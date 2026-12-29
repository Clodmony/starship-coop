#!/usr/bin/env python3
"""Tests tools/coop/release_bundle.py on made-up package folders (#358). No game build, no network.

    python tools/coop/release_bundle_test.py

Makes a clean Windows and Linux package folder (with the real tracked starship.o2r bytes and README/version/notes
files), then checks that release_bundle.py:
  - writes the Linux .tar.gz (executable flags kept), the Windows .zip and SHA256SUMS.txt with matching hashes;
  - accepts packages inside artifact subfolders;
  - refuses a missing platform, different build ids, a wrong tag, notes that differ, a bad folder name, a missing
    update.py, a package scan hit, a non-empty output folder and a badly named tag.
Exit code 0 when every scenario holds, 1 otherwise.
"""
import hashlib
import shutil
import subprocess
import sys
import tarfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import package as package_tool  # noqa: E402
import release_bundle as bundle  # noqa: E402

ROOT = package_tool.ROOT
WORK = ROOT / "local" / "test-release-bundle"
TAG = "v0.1.0-coop-alpha1"
BUILD_ID = "0123456789ab"
NOTES = b"# Starship Co-op test notes\n\nGated commit: 0123456789ab\nGate result: PASS\n"
ARCHIVE = None


def archive_bytes():
    global ARCHIVE
    if ARCHIVE is None:
        ARCHIVE = package_tool.port_archive()
    return ARCHIVE


def make_package(parent, platform="linux-x64", build_id=BUILD_ID, tag=TAG, notes=NOTES, update=True, folder_name=None):
    system = platform.split("-")[0]
    name = folder_name or f"starship-coop-{build_id}-{platform}"
    root = WORK / parent / name
    root.mkdir(parents=True)
    exe = "Starship.exe" if system == "windows" else "Starship"
    (root / exe).write_bytes(b"MZ made up" if system == "windows" else b"\x7fELF made up")
    (root / "README.txt").write_text(f"Starship Co-op, build {build_id}, {system.title()} x64\n", encoding="utf-8")
    (root / "config.yml").write_text("made up: true\n", encoding="utf-8")
    (root / "gamecontrollerdb.txt").write_text("made up\n", encoding="utf-8")
    (root / "relay-server.py").write_text("# made up relay server\n", encoding="utf-8")
    if update:
        (root / "update.py").write_text("# made up updater\n", encoding="utf-8")
    (root / "version.txt").write_text(f"build_id={build_id}\nrelease_tag={tag}\nplatform={platform}\n", encoding="utf-8")
    (root / "RELEASE-NOTES.txt").write_bytes(notes)
    (root / "starship.o2r").write_bytes(archive_bytes())
    (root / "assets").mkdir()
    (root / "assets" / "profile.yaml").write_text("made up: true\n", encoding="utf-8")
    return root


def notes_file(name="notes.md", data=NOTES):
    path = WORK / name
    path.write_bytes(data)
    return path


def fresh():
    out = WORK / f"out-{len(list(WORK.iterdir()))}"
    return out


def expect_error(call, word):
    try:
        call()
    except bundle.BundleError as error:
        return None if word in str(error) else f"failed for another reason: {error}"
    return f"passed, but it must fail with {word!r}"


def bundle_ok():
    """The full bundle: layout, hashes, executable flags and the top-level folder name."""
    tag = "v0.1.0-coop-alpha1"
    notes = notes_file("ok-notes.md")
    make_package("packages/artifact-windows", "windows-x64")
    make_package("packages/artifact-linux", "linux-x64")
    out = fresh()
    result = subprocess.run([sys.executable, str(ROOT / "tools" / "coop" / "release_bundle.py"), "--packages",
                             str(WORK / "packages"), "--out", str(out), "--tag", tag, "--notes", str(notes)],
                            capture_output=True, text=True, encoding="utf-8")
    if result.returncode != 0 or "release bundle: OK" not in result.stdout:
        return f"bundle failed: {result.stdout}{result.stderr}"
    win_zip = out / f"starship-coop-{BUILD_ID}-windows-x64.zip"
    lin_tar = out / f"starship-coop-{BUILD_ID}-linux-x64.tar.gz"
    sums = out / "SHA256SUMS.txt"
    for path in (win_zip, lin_tar, sums):
        if not path.is_file():
            return f"missing output {path.name}"
    lines = sums.read_text(encoding="utf-8").splitlines()
    if len(lines) != 2:
        return f"SHA256SUMS.txt has {len(lines)} lines"
    wanted = {f"starship-coop-{BUILD_ID}-windows-x64.zip", f"starship-coop-{BUILD_ID}-linux-x64.tar.gz"}
    for line in lines:
        digest, name = line.split("  ", 1)
        if name not in wanted or hashlib.sha256((out / name).read_bytes()).hexdigest() != digest:
            return f"bad checksum line {line!r}"
    with zipfile.ZipFile(win_zip) as archive:
        names = archive.namelist()
        if f"starship-coop-{BUILD_ID}-windows-x64/Starship.exe" not in names:
            return f"Windows zip lacks the exe in its top folder: {names[:4]}"
        if archive.read(f"starship-coop-{BUILD_ID}-windows-x64/RELEASE-NOTES.txt") != NOTES:
            return "Windows zip RELEASE-NOTES.txt differs"
    with tarfile.open(lin_tar, "r:gz") as archive:
        members = {member.name: member for member in archive.getmembers()}
        prefix = f"starship-coop-{BUILD_ID}-linux-x64"
        if f"{prefix}/Starship" not in members or f"{prefix}/update.py" not in members:
            return f"Linux tar members wrong: {list(members)[:5]}"
        if members[f"{prefix}/Starship"].mode & 0o111 == 0 or members[f"{prefix}/update.py"].mode & 0o111 == 0:
            return "Linux tar lost executable flags on Starship or update.py"
        if members[f"{prefix}/version.txt"].mode != 0o644:
            return f"Linux tar version.txt mode {oct(members[f'{prefix}/version.txt'].mode)}"
        if f"{prefix}/Starship.exe" in members:
            return "Linux tar holds Starship.exe"
        if archive.extractfile(f"{prefix}/Starship").read() != b"\x7fELF made up":
            return "Linux tar Starship bytes differ"
    return None


def missing_platform():
    notes = notes_file("missing-notes.md")
    make_package("missing/artifact", "windows-x64")
    return expect_error(lambda: bundle.make_bundle(WORK / "missing", fresh(), TAG, notes), "missing package for linux-x64")


def different_builds():
    notes = notes_file("diff-notes.md")
    make_package("diff/windows", "windows-x64", build_id=BUILD_ID)
    make_package("diff/linux", "linux-x64", build_id="fedcba987654")
    return expect_error(lambda: bundle.make_bundle(WORK / "diff", fresh(), TAG, notes), "different build ids")


def wrong_tag():
    notes = notes_file("wrong-tag-notes.md")
    make_package("wrong-tag/windows", "windows-x64", tag="v0.2.0-coop")
    make_package("wrong-tag/linux", "linux-x64", tag="v0.2.0-coop")
    return expect_error(lambda: bundle.make_bundle(WORK / "wrong-tag", fresh(), TAG, notes), "expected")


def notes_mismatch():
    notes = notes_file("mismatch-notes.md", b"different notes\n")
    make_package("mismatch/windows", "windows-x64", notes=b"other\n")
    make_package("mismatch/linux", "linux-x64", notes=b"other\n")
    return expect_error(lambda: bundle.make_bundle(WORK / "mismatch", fresh(), TAG, notes), "does not match")


def notes_crlf():
    """Windows checkouts can make the notes CRLF; the bundle compares them as text with LF line ends."""
    notes = notes_file("crlf-notes.md", NOTES)
    make_package("crlf/windows", "windows-x64", notes=NOTES.replace(b"\n", b"\r\n"))
    make_package("crlf/linux", "linux-x64", notes=NOTES)
    try:
        bundle.make_bundle(WORK / "crlf", fresh(), TAG, notes)
    except bundle.BundleError as error:
        return f"CRLF notes in the Windows package were refused: {error}"
    return None


def bad_folder_name():
    notes = notes_file("name-notes.md")
    make_package("name/windows", "windows-x64", folder_name="wrong-name")
    make_package("name/linux", "linux-x64")
    return expect_error(lambda: bundle.make_bundle(WORK / "name", fresh(), TAG, notes), "folder name should be")


def missing_update():
    notes = notes_file("update-notes.md")
    make_package("update/windows", "windows-x64", update=False)
    make_package("update/linux", "linux-x64")
    return expect_error(lambda: bundle.make_bundle(WORK / "update", fresh(), TAG, notes), "missing update.py")


def scan_hit():
    notes = notes_file("scan-notes.md")
    make_package("scan/windows", "windows-x64")
    linux = make_package("scan/linux", "linux-x64")
    (linux / "sf64.o2r").write_bytes(b"made up")
    return expect_error(lambda: bundle.make_bundle(WORK / "scan", fresh(), TAG, notes), "package scan failed")


def output_not_empty():
    notes = notes_file("out-notes.md")
    make_package("out/windows", "windows-x64")
    make_package("out/linux", "linux-x64")
    out = fresh()
    out.mkdir(parents=True)
    (out / "keep.txt").write_text("keep\n", encoding="utf-8")
    return expect_error(lambda: bundle.make_bundle(WORK / "out", out, TAG, notes), "not empty")


def bad_tag():
    notes = notes_file("bad-tag-notes.md")
    make_package("bad-tag/windows", "windows-x64")
    make_package("bad-tag/linux", "linux-x64")
    return expect_error(lambda: bundle.make_bundle(WORK / "bad-tag", fresh(), "v0.1-coop", notes), "invalid tag")


SCENARIOS = {
    "bundle-ok": bundle_ok,
    "missing-platform": missing_platform,
    "different-builds": different_builds,
    "wrong-tag": wrong_tag,
    "notes-mismatch": notes_mismatch,
    "notes-crlf": notes_crlf,
    "bad-folder-name": bad_folder_name,
    "missing-update": missing_update,
    "scan-hit": scan_hit,
    "output-not-empty": output_not_empty,
    "bad-tag": bad_tag,
}


def main():
    shutil.rmtree(WORK, ignore_errors=True)
    WORK.mkdir(parents=True)
    failed = 0
    for name, scenario in SCENARIOS.items():
        try:
            problem = scenario()
        except Exception as error:  # one broken scenario must not hide the others
            problem = f"{type(error).__name__}: {error}"
        failed += problem is not None
        print(f"release bundle test: {name}: {'ok' if problem is None else 'FAIL: ' + problem}")
    if failed:
        print(f"release bundle test: FAIL ({failed} of {len(SCENARIOS)}), kept {WORK}")
        return 1
    shutil.rmtree(WORK, ignore_errors=True)
    print(f"release bundle test: PASS ({len(SCENARIOS)} of {len(SCENARIOS)})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
