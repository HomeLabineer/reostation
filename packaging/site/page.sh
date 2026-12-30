#!/bin/sh
# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Writes the web page into the folder that gets published, next to the update repositories: page.sh SITE [VERSION]
set -eu
site=${1:?Which folder is the site?}
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
version=${2:-$(sed -n 's/^project(.*VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt")}
[ -n "$version" ] || { echo "Which version?" >&2; exit 1; }
mkdir -p "$site/images"
sed "s/@VERSION@/$version/g" "$here/index.html.in" > "$site/index.html"
cp "$root/packaging/io.github.homelabineer.ReoStation.svg" "$site/reostation.svg"
cp "$here/demo.mp4" "$here/demo.webp" "$site/images/"
for name in recent-alerts.webp grouped-events.webp light-theme.webp cutting.webp social.png; do
    cp "$root/docs/images/$name" "$site/images/"
done
