#!/usr/bin/env python3
"""Tests tools/coop/open_net_server.py: finding a server, the command line and the printed help.

    python tools/coop/open_net_server_test.py    # unattended; prints PASS or FAIL. No build, no ROM, no network.

Uses small made-up files in the system temp folder (nothing from the game) and never starts a real server or builds
one. Exit code 0 when every scenario holds, 1 otherwise.
"""
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import open_net_server as helper  # noqa: E402


def fake(path, data=b"made up"):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def located_in_order():
    with tempfile.TemporaryDirectory(prefix="open-net-helper-") as name:
        root = Path(name)
        script_dir = root / "pkg"
        cache = root / "cache"
        beside = fake(script_dir / helper.EXE_NAME)
        env_path = fake(root / "env" / "open-net.exe")
        explicit = fake(root / "explicit" / "open-net.exe")
        cached = fake(helper.cached_server_path(cache))
        env = {"PATH": "", "OPEN_NET_CACHE": str(cache)}
        got = helper.find_server(explicit=str(explicit), script_dir=script_dir, env=env)
        if got != (explicit, "--server"):
            return f"--server did not win: {got}"
        got = helper.find_server(script_dir=script_dir, env={**env, "OPEN_NET_SERVER": str(env_path)})
        if got != (env_path, "OPEN_NET_SERVER"):
            return f"OPEN_NET_SERVER did not beat the script folder: {got}"
        got = helper.find_server(script_dir=script_dir, env=env)
        if got != (beside, "next to this script"):
            return f"the script folder did not beat the cache: {got}"
        empty = root / "empty"
        empty.mkdir()
        got = helper.find_server(script_dir=empty, env=env)
        if got != (cached, "cache"):
            return f"the cached server was not found: {got}"
        # An empty cache folder of our own: the user's cache may hold a built server, and this test must not need it.
        got = helper.find_server(script_dir=empty, env={"PATH": "", "OPEN_NET_CACHE": str(root / "no-cache")})
        if got != (None, None):
            return f"a missing server was reported as found: {got}"
        try:
            helper.find_server(explicit=str(root / "absent.exe"), script_dir=empty, env=env)
        except helper.HelperError as error:
            if "--server" not in str(error):
                return f"the missing --server error does not name the option: {error}"
        else:
            return "a missing --server file was accepted"
        try:
            helper.find_server(script_dir=empty, env={**env, "OPEN_NET_SERVER": str(root / "absent.exe")})
        except helper.HelperError as error:
            if "OPEN_NET_SERVER" not in str(error):
                return f"the missing OPEN_NET_SERVER error does not name the variable: {error}"
        else:
            return "a missing OPEN_NET_SERVER file was accepted"
    return None


def commands():
    cmd = helper.server_command("/opt/open-net", 36100, local=False)
    if cmd != ["/opt/open-net", "-addr", ":36100", "-http", "", "-db", "off", "-relay"]:
        return f"the normal command is wrong: {cmd}"
    cmd = helper.server_command("open-net.exe", 36200, local=True)
    if cmd != ["open-net.exe", "-addr", "127.0.0.1:36200", "-http", "", "-db", "off", "-relay"]:
        return f"the local command is wrong: {cmd}"
    return None


def pinned_source():
    if helper.COMMIT not in helper.SOURCE_URL or not helper.SOURCE_URL.startswith("https://github.com/undecuple/open-net/"):
        return f"the source URL is not the pinned open-net commit: {helper.SOURCE_URL}"
    built = helper.cached_server_path("/tmp/cache", env={})
    if helper.COMMIT[:12] not in built.name or not built.name.startswith("open-net-"):
        return f"the cached server name is wrong: {built}"
    return None


def printed_help():
    lines = helper.announcement("/opt/open-net", 36100, local=False, where="cache", address="192.0.2.10")
    text = "\n".join(lines)
    for needle in ("192.0.2.10:36100", "TCP and UDP", "Firewall", "allow TCP and UDP port 36100", "-relay", "-db off"):
        if needle not in text:
            return f"the LAN announcement lacks {needle!r}: {text}"
    lines = helper.announcement("open-net.exe", 36200, local=True, where="--server", address="192.0.2.10")
    text = "\n".join(lines)
    if "127.0.0.1:36200" not in text or "not needed" not in text or "192.0.2.10" in text:
        return f"the local announcement is wrong: {text}"
    if "allow TCP and UDP" in text:
        return f"the local announcement still asks for a firewall rule: {text}"
    return None


def check_mode():
    with tempfile.TemporaryDirectory(prefix="open-net-helper-") as name:
        binary = fake(Path(name) / "open-net.exe")
        done = subprocess.run([sys.executable, "-I", str(Path(__file__).resolve().parent / "open_net_server.py"),
                               "--check", "--server", str(binary), "--port", "36200", "--local"],
                              capture_output=True, text=True, encoding="utf-8")
        if done.returncode != 0:
            return f"--check failed ({done.returncode}): {done.stdout}{done.stderr}"
        for needle in (str(binary), "-addr 127.0.0.1:36200", "-http", "-db off", "-relay"):
            if needle not in done.stdout:
                return f"--check output lacks {needle!r}: {done.stdout}"
        bad = subprocess.run([sys.executable, "-I", str(Path(__file__).resolve().parent / "open_net_server.py"),
                              "--check", "--server", str(Path(name) / "absent.exe")],
                             capture_output=True, text=True, encoding="utf-8")
        if bad.returncode == 0 or "not found" not in bad.stdout + bad.stderr:
            return f"--check accepted a missing --server file: {bad.stdout}{bad.stderr}"
        port = subprocess.run([sys.executable, "-I", str(Path(__file__).resolve().parent / "open_net_server.py"),
                               "--check", "--port", "70000"],
                              capture_output=True, text=True, encoding="utf-8")
        if port.returncode == 0:
            return "--check accepted port 70000"
    return None


SCENARIOS = {
    "find-order": located_in_order,
    "commands": commands,
    "pinned-source": pinned_source,
    "printed-help": printed_help,
    "check-mode": check_mode,
}


def main():
    failed = 0
    for name, scenario in SCENARIOS.items():
        try:
            problem = scenario()
        except Exception as error:  # one broken scenario must not hide the others
            problem = f"{type(error).__name__}: {error}"
        failed += problem is not None
        print(f"open_net_server_test: {name}: {'ok' if problem is None else 'FAIL: ' + problem}")
    if failed:
        print(f"open_net_server_test: FAIL ({failed} of {len(SCENARIOS)})")
        return 1
    print(f"open_net_server_test: PASS ({len(SCENARIOS)} of {len(SCENARIOS)})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
