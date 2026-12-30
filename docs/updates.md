# How updates reach people

ReoStation never downloads or installs a new version itself. The system does, together with its other updates, from two signed repositories: one for apt, one for Flatpak. Both are plain files on GitHub Pages, under `https://homelabineer.github.io/reostation`.

| | Gets updates by | Turn it off |
|---|---|---|
| **Ubuntu, Debian** | The `.deb`. It brings `/etc/apt/sources.list.d/reostation.sources` and our public keys, `/etc/apt/keyrings/reostation.asc` | Change `Enabled: yes` to `no` in the first file, or delete it |
| **Flatpak** | Installing from `reostation.flatpakref` | `flatpak mask io.github.homelabineer.ReoStation` |

Being offered an update is not the same as getting it unasked. Ubuntu and Debian only install updates without asking for the origins listed in `unattended-upgrades`, and ReoStation isn't one of them.

## The .deb

- **Both files are conffiles.** dpkg keeps what someone changed or deleted, on every upgrade. `apt remove` leaves the files, so ReoStation can be installed again from the repository. `apt purge` deletes them.
- **The keys are in `/etc/apt/keyrings`,** not in `/usr/share/keyrings` where Debian suggests keys that belong to a package. From there they would go with `apt remove`, while the source stays, and apt would complain at every update.
- **Don't change `reostation.sources.in` without a good reason.** Whoever edited theirs is then asked which one to keep, and an upgrade that can't ask stops halfway.
- **To decline before installing:** `echo path-exclude=/etc/apt/sources.list.d/reostation.sources | sudo tee /etc/dpkg/dpkg.cfg.d/no-reostation-source`
- **An upgrade to the next Ubuntu turns the source off,** as it does with everyone's except Ubuntu's own. Change `no` back to `yes` afterwards.
- **The app looks at the source.** If it's on, the About page shows the apt command. If it's off or gone, it says to download the file.
- **Without `packaging/updates/reostation.asc`,** the public keys, a package has no source and is one to download by hand.

## The repositories

`packaging/updates/apt.sh` adds packages to the apt repository. Every distribution release has a suite with its code name (`resolute`, `trixie`), because their packages differ. The script reads the suite from the package. Ubuntu 26.10 uses `resolute` until it needs a package of its own.

It keeps three versions per suite, for people with older lists and for going back one. The lists are also there under their hash, and those copies stay, because GitHub lets caches keep an old `InRelease` for ten minutes. There is no `Valid-Until`: it would mean signing again every few weeks, even without a release.

`packaging/updates/flatpak.sh` adds `.flatpak` files to the Flatpak repository and writes `reostation.flatpakref` and `reostation.flatpakrepo`. It keeps two versions.

GitHub Pages allows 1 GB per site and about 100 GB of traffic a month. Three versions for two distributions are about 18 MB, and the Flatpak repository with two versions about 150 files and 9 MB. At 3 to 4 MB per update, the traffic is enough for some 25,000 updates a month.

## A release

1. Build and check the packages and the `.flatpak` as before.
2. Get the published site, a branch called `gh-pages`, into a folder of its own.
3. Add the new files and sign:

```bash
packaging/updates/apt.sh PACKAGES SITE KEY
```

```bash
packaging/updates/flatpak.sh FLATPAKS SITE KEY
```

4. Write the web page for the new version into an empty folder and publish that at https://reostation.com. Its text is in `packaging/site`, its pictures come from `docs/images`:

```bash
packaging/site/page.sh FOLDER
```

The update site's own `index.html` is `packaging/site/moved.html`. It sends people there and needs no change.

5. Commit the site as the branch's only commit and push it. Old packages would otherwise stay in the history forever.
6. On a fresh system, see that `apt update` offers the new version.
7. Publish the release on GitHub, last. The app's update check looks there, and by then the system has to know the version too.

The release page carries the two `.deb` files and `reostation.flatpakref`, but no `.flatpak`: one of those never updates. **Don't build it with `--repo-url` to fix that.** Installed over an older `.flatpak`, it does get updates, but Flatpak then doesn't check their signatures.

People who have ReoStation from a `.flatpak` switch once. Their settings stay:

```bash
flatpak remote-add --user --if-not-exists reostation https://homelabineer.github.io/reostation/reostation.flatpakrepo
```

```bash
flatpak install --user --reinstall reostation io.github.homelabineer.ReoStation
```

## The keys

There are two, only for this: one that signs, and a spare that stays offline. Everyone gets both public keys from the start, so the spare works the day it's needed. The scripts refuse a key that isn't among the public ones.

Make each in an empty `GNUPGHOME` of its own, never among your everyday keys, and give it a passphrase. Put both public keys into one file, `packaging/updates/reostation.asc`. The private keys never go into this repository.

```bash
gpg --quick-generate-key "ReoStation updates 1" ed25519 sign never
```


- **The signing key is lost:** sign with the spare. Make a new spare and put its public key in `reostation.asc`, in place of the lost one.
- **It's stolen:** a thief also needs a way into the site, which is only served over HTTPS. Still, act at once. Change the GitHub password and look at who has access. Check the site's files against your own copy. Take the stolen key out of `reostation.asc`, put a new spare in, and publish a new version signed with the old spare. Say so on the release page: a computer trusts the stolen key until it has that version. Flatpak only adds keys and never drops one, so those people have to run `flatpak remote-delete --user --force reostation` and add it again.
- **Both are lost:** nobody gets updates any more, and `apt` or `flatpak` complain once something is signed with a new key. Publish a version with new keys as a download, and say that it has to be installed by hand.

## Try it

Both scripts use throwaway keys and a web server of their own. They need Podman and Flatpak, and never touch your own keys or Flatpak apps.

```bash
packaging/updates/try-apt.sh /tmp/try-apt
```

```bash
packaging/updates/try-flatpak.sh /tmp/try-flatpak OLD.flatpak NEW.flatpak
```
