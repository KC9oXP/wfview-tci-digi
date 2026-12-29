#!/usr/bin/env bash
# Publishes the packages of a version tag on the Releases page. Run by GitHub's build.
# Usage: publish-release.sh <tag> <folder with the packages>     (tag: v1.0.5-beta or v1.0.5)
set -euo pipefail
tag="$1"; dir="$2"
repo="$(cd "$(dirname "$0")/.." && pwd)"
ver="$(sed -n 's/^VERSION = //p' "$repo/wfview-tci-digi.pro" | tr -d '[:space:]')"
stage=""
case "$tag" in
  "v$ver") ;;
  "v$ver-"*) stage="${tag#v"$ver"-}" ;;
  *) echo "Tag $tag does not match version $ver in wfview-tci-digi.pro"; exit 1 ;;
esac
notes="$repo/docs/release-notes/$ver.md"
[ -s "$notes" ] || { echo "No release notes: docs/release-notes/$ver.md"; exit 1; }
# x86-64 before ARM: versions up to 1.0.4 offer the first AppImage they see.
files=(
  "wfview-tci-digi-$ver-win64-setup.exe"
  "wfview-tci-digi-$ver-win64.zip"
  "wfview-tci-digi_${ver}_amd64.deb"
  "wfview-tci-digi-$ver-x86_64.AppImage"
  "wfview-tci-digi_${ver}_arm64.deb"
  "wfview-tci-digi-$ver-aarch64.AppImage"
)
for i in "${!files[@]}"; do
  files[i]="$dir/${files[i]}"
  [ -s "${files[i]}" ] || { echo "Package missing: ${files[i]}"; exit 1; }
done
title="wfview TCI Digi $ver"
[ -z "$stage" ] || title="$title ($stage)"
# A draft first, so nobody sees a release with half its files. Safe to run again.
if ! gh release view "$tag" >/dev/null 2>&1; then
  gh release create "$tag" --verify-tag --draft --title "$title" --notes-file "$notes"
fi
for f in "${files[@]}"; do gh release upload "$tag" "$f" --clobber; done
gh release edit "$tag" --title "$title" --notes-file "$notes" --draft=false --latest
