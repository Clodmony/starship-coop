#!/usr/bin/env python3
"""Tests for tools/coop/relay_server.py: room errors, host release and takeover, the room-full reply, CHECK replies and
the HTTP admin tools. Starts the real server on loopback; needs Python 3 only (no game, no build).

    python tools/coop/relay_server_test.py
"""
import json
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SERVER = ROOT / "tools" / "coop" / "relay_server.py"

MAGIC = b"SRCOOPR1"
TYPE_HOST_REGISTER = 1
TYPE_CLIENT_JOIN = 2
TYPE_HOST_STATE = 3
TYPE_HOST_RELEASE = 9
TYPE_JOIN_RESULT = 5
TYPE_HOST_RESULT = 6
TYPE_CHECK = 7
TYPE_CHECK_REPLY = 8
NO_ROOM = b"--------"
JOIN_ACCEPTED = 0
JOIN_NO_ROOM = 1
JOIN_FULL = 2
JOIN_CLOSED = 3
HOST_OK = 0
HOST_ROOM_IN_USE = 1
HOST_BLOCKED = 3
CHECK_SERVER_UP = 0
CHECK_ROOM_OPEN = 1
CHECK_ROOM_NOT_FOUND = 2
CHECK_ROOM_FULL = 3
TOKEN = "test-admin-token"


def fail(what):
    raise AssertionError(what)


def control(kind, code, payload=b""):
    if len(code) != 8:
        fail(f"bad test room code {code!r}")
    return MAGIC + bytes([kind]) + code + payload


def udp_socket():
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("127.0.0.1", 0))
    return sock


def recv_control(sock, timeout=2.0):
    sock.settimeout(timeout)
    data, _ = sock.recvfrom(65535)
    if len(data) < 17 or data[:8] != MAGIC:
        fail(f"not a relay control packet: {data[:24]!r}")
    return data[8], data[9:17], data[17:]


def recv_until(sock, kind, code=None, timeout=2.0):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        got_kind, got_code, payload = recv_control(sock, max(0.05, end - time.monotonic()))
        if got_kind == kind and (code is None or got_code == code):
            return payload
    fail(f"no control type {kind} for {code!r}")


def recv_types(sock, kinds, code, timeout=2.0):
    seen = {}
    end = time.monotonic() + timeout
    while len(seen) < len(kinds):
        if time.monotonic() >= end:
            fail(f"only got control types {sorted(seen)} for {code!r}")
        kind, got_code, payload = recv_control(sock, max(0.05, end - time.monotonic()))
        if got_code == code and kind in kinds and kind not in seen:
            seen[kind] = payload
    return seen


def expect_join_result(sock, code, status):
    payload = recv_until(sock, TYPE_JOIN_RESULT, code)
    if payload != bytes([status]):
        fail(f"join result {list(payload)} != [{status}] for {code!r}")


def expect_host_result(sock, code, status):
    payload = recv_until(sock, TYPE_HOST_RESULT, code)
    if payload != bytes([status]):
        fail(f"host result {list(payload)} != [{status}] for {code!r}")


def check(sock, server, code, status, clients=None):
    sock.sendto(control(TYPE_CHECK, code), server)
    payload = recv_until(sock, TYPE_CHECK_REPLY, code)
    if len(payload) != 2 or payload[0] != status:
        fail(f"check {code!r}: got {list(payload)}, wanted status {status}")
    if clients is not None and payload[1] != clients:
        fail(f"check {code!r}: client count {payload[1]} != {clients}")


def main():
    with tempfile.TemporaryDirectory(prefix="relay-test-") as tmp:
        tmp_path = Path(tmp)
        info = tmp_path / "info.json"
        log_path = tmp_path / "server.log"
        log = open(log_path, "w", encoding="utf-8")
        proc = subprocess.Popen(
            [sys.executable, "-u", str(SERVER), "--bind", "127.0.0.1", "--port", "0", "--info-file", str(info),
             "--admin-port", "0", "--admin-token", TOKEN, "--verbose"],
            stdout=log, stderr=subprocess.STDOUT)
        sockets = []
        try:
            deadline = time.monotonic() + 10
            data = None
            while time.monotonic() < deadline:
                if proc.poll() is not None:
                    log.flush()
                    fail(f"relay server exited with {proc.returncode}: "
                         f"{log_path.read_text(encoding='utf-8', errors='replace')[-500:]}")
                try:
                    data = json.loads(info.read_text(encoding="utf-8"))
                    break
                except (OSError, ValueError):
                    time.sleep(0.05)
            if data is None or "admin_port" not in data:
                fail(f"relay server wrote no admin port: {data}")
            server = ("127.0.0.1", data["port"])
            admin_base = f"http://127.0.0.1:{data['admin_port']}"

            def admin(method, path, token=TOKEN):
                headers = {"Authorization": f"Bearer {token}"} if token is not None else {}
                request = urllib.request.Request(admin_base + path, method=method, headers=headers)
                try:
                    with urllib.request.urlopen(request, timeout=4) as response:
                        return response.status, json.loads(response.read())
                except urllib.error.HTTPError as error:
                    return error.code, json.loads(error.read())

            def new_socket():
                sock = udp_socket()
                sockets.append(sock)
                return sock

            probe = new_socket()
            host = new_socket()
            other_host = new_socket()  # another local port: a different host address for the relay
            host2 = new_socket()
            room = b"ABCD2345"

            # CHECK: the relay alone answers, and a missing room is named as not found.
            check(probe, server, NO_ROOM, CHECK_SERVER_UP, 0)
            check(probe, server, room, CHECK_ROOM_NOT_FOUND, 0)

            # Join a room nobody opened: the relay refuses at once instead of letting the game time out.
            client = new_socket()
            client.sendto(control(TYPE_CLIENT_JOIN, room), server)
            expect_join_result(client, room, JOIN_NO_ROOM)

            # Host registration; a second host address cannot take the active room.
            host.sendto(control(TYPE_HOST_REGISTER, room), server)
            seen = recv_types(host, {TYPE_HOST_RESULT, TYPE_HOST_STATE}, room)
            if seen[TYPE_HOST_RESULT] != bytes([HOST_OK]) or seen[TYPE_HOST_STATE] != b"\x00":
                fail(f"bad host register replies: {seen}")
            other_host.sendto(control(TYPE_HOST_REGISTER, room), server)
            expect_host_result(other_host, room, HOST_ROOM_IN_USE)
            check(probe, server, room, CHECK_ROOM_OPEN, 1)  # the host alone

            # Two clients join; the host gets one HOST_STATE per join.
            client2 = new_socket()
            client.sendto(control(TYPE_CLIENT_JOIN, room), server)
            expect_join_result(client, room, JOIN_ACCEPTED)
            state = recv_until(host, TYPE_HOST_STATE, room)
            if state[0] != 1:
                fail(f"host state count after first join: {list(state)}")
            client2.sendto(control(TYPE_CLIENT_JOIN, room), server)
            expect_join_result(client2, room, JOIN_ACCEPTED)
            state = recv_until(host, TYPE_HOST_STATE, room)
            if state[0] != 2:
                fail(f"host state count after second join: {list(state)}")
            check(probe, server, room, CHECK_ROOM_OPEN, 3)  # host and two clients

            # Admin: token required, status shows the room and counts.
            status, payload = admin("GET", "/status", token=None)
            if status != 401:
                fail(f"admin without a token gave HTTP {status}")
            status, payload = admin("GET", "/status", token="wrong")
            if status != 401:
                fail(f"admin with a wrong token gave HTTP {status}")
            status, payload = admin("GET", "/status")
            if status != 200 or payload.get("room_count") != 1 or payload.get("client_count") != 2:
                fail(f"admin status is wrong: HTTP {status} {payload}")
            if payload["rooms"] != [{"code": "ABCD-2345", "clients": 2}]:
                fail(f"admin room list is wrong: {payload['rooms']}")
            if payload["stats"]["joins"] != 2 or payload["stats"]["join_refused_not_found"] < 1:
                fail(f"admin stats are wrong: {payload['stats']}")

            # Admin close ends the room and tells both clients. ?seconds=0 leaves the code free to open again.
            status, payload = admin("POST", "/rooms/ABCD-2345/close?seconds=0")
            if status != 200 or payload.get("closed") != "ABCD-2345" or payload.get("blocked_s") != 0:
                fail(f"admin close is wrong: HTTP {status} {payload}")
            expect_join_result(client, room, JOIN_CLOSED)
            expect_join_result(client2, room, JOIN_CLOSED)
            check(probe, server, room, CHECK_ROOM_NOT_FOUND, 0)
            status, payload = admin("POST", "/rooms/ABCD-2345/close")
            if status != 404:
                fail(f"closing a missing room gave HTTP {status}")
            status, payload = admin("POST", "/rooms/abc/close")
            if status != 400:
                fail(f"closing a bad room code gave HTTP {status}")

            # Host release closes the room at once and tells the client; another host address can take the code over.
            host.sendto(control(TYPE_HOST_REGISTER, room), server)
            seen = recv_types(host, {TYPE_HOST_RESULT, TYPE_HOST_STATE}, room)
            if seen[TYPE_HOST_RESULT] != bytes([HOST_OK]):
                fail(f"host could not reopen the room after an admin close: {seen}")
            client3 = new_socket()
            client3.sendto(control(TYPE_CLIENT_JOIN, room), server)
            expect_join_result(client3, room, JOIN_ACCEPTED)
            recv_until(host, TYPE_HOST_STATE, room)
            host.sendto(control(TYPE_HOST_RELEASE, room), server)
            expect_join_result(client3, room, JOIN_CLOSED)
            check(probe, server, room, CHECK_ROOM_NOT_FOUND, 0)
            host2.sendto(control(TYPE_HOST_REGISTER, room), server)
            seen = recv_types(host2, {TYPE_HOST_RESULT, TYPE_HOST_STATE}, room)
            if seen[TYPE_HOST_RESULT] != bytes([HOST_OK]) or seen[TYPE_HOST_STATE] != b"\x00":
                fail(f"takeover host register replies are wrong: {seen}")
            check(probe, server, room, CHECK_ROOM_OPEN, 1)

            # A full room: 16 clients are accepted, the 17th gets the full reply, and CHECK says full.
            clients = []
            for index in range(16):
                sock = new_socket()
                clients.append(sock)
                sock.sendto(control(TYPE_CLIENT_JOIN, room), server)
                expect_join_result(sock, room, JOIN_ACCEPTED)
                state = recv_until(host2, TYPE_HOST_STATE, room)
                if state[0] != index + 1:
                    fail(f"host2 state count {state[0]} != {index + 1}")
            extra = new_socket()
            extra.sendto(control(TYPE_CLIENT_JOIN, room), server)
            expect_join_result(extra, room, JOIN_FULL)
            check(probe, server, room, CHECK_ROOM_FULL, 17)  # host and 16 clients

            status, payload = admin("GET", "/rooms")
            if status != 200 or payload.get("rooms") != [{"code": "ABCD-2345", "clients": 16}]:
                fail(f"admin /rooms is wrong: HTTP {status} {payload}")
            status, payload = admin("POST", "/rooms/abcd-2345/close")
            if status != 200 or payload.get("blocked_s") != 30:
                fail(f"admin close with dashes/lower case gave HTTP {status} {payload}")
            # An admin close blocks the code for 30 s by default, so a running host cannot reopen it at once.
            host2.sendto(control(TYPE_HOST_REGISTER, room), server)
            expect_host_result(host2, room, HOST_BLOCKED)
            check(probe, server, room, CHECK_ROOM_NOT_FOUND, 0)
            status, payload = admin("GET", "/status")
            if status != 200 or payload.get("room_count") != 0 or payload["stats"]["rooms_closed_by_admin"] != 2:
                fail(f"status after close is wrong: HTTP {status} {payload}")
            if not payload.get("blocked") or payload["blocked"][0]["code"] != "ABCD-2345":
                fail(f"blocked room list is wrong: {payload.get('blocked')}")
            status, payload = admin("POST", "/rooms/ABCD-2345/close?seconds=oops")
            if status not in (400, 404):
                fail(f"admin close with bad seconds gave HTTP {status}")
            status, payload = admin("POST", "/rooms/ABCD-2345/unblock")
            if status != 200 or payload.get("was_blocked") is not True:
                fail(f"admin unblock is wrong: HTTP {status} {payload}")
            host2.sendto(control(TYPE_HOST_REGISTER, room), server)
            seen = recv_types(host2, {TYPE_HOST_RESULT, TYPE_HOST_STATE}, room)
            if seen[TYPE_HOST_RESULT] != bytes([HOST_OK]) or seen[TYPE_HOST_STATE] != b"\x00":
                fail(f"host2 could not reopen after unblock: {seen}")
            status, payload = admin("POST", "/rooms/ABCD-2345/close?seconds=0")
            if status != 200:
                fail(f"admin close after unblock gave HTTP {status}")
            status, payload = admin("GET", "/status")
            if (status != 200 or payload.get("room_count") != 0 or payload["stats"]["rooms_closed_by_admin"] != 3
                    or payload.get("blocked")):
                fail(f"final admin status is wrong: HTTP {status} {payload}")
            status, payload = admin("GET", "/nope")
            if status != 404:
                fail(f"unknown admin path gave HTTP {status}")
            print("PASS: relay server room errors, host release and takeover, full room, CHECK replies and admin tools")
            return 0
        finally:
            for sock in sockets:
                try:
                    sock.close()
                except OSError:
                    pass
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    proc.kill()
            log.close()


if __name__ == "__main__":
    try:
        sys.exit(main())
    except AssertionError as error:
        print(f"FAIL: {error}", file=sys.stderr)
        sys.exit(1)
