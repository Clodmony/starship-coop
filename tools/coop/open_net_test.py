#!/usr/bin/env python3
"""Real loopback test for the Open Net transport: starts an undecuple/open-net server that has the room kit on
127.0.0.1 and runs coop_open_net_test against it. The program hosts an invite-only room, joins by the room code, sends
reliable and unreliable datagrams both ways, leaves, and joins the same room again by a typed room code.

    python tools/coop/open_net_test.py --server /path/to/open-net --config Release
    python tools/coop/open_net_test.py --no-build --server open-net.exe --config Release
    OPEN_NET_SERVER=/path/to/open-net python tools/coop/open_net_test.py

The server is not vendored (it is AGPL-3.0; the client room kit in the game is MIT). Use an open-net build from main
with the room kit, commit 30d8ceb725e03c321c0da576a35acf42ba538aa4 or newer, or pass OPEN_NET_SERVER. The build
directory must be configured first (python tools/coop/build.py). Prints PASS and exits 0 only when every step passed;
keeps the server log and test log in local/test-open-net/<stamp>/ (or --out).
"""
import argparse
import os
import platform
import shutil
import socket
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
IS_WINDOWS = platform.system() == "Windows"
TARGET = "coop_open_net_test"


class Fail(Exception):
    pass


def find_exe(build_dir, config):
    name = TARGET + (".exe" if IS_WINDOWS else "")
    for path in (build_dir / "coop-open-net-test" / name, build_dir / "coop-open-net-test" / config / name):
        if path.is_file():
            return path
    return None


def find_server(arg):
    candidates = []
    if arg:
        candidates.append(arg)
    env = os.environ.get("OPEN_NET_SERVER")
    if env:
        candidates.append(env)
    for candidate in candidates:
        path = Path(candidate)
        if not path.is_file():
            raise Fail(f"open-net server not found: {candidate}")
        return path.resolve()
    for name in ("open-net", "open-net.exe"):
        found = shutil.which(name)
        if found:
            return Path(found).resolve()
    raise Fail("open-net server not found; pass --server PATH or set OPEN_NET_SERVER (needs a build with the room kit)")


def free_port():
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def start_server(server, port, log_path):
    log = open(log_path, "w", encoding="utf-8")
    cmd = [str(server), "-addr", f"127.0.0.1:{port}", "-http", "", "-db", "off", "-relay", "-log-level", "debug"]
    proc = subprocess.Popen(cmd, stdout=log, stderr=subprocess.STDOUT)
    deadline = time.monotonic() + 10.0
    while time.monotonic() < deadline:
        if proc.poll() is not None:
            log.flush()
            log.close()
            tail = log_path.read_text(encoding="utf-8", errors="replace")[-800:]
            raise Fail(f"the open-net server exited with {proc.returncode}: {tail}")
        try:
            if "msg=started" in log_path.read_text(encoding="utf-8", errors="replace"):
                return proc, log
        except OSError:
            pass
        time.sleep(0.05)
    proc.kill()
    proc.wait()
    log.close()
    raise Fail(f"the open-net server did not start on 127.0.0.1:{port} in 10 s")


def stop_server(proc, log):
    if proc is not None and proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
    if log is not None:
        log.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--build-dir", type=Path, help="default: build/x64 on Windows, build-cmake elsewhere")
    parser.add_argument("--config", default="Debug", choices=["Debug", "Release", "RelWithDebInfo"])
    parser.add_argument("--no-build", action="store_true", help="use the coop_open_net_test already built")
    parser.add_argument("--server", help="open-net server executable (default: OPEN_NET_SERVER or open-net on PATH)")
    parser.add_argument("--port", type=int, help="server port on 127.0.0.1 (default: a free port)")
    parser.add_argument("--timeout", type=int, default=40, help="seconds for the test program")
    parser.add_argument("--out", type=Path, help="log folder, default local/test-open-net/<stamp>")
    args = parser.parse_args()

    out = args.out or (ROOT / "local" / "test-open-net" / time.strftime("%Y%m%d-%H%M%S"))
    out.mkdir(parents=True, exist_ok=True)
    proc = None
    log = None
    try:
        server = find_server(args.server)
        if args.port is not None and not (1 <= args.port <= 65535):
            raise Fail("--port must be from 1 to 65535")
        build_dir = args.build_dir or (Path("build/x64") if IS_WINDOWS else Path("build-cmake"))
        build_dir = build_dir if build_dir.is_absolute() else ROOT / build_dir
        if not args.no_build:
            if shutil.which("cmake") is None:
                raise Fail("cmake not found on PATH")
            build_log = out / "build.log"
            with open(build_log, "w", encoding="utf-8") as handle:
                code = subprocess.run(
                    ["cmake", "--build", str(build_dir), "--config", args.config, "--target", TARGET],
                    cwd=ROOT, stdout=handle, stderr=subprocess.STDOUT).returncode
            if code != 0:
                tail = build_log.read_text(encoding="utf-8", errors="replace").strip().splitlines()[-8:]
                raise Fail(f"{TARGET} did not build (log: {build_log}): " + " | ".join(tail))
        exe = find_exe(build_dir, args.config)
        if exe is None:
            raise Fail(f"no {TARGET} in {build_dir} (run with a configured build directory or --build-dir)")
        attempts = 1 if args.port is not None else 3
        for attempt in range(attempts):
            port = args.port if args.port is not None else free_port()
            try:
                proc, log = start_server(server, port, out / "server.log")
                break
            except Fail:
                if attempt + 1 == attempts:
                    raise
                time.sleep(0.1)
        result = subprocess.run([str(exe), str(port)], cwd=ROOT, capture_output=True, text=True,
                                encoding="utf-8", errors="replace", timeout=args.timeout)
        (out / "test.log").write_text(result.stdout + result.stderr, encoding="utf-8")
        if result.stdout.strip():
            print(result.stdout.strip())
        if result.returncode != 0:
            if result.stderr.strip():
                print(result.stderr.strip(), file=sys.stderr)
            tail = (out / "server.log").read_text(encoding="utf-8", errors="replace").strip().splitlines()[-10:]
            raise Fail(f"{TARGET} exited with {result.returncode}; server log tail: " + " | ".join(tail))
        print(f"RESULT: PASS, real open-net server at 127.0.0.1:{port}, logs in {out}")
        return 0
    except (Fail, OSError, subprocess.TimeoutExpired) as error:
        print(f"RESULT: FAILED, {error}")
        return 1
    finally:
        stop_server(proc, log)


if __name__ == "__main__":
    sys.exit(main())
