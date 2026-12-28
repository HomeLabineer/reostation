# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# What try-apt.sh and try-flatpak.sh share: throwaway keys and a web server, both only in the folder $work.
here=$(cd "$(dirname "$0")" && pwd)
port=${PORT:-18931}
export ARCHIVE_URL=http://127.0.0.1:$port GNUPGHOME=$work/gnupg # never the user's own keys
mkdir -p "$GNUPGHOME" "$work/www"
chmod 700 "$GNUPGHOME"
key() { gpg --batch --with-colons --list-keys "=ReoStation test $1" 2>/dev/null | awk -F: '/^fpr/ { print $10; exit }'; }
for name in good spare wrong; do
    [ -n "$(key $name)" ] || gpg -q --batch --pinentry-mode loopback --passphrase '' --quick-generate-key "ReoStation test $name" ed25519 sign never
done
good=$(key good) spare=$(key spare) wrong=$(key wrong)
[ -s "$work/keys.asc" ] || gpg --batch --armor --export "$good" "$spare" > "$work/keys.asc"

python3 -I -m http.server --bind 127.0.0.1 --directory "$work/www" "$port" > "$work/web.log" 2>&1 &
server=$!
trap 'kill $server; gpgconf --kill all' EXIT
sleep 1
kill -0 $server || { echo "Port $port is taken; choose another with PORT=" >&2; exit 1; }
