#!/bin/bash
# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Tries updates through apt from the package to the purge, in fresh containers with a web server and keys of its own:
# try-apt.sh FOLDER [IMAGE...]. A second run with the same folder doesn't build again. Needs Podman.
set -euo pipefail
work=$(realpath -m "${1:?Which folder to work in?}")
shift
[ $# -gt 0 ] || set -- ubuntu:26.04 debian:13
. "$(dirname "$0")/try-common.sh"

# One build, packed again under other version numbers. $4 changes the files in the folder "p".
pack() { # FROM VERSION TO [COMMAND]
    rm -rf "$work/p"
    dpkg-deb -R "$1" "$work/p"
    sed -i "s/^Version: [^+]*/Version: $2/" "$work/p/DEBIAN/control"
    (cd "$work/p" && eval "${4:-}")
    mkdir -p "$3"
    dpkg-deb --root-owner-group -b "$work/p" "$3/reostation-$2-$(basename "$1")" > /dev/null
}
site() { # NAME PACKAGES KEY...: with everything the site before had
    rm -rf "$work/www/$1"
    [ ! -e "$work/www/$last" ] || cp -r "$work/www/$last" "$work/www/$1"
    "$here/apt.sh" "$work/$2" "$work/www/$1" "${@:3}"
    last=$1
    sleep 1 # the web server goes by the second when apt asks whether something is new
}
failed=0
for image; do
    name=${image//[:.]/} base=$work/base/$name last=none
    if ! ls "$base"/*.deb > /dev/null 2>&1; then
        echo "Building for $image, see $work/$name.log"
        ARCHIVE_KEY=$work/keys.asc nice "$here/../deb/build.sh" "$image" "$base" > "$work/$name.log" 2>&1
    fi
    deb=$(ls "$base"/*.deb)
    rm -rf "$work/$name" "$work/www/"*
    pack "$deb" 1.0 "$work/$name/none" 'rm -r etc DEBIAN/conffiles; sed -i "/ etc\//d" DEBIAN/md5sums' # as packages were before the source
    for v in 1 2 3 4 5; do pack "$deb" 2.$v "$work/$name/$v"; done

    site 1 "$name/1" "$good" > /dev/null
    site 2 "$name/2" "$good" > /dev/null
    if "$here/apt.sh" "$work/$name/3" "$work/www/refused" "$wrong" > /dev/null 2>&1; then
        echo "FAIL $image: a key the packages don't know was used"; failed=1
    fi
    site 3 "$name/3" "$good" > /dev/null
    # The same version 2.3, but signed by someone else, or changed on the way without changing its size
    dist=$(cd "$work/www/3" && echo apt/dists/*)
    for bad in key signature lists package; do cp -r "$work/www/3" "$work/www/bad-$bad"; done
    gpg -q --batch --decrypt "$work/www/3/$dist/InRelease" 2> /dev/null > "$work/Release"
    gpg -q --batch --yes --local-user "$wrong" --output "$work/www/bad-key/$dist/InRelease" --clearsign "$work/Release"
    sed -i 's/^Label: ReoStation/Label: ReoStatiom/' "$work/www/bad-signature/$dist/InRelease"
    find "$work/www/bad-lists/$dist" -name Packages -o -path '*/by-hash/SHA256/*' | while read -r file; do
        if gzip -t "$file" 2> /dev/null; then
            zcat "$file" | sed 's/^Version: 2/Version: 9/' | gzip -9n > "$work/z" && cp "$work/z" "$file"
        else
            sed -i 's/^Version: 2/Version: 9/' "$file"
        fi
    done
    find "$work/www/bad-lists/$dist" -name Packages -execdir gzip -9nkf {} +
    printf x | dd of="$(ls "$work/www/bad-package/apt/pool"/*/*_2.3*.deb)" bs=1 seek=100000 conv=notrunc status=none
    sleep 1
    site 4 "$name/4" "$spare" > /dev/null # the other key that the packages know
    site 5 "$name/5" "$good" > /dev/null

    podman run --rm --network=host --security-opt label=disable -v "$work/$name:/packages:ro" -v "$work/www:/www" \
        -v "$here/try-apt-inside.sh:/try.sh:ro" "$image" bash /try.sh "$ARCHIVE_URL" || failed=1
done
[ $failed = 0 ] && echo "All passed" || { echo "Something failed"; exit 1; }
