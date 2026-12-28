#!/bin/sh
# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Adds released .deb packages to our signed apt repository: apt.sh PACKAGES SITE KEY
# PACKAGES is a folder with .deb files, SITE the folder that gets published (new or existing), KEY the fingerprint to
# sign with. See docs/updates.md.
set -eu
packages=${1:?Which folder has the packages?} site=${2:?Which folder is the site?} key=${3:?Which key?}
keep=3 # versions per release: someone whose lists are old can still install, and anyone can go back one
die() { echo "$*" >&2; exit 1; }
mkdir -p "$site/apt/pool" "$site/apt/dists"
touch "$site/.nojekyll" # GitHub Pages should serve the files as they are
apt=$(cd "$site/apt" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# Every distribution release has a suite of its own, because their packages differ. The package itself knows which.
for deb in "$packages"/*.deb; do
    [ -e "$deb" ] || die "No packages in $packages"
    [ "$(dpkg-deb -f "$deb" Package)" = reostation ] || die "$deb isn't ReoStation"
    suite=$(dpkg-deb --fsys-tarfile "$deb" | tar -xO ./etc/apt/sources.list.d/reostation.sources 2>/dev/null | sed -n 's/^Suites: *//p') || true
    case $suite in
    '') echo "Left out, because it has no update source: $deb"; continue ;;
    *[!a-z]*) die "$deb is for a strange suite: $suite" ;;
    esac
    name=reostation_$(dpkg-deb -f "$deb" Version)_$(dpkg-deb -f "$deb" Architecture).deb
    to=$apt/pool/$suite/$name
    [ ! -e "$to" ] || cmp -s "$deb" "$to" || die "$name is already published with other contents. It needs a new version."
    mkdir -p "$apt/pool/$suite"
    cp "$deb" "$to"
    chmod 644 "$to"
done

cd "$apt"
for pool in pool/*/; do
    [ -d "$pool" ] || die "Nothing to publish"
    suite=$(basename "$pool") dist=dists/$(basename "$pool") architectures=
    mkdir -p "$dist/main"
    : > "$work/hashes"
    for arch in $(ls "$pool" | sed -n 's/.*_\([a-z0-9]*\)\.deb$/\1/p' | sort -u); do
        architectures="$architectures $arch" index=main/binary-$arch
        ls "$pool" | grep "_$arch\.deb\$" | sort -V | head -n -$keep | while read -r old; do rm "$pool$old"; done
        mkdir -p "$dist/$index/by-hash/SHA256"
        for deb in $(ls "$pool" | grep "_$arch\.deb\$" | sort -rV); do
            dpkg-deb -f "$pool$deb" | sed '/^$/d' # CPack ends it with an empty line, which would end the entry
            printf 'Filename: %s\nSize: %s\nSHA256: %s\n\n' "$pool$deb" "$(stat -c %s "$pool$deb")" "$(sha256sum < "$pool$deb" | cut -d' ' -f1)"
        done > "$dist/$index/Packages"
        gzip -9nkf "$dist/$index/Packages"
        # Under their hash as well, and those stay: a cache in between may still have the last InRelease.
        for file in Packages Packages.gz; do
            hash=$(sha256sum < "$dist/$index/$file" | cut -d' ' -f1)
            cp "$dist/$index/$file" "$dist/$index/by-hash/SHA256/$hash"
            echo " $hash $(stat -c %s "$dist/$index/$file") $index/$file" >> "$work/hashes"
        done
    done
    {
        printf 'Origin: ReoStation\nLabel: ReoStation\nSuite: %s\nCodename: %s\n' "$suite" "$suite"
        printf 'Date: %s\nArchitectures:%s\nComponents: main\n' "$(LC_ALL=C date -u '+%a, %d %b %Y %H:%M:%S +0000')" "$architectures"
        printf 'Description: ReoStation for %s\nAcquire-By-Hash: yes\nSHA256:\n' "$suite"
        cat "$work/hashes"
    } > "$work/Release"
    gpg --batch --yes --digest-algo SHA512 --local-user "$key" --output "$work/InRelease" --clearsign "$work/Release"

    # Would those who have the newest package accept it? The wrong key would leave everyone without updates.
    newest=$pool$(ls "$pool" | sort -V | tail -1)
    dpkg-deb --fsys-tarfile "$newest" | tar -xO ./etc/apt/keyrings/reostation.asc | gpg --batch --yes --dearmor --output "$work/keyring"
    gpgv -q --keyring "$work/keyring" "$work/InRelease" 2>"$work/gpgv" || { cat "$work/gpgv" >&2; die "$newest doesn't know this key"; }
    cp "$work/InRelease" "$dist/InRelease"
    echo "$suite: $(ls "$pool" | sort -V | tr '\n' ' ')"
done
