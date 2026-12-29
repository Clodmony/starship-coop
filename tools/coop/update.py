#!/usr/bin/env python3
"""Checks for and installs a newer Starship Co-op release (#358). Windows and Linux, Python 3 only.

Run it from an unpacked game folder (where version.txt and starship.o2r are):

    python update.py             # check, then update this folder if a newer release exists
    python update.py --check     # only show the current and newest versions
    python update.py --force     # install the newest release over an older/test build
    python update.py --dir PATH  # update another game folder

It reads the project's published releases from GitHub, picks the newest one with a package for this system
(starship-coop-<id>-windows-x64.zip or starship-coop-<id>-linux-x64.tar.gz) and its SHA256SUMS.txt. A package with a
final release tag stays on final releases (no alpha, beta or rc in the tag); a pre-release or test build can move to
the newest pre-release or release. The download is checked against that SHA256 before anything is installed. A zip or tar.gz is unpacked only after every member path is
checked (no absolute paths, drive letters, '..', links or devices). The package's version.txt must say the expected
release tag, platform and build id.

Files from the package replace the game files in place. Other files stay, including sf64.o2r, settings and saves. If a
write fails, files already replaced are put back. A running game keeps its executable locked on Windows: close the game
first. Exit code 0 on a successful check or update, 1 on an error.

--api URL and --platform windows-x64|linux-x64 exist for mirrors and the offline tests (update_test.py).
"""
import argparse
import hashlib
import json
import os
import platform
import re
import shutil
import stat
import sys
import tarfile
import tempfile
import urllib.error
import urllib.request
import zipfile
from pathlib import Path, PurePosixPath

API_URL = "https://api.github.com/repos/Clodmony/starship-coop/releases?per_page=20"
RELEASES_URL = "https://github.com/Clodmony/starship-coop/releases"
TAG = re.compile(r"^v([0-9]{1,6})\.([0-9]{1,6})\.([0-9]{1,6})-coop(?:-(alpha|beta|rc)([0-9]{1,6}))?$")
STAGES = {None: 3, "alpha": 0, "beta": 1, "rc": 2}
PLATFORMS = {
    "windows-x64": {"suffix": "-windows-x64.zip", "exe": "Starship.exe", "archive": "zip"},
    "linux-x64": {"suffix": "-linux-x64.tar.gz", "exe": "Starship", "archive": "tar"},
}
CHECKSUM_LINE = re.compile(r"^([0-9a-fA-F]{64})\s+\*?(.+?)\s*$")


class UpdateError(Exception):
    pass


def parse_tag(tag):
    """A sortable version tuple, or None if `tag` is not vX.Y.Z-coop[-alphaN|-betaN|-rcN]."""
    found = TAG.match(tag) if isinstance(tag, str) else None
    if not found:
        return None
    major, minor, patch, stage, number = found.groups()
    return (int(major), int(minor), int(patch), STAGES[stage], int(number or 0))


def is_prerelease(tag):
    """True when the tag names an alpha, beta or rc release."""
    found = TAG.match(tag) if isinstance(tag, str) else None
    return bool(found and found.group(4))


def read_version_file(folder):
    """The fields of version.txt: build_id, release_tag (may be empty) and platform."""
    path = Path(folder) / "version.txt"
    if not path.is_file():
        raise UpdateError(f"{path} not found: run this from an unpacked game folder, or pass --dir PATH")
    fields = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        if "=" in line and not line.lstrip().startswith("#"):
            key, value = line.split("=", 1)
            fields[key.strip()] = value.strip()
    if not fields.get("build_id"):
        raise UpdateError(f"{path} has no build_id")
    if fields.get("release_tag") and parse_tag(fields["release_tag"]) is None:
        raise UpdateError(f"{path} has an invalid release_tag {fields['release_tag']!r}")
    if fields.get("platform") not in PLATFORMS:
        raise UpdateError(f"{path} has an invalid platform {fields.get('platform')!r}")
    return fields


def resolve_platform(name=None):
    if name:
        if name not in PLATFORMS:
            raise UpdateError(f"unknown platform {name!r}: use windows-x64 or linux-x64")
        return name
    if sys.platform == "win32":
        detected = "windows-x64"
    elif sys.platform.startswith("linux"):
        detected = "linux-x64"
    else:
        raise UpdateError(f"no package for {sys.platform}: Starship Co-op releases cover Windows and Linux x64 only")
    machine = platform.machine().lower()
    if machine not in ("x86_64", "amd64", "x64"):
        raise UpdateError(f"this computer is {machine}, but the packages are x64 only")
    return detected


def http_get(url, timeout=20, to_file=None):
    """Reads a URL (GitHub API, archive or checksum file). Sends a User-Agent, as the GitHub API requires."""
    request = urllib.request.Request(url, headers={"User-Agent": "Starship-CoOp-Updater/1", "Accept": "*/*"})
    try:
        with urllib.request.urlopen(request, timeout=timeout) as response:
            if to_file is not None:
                with open(to_file, "wb") as target:
                    shutil.copyfileobj(response, target)
                return None
            return response.read()
    except urllib.error.HTTPError as error:
        raise UpdateError(f"cannot read {url}: HTTP {error.code} {error.reason}") from None
    except (urllib.error.URLError, OSError) as error:
        reason = getattr(error, "reason", error)
        raise UpdateError(f"cannot read {url}: {reason}") from None


def fetch_releases(api_url, timeout=20):
    raw = http_get(api_url, timeout)
    try:
        data = json.loads(raw.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as error:
        raise UpdateError(f"{api_url} did not return JSON: {error}") from None
    if not isinstance(data, list):
        raise UpdateError(f"{api_url} did not return a list of releases")
    return [release for release in data if isinstance(release, dict) and not release.get("draft")]


def choose_release(releases, platform_name, allow_prerelease=True):
    """The newest published release (by version) that has this platform's package and SHA256SUMS.txt."""
    suffix = PLATFORMS[platform_name]["suffix"]
    choices = []
    for release in releases:
        tag = release.get("tag_name")
        version = parse_tag(tag)
        if version is None or (not allow_prerelease and is_prerelease(tag)):
            continue
        assets = [asset for asset in release.get("assets", []) if isinstance(asset, dict)]
        package = next((asset for asset in assets if isinstance(asset.get("name"), str)
                        and asset["name"].startswith("starship-coop-")
                        and asset["name"].endswith(suffix)
                        and "/" not in asset["name"] and "\\" not in asset["name"]), None)
        sums = next((asset for asset in assets if asset.get("name") == "SHA256SUMS.txt"), None)
        if package is None or sums is None:
            continue
        if not isinstance(package.get("browser_download_url"), str) or not isinstance(sums.get("browser_download_url"), str):
            continue
        choices.append((version, release, package, sums))
    if not choices:
        raise UpdateError(f"no published release has a {platform_name} package and SHA256SUMS.txt")
    _, release, package, sums = max(choices, key=lambda choice: choice[0])
    return release, package, sums


def parse_checksums(text, source):
    sums = {}
    for line in text.splitlines():
        if not line.strip():
            continue
        found = CHECKSUM_LINE.match(line)
        if not found:
            raise UpdateError(f"{source} has an invalid checksum line: {line[:80]!r}")
        sums[found.group(2)] = found.group(1).lower()
    return sums


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def safe_member(name):
    """The member's relative path, or raises when it is absolute, has '..', or names a drive."""
    normalized = name.replace("\\", "/")
    if not normalized or normalized.startswith("/") or re.match(r"^[A-Za-z]:", normalized):
        raise UpdateError(f"archive member has an unsafe path: {name!r}")
    parts = [part for part in normalized.split("/") if part not in ("", ".")]
    if not parts or any(part == ".." for part in parts):
        raise UpdateError(f"archive member has an unsafe path: {name!r}")
    return PurePosixPath(*parts)


def extract_archive(archive, platform_name, staging):
    """Extracts a release archive into staging, refusing links, devices and paths outside staging."""
    kind = PLATFORMS[platform_name]["archive"]
    staging = Path(staging)
    try:
        if kind == "zip":
            with zipfile.ZipFile(archive) as bundle:
                for info in bundle.infolist():
                    relative = safe_member(info.filename)
                    if info.is_dir():
                        continue
                    mode = (info.external_attr >> 16) & 0o170000
                    if stat.S_ISLNK(mode):
                        raise UpdateError(f"archive member is a symbolic link: {info.filename!r}")
                    target = staging / relative
                    target.parent.mkdir(parents=True, exist_ok=True)
                    with bundle.open(info) as source, open(target, "wb") as output:
                        shutil.copyfileobj(source, output)
        else:
            with tarfile.open(archive, "r:gz") as bundle:
                for member in bundle.getmembers():
                    relative = safe_member(member.name)
                    if member.isdir():
                        continue
                    if not member.isfile():
                        raise UpdateError(f"archive member is not a regular file: {member.name!r}")
                    target = staging / relative
                    target.parent.mkdir(parents=True, exist_ok=True)
                    source = bundle.extractfile(member)
                    if source is None:
                        raise UpdateError(f"cannot read archive member {member.name!r}")
                    with source, open(target, "wb") as output:
                        shutil.copyfileobj(source, output)
                    os.chmod(target, member.mode & 0o777)
    except UpdateError:
        raise
    except (zipfile.BadZipFile, tarfile.TarError, EOFError, RuntimeError, ValueError) as error:
        raise UpdateError(f"cannot unpack {Path(archive).name}: {error}") from None
    entries = [entry for entry in staging.iterdir()]
    if len(entries) != 1 or not entries[0].is_dir():
        raise UpdateError("release archive must hold one top-level folder")
    return entries[0]


def verify_extracted(root, platform_name, release_tag, asset_name):
    """Checks that the unpacked package is the release and platform the asset name and API said."""
    version = read_version_file(root)
    if version.get("release_tag") != release_tag:
        raise UpdateError(f"package version.txt says release {version.get('release_tag') or 'none'!r}, expected {release_tag!r}")
    if version.get("platform") != platform_name:
        raise UpdateError(f"package version.txt says platform {version.get('platform')!r}, expected {platform_name!r}")
    build_id = version["build_id"]
    if f"-{build_id}-{platform_name}" not in asset_name:
        raise UpdateError(f"package build {build_id!r} does not match asset {asset_name!r}")
    if not (root / PLATFORMS[platform_name]["exe"]).is_file():
        raise UpdateError(f"package has no {PLATFORMS[platform_name]['exe']} executable")
    if not (root / "README.txt").is_file():
        raise UpdateError("package has no README.txt")
    return version


def apply_update(root, install_dir):
    """Copies package files over install_dir. Keeps other files; puts back replaced files if a write fails."""
    root = Path(root)
    install_dir = Path(install_dir)
    backup = Path(tempfile.mkdtemp(prefix="starship-update-backup-"))
    replaced = []
    created = []
    try:
        for source in sorted(root.rglob("*")):
            if source.is_symlink() or not source.is_file():
                continue
            relative = source.relative_to(root)
            target = install_dir / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            if target.exists():
                if target.is_dir():
                    raise UpdateError(f"cannot replace directory {target} with a file")
                saved = backup / relative
                saved.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(target, saved)
                replaced.append((target, saved))
            else:
                created.append(target)
            temporary = target.with_name(target.name + ".update-tmp")
            try:
                shutil.copy2(source, temporary)
                os.replace(temporary, target)
            except Exception:
                try:
                    temporary.unlink()
                except OSError:
                    pass
                raise
    except Exception:
        for target, saved in reversed(replaced):
            try:
                shutil.copy2(saved, target)
            except OSError:
                pass
        for target in reversed(created):
            try:
                target.unlink()
            except OSError:
                pass
        raise
    finally:
        shutil.rmtree(backup, ignore_errors=True)


def run(args):
    platform_name = resolve_platform(args.platform)
    install_dir = Path(args.dir).resolve()
    local = read_version_file(install_dir)
    releases = fetch_releases(args.api, args.timeout)
    local_tag = local.get("release_tag") or ""
    release, asset, sums_asset = choose_release(releases, platform_name,
                                                allow_prerelease=(not local_tag) or is_prerelease(local_tag))
    release_tag = release["tag_name"]
    latest = parse_tag(release_tag)
    current_label = local_tag if local_tag else f"test build {local['build_id']}"
    page = release.get("html_url") or RELEASES_URL
    print(f"update: current {current_label}, newest release {release_tag}")
    print(f"update: release page {page}")

    if not local_tag:
        status = "test"
    elif latest > parse_tag(local_tag):
        status = "update"
    else:
        status = "current"

    if status == "current":
        print(f"update: up to date ({release_tag})")
        if not args.force:
            return 0
        print(f"update: installing {release_tag} again (--force)")
    elif status == "test":
        print(f"update: this is a test build; pass --force to install release {release_tag} over it")
        if args.check or not args.force:
            return 0
        print(f"update: installing {release_tag} over test build {local['build_id']} (--force)")
    else:
        print(f"update: update available: {release_tag}")
        if args.check:
            return 0

    asset_name = asset["name"]
    print(f"update: downloading {asset_name}")
    with tempfile.TemporaryDirectory(prefix="starship-update-") as temp:
        temporary = Path(temp)
        archive = temporary / asset_name
        sums_file = temporary / "SHA256SUMS.txt"
        http_get(asset["browser_download_url"], args.timeout, to_file=archive)
        http_get(sums_asset["browser_download_url"], args.timeout, to_file=sums_file)
        checksums = parse_checksums(sums_file.read_text(encoding="utf-8", errors="replace"), "SHA256SUMS.txt")
        wanted = checksums.get(asset_name)
        if wanted is None:
            raise UpdateError(f"SHA256SUMS.txt has no line for {asset_name}")
        actual = sha256_file(archive)
        if actual != wanted:
            raise UpdateError(f"SHA256 mismatch for {asset_name}: got {actual}, expected {wanted}")
        print(f"update: checksum OK {actual[:16]}...")
        staging = temporary / "unpacked"
        staging.mkdir()
        root = extract_archive(archive, platform_name, staging)
        verify_extracted(root, platform_name, release_tag, asset_name)
        apply_update(root, install_dir)

    notes = install_dir / "RELEASE-NOTES.txt"
    print(f"update: installed {release_tag} in {install_dir}")
    if notes.is_file():
        print(f"update: release notes in {notes}")
    print("update: start the game again. All players need the same build.")
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--dir", type=Path, default=Path(__file__).resolve().parent,
                        help="game folder to check or update (default: this script's folder)")
    parser.add_argument("--check", action="store_true", help="only check and print the result")
    parser.add_argument("--force", action="store_true", help="install the newest release over a test build or current build")
    parser.add_argument("--api", default=API_URL, help="Releases API URL (default: GitHub; for mirrors and tests)")
    parser.add_argument("--platform", choices=sorted(PLATFORMS), help="platform package to use (default: this computer)")
    parser.add_argument("--timeout", type=float, default=20, help="network timeout in seconds (default: 20)")
    args = parser.parse_args(argv)
    try:
        return run(args)
    except UpdateError as error:
        print(f"update: {error}", file=sys.stderr)
        return 1
    except OSError as error:
        print(f"update: file error: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
