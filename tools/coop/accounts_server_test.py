#!/usr/bin/env python3
"""Tests tools/coop/accounts_server.py against a real server on 127.0.0.1 in a temp folder.

    python tools/coop/accounts_server_test.py    # unattended; prints PASS or FAIL. No build, no ROM, no network.

Starts the server on a free loopback port with a SQLite database in the system temp folder (nothing from the game),
then calls it with plain HTTP requests: sign-up rules, sign-in, tokens, profile sync, logout, delete, the rate limit,
closed sign-ups, persistence over a restart, and checks that neither the password nor the token is stored in clear.
Exit code 0 when every check holds, 1 otherwise.
"""
import base64
import contextlib
import io
import json
import socket
import sqlite3
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from contextlib import closing
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import accounts_server as accounts  # noqa: E402

CHECKS = 0
FAILS = 0


def check(ok, what):
    global CHECKS, FAILS
    CHECKS += 1
    if not ok:
        FAILS += 1
        print(f"FAIL {what}")


def rgb(r, g, b):
    return [r, g, b]


def is_error(body):
    """Every error reply is a JSON object with a text in "error" (never a bare string)."""
    return isinstance(body, dict) and isinstance(body.get("error"), str) and body["error"] != ""


def raw_call(port, text):
    """Sends raw bytes to 127.0.0.1:port; returns (status, JSON body) for header cases urllib will not send."""
    with socket.create_connection(("127.0.0.1", port), timeout=10) as sock:
        sock.sendall(text.encode("ascii"))
        data = b""
        while True:
            chunk = sock.recv(4096)
            if not chunk:
                break
            data += chunk
    head, _, body = data.partition(b"\r\n\r\n")
    return int(head.split(b" ")[1]), json.loads(body.decode("utf-8")) if body else {}


def profile(name="ANA", picture=b"", scheme=0, accent=0, custom=None, accent_custom=None, wingman=0):
    return {"name": name, "picture": base64.b64encode(picture).decode("ascii") if picture else "",
            "scheme": scheme, "accent": accent, "custom": custom or rgb(8, 10, 20),
            "accent_custom": accent_custom or rgb(30, 40, 50), "wingman": wingman}


class Client:
    """Calls a server on 127.0.0.1: it is the account server under test; nothing else is contacted."""

    def __init__(self, port):
        self.base = f"http://127.0.0.1:{port}"

    def call(self, method, path, body=None, token=None, raw=None):
        data = raw if raw is not None else (json.dumps(body).encode("utf-8") if body is not None else None)
        request = urllib.request.Request(self.base + path, data=data, method=method)
        if data is not None:
            request.add_header("Content-Type", "application/json")
        if token is not None:
            request.add_header("Authorization", "Bearer " + token)
        try:
            with urllib.request.urlopen(request, timeout=10) as response:
                return response.status, json.loads(response.read().decode("utf-8"))
        except urllib.error.HTTPError as error:
            text = error.read().decode("utf-8")
            return error.code, json.loads(text) if text else {}


def start(db_path, allow_register=True):
    server = accounts.create_server("127.0.0.1", 0, db_path, allow_register=allow_register)
    thread = threading.Thread(target=server.serve_forever, kwargs={"poll_interval": 0.05}, daemon=True)
    thread.start()
    return server, thread


def stop(server, thread):
    server.shutdown()
    server.server_close()
    thread.join(5)


def test_rules():
    check(accounts.valid_username("ana_01") and accounts.valid_username("ABC"), "rules: usernames 3 to 20 letters, digits, _")
    for bad in ("ab", "a" * 21, "ana-01", "ana 01", "aná", ""):
        check(not accounts.valid_username(bad), f"rules: username {bad!r} is refused")
    check(accounts.valid_password("secret123") and accounts.valid_password(" " * 8) and accounts.valid_password("x" * 64),
          "rules: passwords 8 to 64 printable characters")
    for bad in ("short7", "x" * 65, "pässwörd123", "tab\there12"):
        check(not accounts.valid_password(bad) if isinstance(bad, str) else False, f"rules: password {bad!r} is refused")
    check(accounts.valid_name("FOX-1") and accounts.valid_name("A") and accounts.valid_name("A B"), "rules: lobby names")
    for bad in ("", "ANA?", "ana", "TOOLONGNAME", " A", "A "):
        check(not accounts.valid_name(bad), f"rules: name {bad!r} is refused")
    stored = accounts.hash_password("secret123")
    check(stored.startswith("scrypt$") or stored.startswith("pbkdf2$"), "rules: password hash names its algorithm")
    check("secret123" not in stored, "rules: the stored hash holds no password")
    check(accounts.check_password("secret123", stored), "rules: the right password matches")
    check(not accounts.check_password("secret124", stored), "rules: a wrong password does not match")
    check(not accounts.check_password("secret123", "garbage"), "rules: a broken hash never matches")
    check(accounts.hash_password("secret123") != stored, "rules: two hashes of one password differ (salt)")


def test_main():
    with tempfile.TemporaryDirectory(prefix="accounts-server-") as name:
        db = str(Path(name) / "accounts.sqlite")
        server, thread = start(db)
        port = server.server_address[1]
        client = Client(port)
        try:
            # 1. The service line, unknown paths and broken requests: every error is an object with "error".
            status, body = client.call("GET", "/")
            check(status == 200 and body.get("ok") is True and body.get("service") == "starship-coop-accounts", "root: service line")
            status, body = client.call("GET", "/v1/nope")
            check(status == 404 and is_error(body), "unknown path: 404 with an error object")
            status, body = client.call("GET", "/v1/login")
            check(status == 405 and is_error(body), "wrong method: 405 with an error object")
            status, body = client.call("POST", "/v1/login", raw=b"{not json")
            check(status == 400 and is_error(body), "bad JSON: 400 with an error object")
            status, body = client.call("POST", "/v1/login", raw=b"[" + b" " * (accounts.MAX_BODY + 10) + b"]")
            check(status == 413 and is_error(body), "oversize body: 413 with an error object")
            status, body = raw_call(port, "POST /v1/login HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n")
            check(status == 411 and is_error(body), "no Content-Length: 411 with an error object")
            status, body = raw_call(port, "POST /v1/login HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 1_0\r\nConnection: close\r\n\r\n")
            check(status == 400 and is_error(body), "odd Content-Length: 400 with an error object, not 500")

            # 2. Sign-up checks.
            p = profile("ANA")
            for label, body_in in (("short username", {"username": "ab", "password": "secret123", "profile": p}),
                                   ("bad password", {"username": "ana_01", "password": "short", "profile": p}),
                                   ("lower name", {"username": "ana_01", "password": "secret123", "profile": profile("ana")}),
                                   ("long name", {"username": "ana_01", "password": "secret123", "profile": profile("TOOLONGNM")}),
                                   ("bad scheme", {"username": "ana_01", "password": "secret123", "profile": profile(scheme=9)}),
                                   ("bad accent", {"username": "ana_01", "password": "secret123", "profile": profile(accent=10)}),
                                   ("bad color", {"username": "ana_01", "password": "secret123", "profile": profile(custom=[0, 0, 256])}),
                                   ("bad wingman", {"username": "ana_01", "password": "secret123", "profile": profile(wingman=4)}),
                                   ("no profile", {"username": "ana_01", "password": "secret123"})):
                status, reply = client.call("POST", "/v1/register", body_in)
                check(status == 400 and "error" in reply, f"register: {label} refused with 400")
            short_picture = base64.b64encode(b"x" * 100).decode("ascii")
            status, reply = client.call("POST", "/v1/register", {"username": "ana_01", "password": "secret123", "profile": {**p, "picture": short_picture}})
            check(status == 400, "register: picture of the wrong size refused")
            status, reply = client.call("POST", "/v1/register", {"username": "ana_01", "password": "secret123", "profile": {**p, "picture": "!!!!"}})
            check(status == 400, "register: picture that is not base64 refused")

            # 3. A good sign-up, and the same username again in other case.
            status, body = client.call("POST", "/v1/register", {"username": "Ana_01", "password": "secret123", "profile": p})
            check(status == 201 and body.get("username") == "ana_01", "register: 201 and the username in lower case")
            token = body.get("token", "")
            check(len(token) == 64 and all(c in "0123456789abcdef" for c in token), "register: a 64-hex token")
            check(body.get("profile") == p, "register: the profile comes back as sent")
            status, reply = client.call("POST", "/v1/register", {"username": "ANA_01", "password": "another123", "profile": p})
            check(status == 409 and "taken" in reply.get("error", ""), "register: a taken username (any case) is 409")

            # 4. Sign-in checks, wrong passwords and the same error for an unknown user.
            status, reply = client.call("POST", "/v1/login", {"username": "ana_01", "password": "wrongpass1"})
            check(status == 401 and reply.get("error") == "wrong username or password", "login: wrong password is 401")
            status, reply = client.call("POST", "/v1/login", {"username": "nobody_1", "password": "secret123"})
            check(status == 401 and reply.get("error") == "wrong username or password", "login: unknown user gets the same 401")
            status, body = client.call("POST", "/v1/login", {"username": "ANA_01", "password": "secret123"})
            check(status == 200 and body.get("username") == "ana_01", "login: 200, username in lower case")
            token2 = body.get("token", "")
            check(len(token2) == 64 and token2 != token, "login: a new token")
            status, reply = client.call("GET", "/v1/profile", token=token)
            check(status == 401, "login: the old token stops working")
            status, body = client.call("GET", "/v1/profile", token=token2)
            check(status == 200 and body.get("username") == "ana_01" and body.get("profile") == p, "profile: GET returns the profile")
            status, reply = client.call("GET", "/v1/profile")
            check(status == 401 and reply.get("error") == "not signed in", "profile: GET without a token is 401")
            status, reply = client.call("GET", "/v1/profile", token="0" * 64)
            check(status == 401, "profile: GET with an unknown token is 401")

            # 5. Profile sync: a picture and colors go up and come back.
            picture = bytes((i * 7 + 3) % 256 for i in range(accounts.PICTURE_BYTES))
            new_p = profile("FOX-1", picture=picture, scheme=8, accent=9, custom=rgb(1, 2, 3), accent_custom=rgb(250, 251, 252), wingman=3)
            status, body = client.call("PUT", "/v1/profile", {"profile": new_p}, token=token2)
            check(status == 200 and body.get("profile") == new_p, "profile: PUT returns the new profile")
            check(len(body.get("profile", {}).get("picture", "")) == 9216, "profile: the picture is 9216 base64 characters")
            status, body = client.call("GET", "/v1/profile", token=token2)
            check(status == 200 and body.get("profile") == new_p, "profile: GET returns the saved profile")
            check(base64.b64decode(body["profile"]["picture"]) == picture, "profile: the picture bytes are unchanged")
            status, reply = client.call("PUT", "/v1/profile", {"profile": {**new_p, "name": "bad name"}}, token=token2)
            check(status == 400, "profile: PUT with a bad name is 400")
            status, reply = client.call("PUT", "/v1/profile", {"profile": new_p}, token="0" * 64)
            check(status == 401, "profile: PUT with an unknown token is 401")
            with closing(sqlite3.connect(db)) as conn:
                row = conn.execute("SELECT display_name, password FROM accounts WHERE username = 'ana_01'").fetchone()
            check(row is not None and row[0] == "FOX-1", "store: the display name follows the profile")
            check(row is not None and row[1].startswith("scrypt$") and "secret123" not in row[1], "store: the password is a salted hash")
            raw = Path(db).read_bytes()
            check(b"secret123" not in raw and token2.encode() not in raw, "store: neither the password nor the token is in the database file")

            # 6. Logout ends the token; signing in again works.
            status, body = client.call("POST", "/v1/logout", token=token2)
            check(status == 200 and body.get("ok") is True, "logout: 200 ok")
            status, reply = client.call("GET", "/v1/profile", token=token2)
            check(status == 401, "logout: the token stops working")
            status, reply = client.call("POST", "/v1/logout", token=token2)
            check(status == 401, "logout: a second logout is 401")

            # 7. Closed sign-ups: new accounts refused, sign-in still fine.
            server.allow_register = False
            status, reply = client.call("POST", "/v1/register", {"username": "bob_02", "password": "secret123", "profile": profile("BOB")})
            check(status == 403 and "closed" in reply.get("error", ""), "closed: sign-up refused with 403")
            status, body = client.call("POST", "/v1/login", {"username": "ana_01", "password": "secret123"})
            check(status == 200, "closed: an existing account still signs in")
            server.allow_register = True
            token3 = body.get("token", "")

            # 8. The rate limit on wrong passwords: after the limit the right password waits for the window to pass.
            server.login_max_fails = 3
            server.login_window = 0.4
            for i in range(3):
                status, reply = client.call("POST", "/v1/login", {"username": "ana_01", "password": "wrongpass1"})
                check(status == 401, f"limit: wrong password {i + 1} is 401")
            status, reply = client.call("POST", "/v1/login", {"username": "ana_01", "password": "secret123"})
            check(status == 429 and "too many" in reply.get("error", ""), "limit: the next try is 429, even with the right password")
            status, reply = client.call("POST", "/v1/login", {"username": "ana_01", "password": "secret123"})
            check(status == 429, "limit: still 429 right after")
            time.sleep(0.45)
            status, body = client.call("POST", "/v1/login", {"username": "ana_01", "password": "secret123"})
            check(status == 200, "limit: signs in again after the window")
            token4 = body.get("token", "")

            # 9. Delete: wrong password refused and rate-limited, right password removes the account and its token.
            status, reply = client.call("DELETE", "/v1/account", {"password": "wrongpass1"}, token=token4)
            check(status == 401 and reply.get("error") == "wrong password", "delete: wrong password is 401")
            for i in range(2):
                status, reply = client.call("DELETE", "/v1/account", {"password": "wrongpass1"}, token=token4)
                check(status == 401, f"delete: wrong password {i + 2} is 401")
            status, reply = client.call("DELETE", "/v1/account", {"password": "secret123"}, token=token4)
            check(status == 429 and "too many" in reply.get("error", ""),
                  "delete: the next try is 429, even with the right password")
            time.sleep(0.45)
            status, body = client.call("DELETE", "/v1/account", {"password": "secret123"}, token=token4)
            check(status == 200 and body.get("ok") is True, "delete: 200 ok after the window")
            status, reply = client.call("GET", "/v1/profile", token=token4)
            check(status == 401, "delete: the token is gone with the account")
            status, reply = client.call("POST", "/v1/login", {"username": "ana_01", "password": "secret123"})
            check(status == 401, "delete: the account cannot sign in")
            status, body = client.call("POST", "/v1/register", {"username": "ana_01", "password": "secret123", "profile": p})
            check(status == 201, "delete: the username can be used again")
            token5 = body.get("token", "")

            # 10. An expired token is refused.
            with closing(sqlite3.connect(db)) as conn, conn:
                conn.execute("UPDATE accounts SET token_expires = ? WHERE username = 'ana_01'", (int(time.time()) - 10,))
            status, reply = client.call("GET", "/v1/profile", token=token5)
            check(status == 401, "expiry: an expired token is 401")

            # 11. Restart: the accounts and profile are still there, the token stays valid.
            stop(server, thread)
            server, thread = start(db)
            client = Client(server.server_address[1])
            status, body = client.call("POST", "/v1/login", {"username": "ana_01", "password": "secret123"})
            check(status == 200 and body.get("profile", {}).get("name") == "ANA", "restart: the account is still there")
            status, body = client.call("POST", "/v1/login", {"username": "bob_02", "password": "secret123"})
            check(status == 401, "restart: no account was made while sign-ups were closed")
            check(token3 != "" and token4 != "" and token5 != "", "tokens: every sign-in gave a token")
        finally:
            stop(server, thread)


def test_cli():
    """--check, the announcement and a bad port, without starting a server for long."""
    lines = accounts.announcement("127.0.0.1", 36101, "/tmp/accounts.sqlite", True)
    text = "\n".join(lines)
    check("http://127.0.0.1:36101" in text, "cli: the local announcement gives the URL to type")
    check("Sign-ups: open" in text and "HTTPS" not in text, "cli: open sign-ups, no HTTPS note on localhost")
    lines = accounts.announcement("0.0.0.0", 36101, "accounts.sqlite", False, address="198.51.100.10")
    text = "\n".join(lines)
    check("http://198.51.100.10:36101" in text and "HTTPS" in text, "cli: a public listen warns about HTTPS")
    check("Sign-ups: closed" in text, "cli: --no-register is shown")
    quiet = contextlib.redirect_stdout(io.StringIO())
    errors = contextlib.redirect_stderr(io.StringIO())
    with quiet, errors:
        check(accounts.main(["--check", "--local", "--port", "36201"]) == 0, "cli: --check returns 0")
    with tempfile.TemporaryDirectory(prefix="accounts-cli-") as name:
        hold = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        hold.bind(("127.0.0.1", 0))
        hold.listen(1)
        try:
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                code = accounts.main(["--local", "--port", str(hold.getsockname()[1]), "--db", str(Path(name) / "a.sqlite")])
            check(code == 1, "cli: a port in use stops with exit code 1")
        finally:
            hold.close()


def main():
    test_rules()
    test_main()
    test_cli()
    print(f"{'PASS' if FAILS == 0 else 'FAIL'} {CHECKS} checks, {FAILS} failed")
    return 0 if FAILS == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
