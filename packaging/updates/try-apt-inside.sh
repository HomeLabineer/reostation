# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# The part of try-apt.sh inside a fresh container: /packages/none has a package without the source, /packages/1 to 5
# versions 2.1 to 2.5, and /www the sites that offer them. The web server serves whatever /www/apt points to.
. /etc/os-release
url=$1 failed=0 source=/etc/apt/sources.list.d/reostation.sources key=/etc/apt/keyrings/reostation.asc
export DEBIAN_FRONTEND=noninteractive LC_ALL=C
printf 'Acquire::Retries "5";\nAPT::Install-Recommends "false";\n' > /etc/apt/apt.conf.d/99try
check() { local what=$1; shift; if "$@"; then echo "ok   $PRETTY_NAME: $what"; else echo "FAIL $PRETTY_NAME: $what"; tail -15 /tmp/log; failed=1; fi; }
not() { ! "$@"; }
serve() { ln -sfn "$1/apt" /www/apt; }
update() { apt update > /tmp/log 2>&1 < /dev/null; }
upgrade() { update; apt upgrade -y >> /tmp/log 2>&1 < /dev/null; }
install() { apt install -y "$@" > /tmp/log 2>&1 < /dev/null; }
version() { [[ $(dpkg-query -W -f '${db:Status-Status} ${Version}' reostation 2> /dev/null) == "installed $1+"* ]]; }
offered() { [[ $(apt-cache policy reostation | sed -n 's/^  Candidate: //p') == "$1+"* ]] && apt-cache policy reostation | grep -qF "$url"; }
quiet() { ! grep -E '^(W|E|N|Warning|Error|Notice):' /tmp/log; }
complains() { grep -qE '^(W|E|Warning|Error):' /tmp/log; }

serve none
update
install /packages/none/*.deb
check "a version without the source installs" version 1.0
serve 1
install /packages/1/*.deb
check "the first version with the source installs over it" version 2.1
check "the source and its key are there" test -s $source -a -s $key
update
check "apt takes the repository without a complaint" quiet
check "and offers what is in it" offered 2.1
dpkg --add-architecture i386
update
check "also on a computer that has i386 packages too" quiet
dpkg --remove-architecture i386
serve 2
upgrade
check "apt upgrade brings the next version" version 2.2
check "without a complaint" quiet

for bad in key signature lists package; do
    serve bad-$bad
    upgrade
    check "refused, with a complaint: wrong $bad" complains
    check "and the old version stays" version 2.2
done
apt clean # it keeps the wrong package to look at
serve 3
upgrade
check "the real one is taken afterwards" version 2.3
serve 4
upgrade
check "the spare key is taken as well" version 2.4

sed -i 's/^Enabled: yes/Enabled: no/' $source
serve 5
upgrade
check "turned off: no new version" version 2.4
install /packages/5/*.deb
check "a newer package by hand still installs" version 2.5
check "and leaves it turned off" grep -q '^Enabled: no' $source
rm $source
install --reinstall --allow-downgrades /packages/4/*.deb
check "a deleted source" version 2.4
check "doesn't come back" not test -e $source
upgrade
check "and there is no update" version 2.4
check "without a complaint" quiet
apt purge -y reostation > /tmp/log 2>&1

install /packages/4/*.deb
apt remove -y reostation > /tmp/log 2>&1
update
check "removed, not purged: apt has nothing to complain about" quiet
install reostation
check "and ReoStation can come back from the repository" version 2.5
apt purge -y reostation > /tmp/log 2>&1
update
check "purge leaves nothing" test -z "$(find / -xdev \( -path /proc -o -path /www -o -path /packages \) -prune -o \( -iname '*reostation*' -o -name '127.0.0.1*' \) -print | tee /tmp/log)"

echo "path-exclude=$source" > /etc/dpkg/dpkg.cfg.d/no-reostation-source
install /packages/4/*.deb
check "declined before installing: no source" not test -e $source
upgrade
check "and no update" version 2.4
exit $failed
