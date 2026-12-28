#!/bin/bash
# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Tries updates of the Flatpak, with a web server, keys and a Flatpak folder of its own:
# try-flatpak.sh FOLDER OLD.flatpak NEW.flatpak. The two are different versions, for example the last two releases.
# Only the ReoStation part is installed, without the runtime, so it isn't started.
set -euo pipefail
work=$(realpath -m "${1:?Which folder to work in?}") old=$(realpath "${2:?Which old version?}") new=$(realpath "${3:?Which new version?}")
. "$(dirname "$0")/try-common.sh"
id=io.github.homelabineer.ReoStation failed=0
rm -rf "$work/home" "$work/old" "$work/new" "$work/www/"*
mkdir -p "$work/home" "$work/old" "$work/new"
cp "$old" "$work/old/"
cp "$new" "$work/new/"
# Nothing of the user's own Flatpak
export HOME=$work/home XDG_DATA_HOME=$work/home/data XDG_CONFIG_HOME=$work/home/config XDG_CACHE_HOME=$work/home/cache
export FLATPAK_USER_DIR=$work/home/flatpak FLATPAK_SYSTEM_DIR=$work/home/system FLATPAK_CONFIG_DIR=$work/home/etc

gpg --batch --armor --export "$good" > "$work/good.asc" # as if the spare key came later
export ARCHIVE_KEY=$work/good.asc
"$here/flatpak.sh" "$work/old" "$work/www/1" "$good" > "$work/flatpak.log" 2>&1
export ARCHIVE_KEY=$work/keys.asc
cp -r "$work/www/1" "$work/www/wrong"
cp -r "$work/www/1" "$work/www/2"
"$here/flatpak.sh" "$work/new" "$work/www/2" "$good" >> "$work/flatpak.log" 2>&1
"$here/flatpak.sh" "$work/new" "$work/www/spare" "$spare" >> "$work/flatpak.log" 2>&1
if "$here/flatpak.sh" "$work/new" "$work/www/wrong" "$wrong" >> "$work/flatpak.log" 2>&1; then
    echo "FAIL Flatpak: a key that isn't among the public ones was used"; failed=1
fi
gpg --batch --armor --export "$wrong" > "$work/wrong.asc" # someone else, with a repository of their own
ARCHIVE_KEY=$work/wrong.asc "$here/flatpak.sh" "$work/new" "$work/www/wrong" "$wrong" >> "$work/flatpak.log" 2>&1
cp -r "$work/www/2" "$work/www/changed"
# Another program in the place of ours, in the deltas and on its own
find "$work/www/changed/flatpak/objects" -name '*.filez' -size +20k -exec sh -c 'printf changed | dd of="$1" bs=1 seek=9000 conv=notrunc status=none' _ {} \;
find "$work/www/changed/flatpak/deltas" -type f -size +20k -exec sh -c 'printf changed | dd of="$1" bs=1 seek=9000 conv=notrunc status=none' _ {} \;

check() { local what=$1; shift; if "$@"; then echo "ok   Flatpak: $what"; else echo "FAIL Flatpak: $what"; tail -15 "$work/log"; failed=1; fi; }
serve() { ln -sfn "$1/flatpak" "$work/www/flatpak"; ln -sf "$1/reostation.flatpakrepo" "$1/reostation.flatpakref" "$work/www/"; }
fp() { local what=$1; shift; flatpak "$what" --user "$@" > "$work/log" 2>&1 < /dev/null; }
commit() { cat "$work/www/$1/flatpak/refs/heads/app/$id/x86_64/master"; }
is() { [ "$(flatpak info --user --show-commit "$id" 2> /dev/null)" = "$(commit "$1")" ]; }
from() { [ "$(flatpak info --user --show-origin "$id" 2> /dev/null)" = "$1" ]; }

serve 1
check "the .flatpakref installs" fp install -y --no-deps "$ARCHIVE_URL/reostation.flatpakref"
check "the old version" is 1
serve spare
check "refused: the spare key, as long as it's unknown" eval '! fp remote-ls reostation && grep -q "public key not found" "$work/log"'
serve wrong
check "refused: signed with another key" eval '! fp remote-ls reostation && grep -q "public key not found" "$work/log"'
fp update -y --no-deps || true # says there is nothing, rather than what is wrong
check "and the old version stays" is 1
serve changed
check "refused: changed after signing" eval '! fp update -y --no-deps'
check "and the old version stays" is 1
serve 2
check "opting out works" fp mask "$id"
fp update -y --no-deps || true
check "and the old version stays" is 1
fp mask --remove "$id"
check "an update is found" fp update -y --no-deps
check "it's the new version" is 2
serve spare
check "the spare key came with it" fp remote-ls reostation
fp uninstall -y "$id"
fp remote-delete reostation

# Someone who has a .flatpak from the releases page
fp install -y --no-deps "$old"
fp update -y --no-deps || true
check "a file from the releases page doesn't update" is 1
fp remote-add --if-not-exists reostation "$ARCHIVE_URL/reostation.flatpakrepo"
check "but can be switched to the repository" fp install -y --no-deps --reinstall reostation "$id"
check "and is the new version" is 2
check "from there" from reostation
check "with its signatures checked" eval '! flatpak remotes --user --columns=options | grep -q no-gpg-verify'
[ $failed = 0 ] && echo "All passed" || { echo "Something failed"; exit 1; }
