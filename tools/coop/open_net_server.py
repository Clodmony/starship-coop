#!/usr/bin/env python3
"""Starship Co-op Open Net server helper: starts an undecuple/open-net server for the Open Net tab.

    python open-net-server.py                  # all interfaces, port 36100 (TCP and UDP)
    python open-net-server.py --port 36200
    python open-net-server.py --local          # 127.0.0.1 only, for games on this computer
    python open-net-server.py --server PATH    # use this open-net binary
    python open-net-server.py --check          # only show what would run

The helper looks for an open-net server in this order: --server PATH, OPEN_NET_SERVER, open-net(.exe) beside this
script, open-net on PATH, and a server it built before in the cache folder. When there is none, it downloads the source
of the pinned commit below and builds the server with Go 1.22 or newer (CGO_ENABLED=0). The build is kept in the cache
folder (OPEN_NET_CACHE, or the user's cache folder), so later starts need no Go and no internet. The server is a separate
AGPL-3.0 program and is not part of Starship Co-op.

The server listens on TCP and UDP for game connections and enables the relay (-relay), so players behind routers can
still connect through it. -http "" turns the status page off and -db off keeps scores in memory only. In the game, open
the Co-op window's Open Net tab, type the address this script prints into Open Net server, and host or join. Players on
other computers need TCP and UDP port 36100 (or --port) open in this computer's firewall.

In a package this script is named open-net-server.py. It needs Python 3, and Go 1.22+ only when it has to build the
server for the first time (or put an open-net(.exe) next to this script). Exit code 0 when the server stops normally or
when --check succeeds, 1 when it cannot start.

Pinned open-net commit: the vendored room kit in src/port/coop/net/open_net/ comes from the same commit.
"""
import argparse
import os
import platform
import shutil
import socket
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request
import zipfile
from pathlib import Path

COMMIT = "30d8ceb725e03e321c0da576a35acf42ba538aa4"
SOURCE_URL = f"https://github.com/undecuple/open-net/archive/{COMMIT}.zip"
DEFAULT_PORT = 36100
EXE_NAME = "open-net.exe" if os.name == "nt" else "open-net"


class HelperError(Exception):
    """A problem the user can fix, shown as one line without a traceback."""


def cache_dir(env=None):
    """Where a built server is kept: OPEN_NET_CACHE, or the user's cache folder."""
    env = os.environ if env is None else env
    if env.get("OPEN_NET_CACHE"):
        return Path(env["OPEN_NET_CACHE"])
    if os.name == "nt":
        base = env.get("LOCALAPPDATA") or str(Path.home() / "AppData" / "Local")
        return Path(base) / "StarshipCoop" / "open-net"
    base = env.get("XDG_CACHE_HOME") or str(Path.home() / ".cache")
    return Path(base) / "starship-coop" / "open-net"


def cached_server_path(cache=None, env=None):
    """The path of the server built from COMMIT in the cache folder."""
    folder = cache_dir(env) if cache is None else Path(cache)
    return folder / f"open-net-{COMMIT[:12]}{'.exe' if os.name == 'nt' else ''}"


def find_server(explicit=None, script_dir=None, env=None, cache=None):
    """Return (path, where) for an existing server, or (None, None).

    explicit is --server PATH; script_dir holds a possible open-net(.exe) beside this script.
    """
    env = os.environ if env is None else env
    script_dir = Path(__file__).resolve().parent if script_dir is None else Path(script_dir)

    if explicit:
        path = Path(explicit).expanduser()
        if not path.is_file():
            raise HelperError(f"--server {explicit} not found")
        return path, "--server"
    if env.get("OPEN_NET_SERVER"):
        path = Path(env["OPEN_NET_SERVER"]).expanduser()
        if not path.is_file():
            raise HelperError(f"OPEN_NET_SERVER={env['OPEN_NET_SERVER']} not found")
        return path, "OPEN_NET_SERVER"
    for name in (EXE_NAME, "open-net"):
        candidate = script_dir / name
        if candidate.is_file():
            return candidate, "next to this script"
    on_path = shutil.which("open-net", path=env.get("PATH", os.environ.get("PATH", "")))
    if on_path:
        return Path(on_path), "PATH"
    built = cached_server_path(cache, env)
    if built.is_file():
        return built, "cache"
    return None, None


def _extract_server_source(archive, folder):
    """Extract only go.mod and server/ from the GitHub archive, with no unsafe names."""
    prefix = f"open-net-{COMMIT}/"
    wanted = (prefix + "go.mod", prefix + "server/")
    members = []
    for info in archive.infolist():
        name = info.filename
        if not (name == wanted[0] or name.startswith(wanted[1])):
            continue
        if info.is_dir():
            continue
        parts = Path(name).parts
        if name.startswith("/") or ".." in parts or ":" in name:
            raise HelperError("the downloaded source archive has an unsafe path")
        members.append(info)
    if not any(info.filename == wanted[0] for info in members):
        raise HelperError("the downloaded source archive has no go.mod")
    if not any(info.filename.startswith(wanted[1]) for info in members):
        raise HelperError("the downloaded source archive has no server folder")
    for info in members:
        target = folder.joinpath(*Path(info.filename[len(prefix):]).parts)
        target.parent.mkdir(parents=True, exist_ok=True)
        with archive.open(info) as source, open(target, "wb") as out:
            shutil.copyfileobj(source, out)


def build_server(cache=None, env=None):
    """Download COMMIT's source and build the open-net server into the cache folder."""
    env = os.environ if env is None else env
    folder = cache_dir(env) if cache is None else Path(cache)
    target = cached_server_path(folder, env)
    go = env.get("OPEN_NET_GO") or shutil.which("go", path=env.get("PATH", os.environ.get("PATH", "")))
    if not go:
        raise HelperError("no open-net server found and Go 1.22+ is not installed; install Go, pass --server PATH, "
                          "or put open-net(.exe) next to this script")
    folder.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="open-net-build-", dir=str(folder)) as temp_name:
        temp = Path(temp_name)
        archive_path = temp / "source.zip"
        try:
            with urllib.request.urlopen(SOURCE_URL, timeout=60) as response, open(archive_path, "wb") as out:
                shutil.copyfileobj(response, out)
        except (urllib.error.URLError, OSError) as error:
            raise HelperError(f"could not download the open-net source ({SOURCE_URL}): {error}") from error
        try:
            with zipfile.ZipFile(archive_path) as archive:
                _extract_server_source(archive, temp / "src")
        except (zipfile.BadZipFile, OSError) as error:
            raise HelperError(f"could not unpack the downloaded open-net source: {error}") from error
        built = temp / EXE_NAME
        build_env = {key: value for key, value in env.items() if key != "OPEN_NET_HTTP"}
        build_env["CGO_ENABLED"] = "0"
        build_env["GOWORK"] = "off"
        done = subprocess.run([go, "build", "-trimpath", "-ldflags", f"-s -w -X main.version=roomkit-{COMMIT[:12]}",
                               "-o", str(built), "./server"], cwd=temp / "src", env=build_env, capture_output=True,
                              text=True, encoding="utf-8", errors="replace")
        if done.returncode != 0 or not built.is_file():
            detail = (done.stdout + done.stderr).strip().splitlines()
            raise HelperError("could not build the open-net server with Go: " +
                              (detail[-1] if detail else f"go exited with code {done.returncode}"))
        if os.name != "nt":
            os.chmod(built, 0o755)
        os.replace(built, target)
    return target


def server_command(server, port=DEFAULT_PORT, local=False):
    """The open-net command line: game port, status page off, scores in memory, relay fallback on."""
    address = f"127.0.0.1:{int(port)}" if local else f":{int(port)}"
    return [str(server), "-addr", address, "-http", "", "-db", "off", "-relay"]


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


def announcement(server, port=DEFAULT_PORT, local=False, where=None, address=None):
    """The lines printed before the server starts: address, TCP+UDP port and the firewall note."""
    address = local_address() if address is None else address
    lines = ["Open Net server for Starship Co-op"]
    if where:
        lines.append(f"  Server: {server} ({where})")
    else:
        lines.append(f"  Server: {server}")
    if local:
        lines.append(f"  Listening: 127.0.0.1 on port {port} (TCP and UDP), this computer only")
        lines.append(f"  Open Net server field in the game: 127.0.0.1:{port}")
        lines.append("  Firewall: not needed for games on this computer.")
    else:
        lines.append(f"  Listening: all interfaces on port {port} (TCP and UDP)")
        lines.append(f"  Open Net server field in the game: {address}:{port}")
        lines.append(f"  Firewall: allow TCP and UDP port {port} on this computer for players on other PCs.")
        if address == "127.0.0.1":
            lines.append("  Note: no local network address was found; players on other PCs need this computer's address.")
    lines.append("  Relay fallback: on (-relay); scores stay in memory (-db off); status page off.")
    lines.append("  In the game: open the Co-op window (F1, then Co-op), tab Open Net, and host or join.")
    lines.append("  Stop the server with Ctrl+C.")
    return lines


def main(argv=None, env=None):
    env = os.environ if env is None else env
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", type=port_number, default=DEFAULT_PORT, help=f"TCP and UDP port (default {DEFAULT_PORT})")
    parser.add_argument("--local", action="store_true", help="listen on 127.0.0.1 only, for games on this computer")
    parser.add_argument("--server", metavar="PATH", help="use this open-net server binary instead of finding or building one")
    parser.add_argument("--check", action="store_true", help="show which server would run and the command, then stop")
    args = parser.parse_args(argv)

    try:
        server, where = find_server(args.server, env=env)
        if args.check:
            if server is None:
                print("open-net-server: no server found; it would be built from commit " + COMMIT[:12] +
                      f" into {cached_server_path(env=env)}")
                print("  command: " + " ".join(server_command(cached_server_path(env=env), args.port, args.local)))
                return 0
            print(f"open-net-server: {server} ({where})")
            print("  command: " + " ".join(server_command(server, args.port, args.local)))
            return 0
        if server is None:
            print(f"open-net-server: no server found; building commit {COMMIT[:12]} with Go (first start only)")
            server = build_server(env=env)
            where = "built from commit " + COMMIT[:12]
        for line in announcement(server, args.port, args.local, where):
            print(line)
            sys.stdout.flush()
        try:
            done = subprocess.run(server_command(server, args.port, args.local), env=env)
        except OSError as error:
            raise HelperError(f"could not start {server}: {error}") from error
        return done.returncode
    except HelperError as error:
        print(f"open-net-server: {error}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        return 0


if __name__ == "__main__":
    sys.exit(main())
