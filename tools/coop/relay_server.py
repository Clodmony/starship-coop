#!/usr/bin/env python3
"""Starship Co-op relay server: lets friends join with a room code, without router port forwarding.

Run it on a computer that players can reach on one UDP port (a VPS or any internet-facing host):

    python3 tools/coop/relay_server.py                 # UDP port 46464
    python3 tools/coop/relay_server.py --port 50000    # another port
    python3 tools/coop/relay_server.py --info-file relay.json   # writes the bound port (for tests)

Admin tools (optional, off by default): add --admin-port 8787 to run a small HTTP server on 127.0.0.1 that shows the
rooms and stats and closes a room. Closing blocks the room code for 30 seconds by default (?seconds=N changes it,
/rooms/CODE/unblock lifts it). Use --admin-bind with care and set --admin-token (or STARSHIP_RELAY_ADMIN_TOKEN) when
other computers can reach the admin port:

    curl -H "Authorization: Bearer TOKEN" http://127.0.0.1:8787/status
    curl -X POST -H "Authorization: Bearer TOKEN" http://127.0.0.1:8787/rooms/ABCD-2345/close

The server keeps no accounts and stores nothing. A host registers a room code (8 upper-case letters or digits) from its
game's UDP socket and must do so again at least every 30 seconds. A client that joins the room gets a UDP socket of its
own on this server, so the host sees a different address for each client. Whole game datagrams are forwarded unchanged in
both directions; the game protocol and its version stay the same. See docs/coop/PROTOCOL.md for the control packets.

The server only forwards data, and game traffic has no encryption: use it with friends you trust.
"""
import argparse
import hmac
import json
import os
import queue
import selectors
import socket
import struct
import sys
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

MAGIC = b"SRCOOPR1"
HEADER_SIZE = 17  # magic (8), type (1), room code (8)
TYPE_HOST_REGISTER = 1
TYPE_CLIENT_JOIN = 2
TYPE_HOST_STATE = 3  # payload: count (1), then count little-endian UDP ports (2 each)
TYPE_PUNCH = 4
TYPE_JOIN_RESULT = 5  # payload: status (1): 0 accepted, 1 no room, 2 full, 3 host closed the room
TYPE_HOST_RESULT = 6  # payload: status (1): 0 registered, 1 room in use, 2 relay full, 3 blocked by an admin
TYPE_CHECK = 7  # room field: a room code, or NO_ROOM_CODE to check the server only
TYPE_CHECK_REPLY = 8  # payload: status (1), player count (1): host plus joined clients
TYPE_HOST_RELEASE = 9  # the host left the room; the relay closes it for every client
NO_ROOM_CODE = b"--------"

JOIN_ACCEPTED = 0
JOIN_NO_ROOM = 1
JOIN_FULL = 2
JOIN_CLOSED = 3

HOST_OK = 0
HOST_ROOM_IN_USE = 1
HOST_FULL = 2
HOST_BLOCKED = 3

CHECK_SERVER_UP = 0
CHECK_ROOM_OPEN = 1
CHECK_ROOM_NOT_FOUND = 2
CHECK_ROOM_FULL = 3

CODE_LEN = 8
MAX_CLIENTS = 16
MAX_TOTAL_CLIENTS = 256  # keeps select() below its 512-socket limit on Windows
MAX_ROOMS = 1024
ROOM_TTL_SECONDS = 30.0
CLIENT_TTL_SECONDS = 20.0
# An admin close blocks the room code this long by default, so a running host cannot reopen it at once.
ADMIN_BLOCK_SECONDS = 30.0
MAX_ADMIN_BLOCK_SECONDS = 3600.0
# A control datagram only needs a few bytes; anything much larger is dropped.
MAX_CONTROL_SIZE = 128


def code_valid(code):
    return len(code) == CODE_LEN and all(65 <= c <= 90 or 48 <= c <= 57 for c in code)


def format_code(code):
    text = code.decode("ascii", "replace") if isinstance(code, bytes) else code
    return text[:4] + "-" + text[4:8]


def normalize_code(text):
    """Accepts ABCD-2345, abcd 2345 and ABCD2345; returns the 8 byte code or None."""
    if text is None:
        return None
    chars = []
    for ch in text:
        if ch in "- \t":
            continue
        if "a" <= ch <= "z":
            ch = ch.upper()
        if not ("A" <= ch <= "Z" or "0" <= ch <= "9"):
            return None
        chars.append(ch)
    code = "".join(chars)
    if len(code) != CODE_LEN:
        return None
    raw = code.encode("ascii")
    return raw if code_valid(raw) else None


class Client:
    def __init__(self, addr, sock, now):
        self.addr = addr
        self.sock = sock
        self.last_seen = now
        self.room = None
        # Where the host's PUNCH came from on this socket, if one arrived: the host's NAT mapping for this path.
        self.punch_addr = None


class Room:
    def __init__(self, code, host_addr, now):
        self.code = code
        self.host_addr = host_addr
        self.last_seen = now
        self.clients = {}  # client addr -> Client


class AdminRequest:
    def __init__(self, method, path):
        self.method = method
        self.path = path
        self.response = None
        self.event = threading.Event()


class Relay:
    def __init__(self, bind, port, verbose=False):
        self.selector = selectors.DefaultSelector()
        self.bind = bind
        self.main = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.main.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.main.bind((bind, port))
        self.main.setblocking(False)
        self.port = self.main.getsockname()[1]
        self.selector.register(self.main, selectors.EVENT_READ, None)
        self.rooms = {}  # room code bytes -> Room
        self.clients = {}  # client addr -> Client
        self.blocked = {}  # room code bytes -> monotonic time when an admin block ends
        self.verbose = verbose
        self.running = True
        self.started = time.monotonic()
        self.next_cleanup = self.started + 1.0
        self.admin_queue = queue.Queue()
        self.stats = {
            "rooms_created": 0,
            "joins": 0,
            "join_refused_not_found": 0,
            "join_refused_full": 0,
            "host_refused_in_use": 0,
            "host_refused_full": 0,
            "host_refused_blocked": 0,
            "rooms_closed_by_host": 0,
            "rooms_closed_by_admin": 0,
            "rooms_expired": 0,
            "checks": 0,
            "forwarded": 0,
            "dropped": 0,
        }

    def close(self):
        for code, room in list(self.rooms.items()):
            self._close_room(code, True, JOIN_CLOSED)
        for client in list(self.clients.values()):
            self._remove_client(client)
        self.rooms.clear()
        try:
            self.selector.unregister(self.main)
        except (KeyError, ValueError):
            pass
        self.selector.close()
        self.main.close()

    def _log(self, text):
        if self.verbose:
            print(f"relay: {text}", flush=True)

    def _send(self, sock, data, addr):
        try:
            sock.sendto(data, addr)
        except OSError:
            pass

    def _send_host_state(self, room):
        payload = bytearray([len(room.clients)])
        for client in room.clients.values():
            payload += struct.pack("<H", client.sock.getsockname()[1])
        packet = MAGIC + bytes([TYPE_HOST_STATE]) + room.code + bytes(payload)
        self._send(self.main, packet, room.host_addr)

    def _send_join_result(self, addr, code, status):
        packet = MAGIC + bytes([TYPE_JOIN_RESULT]) + code + bytes([status])
        self._send(self.main, packet, addr)

    def _send_host_result(self, addr, code, status):
        packet = MAGIC + bytes([TYPE_HOST_RESULT]) + code + bytes([status])
        self._send(self.main, packet, addr)

    def _send_check_reply(self, addr, code_field, status, clients):
        packet = MAGIC + bytes([TYPE_CHECK_REPLY]) + code_field + bytes([status, min(clients, 255)])
        self._send(self.main, packet, addr)

    def _remove_client(self, client):
        room = client.room
        if room is not None:
            room.clients.pop(client.addr, None)
            client.room = None
        self.clients.pop(client.addr, None)
        try:
            self.selector.unregister(client.sock)
        except (KeyError, ValueError):
            pass
        try:
            client.sock.close()
        except OSError:
            pass

    def _close_room(self, code, tell_clients=True, status=JOIN_CLOSED):
        room = self.rooms.pop(code, None)
        if room is None:
            return False
        for client in list(room.clients.values()):
            if tell_clients:
                self._send_join_result(client.addr, code, status)
            self._remove_client(client)
        return True

    def _cleanup(self, now):
        for code, room in list(self.rooms.items()):
            for client in list(room.clients.values()):
                if now - client.last_seen > CLIENT_TTL_SECONDS:
                    self._log(f"client {client.addr} timed out in room {code.decode('ascii')}")
                    self._remove_client(client)
            if now - room.last_seen > ROOM_TTL_SECONDS:
                self.stats["rooms_expired"] += 1
                self._close_room(code, True, JOIN_CLOSED)
                self._log(f"room {code.decode('ascii')} expired")
        for code, until in list(self.blocked.items()):
            if until <= now:
                self.blocked.pop(code, None)

    def _handle_check(self, code, addr):
        self.stats["checks"] += 1
        if code == NO_ROOM_CODE:
            self._send_check_reply(addr, code, CHECK_SERVER_UP, 0)
            return
        room = self.rooms.get(code)
        if room is None:
            self._send_check_reply(addr, code, CHECK_ROOM_NOT_FOUND, 0)
        elif len(room.clients) >= MAX_CLIENTS or len(self.clients) >= MAX_TOTAL_CLIENTS:
            self._send_check_reply(addr, code, CHECK_ROOM_FULL, 1 + len(room.clients))
        else:
            self._send_check_reply(addr, code, CHECK_ROOM_OPEN, 1 + len(room.clients))

    def _handle_control(self, data, addr, now):
        if len(data) < HEADER_SIZE or len(data) > MAX_CONTROL_SIZE or data[:8] != MAGIC:
            return False
        kind = data[8]
        code = data[9:17]
        if kind == TYPE_CHECK:
            if code == NO_ROOM_CODE or code_valid(code):
                self._handle_check(code, addr)
            return True
        if not code_valid(code):
            return True
        if kind == TYPE_HOST_REGISTER:
            if self.blocked.get(code, 0.0) > now:
                self.stats["host_refused_blocked"] += 1
                self._send_host_result(addr, code, HOST_BLOCKED)
                return True
            room = self.rooms.get(code)
            if room is None:
                if len(self.rooms) >= MAX_ROOMS:
                    self.stats["host_refused_full"] += 1
                    self._send_host_result(addr, code, HOST_FULL)
                    return True
                room = Room(code, addr, now)
                self.rooms[code] = room
                self.stats["rooms_created"] += 1
                self._log(f"room {code.decode('ascii')} opened by {addr}")
                self._send_host_result(addr, code, HOST_OK)
                self._send_host_state(room)
            elif room.host_addr != addr:
                self.stats["host_refused_in_use"] += 1
                self._send_host_result(addr, code, HOST_ROOM_IN_USE)
                return True  # another host already has this room code
            else:
                room.last_seen = now
                self._send_host_result(addr, code, HOST_OK)
                self._send_host_state(room)
        elif kind == TYPE_HOST_RELEASE:
            room = self.rooms.get(code)
            if room is not None and room.host_addr == addr:
                self.stats["rooms_closed_by_host"] += 1
                self._close_room(code, True, JOIN_CLOSED)
                self._log(f"room {code.decode('ascii')} closed by host")
        elif kind == TYPE_CLIENT_JOIN:
            room = self.rooms.get(code)
            if room is None:
                self.stats["join_refused_not_found"] += 1
                self._send_join_result(addr, code, JOIN_NO_ROOM)
                return True
            client = room.clients.get(addr)
            if client is not None:
                client.last_seen = now
                self._send_join_result(addr, code, JOIN_ACCEPTED)
            elif len(room.clients) < MAX_CLIENTS and len(self.clients) < MAX_TOTAL_CLIENTS:
                sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                sock.bind((self.bind, 0))
                sock.setblocking(False)
                client = Client(addr, sock, now)
                client.room = room
                room.clients[addr] = client
                self.clients[addr] = client
                self.selector.register(sock, selectors.EVENT_READ, client)
                self.stats["joins"] += 1
                self._log(f"client {addr} joined room {code.decode('ascii')} on port {sock.getsockname()[1]}")
                self._send_join_result(addr, code, JOIN_ACCEPTED)
                self._send_host_state(room)
            else:
                self.stats["join_refused_full"] += 1
                self._send_join_result(addr, code, JOIN_FULL)
        elif kind == TYPE_PUNCH:
            pass  # only opens the host's DNAT mapping; the relay closes it on receipt
        return True

    def _handle_main(self, data, addr, now):
        if self._handle_control(data, addr, now):
            return
        client = self.clients.get(addr)
        if client is None or client.room is None:
            self.stats["dropped"] += 1
            return
        client.last_seen = now
        # A punch from the host opens a NAT mapping that can have another public port than the one of HOST_REGISTER
        # (symmetric NAT); send this client's datagrams there when the punch came from the host's address.
        target = client.punch_addr if client.punch_addr is not None else client.room.host_addr
        self._send(client.sock, data, target)
        self.stats["forwarded"] += 1

    def _handle_client(self, client, data, addr, now):
        # A punch from the host, or any other control datagram, is not game data and goes no farther.
        if len(data) >= HEADER_SIZE and data[:8] == MAGIC:
            if data[8] == TYPE_PUNCH and client.room is not None and addr[0] == client.room.host_addr[0]:
                client.punch_addr = addr
            return
        room = client.room
        if room is None:
            return
        client.last_seen = now
        self._send(self.main, data, client.addr)
        self.stats["forwarded"] += 1

    def _rooms_json(self):
        return [{"code": format_code(code), "clients": len(room.clients)} for code, room in sorted(self.rooms.items())]

    def _status_json(self):
        now = time.monotonic()
        self._cleanup(now)
        return {
            "ok": True,
            "bind": self.bind,
            "port": self.port,
            "uptime_s": round(now - self.started, 1),
            "room_count": len(self.rooms),
            "client_count": len(self.clients),
            "rooms": self._rooms_json(),
            "blocked": [{"code": format_code(code), "seconds_left": round(until - now, 1)}
                        for code, until in sorted(self.blocked.items()) if until > now],
            "stats": dict(self.stats),
        }

    def _admin_response(self, method, path):
        parsed = urllib.parse.urlsplit(path)
        parts = [part for part in parsed.path.split("/") if part]
        if method == "GET" and parsed.path in ("/", "/status", "/stats"):
            return 200, self._status_json()
        if method == "GET" and parsed.path == "/rooms":
            self._cleanup(time.monotonic())
            return 200, {"ok": True, "rooms": self._rooms_json()}
        if method == "POST" and len(parts) == 3 and parts[0] == "rooms" and parts[2] == "unblock":
            code = normalize_code(parts[1])
            if code is None:
                return 400, {"ok": False, "error": "invalid room code"}
            was_blocked = self.blocked.pop(code, None) is not None
            return 200, {"ok": True, "unblocked": format_code(code), "was_blocked": was_blocked}
        code_text = None
        if method == "POST" and len(parts) == 3 and parts[0] == "rooms" and parts[2] == "close":
            code_text = parts[1]
        elif method == "POST" and len(parts) == 2 and parts[0] == "close":
            code_text = parts[1]
        elif method == "DELETE" and len(parts) == 2 and parts[0] == "rooms":
            code_text = parts[1]
        if code_text is not None:
            query = urllib.parse.parse_qs(parsed.query)
            block_seconds = ADMIN_BLOCK_SECONDS
            if "seconds" in query:
                try:
                    block_seconds = float(query["seconds"][0])
                except ValueError:
                    return 400, {"ok": False, "error": "seconds has to be a number"}
                if not (0.0 <= block_seconds <= MAX_ADMIN_BLOCK_SECONDS):
                    return 400, {"ok": False, "error": "seconds has to be from 0 to 3600"}
            code = normalize_code(code_text)
            if code is None:
                return 400, {"ok": False, "error": "invalid room code"}
            if not self._close_room(code, True, JOIN_CLOSED):
                return 404, {"ok": False, "error": "no such room", "room": format_code(code)}
            if block_seconds > 0:
                self.blocked[code] = time.monotonic() + block_seconds
            else:
                self.blocked.pop(code, None)
            self.stats["rooms_closed_by_admin"] += 1
            self._log(f"room {code.decode('ascii')} closed by admin for {block_seconds:g} s")
            return 200, {"ok": True, "closed": format_code(code), "blocked_s": block_seconds}
        return 404, {"ok": False, "error": "not found"}

    def _drain_admin(self):
        while True:
            try:
                request = self.admin_queue.get_nowait()
            except queue.Empty:
                break
            try:
                request.response = self._admin_response(request.method, request.path)
            except Exception as exc:  # keep the admin server alive on a bad request
                request.response = (500, {"ok": False, "error": f"admin error: {exc}"})
            request.event.set()

    def request_admin(self, method, path, timeout=5.0):
        if not self.running:
            return 503, {"ok": False, "error": "relay is stopping"}
        request = AdminRequest(method, path)
        self.admin_queue.put(request)
        if not request.event.wait(timeout):
            return 504, {"ok": False, "error": "relay did not answer in time"}
        return request.response

    def serve(self):
        while self.running:
            self._drain_admin()
            for key, _ in self.selector.select(timeout=0.1):
                now = time.monotonic()
                if key.data is None:
                    for _ in range(128):
                        try:
                            data, addr = self.main.recvfrom(65535)
                        except (BlockingIOError, InterruptedError):
                            break
                        except OSError:
                            break
                        self._handle_main(data, addr, time.monotonic())
                else:
                    client = key.data
                    for _ in range(128):
                        try:
                            data, addr = client.sock.recvfrom(65535)
                        except (BlockingIOError, InterruptedError):
                            break
                        except OSError:
                            break
                        self._handle_client(client, data, addr, time.monotonic())
            self._drain_admin()
            now = time.monotonic()
            if now >= self.next_cleanup:
                self._cleanup(now)
                self.next_cleanup = now + 1.0


class AdminHandler(BaseHTTPRequestHandler):
    relay = None
    token = None

    def log_message(self, fmt, *args):
        pass

    def _authorized(self):
        if self.token is None:
            return True
        header = self.headers.get("Authorization", "")
        prefix = "Bearer "
        if not header.startswith(prefix):
            return False
        return hmac.compare_digest(header[len(prefix):], self.token)

    def _reply(self, status, payload):
        body = json.dumps(payload, separators=(",", ":")).encode("utf-8") + b"\n"
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _dispatch(self, method, path):
        if not self._authorized():
            self._reply(401, {"ok": False, "error": "unauthorized"})
            return
        status, payload = self.relay.request_admin(method, path)
        self._reply(status, payload)

    def do_GET(self):
        self._dispatch("GET", self.path)

    def do_POST(self):
        try:
            length = int(self.headers.get("Content-Length") or 0)
        except ValueError:
            length = 0
        if length > 0:
            self.rfile.read(min(length, 4096))
        self._dispatch("POST", self.path)

    def do_DELETE(self):
        self._dispatch("DELETE", self.path)


def start_admin(relay, bind, port, token):
    class Handler(AdminHandler):
        pass

    Handler.relay = relay
    Handler.token = token
    server = ThreadingHTTPServer((bind, port), Handler)
    server.daemon_threads = True
    thread = threading.Thread(target=server.serve_forever, kwargs={"poll_interval": 0.1}, daemon=True)
    thread.start()
    return server


def main():
    ap = argparse.ArgumentParser(description="Starship Co-op UDP relay server (no port forwarding for players).")
    ap.add_argument("--bind", default="0.0.0.0", help="IPv4 address to bind (default: 0.0.0.0, all interfaces)")
    ap.add_argument("--port", type=int, default=46464, help="UDP port to listen on (default: 46464; 0 picks a free port)")
    ap.add_argument("--info-file", type=Path, help="write the bound address and port to this JSON file")
    ap.add_argument("--verbose", action="store_true", help="log rooms and clients as they come and go")
    ap.add_argument("--admin-port", type=int, default=None,
                    help="HTTP admin port (default: off; 0 picks a free port)")
    ap.add_argument("--admin-bind", default="127.0.0.1",
                    help="IPv4 address for the HTTP admin server (default: 127.0.0.1, local only)")
    ap.add_argument("--admin-token", default=None,
                    help="Bearer token for the admin server (default: STARSHIP_RELAY_ADMIN_TOKEN)")
    args = ap.parse_args()
    if not (0 <= args.port <= 65535):
        ap.error("port has to be from 0 to 65535")
    if args.admin_port is not None and not (0 <= args.admin_port <= 65535):
        ap.error("admin port has to be from 0 to 65535")
    token = args.admin_token if args.admin_token is not None else os.environ.get("STARSHIP_RELAY_ADMIN_TOKEN")
    if token == "":
        token = None
    if args.admin_port is not None and not token and args.admin_bind not in ("127.0.0.1", "localhost", "::1"):
        ap.error("--admin-token is required when --admin-bind is not a loopback address")
    try:
        relay = Relay(args.bind, args.port, args.verbose)
    except OSError as e:
        print(f"relay: cannot bind UDP {args.bind}:{args.port}: {e}", file=sys.stderr)
        return 1
    admin = None
    if args.admin_port is not None:
        try:
            admin = start_admin(relay, args.admin_bind, args.admin_port, token)
        except OSError as e:
            relay.close()
            print(f"relay: cannot bind HTTP admin {args.admin_bind}:{args.admin_port}: {e}", file=sys.stderr)
            return 1
    if args.info_file is not None:
        info = {"bind": args.bind, "port": relay.port}
        if admin is not None:
            info["admin_bind"] = args.admin_bind
            info["admin_port"] = admin.server_address[1]
        args.info_file.write_text(json.dumps(info) + "\n", encoding="utf-8")
    print(f"relay: listening on UDP {relay.bind}:{relay.port}", flush=True)
    if admin is not None:
        print(f"relay: admin HTTP on {args.admin_bind}:{admin.server_address[1]}", flush=True)
    try:
        relay.serve()
    except KeyboardInterrupt:
        pass
    finally:
        relay.running = False
        if admin is not None:
            admin.shutdown()
            admin.server_close()
        relay.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
