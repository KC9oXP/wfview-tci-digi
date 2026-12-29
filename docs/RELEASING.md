# Release standard

Every release goes on GitHub's Releases page with all of these, and only if every build passed:

| System | Package | File |
|---|---|---|
| Windows (64-bit) | installer | `wfview-tci-digi-<version>-win64-setup.exe` |
| Windows (64-bit) | portable | `wfview-tci-digi-<version>-win64.zip` |
| Debian / Ubuntu / Mint (x86-64) | .deb | `wfview-tci-digi_<version>_amd64.deb` |
| Any Linux (x86-64) | AppImage | `wfview-tci-digi-<version>-x86_64.AppImage` |
| Raspberry Pi OS 13 / Debian 13 / Ubuntu 24.04 or newer (ARM64) | .deb | `wfview-tci-digi_<version>_arm64.deb` |
| Other Linux of the same age (ARM64) | AppImage | `wfview-tci-digi-<version>-aarch64.AppImage` |

Not made: a Mac package (no Mac here to sign or test it on; GitHub still checks that the source
builds there) and 32-bit packages (Qt 6 has no 32-bit Windows version). Packages are not code signed.

ARM64 needs newer systems because Qt's own ARM64 files do (glibc 2.39).

The names are fixed: the program's own update check looks for them.

## Making a release

1. Set `VERSION` in `wfview-tci-digi.pro`. Fixes and small changes raise the last number.
2. Write `docs/release-notes/<version>.md`: what changed, what is not tested yet, known bugs. No
   credit lines for contributors; the commit history has them.
3. Push to `main`. GitHub builds and tests every package
   ([.github/workflows/build.yml](../.github/workflows/build.yml)). Everything must be green.
4. Push the tag, `v<version>-beta` while the program is in beta, later `v<version>`. GitHub builds
   and tests it all once more, then publishes. If anything fails, nothing is published.

The tag must match `VERSION`, and the notes and all six files must be there, or publishing stops.

## What is tested

- Linux, x86-64 and ARM64: every unit test, the FT8/FT4 engine and the end-to-end test.
- Windows: the end-to-end test.
- AppImage: started. Each .deb: installed, started and removed on Ubuntu 24.04
  and Debian 13, and the x86-64 one on Ubuntu 22.04 and Debian 12 too.
- Windows zip: unzipped and started. Installer: installed, started and uninstalled.
- Every package: right version, all translations, and the copyright notice WSJT-X requires.

## Windows packages on your own PC

`packaging\windows\Build-Windows.ps1` builds, tests and makes the zip and the installer. Nothing is
pushed. What it needs is listed at the top of the file.
