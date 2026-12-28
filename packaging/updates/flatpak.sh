#!/bin/sh
# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Adds released .flatpak files to our signed Flatpak repository: flatpak.sh FILES SITE KEY
# FILES is a folder with .flatpak files, SITE the folder that gets published (new or existing), KEY the fingerprint to
# sign with. See docs/updates.md.
set -eu
files=${1:?Which folder has the .flatpak files?} site=${2:?Which folder is the site?} key=${3:?Which key?}
url=${ARCHIVE_URL:-https://homelabineer.github.io/reostation}
id=io.github.homelabineer.ReoStation
root=$(cd "$(dirname "$0")/../.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
gpg --batch --yes --dearmor --output "$work/keyring" "${ARCHIVE_KEY:-$root/packaging/updates/reostation.asc}" # the public keys, the spare one too
echo | gpg --batch --local-user "$key" --sign | gpgv -q --keyring "$work/keyring" > /dev/null 2>&1 || { echo "$key isn't one of the public keys" >&2; exit 1; }
repo=$site/flatpak
# Git doesn't keep empty folders, but OSTree wants them.
mkdir -p "$repo/objects" "$repo/refs/heads" "$repo/refs/remotes" "$repo/refs/mirrors" "$repo/state" "$repo/tmp" "$repo/extensions"
[ -e "$repo/config" ] || printf '[core]\nrepo_version=1\nmode=archive-z2\n' > "$repo/config"
touch "$site/.nojekyll" # GitHub Pages should serve the files as they are

ls "$files"/*.flatpak | sort -V | while read -r file; do
    flatpak build-import-bundle --no-update-summary --gpg-sign="$key" "$repo" "$file"
done
# The public keys go along, so that people get a new spare one with their next update.
# The newest version and the one before. Deltas make a download one file instead of many.
flatpak build-update-repo --title=ReoStation --homepage=https://github.com/HomeLabineer/reostation \
    --gpg-import="$work/keyring" --generate-static-deltas --prune --prune-depth=1 --gpg-sign="$key" "$repo"

about="Title=ReoStation
Comment=Native app for Reolink cameras and recorders
Homepage=https://github.com/HomeLabineer/reostation
Icon=$url/reostation.svg
Url=$url/flatpak
GPGKey=$(base64 -w0 < "$work/keyring")"
cp "$root/packaging/$id.svg" "$site/reostation.svg"
printf '[Flatpak Repo]\n%s\n' "$about" > "$site/reostation.flatpakrepo"
printf '[Flatpak Ref]\nName=%s\nBranch=master\nIsRuntime=false\nSuggestRemoteName=reostation\nRuntimeRepo=https://dl.flathub.org/repo/flathub.flatpakrepo\n%s\n' "$id" "$about" > "$site/reostation.flatpakref"
