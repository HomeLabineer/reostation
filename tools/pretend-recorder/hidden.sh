#!/bin/sh
# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Runs a command on a desktop of its own that nobody sees: a virtual screen, its own message bus and its own
# settings. For self-tests, so that they neither pop up nor take the keyboard from whoever is at the computer.
set -eu
command -v kwin_wayland >/dev/null || { echo "This needs kwin_wayland" >&2; exit 1; }
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
cat > "$dir/bus.conf" <<XML
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN" "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig><type>session</type><listen>unix:tmpdir=/tmp</listen><auth>EXTERNAL</auth>
<policy context="default"><allow send_destination="*" eavesdrop="true"/><allow eavesdrop="true"/><allow own="*"/></policy></busconfig>
XML
cat > "$dir/run.sh" <<'SH'
name=$1; config=$2; tools=$3; shift 3
env -u WAYLAND_DISPLAY -u DISPLAY XDG_CONFIG_HOME="$config" kwin_wayland --virtual --width 3840 --height 2400 --scale 2 --socket "$name" --no-lockscreen --no-global-shortcuts >"$config/kwin.log" 2>&1 &
kwin=$!
python3 "$tools/desktop.py" >"$config/desktop.log" 2>&1 & # takes the notices
desktop=$!
trap 'kill $kwin $desktop 2>/dev/null || true' EXIT INT TERM
for i in $(seq 100); do [ -S "$XDG_RUNTIME_DIR/$name" ] && break; sleep 0.1; done
[ -S "$XDG_RUNTIME_DIR/$name" ] || { echo "The hidden desktop didn't start" >&2; tail -5 "$config/kwin.log" >&2; exit 1; }
env -u DISPLAY WAYLAND_DISPLAY="$name" QT_QPA_PLATFORM=wayland "$@"
SH
dbus-run-session --config-file="$dir/bus.conf" -- sh "$dir/run.sh" "reostation-test-$$" "$dir" "$(cd "$(dirname "$0")" && pwd)" "$@"
