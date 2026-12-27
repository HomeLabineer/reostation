#!/bin/sh
# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Makes footage for a camera that sends Clear turned a quarter to the right, as the Duo 3 does: sideways.sh FOOTAGE TO
# Everything but the wide front camera's Clear video is linked.
set -eu
from=$(cd "$1" && pwd) to=$2
mkdir -p "$to/media"
ln -sf "$from/footage.json" "$to/"
for f in "$from"/media/*; do
    n=$(basename "$f")
    case $n in
        front-*-main.h264) [ -s "$to/media/$n" ] || { ffmpeg -v error -nostdin -r 15 -i "$f" -vf transpose=1 -c:v libx264 -preset ultrafast -crf 26 -bf 0 -fps_mode passthrough -x264-params keyint=30:min-keyint=30:scenecut=0:aud=1:repeat-headers=1 -f h264 "$to/media/$n.part" && mv "$to/media/$n.part" "$to/media/$n"; } & ;;
        *) ln -sf "$f" "$to/media/" ;;
    esac
done
wait
