#!/usr/bin/env python3
"""Tests the in-game update center (#358 follow-up) against a local HTTP server. No game build, no ROM, no internet.

    python tools/coop/update_center_test.py
    python tools/coop/update_center_test.py --no-build --config Release --exe build/x64/coop-update-test/Release/coop_update_test.exe

Builds tools/coop/updatetest (coop_update_test) and drives it with made-up releases and packages from a local server:
  - tag order, SHA-256, version.txt parsing, helper result file and rollback-safe apply (the program's own self-test);
  - checking shows an update, current release, prerelease channel, draft skip and test-build install;
  - downloading a Windows zip and a Linux tar.gz, checking SHA256SUMS.txt and the package files, then staging;
  - the background controller checks, downloads and installs; cancel stops a download and leaves the install folder alone;
  - an active Co-op session blocks check, download and install until the session ends;
  - a temp folder, game folder, helper folder and helper command line with non-ASCII characters;
  - the helper applies a staged package, keeps sf64.o2r/settings, removes staging, writes update-result.txt and starts
    the new game executable (a copy of the test program named Starship.exe or Starship, which writes restart-marker.txt);
  - a write failure rolls replaced files back and the helper reports the error;
  - wrong checksum, missing checksum line, unsafe zip path, tar link, damaged archive, wrong package tag or platform,
    missing package, HTTP error and bad JSON are refused.

Exit code 0 when every scenario holds, 1 otherwise.
"""
import argparse
import functools
import hashlib
import io
import json
import os
import shutil
import subprocess
import sys
import tarfile
import threading
import time
import zipfile
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WORK = ROOT / "local" / "test-update-center"
SERVED = WORK / "served"
BASE_URL = ""
SERVER = None
TAG_OLD = "v0.1.0-coop-alpha1"
TAG_NEW = "v0.2.0-coop-alpha2"
TAG_STABLE = "v0.1.0-coop"
ID_OLD = "111122223333"
ID_NEW = "aaaabbbbcccc"
EXE = {"windows-x64": "Starship.exe", "linux-x64": "Starship"}
HOST_PLATFORM = "windows-x64" if os.name == "nt" else "linux-x64"


class Fail(Exception):
    pass


class Handler(SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        if self.path == "/error":
            self.send_error(500, "made up error")
            return
        if self.path.startswith("/slow/"):
            path = (SERVED / self.path[len("/slow/"):]).resolve()
            if not path.is_file():
                self.send_error(404)
                return
            data = path.read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            try:
                for at in range(0, len(data), 8192):
                    self.wfile.write(data[at:at + 8192])
                    self.wfile.flush()
                    time.sleep(0.04)
            except OSError:
                pass
            return
        super().do_GET()


def expect(condition, what):
    if not condition:
        raise Fail(what)


def start_server():
    global SERVER, BASE_URL
    handler = functools.partial(Handler, directory=str(SERVED))
    SERVER = ThreadingHTTPServer(("127.0.0.1", 0), handler)
    BASE_URL = f"http://127.0.0.1:{SERVER.server_address[1]}"
    threading.Thread(target=SERVER.serve_forever, daemon=True).start()


def stop_server():
    if SERVER is not None:
        SERVER.shutdown()
        SERVER.server_close()


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def package_files(build_id, platform, tag, marker, version_tag=None, version_platform=None, exe_bytes=None,
                  include_readme=True, extra_files=None):
    prefix = f"starship-coop-{build_id}-{platform}"
    system = platform.split("-")[0]
    default_exe = b"MZ new game" if system == "windows" else b"\x7fELF new game"
    files = {
        EXE[platform]: (exe_bytes if exe_bytes is not None else default_exe, 0o755),
        "update.py": (f"# update script {marker}\n".encode(), 0o644),
        "version.txt": (f"build_id={build_id}\nrelease_tag={version_tag if version_tag is not None else tag}\n"
                        f"platform={version_platform if version_platform is not None else platform}\n".encode(), 0o644),
        "RELEASE-NOTES.txt": (f"# Notes for {tag} ({marker})\n".encode(), 0o644),
        "config.yml": (b"new_setting: true\n", 0o644),
        "assets/profile.yaml": (f"profile: {marker}\n".encode(), 0o644),
    }
    if include_readme:
        files["README.txt"] = (f"Starship Co-op README {marker}\n".encode(), 0o644)
    for relative, (data, mode) in (extra_files or {}).items():
        files[relative] = (data, mode)
    return prefix, files


def make_archive(platform, build_id, tag, marker, version_tag=None, version_platform=None, exe_bytes=None,
                 include_readme=True, extra_files=None):
    prefix, files = package_files(build_id, platform, tag, marker, version_tag, version_platform, exe_bytes,
                                  include_readme, extra_files)
    if platform == "windows-x64":
        out = io.BytesIO()
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as archive:
            for relative, (data, mode) in sorted(files.items()):
                info = zipfile.ZipInfo(f"{prefix}/{relative}", date_time=(2020, 1, 1, 0, 0, 0))
                info.compress_type = zipfile.ZIP_DEFLATED
                info.external_attr = (mode & 0o777) << 16
                archive.writestr(info, data)
        return out.getvalue()
    out = io.BytesIO()
    with tarfile.open(fileobj=out, mode="w:gz") as archive:
        for relative, (data, mode) in sorted(files.items()):
            info = tarfile.TarInfo(f"{prefix}/{relative}")
            info.size = len(data)
            info.mode = 0o755 if relative == EXE[platform] else 0o644
            info.mtime = 0
            archive.addfile(info, io.BytesIO(data))
    return out.getvalue()


def zip_traversal(platform, build_id, tag, marker):
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w") as archive:
        archive.writestr("../evil.txt", b"outside")
    return out.getvalue()


def tar_symlink(platform, build_id, tag, marker):
    prefix, files = package_files(build_id, platform, tag, marker)
    out = io.BytesIO()
    with tarfile.open(fileobj=out, mode="w:gz") as archive:
        for relative, (data, mode) in sorted(files.items()):
            info = tarfile.TarInfo(f"{prefix}/{relative}")
            info.size = len(data)
            info.mode = mode
            archive.addfile(info, io.BytesIO(data))
        link = tarfile.TarInfo(f"{prefix}/link")
        link.type = tarfile.SYMTYPE
        link.linkname = "../outside"
        archive.addfile(link)
    return out.getvalue()


def not_archive(platform, build_id, tag, marker):
    return b"this is not a zip or a tar.gz"


def make_release(tag, build_id, marker, store, platforms=("windows-x64", "linux-x64"), version_tag=None,
                 version_platform=None, transform=None, break_sums=False, omit_sums_entry=False, draft=False,
                 body=None, slow=False, exe_bytes=None, include_readme=True, extra_files=None):
    folder = SERVED / "files" / store
    folder.mkdir(parents=True, exist_ok=True)
    assets = []
    sums = []
    for platform in platforms:
        if transform:
            data = transform(platform, build_id, tag, marker)
        else:
            data = make_archive(platform, build_id, tag, marker, version_tag, version_platform, exe_bytes,
                                include_readme, extra_files)
        name = f"starship-coop-{build_id}-{platform}" + (".zip" if platform == "windows-x64" else ".tar.gz")
        (folder / name).write_bytes(data)
        prefix = "/slow/files" if slow else "/files"
        assets.append({"name": name, "browser_download_url": f"{BASE_URL}{prefix}/{store}/{name}"})
        if not (omit_sums_entry and platform == "windows-x64"):
            digest = "0" * 64 if break_sums else sha256(data)
            sums.append(f"{digest}  {name}\n")
    if omit_sums_entry:
        sums = [line for line in sums if "-linux-x64.tar.gz" not in line]
    (folder / "SHA256SUMS.txt").write_text("".join(sums), encoding="utf-8")
    assets.append({"name": "SHA256SUMS.txt", "browser_download_url": f"{BASE_URL}/files/{store}/SHA256SUMS.txt"})
    return {"tag_name": tag, "html_url": f"https://github.com/Clodmony/starship-coop/releases/tag/{tag}",
            "draft": draft, "assets": assets,
            "body": body if body is not None else f"# Release notes for {tag}\n\n- Marker {marker}\n- Second line\n"}


def write_api(name, releases):
    path = SERVED / name
    path.write_text(json.dumps(releases), encoding="utf-8")
    return f"{BASE_URL}/{name}"


def make_install(name, tag=TAG_OLD, build_id=ID_OLD, platform="windows-x64", tag_line=None):
    folder = WORK / "installs" / name
    folder.mkdir(parents=True)
    exe = EXE[platform]
    (folder / exe).write_bytes(b"old game")
    (folder / "README.txt").write_text("old readme\n", encoding="utf-8")
    release_tag = tag if tag_line is None else tag_line
    (folder / "version.txt").write_text(f"build_id={build_id}\nrelease_tag={release_tag}\nplatform={platform}\n",
                                        encoding="utf-8")
    (folder / "config.yml").write_text("old_setting: true\n", encoding="utf-8")
    (folder / "assets").mkdir()
    (folder / "assets" / "profile.yaml").write_text("profile: old\n", encoding="utf-8")
    (folder / "sf64.o2r").write_bytes(bytes.fromhex("80371240") + b" user rom archive")
    (folder / "settings.json").write_text('{"keys": "mine"}\n', encoding="utf-8")
    return folder


def snapshot(folder):
    return {p.relative_to(folder).as_posix(): p.read_bytes() for p in sorted(folder.rglob("*")) if p.is_file()}


def clean_env(extra=None):
    env = {key: value for key, value in os.environ.items()
           if key.lower() not in ("http_proxy", "https_proxy", "all_proxy") and not key.startswith("SF64_COOP_UPDATE_")
           and key != "SHIP_HOME"}
    env["NO_PROXY"] = "127.0.0.1,localhost"
    env["no_proxy"] = "127.0.0.1,localhost"
    env.update(extra or {})
    return env


def run_exe(exe, *args, extra_env=None, timeout=40):
    return subprocess.run([str(exe), *args], capture_output=True, text=True, encoding="utf-8",
                          errors="replace", env=clean_env(extra_env), timeout=timeout)


def output_of(result):
    return (result.stdout + result.stderr).strip()


def read_json(path):
    return json.loads(Path(path).read_text(encoding="utf-8"))


def call_status(exe, mode, api, install, platform, out_file, cancel_ms=None, temp_parent=None):
    args = [mode, api, str(install), platform]
    if mode == "download":
        args.append(str(temp_parent))
    args.append(str(out_file))
    if cancel_ms is not None:
        args.append(str(cancel_ms))
    result = run_exe(exe, *args)
    expect(result.returncode == 0, f"{mode} returned {result.returncode}: {output_of(result)}")
    return read_json(out_file)


def assert_install_unchanged(install, before, what):
    expect(snapshot(install) == before, f"{what} changed the game folder")


def assert_no_temp_files(install):
    for path in install.rglob("*"):
        expect(".update-tmp" not in path.name, f"temporary file left in game folder: {path}")


def assert_temp_clean(parent):
    entries = list(Path(parent).glob("starship-coop-update-*"))
    expect(not entries, f"temporary update folder left behind: {entries}")


class Suite:
    def __init__(self, exe):
        self.exe = Path(exe)
        self.api = ""
        self.release = None
        self.stable_api = ""
        self.test_api = ""

    def setup_releases(self):
        stable = make_release(TAG_STABLE, "abcdef123456", "stable", "stable")
        self.api = write_api("releases.json", [self.release, stable])
        self.stable_api = write_api("stable.json", [self.release, stable])
        # Test build check: older release only, so the test build sees an update; separate API for clarity.
        self.test_api = write_api("test-build.json", [self.release])

    def test_selftest(self):
        result = run_exe(self.exe, "selftest")
        expect(result.returncode == 0 and "coop_update_test: PASS" in result.stdout, output_of(result))

    def test_check_update(self):
        install = make_install("check-update")
        before = snapshot(install)
        status = call_status(self.exe, "check", self.api, install, "windows-x64", WORK / "out" / "check-update.json")
        expect(status["state"] == "UpdateAvailable", status)
        expect(status["updateAvailable"] is True, status)
        expect(status["currentTag"] == TAG_OLD and status["latestTag"] == TAG_NEW, status)
        expect("Marker alpha2" in status["releaseNotes"], f"no release notes: {status}")
        expect(status["releasePageUrl"].endswith("/" + TAG_NEW), status)
        expect(status["assetName"].startswith("starship-coop-" + ID_NEW) and status["assetName"].endswith(".zip"),
               status)
        expect(status["assetUrl"] and status["sumsUrl"] and not status["error"], status)
        assert_install_unchanged(install, before, "check")

    def test_check_up_to_date(self):
        install = make_install("check-current", tag=TAG_NEW, build_id=ID_NEW)
        status = call_status(self.exe, "check", self.api, install, "windows-x64", WORK / "out" / "check-current.json")
        expect(status["state"] == "UpToDate" and status["updateAvailable"] is False, status)
        expect(status["latestTag"] == TAG_NEW and not status["error"], status)

    def test_stable_channel_and_drafts(self):
        install = make_install("check-stable", tag=TAG_STABLE, build_id="abcdef123456")
        status = call_status(self.exe, "check", self.stable_api, install, "windows-x64",
                             WORK / "out" / "check-stable.json")
        expect(status["state"] == "UpToDate" and status["latestTag"] == TAG_STABLE, status)
        draft = make_release("v9.0.0-coop", "dddddddddddd", "draft", "draft", draft=True)
        no_package = {"tag_name": "v8.0.0-coop", "draft": False, "assets": []}
        api = write_api("draft.json", [draft, no_package, self.release, self.release])
        first = make_install("draft-first", tag=TAG_OLD, build_id=ID_OLD)
        status = call_status(self.exe, "check", api, first, "windows-x64", WORK / "out" / "draft.json")
        expect(status["state"] == "UpdateAvailable" and status["latestTag"] == TAG_NEW, status)

    def test_test_build_offers_release(self):
        install = make_install("test-build", tag="", build_id="ffffffffffff")
        status = call_status(self.exe, "check", self.test_api, install, "windows-x64",
                             WORK / "out" / "test-build.json")
        expect(status["state"] == "UpdateAvailable" and status["updateAvailable"] is True, status)
        expect(status["currentLabel"] == "test build ffffffffffff", status)
        temp = WORK / "tmp" / "test-build"
        staged = call_status(self.exe, "download", self.test_api, install, "windows-x64",
                             WORK / "out" / "test-build-download.json", temp_parent=temp)
        expect(staged["state"] == "ReadyToInstall", staged)

    def test_download_windows_and_apply(self):
        install = make_install("apply-windows")
        before = snapshot(install)
        temp = WORK / "tmp" / "windows"
        staged = call_status(self.exe, "download", self.api, install, "windows-x64",
                             WORK / "out" / "stage-windows.json", temp_parent=temp)
        expect(staged["state"] == "ReadyToInstall" and staged["progressKnown"] is True, staged)
        expect(staged["progress"] >= 0.99, staged)
        root = Path(staged["stagingRoot"])
        expect(root.is_dir() and (root / "Starship.exe").is_file() and (root / "README.txt").is_file(), staged)
        assert_install_unchanged(install, before, "download")
        result = run_exe(self.exe, "apply", staged["stagingRoot"], install, WORK / "out" / "apply-windows.json")
        expect(result.returncode == 0, output_of(result))
        applied = read_json(WORK / "out" / "apply-windows.json")
        expect(applied["ok"] is True and not applied["error"], applied)
        expect((install / "Starship.exe").read_bytes() == b"MZ new game", "Starship.exe was not replaced")
        expect((install / "README.txt").read_text(encoding="utf-8") == "Starship Co-op README alpha2\n",
               "README.txt was not replaced")
        expect((install / "version.txt").read_text(encoding="utf-8") ==
               f"build_id={ID_NEW}\nrelease_tag={TAG_NEW}\nplatform=windows-x64\n", "version.txt wrong")
        expect((install / "RELEASE-NOTES.txt").read_text(encoding="utf-8") ==
               f"# Notes for {TAG_NEW} (alpha2)\n", "release notes wrong")
        expect((install / "config.yml").read_text(encoding="utf-8") == "new_setting: true\n", "config not replaced")
        expect((install / "assets" / "profile.yaml").read_text(encoding="utf-8") == "profile: alpha2\n",
               "asset not replaced")
        expect((install / "sf64.o2r").read_bytes() == bytes.fromhex("80371240") + b" user rom archive",
               "sf64.o2r was not kept")
        expect((install / "settings.json").read_text(encoding="utf-8") == '{"keys": "mine"}\n',
               "settings were not kept")
        assert_no_temp_files(install)
        shutil.rmtree(temp, ignore_errors=True)

    def test_download_linux_tar_stage(self):
        install = make_install("apply-linux", platform="linux-x64")
        temp = WORK / "tmp" / "linux"
        staged = call_status(self.exe, "download", self.api, install, "linux-x64",
                             WORK / "out" / "stage-linux.json", temp_parent=temp)
        expect(staged["state"] == "ReadyToInstall", staged)
        root = Path(staged["stagingRoot"])
        expect((root / "Starship").read_bytes() == b"\x7fELF new game", "Linux executable missing from staging")
        result = run_exe(self.exe, "apply", staged["stagingRoot"], install, WORK / "out" / "apply-linux.json")
        expect(result.returncode == 0, output_of(result))
        applied = read_json(WORK / "out" / "apply-linux.json")
        expect(applied["ok"] is True, applied)
        expect((install / "Starship").read_bytes() == b"\x7fELF new game", "Starship not replaced")
        expect((install / "version.txt").read_text(encoding="utf-8").endswith("platform=linux-x64\n"),
               "version.txt wrong")
        expect((install / "sf64.o2r").is_file() and (install / "settings.json").is_file(),
               "user files lost on Linux apply")
        assert_no_temp_files(install)
        shutil.rmtree(temp, ignore_errors=True)

    def test_center_background(self):
        install = make_install("center", tag=TAG_OLD, build_id=ID_OLD, platform=HOST_PLATFORM)
        env = {"SF64_COOP_UPDATE_API": self.api}
        check_out = WORK / "out" / "center-check.json"
        result = run_exe(self.exe, "center-check", install, check_out, extra_env=env)
        expect(result.returncode == 0, f"center-check returned {result.returncode}: {output_of(result)}")
        status = read_json(check_out)
        expect(status["state"] == "UpdateAvailable" and status["latestTag"] == TAG_NEW, status)
        download_out = WORK / "out" / "center-download.json"
        result = run_exe(self.exe, "center-download", install, download_out, extra_env=env)
        expect(result.returncode == 0, f"center-download returned {result.returncode}: {output_of(result)}")
        downloaded = read_json(download_out)
        expect(downloaded["state"] == "ReadyToInstall" and downloaded["stagingRoot"], downloaded)
        staging = Path(downloaded["stagingRoot"])
        expect(staging.is_dir(), "center staging missing")
        shutil.rmtree(staging.parent.parent, ignore_errors=True)

    def test_cancel_download(self):
        install = make_install("cancel", tag=TAG_OLD)
        before = snapshot(install)
        temp = WORK / "tmp" / "cancel"
        status = call_status(self.exe, "download", self.api, install, "windows-x64",
                             WORK / "out" / "cancel.json", cancel_ms=1, temp_parent=temp)
        expect(status["state"] == "UpdateAvailable" and status["message"] == "Update cancelled.", status)
        expect(not status["error"] and not status["stagingRoot"], status)
        assert_install_unchanged(install, before, "cancel")
        assert_temp_clean(temp)

    def test_cancel_slow_download(self):
        slow_release = make_release(TAG_NEW, ID_NEW, "slow", "slow", body="# Slow release\n",
                                    slow=True, extra_files={"padding.bin": (os.urandom(400 * 1024), 0o644)})
        api = write_api("slow.json", [slow_release])
        install = make_install("cancel-slow")
        before = snapshot(install)
        temp = WORK / "tmp" / "cancel-slow"
        status = call_status(self.exe, "download", api, install, "windows-x64",
                             WORK / "out" / "cancel-slow.json", cancel_ms=250, temp_parent=temp)
        expect(status["state"] == "UpdateAvailable" and status["message"] == "Update cancelled.", status)
        expect(not status["stagingRoot"], status)
        assert_install_unchanged(install, before, "slow cancel")
        assert_temp_clean(temp)

    def test_helper_no_restart(self):
        install = make_install("helper-no-restart")
        temp = WORK / "tmp" / "helper-no-restart"
        staged = call_status(self.exe, "download", self.api, install, "windows-x64",
                             WORK / "out" / "helper-stage.json", temp_parent=temp)
        expect(staged["state"] == "ReadyToInstall", staged)
        staging = Path(staged["stagingRoot"])
        temp_base = staging.parent.parent
        result = run_exe(self.exe, "helper", staged["stagingRoot"], install, "0")
        expect(result.returncode == 0, output_of(result))
        expect((install / "update-result.txt").read_text(encoding="utf-8") == f"ok {TAG_NEW}\n",
               "helper result file wrong")
        expect((install / "Starship.exe").read_bytes() == b"MZ new game", "helper did not replace the game")
        expect((install / "sf64.o2r").is_file() and (install / "settings.json").is_file(),
               "helper lost user files")
        expect(not temp_base.exists(), f"helper did not remove staging: {temp_base}")
        taken = run_exe(self.exe, "take-result", install, WORK / "out" / "take-result.json")
        expect(taken.returncode == 0, output_of(taken))
        expect(read_json(WORK / "out" / "take-result.json")["result"] == f"ok {TAG_NEW}", "result not read")
        expect(not (install / "update-result.txt").exists(), "result file was not removed")
        shutil.rmtree(temp, ignore_errors=True)

    def test_helper_restart(self):
        platform = HOST_PLATFORM
        exe_name = EXE[platform]
        install = make_install("helper-restart", platform=platform)
        exe_bytes = self.exe.read_bytes()
        release = make_release(TAG_NEW, ID_NEW, "restart", "restart", platforms=(platform,), exe_bytes=exe_bytes)
        api = write_api("restart.json", [release])
        temp = WORK / "tmp" / "helper-restart"
        staged = call_status(self.exe, "download", api, install, platform,
                             WORK / "out" / "restart-stage.json", temp_parent=temp)
        expect(staged["state"] == "ReadyToInstall", staged)
        result = run_exe(self.exe, "helper", staged["stagingRoot"], install, "1")
        expect(result.returncode == 0, output_of(result))
        marker = install / "restart-marker.txt"
        deadline = time.monotonic() + 10
        while not marker.exists() and time.monotonic() < deadline:
            time.sleep(0.05)
        expect(marker.exists(), "the restarted game did not run")
        expect((install / "update-result.txt").read_text(encoding="utf-8") == f"ok {TAG_NEW}\n",
               "restart helper result wrong")
        expect((install / exe_name).read_bytes() == exe_bytes, "restarted executable not installed")
        shutil.rmtree(temp, ignore_errors=True)

    def test_center_cancel(self):
        slow_release = make_release(TAG_NEW, ID_NEW, "slow-center", "slow-center", body="# Slow release\n",
                                    slow=True, extra_files={"padding.bin": (os.urandom(400 * 1024), 0o644)})
        api = write_api("slow-center.json", [slow_release])
        install = make_install("center-cancel", platform=HOST_PLATFORM)
        before = snapshot(install)
        temp = WORK / "tmp" / "center-cancel"
        temp.mkdir(parents=True)
        env = {"SF64_COOP_UPDATE_API": api, "TEMP": str(temp), "TMP": str(temp), "TMPDIR": str(temp)}
        result = run_exe(self.exe, "center-cancel", str(install), WORK / "out" / "center-cancel.json", extra_env=env)
        expect(result.returncode == 0, f"center-cancel returned {result.returncode}: {output_of(result)}")
        status = read_json(WORK / "out" / "center-cancel.json")
        expect(status["state"] == "UpdateAvailable" and status["message"] == "Update cancelled.", status)
        expect(not status["error"] and not status["stagingRoot"], status)
        assert_install_unchanged(install, before, "center cancel")
        assert_temp_clean(temp)
        shutil.rmtree(temp, ignore_errors=True)

    def test_center_session_guard(self):
        install = make_install("center-guard", platform=HOST_PLATFORM)
        before = snapshot(install)
        result = run_exe(self.exe, "center-guard", str(install), WORK / "out" / "center-guard.json",
                         extra_env={"SF64_COOP_UPDATE_API": self.api})
        expect(result.returncode == 0, f"center-guard returned {result.returncode}: {output_of(result)}")
        data = read_json(WORK / "out" / "center-guard.json")
        blocked = data["blocked"]
        expect(blocked["state"] == "Idle" and "Leave the Co-op session" in blocked["message"], blocked)
        blocked_download = data["blockedDownload"]
        expect(blocked_download["state"] == "Idle" and "Leave the Co-op session" in blocked_download["message"],
               blocked_download)
        expect(data["spawned"] is False and "Leave the Co-op session" in data["spawnError"], data)
        unblocked = data["unblocked"]
        expect(unblocked["state"] == "UpdateAvailable" and unblocked["latestTag"] == TAG_NEW, unblocked)
        assert_install_unchanged(install, before, "session guard")

    def test_non_ascii_paths(self):
        name = "caf\u00e9-\u0394"
        platform = HOST_PLATFORM
        exe_name = EXE[platform]
        install = make_install(f"non-ascii-{name}", platform=platform)
        temp = WORK / "tmp" / f"{name}-temp"
        temp.mkdir(parents=True, exist_ok=True)
        env = {"SF64_COOP_UPDATE_API": self.api, "SF64_COOP_UPDATE_INSTALL_DIR": str(install),
               "TEMP": str(temp), "TMP": str(temp), "TMPDIR": str(temp)}
        result = run_exe(self.exe, "center-download-install", "-", WORK / "out" / "non-ascii.json", extra_env=env)
        expect(result.returncode == 0, f"center-download-install returned {result.returncode}: {output_of(result)}")
        status = read_json(WORK / "out" / "non-ascii.json")
        expect(status["state"] == "Idle" and status["message"] == "Installing update...", status)
        result_path = install / "update-result.txt"
        deadline = time.monotonic() + 15
        result_text = ""
        while time.monotonic() < deadline:
            if result_path.is_file():
                result_text = result_path.read_text(encoding="utf-8").strip()
                if result_text:
                    break
            time.sleep(0.05)
        expect(result_text == f"ok {TAG_NEW}", f"non-ASCII helper result was {result_text!r}")
        expect((install / exe_name).read_bytes() == (b"MZ new game" if platform == "windows-x64" else b"\x7fELF new game"),
               "non-ASCII install was not applied")
        expect((install / "sf64.o2r").is_file() and (install / "settings.json").is_file(),
               "non-ASCII install lost user files")
        assert_no_temp_files(install)
        for _ in range(20):
            shutil.rmtree(temp, ignore_errors=True)
            if not temp.exists():
                break
            time.sleep(0.05)
        shutil.rmtree(temp, ignore_errors=True)

    def test_helper_rollback(self):
        install = make_install("helper-rollback")
        (install / "zdir").mkdir()
        (install / "zdir" / "keep.txt").write_text("keep\n", encoding="utf-8")
        release = make_release(TAG_NEW, ID_NEW, "rollback", "rollback",
                               extra_files={"zdir": (b"new file where a directory is\n", 0o644)})
        api = write_api("rollback.json", [release])
        temp = WORK / "tmp" / "helper-rollback"
        staged = call_status(self.exe, "download", api, install, "windows-x64",
                             WORK / "out" / "rollback-stage.json", temp_parent=temp)
        expect(staged["state"] == "ReadyToInstall", staged)
        before = snapshot(install)
        result = run_exe(self.exe, "helper", staged["stagingRoot"], install, "0")
        expect(result.returncode == 1, f"helper should fail: {output_of(result)}")
        result_text = (install / "update-result.txt").read_text(encoding="utf-8").strip()
        expect(result_text.startswith("error ") and "cannot replace directory" in result_text, result_text)
        after = {name: data for name, data in snapshot(install).items() if name != "update-result.txt"}
        expect(after == before, "failed helper changed the game folder")
        expect((install / "zdir" / "keep.txt").exists(), "zdir was lost")
        assert_no_temp_files(install)
        shutil.rmtree(temp, ignore_errors=True)

    def bad_download(self, name, api, install_platform="windows-x64", contains="", account_platform=None):
        install = make_install(name, platform=install_platform)
        before = snapshot(install)
        temp = WORK / "tmp" / name
        status = call_status(self.exe, "download", api, install, account_platform or install_platform,
                             WORK / "out" / f"{name}.json", temp_parent=temp)
        expect(status["state"] == "Error", f"{name}: state {status}")
        expect(contains in status["error"], f"{name}: error lacks {contains!r}: {status['error']}")
        expect(not status["stagingRoot"], f"{name}: staging root set on error")
        assert_install_unchanged(install, before, name)
        assert_temp_clean(temp)

    def test_bad_checksum(self):
        release = make_release(TAG_NEW, ID_NEW, "badsum", "badsum", break_sums=True)
        self.bad_download("bad-checksum", write_api("badsum.json", [release]), contains="SHA256 mismatch")

    def test_missing_checksum_line(self):
        release = make_release(TAG_NEW, ID_NEW, "nosumsline", "nosumsline", omit_sums_entry=True)
        self.bad_download("missing-sums", write_api("nosumsline.json", [release]), contains="has no line for")

    def test_zip_traversal(self):
        release = make_release(TAG_NEW, ID_NEW, "traversal", "traversal", transform=zip_traversal)
        self.bad_download("traversal", write_api("traversal.json", [release]), contains="unsafe path")
        expect(not (WORK / "evil.txt").exists() and not (WORK / "installs" / "evil.txt").exists(),
               "zip traversal wrote outside staging")
        for result_path in (WORK / "out" / "traversal.json",):
            status = read_json(result_path)
            expect("unsafe path" in status["error"], status["error"])

    def test_tar_link(self):
        release = make_release(TAG_NEW, ID_NEW, "tarlink", "tarlink", transform=tar_symlink)
        self.bad_download("tar-link", write_api("tarlink.json", [release]), install_platform="linux-x64",
                          contains="not a regular file")

    def test_local_platform_mismatch(self):
        install = make_install("local-platform", platform="linux-x64")
        status = call_status(self.exe, "check", self.api, install, "windows-x64",
                             WORK / "out" / "local-platform.json")
        expect(status["state"] == "Error" and "version.txt is for linux-x64" in status["error"], status)

    def test_damaged_archive(self):
        release = make_release(TAG_NEW, ID_NEW, "corrupt", "corrupt", transform=not_archive)
        self.bad_download("damaged", write_api("corrupt.json", [release]), contains="cannot unpack")

    def test_wrong_package_tag(self):
        release = make_release(TAG_NEW, ID_NEW, "wrongtag", "wrongtag", version_tag="v0.3.0-coop-alpha1")
        self.bad_download("wrong-tag", write_api("wrongtag.json", [release]), contains="expected 'v0.2.0-coop-alpha2'")

    def test_wrong_package_platform(self):
        release = make_release(TAG_NEW, ID_NEW, "wrongplat", "wrongplat", version_platform="linux-x64")
        self.bad_download("wrong-platform", write_api("wrongplat.json", [release]),
                          contains="expected 'windows-x64'")

    def test_missing_readme(self):
        release = make_release(TAG_NEW, ID_NEW, "noreadme", "noreadme", include_readme=False)
        self.bad_download("missing-readme", write_api("noreadme.json", [release]), contains="README.txt")

    def test_http_and_json_errors(self):
        install = make_install("http-error")
        status = call_status(self.exe, "check", f"{BASE_URL}/error", install, "windows-x64",
                             WORK / "out" / "http-error.json")
        expect(status["state"] == "Error" and "HTTP 500" in status["error"], status)
        (SERVED / "badjson.json").write_text("not json", encoding="utf-8")
        status = call_status(self.exe, "check", f"{BASE_URL}/badjson.json", install, "windows-x64",
                             WORK / "out" / "bad-json.json")
        expect(status["state"] == "Error" and "did not return JSON" in status["error"], status)

    def test_missing_package(self):
        release = make_release(TAG_NEW, ID_NEW, "linuxonly", "linuxonly", platforms=("linux-x64",))
        api = write_api("linuxonly.json", [release])
        install = make_install("missing-package")
        status = call_status(self.exe, "check", api, install, "windows-x64", WORK / "out" / "missing-package.json")
        expect(status["state"] == "Error" and "no published release has a windows-x64 package" in status["error"],
               status)

    def test_apply_rollback(self):
        root = WORK / "rollback" / "package"
        install = WORK / "rollback" / "install"
        root.mkdir(parents=True)
        install.mkdir(parents=True)
        (root / "a.txt").write_text("new a\n", encoding="utf-8")
        (root / "b.txt").write_text("new b\n", encoding="utf-8")
        (root / "zdir").write_text("new file where a directory is\n", encoding="utf-8")
        (install / "a.txt").write_text("old a\n", encoding="utf-8")
        (install / "b.txt").write_text("old b\n", encoding="utf-8")
        (install / "zdir").mkdir()
        (install / "zdir" / "keep.txt").write_text("keep\n", encoding="utf-8")
        result = run_exe(self.exe, "apply", root, install, WORK / "out" / "rollback.json")
        expect(result.returncode == 0, output_of(result))
        applied = read_json(WORK / "out" / "rollback.json")
        expect(applied["ok"] is False and "cannot replace directory" in applied["error"], applied)
        expect((install / "a.txt").read_text(encoding="utf-8") == "old a\n", "a.txt not restored")
        expect((install / "b.txt").read_text(encoding="utf-8") == "old b\n", "b.txt not restored")
        expect((install / "zdir" / "keep.txt").read_text(encoding="utf-8") == "keep\n", "zdir lost")
        assert_no_temp_files(install)


SCENARIOS = [
    "selftest", "check_update", "check_up_to_date", "stable_channel_and_drafts", "test_build_offers_release",
    "download_windows_and_apply", "download_linux_tar_stage", "center_background", "cancel_download",
    "cancel_slow_download", "center_cancel", "center_session_guard", "non_ascii_paths", "helper_no_restart",
    "helper_restart",
    "helper_rollback", "bad_checksum", "missing_checksum_line", "zip_traversal", "tar_link", "local_platform_mismatch",
    "damaged_archive", "wrong_package_tag", "wrong_package_platform", "missing_readme", "http_and_json_errors",
    "missing_package", "apply_rollback",
]


def find_exe(build_dir, config):
    name = "coop_update_test.exe" if os.name == "nt" else "coop_update_test"
    for path in (build_dir / "coop-update-test" / config / name, build_dir / "coop-update-test" / name):
        if path.is_file():
            return path
    return None


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--build-dir", type=Path, help="default: build/x64 on Windows, build-cmake elsewhere")
    parser.add_argument("--config", default="Debug", choices=["Debug", "Release", "RelWithDebInfo"])
    parser.add_argument("--no-build", action="store_true", help="use the coop_update_test already built")
    parser.add_argument("--exe", type=Path, help="path of coop_update_test")
    parser.add_argument("--keep", action="store_true", help="keep the test folders")
    parser.add_argument("--only", help="comma separated scenario names")
    return parser.parse_args()


def main():
    args = parse_args()
    names = args.only.split(",") if args.only else SCENARIOS
    unknown = [name for name in names if name not in SCENARIOS]
    if unknown:
        print(f"update_center_test: unknown scenario {', '.join(unknown)}; known: {', '.join(SCENARIOS)}")
        return 2
    build_dir = args.build_dir or Path("build/x64" if os.name == "nt" else "build-cmake")
    build_dir = build_dir if build_dir.is_absolute() else ROOT / build_dir
    exe = args.exe
    if exe is None:
        if not args.no_build:
            if shutil.which("cmake") is None:
                print("update_center_test: FAILED, cmake not found")
                return 1
            log = WORK / "build.log"
            WORK.mkdir(parents=True, exist_ok=True)
            with open(log, "w", encoding="utf-8") as out:
                code = subprocess.run(["cmake", "--build", str(build_dir), "--config", args.config, "--target",
                                       "coop_update_test"], stdout=out, stderr=subprocess.STDOUT).returncode
            if code != 0:
                lines = log.read_text(encoding="utf-8", errors="replace").strip().splitlines()[-12:]
                print("\n".join(lines))
                print(f"update_center_test: FAILED, coop_update_test did not build (log: {log})")
                return 1
        exe = find_exe(build_dir, args.config)
    if exe is None or not Path(exe).is_file():
        print(f"update_center_test: FAILED, coop_update_test not found in {build_dir}")
        return 1

    shutil.rmtree(WORK, ignore_errors=True)
    (WORK / "out").mkdir(parents=True)
    SERVED.mkdir(parents=True)
    start_server()
    failures = []
    suite = Suite(exe)
    try:
        suite.release = make_release(TAG_NEW, ID_NEW, "alpha2", "alpha2",
                                     body="# Release notes for v0.2.0-coop-alpha2\n\n- Marker alpha2\n- Fixed relay\n")
        suite.setup_releases()
        for name in names:
            try:
                getattr(suite, f"test_{name}")()
                print(f"ok {name}")
            except Fail as error:
                failures.append(f"{name}: {error}")
                print(f"FAIL {name}: {error}")
    finally:
        stop_server()
    for failure in failures:
        print(f"FAIL {failure}")
    if failures:
        print(f"update_center_test: FAILED ({len(failures)} of {len(names)})")
        return 1
    print("update_center_test: PASS")
    if not args.keep:
        shutil.rmtree(WORK, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
