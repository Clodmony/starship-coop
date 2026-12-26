#!/usr/bin/env python3
"""Tests tools/coop/update.py against a local HTTP server (#358). No game build, no internet.

    python tools/coop/update_test.py

The server offers made-up releases and packages (a small folder with Starship/Starship.exe, version.txt, README.txt,
update.py, RELEASE-NOTES.txt and assets/profile.yaml). Scenarios check:
  - version order (alpha < beta < rc < final, and by X.Y.Z), drafts and releases without packages are skipped;
  - --check shows an update, up to date, or a test build, and changes no files;
  - a Windows zip and a Linux tar.gz update the game folder, keep sf64.o2r and user settings, and replace old files;
  - an installed update.py can update itself;
  - --force installs over a current release or a test build;
  - a wrong SHA256, an unsafe zip path, a tar link, a package with the wrong tag or platform, a missing package, an
    HTTP error and a bad API answer are refused, and the game folder stays as it was;
  - a failed apply_update puts replaced files back.
Exit code 0 when every scenario holds, 1 otherwise.
"""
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
import zipfile
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import update as update_mod  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
WORK = ROOT / "local" / "test-update"
SERVED = WORK / "served"
BASE_URL = ""
SERVER = None
TAG_OLD = "v0.1.0-coop-alpha1"
TAG_NEW = "v0.2.0-coop-alpha2"
ID_OLD = "111122223333"
ID_NEW = "aaaabbbbcccc"
EXE = {"windows-x64": "Starship.exe", "linux-x64": "Starship"}


class Handler(SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        if self.path == "/error":
            self.send_error(500, "made up error")
            return
        super().do_GET()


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


def package_files(build_id, platform, tag, marker, version_tag=None):
    prefix = f"starship-coop-{build_id}-{platform}"
    system = platform.split("-")[0]
    files = {
        EXE[platform]: (b"MZ new game" if system == "windows" else b"\x7fELF new game", 0o644),
        "README.txt": (f"Starship Co-op README {marker}\n".encode(), 0o644),
        "update.py": (f"# update script {marker}\n".encode(), 0o644),
        "version.txt": (f"build_id={build_id}\nrelease_tag={version_tag if version_tag is not None else tag}\n"
                        f"platform={platform}\n".encode(), 0o644),
        "RELEASE-NOTES.txt": (f"# Notes for {tag} ({marker})\n".encode(), 0o644),
        "config.yml": (b"new_setting: true\n", 0o644),
        "assets/profile.yaml": (f"profile: {marker}\n".encode(), 0o644),
    }
    return prefix, files


def make_archive(platform, build_id, tag, marker, version_tag=None):
    prefix, files = package_files(build_id, platform, tag, marker, version_tag)
    if platform == "windows-x64":
        out = io.BytesIO()
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as archive:
            for relative, (data, mode) in sorted(files.items()):
                info = zipfile.ZipInfo(f"{prefix}/{relative}", date_time=(2020, 1, 1, 0, 0, 0))
                info.compress_type = zipfile.ZIP_DEFLATED
                info.external_attr = mode << 16
                archive.writestr(info, data)
        return out.getvalue()
    out = io.BytesIO()
    with tarfile.open(fileobj=out, mode="w:gz") as archive:
        for relative, (data, mode) in sorted(files.items()):
            info = tarfile.TarInfo(f"{prefix}/{relative}")
            info.size = len(data)
            info.mode = 0o755 if relative in ("Starship", "update.py") else 0o644
            info.mtime = 0
            archive.addfile(info, io.BytesIO(data))
    return out.getvalue()


def zip_traversal(platform, build_id, tag, marker, version_tag=None):
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w") as archive:
        archive.writestr("../evil.txt", b"outside")
    return out.getvalue()


def not_archive(platform, build_id, tag, marker, version_tag=None):
    return b"this is not a zip or a tar.gz"


def tar_symlink(platform, build_id, tag, marker, version_tag=None):
    prefix, files = package_files(build_id, platform, tag, marker, version_tag)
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


def make_release(tag, build_id, marker, store, platforms=("windows-x64", "linux-x64"), version_tag=None,
                 transform=None, break_sums=False, omit_sums_entry=False, draft=False):
    folder = SERVED / "files" / store
    folder.mkdir(parents=True, exist_ok=True)
    assets = []
    sums = []
    for platform in platforms:
        if transform:
            data = transform(platform, build_id, tag, marker, version_tag)
        else:
            data = make_archive(platform, build_id, tag, marker, version_tag)
        name = f"starship-coop-{build_id}-{platform}" + (".zip" if platform == "windows-x64" else ".tar.gz")
        (folder / name).write_bytes(data)
        assets.append({"name": name, "browser_download_url": f"{BASE_URL}/files/{store}/{name}"})
        if not (omit_sums_entry and platform == "windows-x64"):
            digest = "0" * 64 if break_sums else sha256(data)
            sums.append(f"{digest}  {name}\n")
    if omit_sums_entry:
        sums = [line for line in sums if "-linux-x64.tar.gz" not in line]
    (folder / "SHA256SUMS.txt").write_text("".join(sums), encoding="utf-8")
    assets.append({"name": "SHA256SUMS.txt", "browser_download_url": f"{BASE_URL}/files/{store}/SHA256SUMS.txt"})
    return {"tag_name": tag, "html_url": f"https://github.com/Clodmony/starship-coop/releases/tag/{tag}",
            "draft": draft, "assets": assets}


def write_api(name, releases):
    path = SERVED / name
    path.write_text(json.dumps(releases), encoding="utf-8")
    return f"{BASE_URL}/{name}"


def make_install(name, tag=TAG_OLD, build_id=ID_OLD, platform="windows-x64"):
    folder = WORK / "installs" / name
    folder.mkdir(parents=True)
    exe = EXE[platform]
    (folder / exe).write_bytes(b"old game")
    (folder / "README.txt").write_text("old readme\n", encoding="utf-8")
    (folder / "version.txt").write_text(f"build_id={build_id}\nrelease_tag={tag}\nplatform={platform}\n",
                                         encoding="utf-8")
    (folder / "config.yml").write_text("old_setting: true\n", encoding="utf-8")
    (folder / "assets").mkdir()
    (folder / "assets" / "profile.yaml").write_text("profile: old\n", encoding="utf-8")
    (folder / "sf64.o2r").write_bytes(b"user rom archive")
    (folder / "settings.json").write_text('{"keys": "mine"}\n', encoding="utf-8")
    return folder


def snapshot(folder):
    return {p.relative_to(folder).as_posix(): p.read_bytes() for p in sorted(folder.rglob("*")) if p.is_file()}


def run_update(*args, timeout=30):
    env = {key: value for key, value in os.environ.items() if key.lower() not in ("http_proxy", "https_proxy",
                                                                                   "all_proxy")}
    env["NO_PROXY"] = "127.0.0.1,localhost"
    env["no_proxy"] = "127.0.0.1,localhost"
    return subprocess.run([sys.executable, str(ROOT / "tools" / "coop" / "update.py"), *args],
                          capture_output=True, text=True, encoding="utf-8", env=env, timeout=timeout)


def text_of(result):
    return result.stdout + result.stderr


def api_url(name="releases.json"):
    return f"{BASE_URL}/{name}"


def semver_order():
    ordered = [TAG_OLD, "v0.1.0-coop-alpha2", "v0.1.0-coop-beta1", "v0.1.0-coop-rc1", "v0.1.0-coop",
               "v0.2.0-coop-alpha1", "v1.0.0-coop"]
    parsed = [update_mod.parse_tag(tag) for tag in ordered]
    if any(value is None for value in parsed) or parsed != sorted(parsed) or len(set(parsed)) != len(parsed):
        return f"version order wrong: {list(zip(ordered, parsed))}"
    if any(update_mod.parse_tag(bad) is not None for bad in ("v0.1-coop", "v0.1.0-coop-final", "v1234567.0.0-coop")):
        return "a bad tag parsed"
    releases = [
        {"tag_name": "v9.9.9-coop-alpha1", "assets": []},
        {"tag_name": TAG_NEW, "assets": [
            {"name": f"starship-coop-{ID_NEW}-windows-x64.zip", "browser_download_url": "x"},
            {"name": "SHA256SUMS.txt", "browser_download_url": "y"}]},
        {"tag_name": TAG_OLD, "assets": [
            {"name": f"starship-coop-{ID_OLD}-linux-x64.tar.gz", "browser_download_url": "x"},
            {"name": f"starship-coop-{ID_OLD}-windows-x64.zip", "browser_download_url": "x"},
            {"name": "SHA256SUMS.txt", "browser_download_url": "y"}]},
    ]
    release, asset, _ = update_mod.choose_release(releases, "linux-x64")
    if release["tag_name"] != TAG_OLD or not asset["name"].endswith(".tar.gz"):
        return f"wrong choice for linux: {release['tag_name']} {asset['name']}"
    release, asset, _ = update_mod.choose_release(releases, "windows-x64")
    if release["tag_name"] != TAG_NEW or not asset["name"].endswith(".zip"):
        return f"wrong choice for windows: {release['tag_name']} {asset['name']}"
    stable = {"tag_name": "v0.1.0-coop", "assets": [
        {"name": f"starship-coop-{ID_OLD}-windows-x64.zip", "browser_download_url": "x"},
        {"name": "SHA256SUMS.txt", "browser_download_url": "y"}]}
    release, _, _ = update_mod.choose_release(releases + [stable], "windows-x64", allow_prerelease=False)
    if release["tag_name"] != "v0.1.0-coop":
        return f"a final package was offered prerelease {release['tag_name']}"
    release, _, _ = update_mod.choose_release(releases + [stable], "windows-x64")
    if release["tag_name"] != TAG_NEW:
        return f"a prerelease package did not get the newer prerelease: {release['tag_name']}"
    return None


def check_update():
    folder = make_install("check-update")
    before = snapshot(folder)
    result = run_update("--dir", str(folder), "--check", "--platform", "windows-x64", "--api", api_url())
    if result.returncode != 0 or "update available: v0.2.0-coop-alpha2" not in text_of(result):
        return f"check failed: rc {result.returncode}: {text_of(result)}"
    if snapshot(folder) != before:
        return "check changed files"
    if "release page https://github.com/Clodmony/starship-coop/releases/tag/" not in result.stdout:
        return "check did not print the release page"
    return None


def check_current():
    folder = make_install("check-current", tag=TAG_NEW, build_id=ID_NEW)
    result = run_update("--dir", str(folder), "--check", "--platform", "windows-x64", "--api", api_url())
    if result.returncode != 0 or "up to date (v0.2.0-coop-alpha2)" not in text_of(result):
        return f"current check failed: {text_of(result)}"
    return None


def stable_channel():
    """A final release package stays on final releases; a pre-release package can move to a newer pre-release."""
    folder = make_install("stable-channel", tag="v0.1.0-coop", build_id="abcdef123456")
    result = run_update("--dir", str(folder), "--check", "--platform", "windows-x64", "--api", api_url("stable.json"))
    if result.returncode != 0 or "up to date (v0.1.0-coop)" not in text_of(result):
        return f"stable check failed: {text_of(result)}"
    if "alpha" in result.stdout:
        return f"a final package was offered an alpha release: {result.stdout}"
    folder = make_install("prerelease-channel", tag="v0.1.0-coop-alpha1", build_id=ID_OLD,
                          platform="windows-x64")
    result = run_update("--dir", str(folder), "--check", "--platform", "windows-x64", "--api", api_url())
    if result.returncode != 0 or "update available: v0.2.0-coop-alpha2" not in text_of(result):
        return f"prerelease check failed: {text_of(result)}"
    return None


def test_build_needs_force():
    folder = make_install("test-build", tag="", build_id="ffffffffffff")
    before = snapshot(folder)
    result = run_update("--dir", str(folder), "--check", "--platform", "windows-x64", "--api", api_url())
    if result.returncode != 0 or "test build; pass --force" not in text_of(result):
        return f"test-build check failed: {text_of(result)}"
    result = run_update("--dir", str(folder), "--platform", "windows-x64", "--api", api_url())
    if result.returncode != 0 or "test build; pass --force" not in text_of(result):
        return f"test-build update without --force failed: {text_of(result)}"
    if snapshot(folder) != before:
        return "test-build update without --force changed files"
    result = run_update("--dir", str(folder), "--platform", "windows-x64", "--force", "--api", api_url())
    if result.returncode != 0 or "installed v0.2.0-coop-alpha2" not in text_of(result):
        return f"test-build --force failed: {text_of(result)}"
    if "release_tag=v0.2.0-coop-alpha2" not in (folder / "version.txt").read_text(encoding="utf-8"):
        return "test-build --force did not install the release"
    if (folder / "sf64.o2r").read_bytes() != b"user rom archive" or (folder / "settings.json").exists() is False:
        return "user files were lost on --force"
    return None


def apply_windows():
    folder = make_install("apply-windows", platform="windows-x64")
    result = run_update("--dir", str(folder), "--platform", "windows-x64", "--api", api_url())
    if result.returncode != 0 or "installed v0.2.0-coop-alpha2" not in text_of(result):
        return f"Windows update failed: rc {result.returncode}: {text_of(result)}"
    if (folder / "Starship.exe").read_bytes() != b"MZ new game":
        return "Starship.exe was not replaced"
    if (folder / "README.txt").read_text(encoding="utf-8") != "Starship Co-op README alpha2\n":
        return "README.txt was not replaced"
    if (folder / "version.txt").read_text(encoding="utf-8") != \
            f"build_id={ID_NEW}\nrelease_tag={TAG_NEW}\nplatform=windows-x64\n":
        return f"version.txt wrong: {(folder / 'version.txt').read_text(encoding='utf-8')!r}"
    if (folder / "RELEASE-NOTES.txt").read_text(encoding="utf-8") != f"# Notes for {TAG_NEW} (alpha2)\n":
        return "RELEASE-NOTES.txt missing or wrong"
    if (folder / "update.py").read_text(encoding="utf-8") != "# update script alpha2\n":
        return "update.py was not replaced"
    if (folder / "assets" / "profile.yaml").read_text(encoding="utf-8") != "profile: alpha2\n":
        return "assets/profile.yaml was not replaced"
    if (folder / "sf64.o2r").read_bytes() != b"user rom archive":
        return "sf64.o2r was not kept"
    if (folder / "settings.json").read_text(encoding="utf-8") != '{"keys": "mine"}\n':
        return "user settings were not kept"
    if "checksum OK" not in result.stdout or "release notes in" not in result.stdout:
        return f"missing checksum/notes lines: {result.stdout}"
    if any(path.name.endswith(".update-tmp") for path in folder.rglob("*")):
        return "temporary file left in game folder"
    return None


def self_replace():
    folder = make_install("self-replace", platform="windows-x64")
    shutil.copy2(ROOT / "tools" / "coop" / "update.py", folder / "update.py")
    env = {key: value for key, value in os.environ.items() if key.lower() not in ("http_proxy", "https_proxy",
                                                                                   "all_proxy")}
    env["NO_PROXY"] = "127.0.0.1,localhost"
    env["no_proxy"] = "127.0.0.1,localhost"
    result = subprocess.run([sys.executable, str(folder / "update.py"), "--dir", str(folder), "--platform",
                             "windows-x64", "--api", api_url()], capture_output=True, text=True, encoding="utf-8",
                            env=env)
    if result.returncode != 0:
        return f"installed copy of update.py failed: rc {result.returncode}: {text_of(result)}"
    if (folder / "update.py").read_text(encoding="utf-8") != "# update script alpha2\n":
        return "update.py did not replace itself"
    return None


def apply_linux():
    folder = make_install("apply-linux", platform="linux-x64")
    result = run_update("--dir", str(folder), "--platform", "linux-x64", "--api", api_url())
    if result.returncode != 0 or "installed v0.2.0-coop-alpha2" not in text_of(result):
        return f"Linux update failed: rc {result.returncode}: {text_of(result)}"
    if (folder / "Starship").read_bytes() != b"\x7fELF new game":
        return "Starship was not replaced from the tar.gz"
    if (folder / "sf64.o2r").read_bytes() != b"user rom archive" or not (folder / "settings.json").is_file():
        return "user files were lost on the Linux update"
    if sys.platform != "win32" and (folder / "Starship").stat().st_mode & 0o111 == 0:
        return "Starship is not executable after the Linux update"
    return None


def force_current():
    folder = make_install("force-current", tag=TAG_NEW, build_id=ID_NEW)
    (folder / "README.txt").write_text("locally changed\n", encoding="utf-8")
    result = run_update("--dir", str(folder), "--platform", "windows-x64", "--force", "--api", api_url())
    if result.returncode != 0 or "installing v0.2.0-coop-alpha2 again" not in text_of(result):
        return f"force current failed: {text_of(result)}"
    if (folder / "README.txt").read_text(encoding="utf-8") != "Starship Co-op README alpha2\n":
        return "--force did not rewrite the files"
    return None


def bad_checksum():
    folder = make_install("bad-checksum")
    before = snapshot(folder)
    result = run_update("--dir", str(folder), "--platform", "windows-x64", "--api", api_url("badsum.json"))
    if result.returncode == 0 or "SHA256 mismatch" not in text_of(result):
        return f"bad checksum was not refused: rc {result.returncode}: {text_of(result)}"
    if snapshot(folder) != before:
        return "bad checksum changed the game folder"
    return None


def checksum_line_missing():
    folder = make_install("sums-missing")
    before = snapshot(folder)
    result = run_update("--dir", str(folder), "--platform", "windows-x64", "--api", api_url("nosumsline.json"))
    if result.returncode == 0 or "has no line for" not in text_of(result):
        return f"missing checksum line was not refused: {text_of(result)}"
    if snapshot(folder) != before:
        return "missing checksum line changed the game folder"
    return None


def traversal():
    folder = make_install("traversal")
    before = snapshot(folder)
    result = run_update("--dir", str(folder), "--platform", "windows-x64", "--api", api_url("traversal.json"))
    if result.returncode == 0 or "unsafe path" not in text_of(result):
        return f"zip traversal was not refused: {text_of(result)}"
    if snapshot(folder) != before:
        return "zip traversal changed the game folder"
    if (WORK / "evil.txt").exists() or (folder.parent / "evil.txt").exists():
        return "zip traversal wrote outside staging"
    return None


def tar_link():
    folder = make_install("tar-link", platform="linux-x64")
    before = snapshot(folder)
    result = run_update("--dir", str(folder), "--platform", "linux-x64", "--api", api_url("tarlink.json"))
    if result.returncode == 0 or "not a regular file" not in text_of(result):
        return f"tar symlink was not refused: {text_of(result)}"
    if snapshot(folder) != before:
        return "tar symlink changed the game folder"
    return None


def wrong_package_tag():
    folder = make_install("wrong-package-tag")
    before = snapshot(folder)
    result = run_update("--dir", str(folder), "--platform", "windows-x64", "--api", api_url("mismatch.json"))
    if result.returncode == 0 or "expected 'v0.3.0-coop-alpha1'" not in text_of(result):
        return f"package with wrong tag was not refused: {text_of(result)}"
    if snapshot(folder) != before:
        return "package with wrong tag changed the game folder"
    return None


def missing_asset():
    folder = make_install("missing-asset", platform="linux-x64")
    result = run_update("--dir", str(folder), "--platform", "linux-x64", "--api", api_url("missing.json"))
    if result.returncode == 0 or "no published release has a linux-x64 package" not in text_of(result):
        return f"missing Linux package was not reported: {text_of(result)}"
    return None


def api_error():
    folder = make_install("api-error")
    result = run_update("--dir", str(folder), "--check", "--platform", "windows-x64", "--api", f"{BASE_URL}/error")
    if result.returncode == 0 or "HTTP 500" not in text_of(result):
        return f"HTTP error was not reported: {text_of(result)}"
    result = run_update("--dir", str(folder), "--check", "--platform", "windows-x64", "--api", api_url("badjson.json"))
    if result.returncode == 0 or "did not return JSON" not in text_of(result):
        return f"bad JSON was not reported: {text_of(result)}"
    return None


def no_version_file():
    folder = WORK / "installs" / "no-version"
    folder.mkdir(parents=True)
    result = run_update("--dir", str(folder), "--check", "--platform", "windows-x64", "--api", api_url())
    if result.returncode == 0 or "version.txt not found" not in text_of(result):
        return f"missing version.txt was not reported: {text_of(result)}"
    return None


def damaged_archive():
    folder = make_install("damaged-archive")
    before = snapshot(folder)
    result = run_update("--dir", str(folder), "--platform", "windows-x64", "--api", api_url("corrupt.json"))
    if result.returncode == 0 or "cannot unpack" not in text_of(result) or "Traceback" in text_of(result):
        return f"damaged archive was not refused cleanly: rc {result.returncode}: {text_of(result)}"
    if snapshot(folder) != before:
        return "damaged archive changed the game folder"
    return None


def temp_tidy():
    """A failed replace leaves no .update-tmp file and puts the old file back."""
    root = WORK / "tidy" / "package"
    install = WORK / "tidy" / "install"
    root.mkdir(parents=True)
    install.mkdir(parents=True)
    (root / "a.txt").write_text("new\n", encoding="utf-8")
    (install / "a.txt").write_text("old\n", encoding="utf-8")
    original = update_mod.os.replace

    def fail(src, dst):
        raise OSError("made up replace failure")

    update_mod.os.replace = fail
    try:
        try:
            update_mod.apply_update(root, install)
        except OSError:
            pass
        else:
            return "apply_update did not fail on the made-up replace error"
    finally:
        update_mod.os.replace = original
    if (install / "a.txt").read_text(encoding="utf-8") != "old\n":
        return "apply_update did not put the old file back"
    if any(path.name.endswith(".update-tmp") for path in install.rglob("*")):
        return "a .update-tmp file was left behind"
    return None


def rollback():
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
    try:
        update_mod.apply_update(root, install)
    except update_mod.UpdateError as error:
        if "cannot replace directory" not in str(error):
            return f"rollback failed for another reason: {error}"
    else:
        return "apply_update did not fail on the directory conflict"
    if (install / "a.txt").read_text(encoding="utf-8") != "old a\n" or \
            (install / "b.txt").read_text(encoding="utf-8") != "old b\n":
        return "apply_update did not put replaced files back"
    if not (install / "zdir" / "keep.txt").is_file():
        return "apply_update lost the directory it could not replace"
    return None


def fixtures():
    write_api("releases.json", [
        make_release("v9.0.0-coop", ID_NEW, "draft", "draft", draft=True),
        {"tag_name": "v0.3.0-coop-alpha1", "html_url": "https://example.invalid/none", "draft": False, "assets": []},
        make_release(TAG_NEW, ID_NEW, "alpha2", "alpha2"),
        make_release(TAG_OLD, ID_OLD, "alpha1", "alpha1"),
    ])
    write_api("stable.json", [make_release(TAG_NEW, ID_NEW, "alpha2", "stable-alpha2"),
                              make_release("v0.1.0-coop", "abcdef123456", "stable", "stable-final")])
    write_api("badsum.json", [make_release(TAG_NEW, ID_NEW, "badsum", "badsum", break_sums=True)])
    write_api("nosumsline.json", [make_release(TAG_NEW, ID_NEW, "nosums", "nosums", omit_sums_entry=True)])
    write_api("traversal.json", [make_release(TAG_NEW, ID_NEW, "trav", "trav", transform=zip_traversal)])
    write_api("tarlink.json", [make_release(TAG_NEW, ID_NEW, "link", "tarlink", transform=tar_symlink)])
    write_api("corrupt.json", [make_release(TAG_NEW, ID_NEW, "corrupt", "corrupt", transform=not_archive)])
    write_api("mismatch.json", [make_release("v0.3.0-coop-alpha1", "ddddeeeeffff", "mismatch", "mismatch",
                                             version_tag=TAG_NEW)])
    write_api("missing.json", [make_release("v0.3.0-coop-alpha1", "ddddeeeeffff", "missing", "missing",
                                            platforms=("windows-x64",))])
    (SERVED / "badjson.json").write_text("not json", encoding="utf-8")


SCENARIOS = {
    "semver-order": semver_order,
    "check-update": check_update,
    "check-current": check_current,
    "stable-channel": stable_channel,
    "test-build-needs-force": test_build_needs_force,
    "apply-windows": apply_windows,
    "self-replace": self_replace,
    "apply-linux": apply_linux,
    "force-current": force_current,
    "bad-checksum": bad_checksum,
    "checksum-line-missing": checksum_line_missing,
    "zip-traversal": traversal,
    "tar-link": tar_link,
    "damaged-archive": damaged_archive,
    "wrong-package-tag": wrong_package_tag,
    "missing-asset": missing_asset,
    "api-error": api_error,
    "no-version-file": no_version_file,
    "rollback": rollback,
    "temp-tidy": temp_tidy,
}


def main():
    shutil.rmtree(WORK, ignore_errors=True)
    SERVED.mkdir(parents=True)
    start_server()
    try:
        fixtures()
        failed = 0
        for name, scenario in SCENARIOS.items():
            try:
                problem = scenario()
            except Exception as error:  # one broken scenario must not hide the others
                problem = f"{type(error).__name__}: {error}"
            failed += problem is not None
            print(f"update test: {name}: {'ok' if problem is None else 'FAIL: ' + problem}")
    finally:
        stop_server()
    if failed:
        print(f"update test: FAIL ({failed} of {len(SCENARIOS)}), kept {WORK}")
        return 1
    shutil.rmtree(WORK, ignore_errors=True)
    print(f"update test: PASS ({len(SCENARIOS)} of {len(SCENARIOS)})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
