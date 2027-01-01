# Contributing

Reports from hardware we don't have are the most useful help right now, above all PTZ, dual-lens and battery cameras, the Duo 3, the Home Hub, and recorders other than the RLN36. In ReoStation, open About and choose *Report a problem*. It writes a report without names, addresses or passwords that you can paste into an issue.

## Build

You need CMake, Ninja, a C++20 compiler, Qt 6.5 or newer, libmpv, FFmpeg, libsecret, libpulse and OpenSSL. On Fedora with RPM Fusion:

```bash
sudo dnf install cmake ninja-build gcc-c++ qt6-qtbase-devel mpv-devel ffmpeg-devel libsecret-devel pulseaudio-libs-devel openssl-devel qt6-qtimageformats
```

```bash
git clone https://github.com/HomeLabineer/reostation.git && cd reostation
```

```bash
cmake -S . -B build -G Ninja
```

```bash
cmake --build build
```

```bash
cmake --install build --prefix ~/.local
```

Then open ReoStation from your app menu, or run `reostation`.

Add `-DREOSTATION_SANITIZE=ON` to the first `cmake` command for memory checks. If you package ReoStation, set `-DREOSTATION_CHANNEL=dnf`, `apt`, `file` (something people download by hand) or the name of your package manager, so the update check gives the right advice. Flatpak is recognized automatically.

### On Windows

Install [MSYS2](https://www.msys2.org), open its **UCRT64** shell and run these. The last one makes the installer.

```bash
pacman -S --needed git mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,pkgconf,qt6-base,qt6-svg,qt6-imageformats,mpv,ffmpeg,openssl,mesa,nsis}
```

```bash
git clone https://github.com/HomeLabineer/reostation.git && cd reostation
```

```bash
packaging/windows/build.sh ~/installer
```

The program itself is then in `build-installer/app`. For working on ReoStation, `cmake -B build -G Ninja && ninja -C build` and `ctest --test-dir build` do the same as on Linux.

What differs from Linux is in files that end in `_win.cpp`: passwords, the microphone, starting at sign-in and keeping the screen on.

## Test

`ctest --test-dir build` covers parsing, encryption, settings and the widgets that work without video.

Everything else is tested by driving the real app. You don't need a camera for that: the [pretend recorder](tools/pretend-recorder/README.md) plays footage of a made-up house. The footage has to be rendered once, see [tools/demo-set](tools/demo-set/README.md).

```bash
tools/pretend-recorder/try.sh -- --self-test /tmp/shots 2026-12-24T14:32:05 live
```

The last word is the part to test. Screenshots go to the folder, so use a new one each time. The tests run on a hidden desktop (this needs KWin) and don't open windows; `SHOW=1` shows them.

| Part | What it tries | Needs |
|---|---|---|
| `live`, `pages`, `follow`, `fold`, `look` | Live view, layouts, narrow windows, light and dark | |
| `recordings`, `split`, `events`, `cut` | Playback, several cameras, events, cutting | |
| `days` | Events of several days | `DAYS=3` |
| `arrange` | Events by camera, in columns and rows, and cameras dragged into another order | `DAYS=2` |
| `visits` | Several sightings of the same kind in one row on the Events page | |
| `alerts` | Desktop alerts and the tray | |
| `groups` | Camera groups on the Events and Live pages | |
| `full` | Starting in full screen before the recorder is there | `LATE=10`, and `--full-screen` before `--self-test` |
| `awake` | The screen stays on in full screen, with a stand-in for the desktop | |
| `smooth` | The window doesn't stand still, whatever is changed: layouts, sizes, full screen, dragging in the editor | |
| `unseen` | Video pauses while its window is minimized, but for what someone listens to | |
| `extras` | Own windows, volumes, default zoom, doorbell messages, finding devices | `BATTERY=2` |
| `buttons`, `zones`, `care`, `guard` | Lights, sirens and the PIN, zones, maintenance, and what goes wrong sooner or later | `care` wants `CAMERA=3` |
| `copy` | Settings of one camera copied to others, with one that refuses and one whose line breaks | |
| `hover` | Pictures above the timeline of recordings | |
| `columns` | What can be put away: the column of Recordings, the player of Events, the last cut | |
| `last` | Saving the last minutes from live view | `AHEAD=` the seconds from now to 14:34:45 on 2026-12-24 |
| `two` | Several recorders | `RECORDERS=2` |
| `fluent` | Fluent over one connection of Reolink's own protocol and over RTSP, compared; layouts, a camera watched twice, silent cameras, lost connections, devices that only show one camera at a time | |
| `outage` | Live video while the network, the recorder or a single stream goes away for a while | |
| `clock` | A recorder whose clock is wrong | `AHEAD=300`, also with `RECORDERS=2` |
| `behind` | What happens now, on a recorder whose clock is days behind | `AHEAD=` as for `last` |
| `single` | A camera without a recorder | `SINGLE=3` |
| `ptz` | PTZ and a second lens | `PTZ=1` |
| `help` | The help panel, the Help page and its search | |
| `updates` | The update check, against a page of its own; tests never ask GitHub | |
| `old` | Firmware with outdated encryption | `OLD=1` |
| `side` | A camera that sends its video sideways | Footage from `sideways.sh` |

`reostation --self-test DIR TIME PART` also runs against your own recorder. It never changes settings there, and parts that would are refused. Go easy on it: many quick starts can use up a recorder's playback connections for a few minutes.

## Build the .deb packages

This needs Podman, on any distribution. Each release gets its own package, because their FFmpeg versions differ:

```bash
packaging/deb/build.sh ubuntu:26.04 /tmp/packages
```

```bash
packaging/deb/build.sh debian:13 /tmp/packages
```

Install one with `sudo apt install ./` and its name. Ubuntu 24.04 and Debian 12 are too old: they have Qt 6.4.

## Build the Flatpak

This needs `org.flatpak.Builder` and `org.kde.Sdk//6.11` from Flathub.

```bash
flatpak run org.flatpak.Builder --user --force-clean --state-dir=build/flatpak-state --repo=build/flatpak-repo build/flatpak packaging/io.github.homelabineer.ReoStation.yml
```

```bash
flatpak build-bundle build/flatpak-repo ReoStation.flatpak io.github.homelabineer.ReoStation --runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo
```

## Publish updates

People get new versions from our own apt and Flatpak repositories. How they are made, how a release works and what to do about a lost or stolen key: [docs/updates.md](docs/updates.md).

## The README's clip

`demo` is a part that films the clip at the top of the README, and `tools/demo-set/clip.py` adds the pointer and captions. The demo cameras already have their names in the picture, so put `names=false` under `[view]` in `tools/demo-set/footage/app/config/reostation/reostation.ini` first. The live view has a layout of its own:

```bash
mkdir -p /tmp/clip && cp tools/demo-set/clip-layout.json /tmp/clip/layouts.json
```

```bash
LINGER=8 CLOCK=2026-12-25T11:19:50 tools/pretend-recorder/try.sh -- --self-test /tmp/clip 2026-12-24T14:32:05 demo
```

```bash
python3 tools/demo-set/clip.py /tmp/clip docs/images/demo.gif 1
```

## Write help

The files in `docs/help` are shown in the app and on GitHub. Everything before `<!-- more -->` also goes in the panel beside the page, so keep that part short. A new topic needs a line in `docs/help/README.md`. `test_ui` checks the format and the links.

## Send a change

Bug reports and ideas are welcome, and usually the biggest help. If you'd like to send code, open an issue first, so we can agree on it before you put work into it.

**Code is only merged after its author has signed a contributor agreement.** You keep the copyright to your part, ReoStation stays available under the GPL 3.0 or later, and HomeLabineer may also offer it under other licenses. There's no agreement to sign yet: it will be written when the first change needs one. Until then, pull requests are read but not merged.

- Start new source files with the two `SPDX` lines the others have.
- Keep `src/core` free of widgets, and add a test for what you fix.
- On-screen text is plain American English: short, for home users, and buttons say what happens.
- Don't put real addresses, camera names, serial numbers or footage into code, tests or issues.
- Don't copy code from projects under the AGPL, such as neolink or Reoling.
