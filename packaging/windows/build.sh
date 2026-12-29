#!/bin/bash
# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Makes the Windows installer: packaging/windows/build.sh OUTPUT-FOLDER
# Runs in MSYS2's UCRT64 shell; CONTRIBUTING.md says what has to be installed there.
# Leaves the program itself in build-installer/app, to look at or to run without installing.
set -euo pipefail
cd "$(dirname "$0")/../.."
root=$PWD out=$(mkdir -p "$1" && cd "$1" && pwd) work=$root/build-installer app=$root/build-installer/app
version=$(sed -n 's/^project(reostation VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
[ "${MSYSTEM:-}" = UCRT64 ] || { echo "Run this in the UCRT64 shell of MSYS2" >&2; exit 1; }

cmake -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DREOSTATION_CHANNEL=file
ninja -C "$work/build" reostation

rm -rf "$app"
mkdir -p "$app/plugins" "$app/licenses"
strip -g -o "$app/reostation.exe" "$work/build/reostation.exe"
printf '[Paths]\nPlugins = plugins\n' > "$app/qt.conf"
qt=/ucrt64/share/qt6/plugins
for p in platforms/qwindows platforms/qoffscreen styles/qmodernwindowsstyle iconengines/qsvgicon \
         imageformats/{qgif,qico,qjpeg,qsvg,qwebp} tls/{qcertonlybackend,qopensslbackend,qschannelbackend} networkinformation/qnetworklistmanager; do
  mkdir -p "$app/plugins/${p%/*}"
  cp "$qt/$p.dll" "$app/plugins/${p%/*}/"
done
# Qt takes this one where Windows has no real OpenGL: in virtual machines, or without a graphics driver.
cp /ucrt64/bin/opengl32.dll "$app/opengl32sw.dll"

# Whatever those load, as long as it is MSYS2's and not Windows' own. From /, or ldd finds libraries that lie around here.
(cd / && find "$app" -name '*.exe' -o -name '*.dll' | xargs ldd 2>/dev/null | awk '$3 ~ /^\/ucrt64\//{print $3}' | sort -u) > "$work/libraries.txt"
xargs cp -t "$app" < "$work/libraries.txt"
missing=$(cd / && find "$app" -name '*.exe' -o -name '*.dll' | xargs ldd 2>/dev/null | grep -i 'not found' || true)
[ -z "$missing" ] || { echo "Missing: $missing" >&2; exit 1; }

# What is in there from others: their licenses, and where the exact source is.
cp LICENSE "$app/licenses/ReoStation.txt"
cp THIRD_PARTY.md "$app/licenses/THIRD_PARTY.txt"
cp packaging/windows/licenses/*.txt "$app/licenses/" # which MSYS2's packages leave out
{
  echo "ReoStation $version for Windows comes with these libraries, built by MSYS2 (https://www.msys2.org)."
  echo "Their licenses are in the files and folders next to this one; the GPL 3.0 is in ReoStation.txt. The source of ReoStation: https://github.com/HomeLabineer/reostation/tree/v$version"
  echo "The source of each library, with the changes and commands it was built with:"
  echo
  { cat "$work/libraries.txt"; echo /ucrt64/bin/opengl32.dll; (cd "$app/plugins" && find . -name '*.dll' | sed "s|^\.|$qt|"); } | xargs pacman -Qqo | sort -u > "$work/packages.txt"
  while read -r p; do
    d=$(ls -d /var/lib/pacman/local/"$p"-[0-9r]* | head -1)/desc
    field() { awk -v f="%$1%" '$0==f{on=1;next} /^$/{on=0} on' "$d" | paste -sd' '; }
    printf '%s %s (%s)\n    https://repo.msys2.org/mingw/sources/%s-%s.src.tar.zst\n' "${p#mingw-w64-ucrt-x86_64-}" "$(field VERSION)" "$(field LICENSE)" "$(field BASE)" "$(field VERSION | sed 's/:/~/')"
    l=/ucrt64/share/licenses/${p#mingw-w64-ucrt-x86_64-}
    if [ -d "$l" ]; then cp -r "$l" "$app/licenses/"
    else pacman -Qlq "$p" | grep -iE '/(license|copying)[^/]*$' | xargs -r cp -t "$(mkdir -p "$app/licenses/${l##*/}" && echo "$app/licenses/${l##*/}")"; rmdir "$app/licenses/${l##*/}" 2>/dev/null || true; fi
  done < "$work/packages.txt"
} > "$app/licenses/SOURCES.txt"
unix2dos -q "$app"/licenses/*.txt 2>/dev/null || sed -i 's/\r*$/\r/' "$app"/licenses/*.txt

# The uninstaller removes exactly what was installed, and no folder that holds anything else.
(cd "$app" && find . -type f | sed 's|^\./||; s|/|\\|g; s|.*|Delete "$INSTDIR\\&"|'
 find . -mindepth 1 -type d | sort -r | sed 's|^\./||; s|/|\\|g; s|.*|RMDir "$INSTDIR\\&"|') > "$work/remove.nsh"
size=$(du -sk "$app" | cut -f1)
makensis -V2 -DVERSION="$version" -DSIZE="$size" -DAPP="$(cygpath -w "$app")" -DREMOVE="$(cygpath -w "$work/remove.nsh")" \
  -DOUT="$(cygpath -w "$out/reostation-$version-windows-setup.exe")" packaging/windows/installer.nsi
ls -l "$out/reostation-$version-windows-setup.exe"
