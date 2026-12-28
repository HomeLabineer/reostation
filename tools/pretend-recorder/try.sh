#!/bin/sh
# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Opens ReoStation on the pretend recorder: try.sh [FOOTAGE] [-- what ReoStation should get]
# It keeps settings, layouts and cuts of its own in FOOTAGE/app, away from yours.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
footage=$root/tools/demo-set/footage
if [ $# -gt 0 ] && [ "$1" != -- ]; then footage=$(cd "$1" && pwd); shift; fi
if [ "${1:-}" = -- ]; then shift; fi
app=$footage/app
port=${PORT:-9000} web=${WEB_PORT:-8443} rtsp=${RTSP_PORT:-8554}
mkdir -p "$app/config/reostation" "$app/cache" "$app/clips"
[ -e "$app/config/reostation/reostation.ini" ] || cat > "$app/config/reostation/reostation.ini" <<INI
[device]
host=127.0.0.1
user=admin
port=$port
webPort=$web
rtspPort=$rtsp
[clips]
folder=$app/clips
[view]
theme=dark
INI
# RECORDERS=2 adds a second one with the same footage, and a third that never answers.
if [ "${RECORDERS:-1}" = 2 ]; then
    grep -q '^\[device1\]' "$app/config/reostation/reostation.ini" || cat >> "$app/config/reostation/reostation.ini" <<INI
[device1]
host=127.0.0.1
user=admin
name=Cabin
port=$((port + 1))
webPort=$((web + 1))
rtspPort=$((rtsp + 1))
[device2]
host=127.0.0.1
user=admin
name=Boathouse
port=$((port + 2))
webPort=$((web + 2))
rtspPort=$((rtsp + 2))
INI
    # LATE=15 lets it start that many seconds later.
    (sleep "${LATE:-0}"; exec "$root/build/pretend-recorder" "$footage" --answers "$root/tests/data/recorder.json" --port $((port + 1)) --web-port $((web + 1)) --rtsp-port $((rtsp + 1)) ${AHEAD:+--ahead -$AHEAD} --time night </dev/null) &
    second=$!
fi
# CAMERA=3 starts that camera (counted from 0) once more on its own, two ports up, as if it could be asked directly.
if [ -n "${CAMERA:-}" ]; then
    "$root/build/pretend-recorder" "$footage" --single "$CAMERA" --web-off --answers "$root/tests/data/recorder.json" --port $((port + 2)) --web-port $((web + 2)) --rtsp-port $((rtsp + 2)) </dev/null &
    second="${second:-} $!"
fi
# BATTERY=2 makes that camera a battery camera, OLD=1 gives the recorder firmware with outdated encryption.
# PTZ=1 gives the last camera a motor and a second lens. SINGLE=3 is that camera without a recorder instead, with its web access still off, as new ones come.
# DAYS=3 repeats the recordings on the two days before.
# AHEAD=300 makes its clock wrong by that many seconds, and a second one's the other way.
late=0; [ "${RECORDERS:-1}" = 2 ] || late=${LATE:-0} # with a single recorder it is that one
(sleep "$late"; exec "$root/build/pretend-recorder" "$footage" ${SINGLE:+--single $SINGLE --web-off} ${PTZ:+--ptz} ${BATTERY:+--battery $BATTERY} ${OLD:+--old --web-off} ${CLOCK:+--clock $CLOCK} ${LINGER:+--linger $LINGER} ${AHEAD:+--ahead $AHEAD} ${DAYS:+--days $DAYS} --answers "$root/tests/data/recorder.json" --port "$port" --web-port "$web" --rtsp-port "$rtsp" --time "${TIME:-day}" <&0) <&0 &
recorder=$!
trap 'kill $recorder ${second:-} 2>/dev/null || true' EXIT INT TERM
sleep 1
kill -0 $recorder
# APP="flatpak run …" tries another build than the one in build/.
# Self-tests get a hidden desktop, so they don't get in the way of whoever is at the computer. SHOW=1 shows them.
hidden=
case " $* " in *" --self-test "*) [ -n "${SHOW:-}${QT_QPA_PLATFORM:-}" ] || hidden="$root/tools/pretend-recorder/hidden.sh" ;; esac
$hidden env XDG_CONFIG_HOME=$app/config XDG_CACHE_HOME=$app/cache REOSTATION_DEMO_PASSWORD=demo ${APP:-"$root/build/reostation"} "$@"
