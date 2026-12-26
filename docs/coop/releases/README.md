# Release notes

One file for each release tag: `docs/coop/releases/<tag>.md`. The tag is `vX.Y.Z-coop` or
`vX.Y.Z-coop-<alpha|beta|rc><n>`, for example `v0.1.0-coop-alpha1`.

- Copy `TEMPLATE.md` to `<tag>.md` and fill in every `TODO`.
- `tools/coop/release_check.py` checks the first lines (`Gated commit:`, `Gate result: PASS`) and the sections
  `## What you need`, `## How to play together`, `## Download and update`, `## QA`, `## Known issues`.
  `release_check_test.py` also checks that `TEMPLATE.md` has every section and that the workflows keep their release steps.
- `.github/workflows/release.yml` uses the file as the draft release's text.
- `tools/coop/package.py` copies it into each package as `RELEASE-NOTES.txt`, and `release_bundle.py` checks that both
  packages hold the same text before it makes the Windows `.zip`, the Linux `.tar.gz` and `SHA256SUMS.txt`.

The upstream [Releases page](https://github.com/Clodmony/starship-coop/releases) is still empty, and the release workflow has
run only on the fork `Miru676/starship-coop`: its run on the alpha1 tag checked the tag and the gate record, built the
Windows package, failed the Linux compile and made no release; alpha2 is the first tag with both packages, on the fork's
[Releases page](https://github.com/Miru676/starship-coop/releases). The updater and `update.py` still read the upstream
repository (last paragraph). The steps to make the first release are in `docs/coop/MAINTAINING.md`, "Releases".

A package has `version.txt` (build id, release tag and platform) and `update.py`. In the game, a player opens the Co-op
window (F1, then Co-op) and clicks `Check for updates`. The window shows the newest release and its release notes, then can
download and install it; the game closes, a helper replaces the files and starts the game again. Updates are off while a Co-op
session is open, so leave the session first. Outside the game, a player
closes it and runs `update.py` in the game's folder (`py -3 update.py` on Windows, `python3 update.py` on Linux; `--check`
checks only). Both read the published releases from the GitHub API, take the newest one with the package for that system and
a `SHA256SUMS.txt`, check the SHA256, and replace the game files. A final release package skips alpha, beta and rc releases;
a pre-release or test build can move to the newest pre-release or release. Both keep `sf64.o2r`, settings and saves.
`update.py` needs `--force` for a test build; the in-game window offers the release directly. Their tests use local test
servers (`tools/coop/update_center_test.py`, `tools/coop/update_test.py`); neither has yet run against a published release
of the upstream repository, which has none (they do not find the packages on this fork).
