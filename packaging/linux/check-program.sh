#!/usr/bin/env bash
# Starts a packaged program and checks its version, the notice WSJT-X requires and the
# translations, then opens its window on a virtual screen (needs xvfb).
# Usage: check-program.sh <program> <version>
set -euo pipefail
prog="$1"; ver="$2"
repo="$(cd "$(dirname "$0")/../.." && pwd)"
tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT
xvfb-run -a timeout 60 "$prog" --version | tee "$tmp/version"
grep -qw -- "$ver" "$tmp/version" || { echo "wrong version, expected $ver"; exit 1; }
xvfb-run -a timeout 60 "$prog" --licenses > "$tmp/licenses"
grep -q "look-and-feel of WSJT-X" "$tmp/licenses" || { echo "WSJT-X notice missing"; exit 1; }
xvfb-run -a timeout 60 "$prog" --list-languages > "$tmp/languages"
for ts in "$repo"/translations/wfview_tci_digi_*.ts; do
  code="$(basename "$ts" .ts)"; code="${code#wfview_tci_digi_}"
  grep -q "^$code " "$tmp/languages" || { echo "translation $code missing"; exit 1; }
done
# The program must stay up with its window open (missing plugins show up here).
rc=0; xvfb-run -a timeout 8 "$prog" > "$tmp/run" 2>&1 || rc=$?
[ "$rc" = 124 ] || { echo "the program ended by itself (exit $rc)"; cat "$tmp/run"; exit 1; }
echo "$prog: OK"
