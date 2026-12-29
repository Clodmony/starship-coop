#!/usr/bin/env python3
"""Turns the Windows and Linux packages of one release into the files a GitHub release publishes (#358).

    python tools/coop/release_bundle.py --packages packages --out out --tag v0.1.0-coop-alpha1 \\
        --notes docs/coop/releases/v0.1.0-coop-alpha1.md

The packages are the folders that package.py made (one Windows, one Linux), as downloaded from the build workflow's
artifacts. This script:
  - finds the two package folders under --packages (directly or inside artifact folders);
  - scans both with package.py's game-data scan again;
  - checks that both have the same build id, the tag in version.txt is --tag, the platform names match, both hold
    RELEASE-NOTES.txt identical to --notes, and both have update.py and version.txt;
  - writes starship-coop-<id>-linux-x64.tar.gz (keeps executable flags), starship-coop-<id>-windows-x64.zip and
    SHA256SUMS.txt into --out (which must be new or empty).

Exit code 0 on OK, 1 on an error. release_bundle_test.py tests this without a build or the network.
"""
import argparse
import gzip
import hashlib
import re
import sys
import tarfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parent))
import package as package_tool  # noqa: E402

TAG = re.compile(r"^v[0-9]{1,6}\.[0-9]{1,6}\.[0-9]{1,6}-coop(?:-(?:alpha|beta|rc)[0-9]{1,6})?$")
PLATFORMS = ("windows-x64", "linux-x64")


class BundleError(Exception):
    pass


def normalized_notes(path):
    """Notes bytes with LF line ends: packages come from a Linux and a Windows checkout."""
    return Path(path).read_bytes().replace(b"\r\n", b"\n").replace(b"\r", b"\n")


def read_fields(path):
    fields = {}
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        if "=" in line and not line.lstrip().startswith("#"):
            key, value = line.split("=", 1)
            fields[key.strip()] = value.strip()
    return fields


def find_packages(folder):
    """Package roots under folder: directories with version.txt, README.txt and one of the game executables."""
    roots = []
    for version in sorted(Path(folder).rglob("version.txt")):
        root = version.parent
        if (root / "README.txt").is_file() and ((root / "Starship.exe").is_file() or (root / "Starship").is_file()):
            roots.append(root)
    return roots


def check_packages(folder, tag, notes):
    """Returns {platform: (root, build_id)} after checking both packages. Raises BundleError on any problem."""
    roots = find_packages(folder)
    packages = {}
    for root in roots:
        problems = package_tool.scan(root)
        if problems:
            raise BundleError(f"{root}: package scan failed: {'; '.join(problems[:3])}")
        fields = read_fields(root / "version.txt")
        build_id = fields.get("build_id", "")
        platform = fields.get("platform", "")
        if not build_id:
            raise BundleError(f"{root / 'version.txt'} has no build_id")
        if platform not in PLATFORMS:
            raise BundleError(f"{root / 'version.txt'} has an invalid platform {platform!r}")
        if platform in packages:
            raise BundleError(f"more than one {platform} package under {folder}: {packages[platform][0]} and {root}")
        if fields.get("release_tag") != tag:
            raise BundleError(f"{root / 'version.txt'} says release {fields.get('release_tag') or 'none'!r}, expected {tag!r}")
        canonical = f"starship-coop-{build_id}-{platform}"
        if root.name != canonical:
            raise BundleError(f"{root}: folder name should be {canonical} (from version.txt)")
        engine = "Starship.exe" if platform == "windows-x64" else "Starship"
        if not (root / engine).is_file():
            raise BundleError(f"{root}: missing {engine}")
        if not (root / "update.py").is_file():
            raise BundleError(f"{root}: missing update.py")
        packed_notes = root / "RELEASE-NOTES.txt"
        if not packed_notes.is_file():
            raise BundleError(f"{root}: missing RELEASE-NOTES.txt")
        if normalized_notes(packed_notes) != normalized_notes(notes):
            raise BundleError(f"{root}: RELEASE-NOTES.txt does not match {notes}")
        packages[platform] = (root, build_id)
    missing = [platform for platform in PLATFORMS if platform not in packages]
    if missing:
        raise BundleError(f"missing package for {', '.join(missing)} under {folder}")
    build_ids = {packages[platform][1] for platform in PLATFORMS}
    if len(build_ids) != 1:
        raise BundleError(f"the packages have different build ids: " +
                          ", ".join(f"{platform}={packages[platform][1]}" for platform in PLATFORMS))
    return packages


def package_files(root):
    files = []
    for path in sorted(root.rglob("*")):
        if path.is_symlink():
            raise BundleError(f"{path}: symbolic link in package")
        if path.is_file():
            files.append((path.relative_to(root).as_posix(), path))
    return files


def make_tar_gz(root, arcname, out_path):
    with open(out_path, "wb") as raw:
        with gzip.GzipFile(filename="", mode="wb", fileobj=raw, mtime=0) as compressed:
            with tarfile.open(fileobj=compressed, mode="w") as archive:
                for relative, path in package_files(root):
                    info = tarfile.TarInfo(f"{arcname}/{relative}")
                    info.size = path.stat().st_size
                    info.mode = 0o755 if relative in ("Starship", "update.py") else 0o644
                    info.mtime = 0
                    with open(path, "rb") as stream:
                        archive.addfile(info, stream)


def make_zip(root, arcname, out_path):
    with zipfile.ZipFile(out_path, "w", zipfile.ZIP_DEFLATED) as archive:
        for relative, path in package_files(root):
            info = zipfile.ZipInfo(f"{arcname}/{relative}", date_time=(2020, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.create_system = 0
            info.external_attr = (0o755 if relative in ("Starship", "Starship.exe", "update.py") else 0o644) << 16
            archive.writestr(info, path.read_bytes())


def make_bundle(packages_dir, out_dir, tag, notes):
    if not TAG.match(tag):
        raise BundleError(f"invalid tag {tag!r}: use vX.Y.Z-coop or vX.Y.Z-coop-<alpha|beta|rc><n>")
    notes = Path(notes)
    if not notes.is_file():
        raise BundleError(f"release notes not found: {notes}")
    out_dir = Path(out_dir)
    if out_dir.exists() and any(out_dir.iterdir()):
        raise BundleError(f"output folder is not empty: {out_dir}")
    packages = check_packages(packages_dir, tag, notes)
    build_id = packages["windows-x64"][1]
    out_dir.mkdir(parents=True, exist_ok=True)
    linux_name = f"starship-coop-{build_id}-linux-x64.tar.gz"
    windows_name = f"starship-coop-{build_id}-windows-x64.zip"
    make_tar_gz(packages["linux-x64"][0], f"starship-coop-{build_id}-linux-x64", out_dir / linux_name)
    make_zip(packages["windows-x64"][0], f"starship-coop-{build_id}-windows-x64", out_dir / windows_name)
    names = sorted((linux_name, windows_name))
    sums = []
    for name in names:
        digest = hashlib.sha256()
        with open(out_dir / name, "rb") as stream:
            for block in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(block)
        sums.append(f"{digest.hexdigest()}  {name}\n")
    (out_dir / "SHA256SUMS.txt").write_text("".join(sums), encoding="utf-8")
    return build_id, names


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--packages", type=Path, required=True, help="folder holding the downloaded package folders")
    parser.add_argument("--out", type=Path, required=True, help="output folder for the archives and SHA256SUMS.txt")
    parser.add_argument("--tag", required=True, help="release tag (vX.Y.Z-coop or vX.Y.Z-coop-<alpha|beta|rc><n>)")
    parser.add_argument("--notes", type=Path, required=True, help="release notes markdown file")
    args = parser.parse_args(argv)
    try:
        build_id, names = make_bundle(args.packages, args.out, args.tag, args.notes)
    except BundleError as error:
        print(f"release bundle: FAILED: {error}", file=sys.stderr)
        return 1
    print(f"release bundle: OK build {build_id}: {names[0]}, {names[1]}, SHA256SUMS.txt")
    return 0


if __name__ == "__main__":
    sys.exit(main())
