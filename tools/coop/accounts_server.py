#!/usr/bin/env python3
"""Starship Co-op Open Net accounts server helper: a small account server for the game's Open Net tab.

    python accounts-server.py                  # all interfaces, port 36101, database accounts.sqlite in this folder
    python accounts-server.py --port 36201
    python accounts-server.py --local          # 127.0.0.1 only, for games on this computer
    python accounts-server.py --no-register    # close new sign-ups (existing accounts can still sign in)
    python accounts-server.py --db PATH        # SQLite database file (default: accounts.sqlite)
    python accounts-server.py --check          # only show what would run and stop

The Account box on the Open Net tab signs in to this server (or creates an account). The server keeps each player's
profile - lobby name, 48 x 48 picture, ship colors and preferred wingman - so it follows the player to any PC. The
game talks to it with small JSON requests over HTTP; there is no HTML page.

What it stores, in one SQLite file, per account: the username (lower case), a salted scrypt hash of the password
(never the password itself), the profile, and one sign-in token, itself stored only as a SHA-256 hash. A new sign-in
replaces the old token, so an account is signed in on one PC at a time. A token lasts 30 days.

Security: use it on localhost or a trusted network only, or put it behind HTTPS (for example Caddy, with an automatic
certificate, in front of 127.0.0.1:36101). Without HTTPS the password travels in clear text. Five wrong passwords for
one username from one address within a minute stop tries for that username until the minute is over.
--no-register closes new sign-ups; DELETE /v1/account deletes an account and its profile.

Requests (JSON bodies, at most 16 KB; replies are JSON):
    POST   /v1/register {"username","password","profile"} -> 201 {"username","token","profile"}
    POST   /v1/login    {"username","password"}           -> 200 {"username","token","profile"}
    GET    /v1/profile  (Authorization: Bearer <token>)   -> 200 {"username","profile"}
    PUT    /v1/profile  (Bearer token) {"profile"}        -> 200 {"username","profile"}
    POST   /v1/logout   (Bearer token)                    -> 200 {"ok":true}
    DELETE /v1/account  (Bearer token) {"password"}       -> 200 {"ok":true}
    GET    /                                              -> 200 {"ok":true,"service":"starship-coop-accounts"}
Errors carry {"error":"..."} with HTTP 400, 401, 403, 404, 405, 409, 413, 429 or 500.

A profile is {"name","picture","scheme","accent","custom":[r,g,b],"accent_custom":[r,g,b],"wingman"}: name holds 1 to
8 characters from A-Z 0-9 space - . ! :, picture is base64 of 48 x 48 x 3 bytes or "", scheme is 0 to 8, accent is
0 to 9, each color is 0 to 255, and wingman is 0 (none) or 1 to 3. The game checks the same rules in
src/port/coop/net/account.c.

Needs Python 3.8 or newer and nothing outside the standard library. Exit code 0 when the server stops with Ctrl+C or
when --check succeeds, 1 when it cannot start. python tools/coop/accounts_server_test.py tests this file.
"""
import argparse
import base64
import binascii
import hashlib
import hmac
import json
import re
import secrets
import socket
import sqlite3
import sys
import threading
import time
from contextlib import closing
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

DEFAULT_PORT = 36101
MAX_BODY = 16384
TOKEN_TTL_SECONDS = 30 * 24 * 3600
LOGIN_MAX_FAILS = 5
LOGIN_WINDOW_SECONDS = 60.0
SCRYPT_N, SCRYPT_R, SCRYPT_P = 2 ** 14, 8, 1
PBKDF2_ROUNDS = 600000
PICTURE_BYTES = 48 * 48 * 3
PICTURE_B64_MAX = (PICTURE_BYTES // 3 + 1) * 4
NAME_CHARS = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.!:"
NAME_MAX = 8
USERNAME_RE = re.compile(r"[A-Za-z0-9_]{3,20}")
TOKEN_RE = re.compile(r"[0-9a-f]{64}")
SCHEMES, ACCENTS, WINGMAN_MAX = 9, 10, 3

SCHEMA = """
CREATE TABLE IF NOT EXISTS accounts (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    username TEXT NOT NULL UNIQUE,
    display_name TEXT NOT NULL,
    password TEXT NOT NULL,
    token_hash TEXT,
    token_expires INTEGER,
    profile TEXT NOT NULL,
    created INTEGER NOT NULL,
    updated INTEGER NOT NULL
)
"""


# ---- Passwords, tokens and rules (the same rules as src/port/coop/net/account.c) ----

def hash_password(password):
    """A self-describing salted hash: 'scrypt$n$r$p$<salt hex>$<hash hex>', else 'pbkdf2$<rounds>$<salt>$<hash>'."""
    salt = secrets.token_bytes(16)
    try:
        digest = hashlib.scrypt(password.encode("utf-8"), salt=salt, n=SCRYPT_N, r=SCRYPT_R, p=SCRYPT_P, dklen=32,
                                maxmem=64 * 1024 * 1024)
        return f"scrypt${SCRYPT_N}${SCRYPT_R}${SCRYPT_P}${salt.hex()}${digest.hex()}"
    except (AttributeError, ValueError):
        digest = hashlib.pbkdf2_hmac("sha256", password.encode("utf-8"), salt, PBKDF2_ROUNDS, dklen=32)
        return f"pbkdf2${PBKDF2_ROUNDS}${salt.hex()}${digest.hex()}"


def check_password(password, stored):
    """True when password matches the stored hash; constant-time compare. A broken hash counts as no match."""
    parts = stored.split("$")
    try:
        if parts[0] == "scrypt" and len(parts) == 6:
            n, r, p, salt, want = int(parts[1]), int(parts[2]), int(parts[3]), bytes.fromhex(parts[4]), bytes.fromhex(parts[5])
            got = hashlib.scrypt(password.encode("utf-8"), salt=salt, n=n, r=r, p=p, dklen=len(want), maxmem=64 * 1024 * 1024)
        elif parts[0] == "pbkdf2" and len(parts) == 4:
            rounds, salt, want = int(parts[1]), bytes.fromhex(parts[2]), bytes.fromhex(parts[3])
            got = hashlib.pbkdf2_hmac("sha256", password.encode("utf-8"), salt, rounds, dklen=len(want))
        else:
            return False
    except (ValueError, binascii.Error):
        return False
    return hmac.compare_digest(got, want)


def new_token():
    return secrets.token_hex(32)


def token_hash(token):
    return hashlib.sha256(token.encode("ascii")).hexdigest()


def valid_username(text):
    return isinstance(text, str) and USERNAME_RE.fullmatch(text) is not None


def valid_password(text):
    return (isinstance(text, str) and 8 <= len(text) <= 64
            and all(0x20 <= ord(c) <= 0x7E for c in text))


def valid_name(text):
    """A lobby name: 1 to 8 characters from NAME_CHARS, no space at either end (the game's name rules)."""
    return (isinstance(text, str) and 1 <= len(text) <= NAME_MAX and text == text.strip()
            and all(c in NAME_CHARS for c in text))


def valid_rgb(value):
    return (isinstance(value, list) and len(value) == 3
            and all(isinstance(c, int) and not isinstance(c, bool) and 0 <= c <= 255 for c in value))


def clean_profile(value):
    """The profile with only its known fields, or ValueError with the reason it is not valid."""
    if not isinstance(value, dict):
        raise ValueError("profile must be an object")
    name = value.get("name")
    if not valid_name(name):
        raise ValueError("profile name must be 1 to 8 characters: A-Z, 0-9, space and - . ! :")
    picture = value.get("picture", "")
    if not isinstance(picture, str) or len(picture) > PICTURE_B64_MAX:
        raise ValueError("picture must be base64 of a 48 x 48 x 3 byte picture")
    if picture:
        try:
            raw = base64.b64decode(picture.encode("ascii"), validate=True)
        except (binascii.Error, ValueError, UnicodeEncodeError):
            raise ValueError("picture is not base64") from None
        if len(raw) != PICTURE_BYTES:
            raise ValueError("picture must be 48 x 48 x 3 bytes (6912)")
    profile = {"name": name, "picture": picture}
    for label, low, high in (("scheme", 0, SCHEMES - 1), ("accent", 0, ACCENTS - 1), ("wingman", 0, WINGMAN_MAX)):
        number = value.get(label)
        if not isinstance(number, int) or isinstance(number, bool) or not (low <= number <= high):
            raise ValueError(f"{label} must be {low} to {high}")
        profile[label] = number
    for label in ("custom", "accent_custom"):
        if not valid_rgb(value.get(label)):
            raise ValueError(f"{label} must be three numbers 0 to 255")
        profile[label] = list(value[label])
    return profile


# ---- Storage ----

def connect(db_path):
    conn = sqlite3.connect(db_path, timeout=5.0)
    conn.row_factory = sqlite3.Row
    return conn


def init_db(db_path):
    with closing(connect(db_path)) as conn:
        conn.execute(SCHEMA)
        conn.commit()


class AccountServer(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, address, db_path, allow_register=True):
        self.db_path = str(db_path)
        self.allow_register = allow_register
        self.login_max_fails = LOGIN_MAX_FAILS
        self.login_window = LOGIN_WINDOW_SECONDS
        self.failures = {}  # (address, username) -> [time, ...] of the wrong passwords within the window
        self.failures_lock = threading.Lock()
        # Checked against when a username is unknown, so a wrong username takes as long as a wrong password
        # (the answer is the same 401 for both).
        self.dummy_hash = hash_password("not-a-real-account-password")
        init_db(self.db_path)
        super().__init__(address, AccountHandler)

    def _recent_fails(self, address, username, now):
        key = (address, username)
        kept = [t for t in self.failures.get(key, []) if now - t < self.login_window]
        if kept:
            self.failures[key] = kept
        else:
            self.failures.pop(key, None)
        return kept

    def too_many_fails(self, address, username):
        with self.failures_lock:
            return len(self._recent_fails(address, username, time.monotonic())) >= self.login_max_fails

    def note_fail(self, address, username):
        now = time.monotonic()
        with self.failures_lock:
            kept = self._recent_fails(address, username, now)
            kept.append(now)
            self.failures[(address, username)] = kept
            if len(self.failures) > 1000:
                # A busy server with many made-up usernames: forget the keys whose fails have all run out.
                self.failures = {key: times for key, times in self.failures.items()
                                 if any(now - t < self.login_window for t in times)}

    def clear_fails(self, address, username):
        with self.failures_lock:
            self.failures.pop((address, username), None)


class AccountHandler(BaseHTTPRequestHandler):
    server_version = "StarshipCoopAccounts/1"

    def log_message(self, fmt, *args):
        pass  # quiet: the start lines are printed once by main()

    def do_GET(self):
        self._handle("GET")

    def do_POST(self):
        self._handle("POST")

    def do_PUT(self):
        self._handle("PUT")

    def do_DELETE(self):
        self._handle("DELETE")

    def _send(self, status, obj):
        data = json.dumps(obj, separators=(",", ":"), ensure_ascii=True).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def _handle(self, method):
        try:
            self._route(method)
        except OSError:
            pass  # the client closed the connection
        except Exception:  # a bug or a broken database must not stop the server for other players
            try:
                self._send(500, {"error": "the account server had a problem"})
            except OSError:
                pass

    def _read_json(self):
        """(obj, None) for a small JSON object body, else (None, (status, message))."""
        length = self.headers.get("Content-Length")
        if length is None or length == "":
            return None, (411, "Content-Length is needed")
        if not (length.isascii() and length.isdigit()):
            return None, (400, "Content-Length is not a number")
        size = int(length)
        if size > MAX_BODY:
            return None, (413, "request body is too big")
        raw = self.rfile.read(size) if size else b""
        try:
            value = json.loads(raw.decode("utf-8")) if raw else {}
        except (ValueError, UnicodeDecodeError):
            return None, (400, "body is not JSON")
        if not isinstance(value, dict):
            return None, (400, "body must be a JSON object")
        return value, None

    def _bearer(self):
        header = self.headers.get("Authorization", "")
        if not header.startswith("Bearer "):
            return None
        token = header[len("Bearer "):].strip()
        return token if TOKEN_RE.fullmatch(token) else None

    def _account_for_token(self, conn, token):
        row = conn.execute("SELECT * FROM accounts WHERE token_hash = ?", (token_hash(token),)).fetchone()
        if (row is None) or (row["token_expires"] is None) or (row["token_expires"] < time.time()):
            return None
        return row

    def _route(self, method):
        path = self.path.split("?", 1)[0]
        if path == "/":
            if method != "GET":
                self._send(405, {"error": "method not allowed"})
                return
            self._send(200, {"ok": True, "service": "starship-coop-accounts"})
            return
        allowed = {"/v1/register": ("POST",), "/v1/login": ("POST",), "/v1/profile": ("GET", "PUT"),
                   "/v1/logout": ("POST",), "/v1/account": ("DELETE",)}.get(path)
        if allowed is None:
            self._send(404, {"error": "not found"})
            return
        if method not in allowed:
            self._send(405, {"error": "method not allowed"})
            return
        address = self.client_address[0]
        if path == "/v1/register":
            self._register(address)
        elif path == "/v1/login":
            self._login(address)
        elif path == "/v1/profile":
            self._profile(method)
        elif path == "/v1/logout":
            self._logout()
        else:
            self._delete()

    def _register(self, address):
        if not self.server.allow_register:
            self._send(403, {"error": "sign-ups are closed on this server"})
            return
        body, problem = self._read_json()
        if problem:
            self._send(problem[0], {"error": problem[1]})
            return
        username, password = body.get("username"), body.get("password")
        if not valid_username(username):
            self._send(400, {"error": "username must be 3 to 20 letters, digits or _"})
            return
        if not valid_password(password):
            self._send(400, {"error": "password must be 8 to 64 printable characters"})
            return
        try:
            profile = clean_profile(body.get("profile"))
        except ValueError as error:
            self._send(400, {"error": str(error)})
            return
        username = username.lower()
        token = new_token()
        now = int(time.time())
        try:
            with closing(connect(self.server.db_path)) as conn:
                with conn:
                    conn.execute("INSERT INTO accounts (username, display_name, password, token_hash, token_expires,"
                                 " profile, created, updated) VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
                                 (username, profile["name"], hash_password(password), token_hash(token),
                                  now + TOKEN_TTL_SECONDS, json.dumps(profile, separators=(",", ":")), now, now))
        except sqlite3.IntegrityError:
            self._send(409, {"error": "that username is taken"})
            return
        self._send(201, {"username": username, "token": token, "profile": profile})

    def _login(self, address):
        body, problem = self._read_json()
        if problem:
            self._send(problem[0], {"error": problem[1]})
            return
        username, password = body.get("username"), body.get("password")
        if not valid_username(username) or not valid_password(password):
            self._send(400, {"error": "username and password are needed"})
            return
        username = username.lower()
        if self.server.too_many_fails(address, username):
            self._send(429, {"error": "too many tries, wait a minute"})
            return
        token = new_token()
        now = int(time.time())
        with closing(connect(self.server.db_path)) as conn:
            row = conn.execute("SELECT * FROM accounts WHERE username = ?", (username,)).fetchone()
            matched = check_password(password, row["password"] if row is not None else self.server.dummy_hash)
            if (row is None) or not matched:
                self.server.note_fail(address, username)
                self._send(401, {"error": "wrong username or password"})
                return
            self.server.clear_fails(address, username)
            with conn:
                conn.execute("UPDATE accounts SET token_hash = ?, token_expires = ? WHERE id = ?",
                             (token_hash(token), now + TOKEN_TTL_SECONDS, row["id"]))
        self._send(200, {"username": username, "token": token, "profile": json.loads(row["profile"])})

    def _profile(self, method):
        token = self._bearer()
        if token is None:
            self._send(401, {"error": "not signed in"})
            return
        with closing(connect(self.server.db_path)) as conn:
            row = self._account_for_token(conn, token)
            if row is None:
                self._send(401, {"error": "not signed in"})
                return
            if method == "GET":
                self._send(200, {"username": row["username"], "profile": json.loads(row["profile"])})
                return
            body, problem = self._read_json()
            if problem:
                self._send(problem[0], {"error": problem[1]})
                return
            try:
                profile = clean_profile(body.get("profile"))
            except ValueError as error:
                self._send(400, {"error": str(error)})
                return
            with conn:
                conn.execute("UPDATE accounts SET display_name = ?, profile = ?, updated = ? WHERE id = ?",
                             (profile["name"], json.dumps(profile, separators=(",", ":")), int(time.time()), row["id"]))
        self._send(200, {"username": row["username"], "profile": profile})

    def _logout(self):
        token = self._bearer()
        if token is None:
            self._send(401, {"error": "not signed in"})
            return
        with closing(connect(self.server.db_path)) as conn:
            row = self._account_for_token(conn, token)
            if row is None:
                self._send(401, {"error": "not signed in"})
                return
            with conn:
                conn.execute("UPDATE accounts SET token_hash = NULL, token_expires = NULL WHERE id = ?", (row["id"],))
        self._send(200, {"ok": True})

    def _delete(self):
        token = self._bearer()
        if token is None:
            self._send(401, {"error": "not signed in"})
            return
        body, problem = self._read_json()
        if problem:
            self._send(problem[0], {"error": problem[1]})
            return
        password = body.get("password")
        if not isinstance(password, str):
            self._send(400, {"error": "password is needed"})
            return
        address = self.client_address[0]
        with closing(connect(self.server.db_path)) as conn:
            row = self._account_for_token(conn, token)
            if row is None:
                self._send(401, {"error": "not signed in"})
                return
            username = row["username"]
            if self.server.too_many_fails(address, username):
                self._send(429, {"error": "too many tries, wait a minute"})
                return
            if not check_password(password, row["password"]):
                self.server.note_fail(address, username)
                self._send(401, {"error": "wrong password"})
                return
            self.server.clear_fails(address, username)
            with conn:
                conn.execute("DELETE FROM accounts WHERE id = ?", (row["id"],))
        self._send(200, {"ok": True})


def create_server(host="127.0.0.1", port=DEFAULT_PORT, db_path="accounts.sqlite", allow_register=True):
    """The HTTP server bound to host:port with its database at db_path, ready for serve_forever() (tests use port 0)."""
    return AccountServer((host, int(port)), db_path, allow_register=allow_register)


def port_number(text):
    try:
        port = int(text)
    except ValueError as error:
        raise argparse.ArgumentTypeError(f"not a port number: {text!r}") from error
    if not 1 <= port <= 65535:
        raise argparse.ArgumentTypeError(f"port out of range 1..65535: {port}")
    return port


def local_address():
    """This computer's address on the local network, or 127.0.0.1 when it has none."""
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.connect(("10.255.255.255", 1))  # no packet is sent: this only selects the outgoing interface
            address = sock.getsockname()[0]
            if address and not address.startswith("0."):
                return address
    except OSError:
        pass
    return "127.0.0.1"


def announcement(host, port, db_path, allow_register, address=None):
    """The lines printed before the server starts: the address to type in the game, the database and the HTTPS note."""
    local = host in ("127.0.0.1", "localhost")
    address = "127.0.0.1" if local else (local_address() if address is None else address)
    lines = ["Accounts server for Starship Co-op"]
    if local:
        lines.append(f"  Listening: 127.0.0.1 on port {port} (HTTP), this computer only")
    else:
        lines.append(f"  Listening: all interfaces on port {port} (HTTP)")
    lines.append(f"  Account server field in the game (Open Net tab): http://{address}:{port}")
    lines.append(f"  Database: {db_path}")
    lines.append("  Sign-ups: open" if allow_register else "  Sign-ups: closed (--no-register)")
    if not local:
        lines.append("  HTTPS: not used. Use this only on localhost or a trusted network; for the internet put this")
        lines.append("  server behind HTTPS (for example Caddy) so passwords do not travel in clear text.")
    lines.append("  In the game: open the Co-op window (F1, then Co-op), tab Open Net, Account box.")
    lines.append("  Stop the server with Ctrl+C.")
    return lines


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", type=port_number, default=DEFAULT_PORT, help=f"HTTP port (default {DEFAULT_PORT})")
    parser.add_argument("--host", default=None, help="address to listen on (default: all interfaces, or 127.0.0.1 with --local)")
    parser.add_argument("--local", action="store_true", help="listen on 127.0.0.1 only, for games on this computer")
    parser.add_argument("--db", default="accounts.sqlite", help="SQLite database file (default: accounts.sqlite)")
    parser.add_argument("--no-register", action="store_true", help="close new sign-ups; existing accounts can still sign in")
    parser.add_argument("--check", action="store_true", help="show what would run, then stop")
    args = parser.parse_args(argv)
    host = args.host or ("127.0.0.1" if args.local else "0.0.0.0")
    db_path = str(Path(args.db).expanduser().resolve())
    if args.check:
        for line in announcement(host, args.port, db_path, not args.no_register):
            print(line)
        return 0
    try:
        server = create_server(host, args.port, db_path, allow_register=not args.no_register)
    except (OSError, sqlite3.Error) as error:
        print(f"accounts-server: could not start: {error}", file=sys.stderr)
        return 1
    for line in announcement(host, args.port, db_path, not args.no_register):
        print(line)
    sys.stdout.flush()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
