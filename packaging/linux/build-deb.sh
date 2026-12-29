#!/usr/bin/env bash
# Makes the .deb from the AppDir that build-appdir.sh collected.
#
# Usage: build-deb.sh <AppDir> <version> <amd64|arm64> <out-dir>
#
# The program needs a newer Qt than Ubuntu 22.04 and Debian 12 have, so the package carries
# its own under /usr/lib/wfview-tci-digi; everything else comes from the system. The list of
# system packages is worked out from what the bundled files really link to, on the machine
# that builds (the oldest supported Ubuntu), so the package installs there and on anything newer.
set -euo pipefail
appdir="$1"; ver="$2"; arch="$3"; out="$4"
name=wfview-tci-digi
repo="$(cd "$(dirname "$0")/../.." && pwd)"
root="$(mktemp -d)"
trap 'rm -rf "$root"' EXIT
priv="$root/usr/lib/$name"
mkdir -p "$root/DEBIAN" "$priv" "$root/usr/bin" "$root/usr/share/applications" \
  "$root/usr/share/icons/hicolor/256x256/apps" "$root/usr/share/doc/$name" "$out"

for d in bin lib plugins translations; do
  if [ -d "$appdir/usr/$d" ]; then cp -a "$appdir/usr/$d" "$priv/"; fi
done
ln -s "../lib/$name/bin/$name" "$root/usr/bin/$name"
cp "$repo/dist/linux/$name.desktop" "$root/usr/share/applications/"
cp "$repo/icons/$name.png" "$root/usr/share/icons/hicolor/256x256/apps/"
cp "$repo/README.md" "$repo/THIRD-PARTY-NOTICES.txt" "$repo/resources/sounds/LICENSE-Kokoro.txt" "$root/usr/share/doc/$name/"
cp "$repo/LICENSE" "$root/usr/share/doc/$name/"
{ echo "wfview TCI Digi, https://github.com/KC9oXP/wfview-tci-digi"
  echo "GNU General Public License version 3: see /usr/share/common-licenses/GPL-3 and LICENSE here."
  echo
  cat "$repo/engine/wsjtx/NOTICE.txt"
  echo
  echo "Everything else this package contains: THIRD-PARTY-NOTICES.txt."; } > "$root/usr/share/doc/$name/copyright"

# The package a file belongs to; nothing when no package holds it.
owner() { { dpkg -S "$1" 2>/dev/null || true; } | { grep -v '^\(local \)\?diversion ' || true; } | head -1 | cut -d: -f1; }

# System libraries the bundled files link to -> the packages that hold them.
deps="$(find "$priv" -type f \( -name '*.so*' -o -path '*/bin/*' \) -print0 \
  | (LD_LIBRARY_PATH="$priv/lib" xargs -0 -n1 ldd 2>/dev/null || true) \
  | awk '/=> \//{print $3}' | grep -v "^$priv" | sort -u \
  | while read -r lib; do
      p="$(owner "$(readlink -f "$lib")")"
      [ -n "$p" ] || p="$(owner "$lib")"
      # A copy in /usr/local hides the system's own on some build machines.
      if [ -z "$p" ]; then p="$(owner "*/$(dpkg-architecture -qDEB_HOST_MULTIARCH)/$(basename "$lib")")"; fi
      if [ -z "$p" ]; then echo "no package holds $lib" >&2; exit 1; fi
      echo "$p"
    done | sort -u)"
[ -n "$deps" ] || { echo "no dependencies found"; exit 1; }
glibc="$(ldd --version | head -1 | grep -oE '[0-9]+\.[0-9]+$')"
list="libc6 (>= $glibc)"
for p in $deps; do
  # Ubuntu 24.04 and Debian 13 renamed some packages (libfoo0 -> libfoo0t64). The new ones
  # still answer to the old name, not the other way round.
  p="${p%t64}"
  [ "$p" = libc6 ] || list="$list, $p"
done

find "$root" -type d -exec chmod 755 {} +
find "$root" -type f -exec chmod 644 {} +
chmod 755 "$priv/bin/$name"
size="$(du -sk --exclude=DEBIAN "$root" | cut -f1)"
cat > "$root/DEBIAN/control" <<EOF
Package: $name
Version: $ver
Architecture: $arch
Maintainer: Michael Rippey <149127277+KC9oXP@users.noreply.github.com>
Installed-Size: $size
Depends: $list
Section: hamradio
Priority: optional
Homepage: https://github.com/KC9oXP/wfview-tci-digi
Description: Digital modes for amateur radio, working with wfview over TCI
 CW, RTTY, PSK, Feld Hell, Olivia/Contestia, MT63, SSTV, AMTOR FEC, FT8/FT4
 and WSPR (receive and transmit), NAVTEX, WEFAX and WWV time (receive).
 wfview runs the radio; this program works through its TCI server.
EOF
deb="$out/${name}_${ver}_${arch}.deb"
dpkg-deb --root-owner-group --build "$root" "$deb"
dpkg-deb --info "$deb"
