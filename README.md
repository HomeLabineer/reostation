<p align="center"><img src="packaging/icon-128.png" width="96" alt=""></p>
<h1 align="center">ReoStation</h1>
<p align="center"><b>Your Reolink cameras and recorders on Linux and Windows, in a native app.</b><br>Live view, recordings, events, alerts and settings. Free and open source.<br><sub>Not affiliated with Reolink.</sub></p>
<p align="center"><b><a href="https://github.com/HomeLabineer/reostation/releases/latest">Download</a></b> for Windows, Ubuntu 26.04 and Debian 13, or as a Flatpak for Fedora and others · <a href="#install">How to install</a> · <a href="docs/help/README.md">Documentation</a></p>
<p align="center">
<a href="https://github.com/HomeLabineer/reostation/releases/latest"><img src="docs/images/badges/version.svg" alt="Latest version"></a>
<a href="LICENSE"><img src="docs/images/badges/license.svg" alt="License: GPL 3.0 or later"></a>
<a href="#install"><img src="docs/images/badges/platform.svg" alt="Platforms: Linux and Windows"></a>
<a href="https://github.com/HomeLabineer/reostation/actions/workflows/gitleaks.yml"><img src="https://github.com/HomeLabineer/reostation/actions/workflows/gitleaks.yml/badge.svg?branch=main" alt="Secret scan"></a>
<a href="https://ko-fi.com/homelabineer"><img src="docs/images/badges/ko-fi.svg" alt="Leave a tip on Ko-fi"></a>
</p>

![Demo: live video with the latest alerts beside it, a courier rings the doorbell and is answered, the events of a day and a night are looked through, and a recording of the dog is trimmed](docs/images/demo.gif)

> **Early beta.** So far it has only been tried with one recorder and five camera models. [Tell us about yours.](../../issues/new?template=it_works.yml)

## What it does

- **Live view:** ready-made or custom layouts, cameras in their own windows, sound, two-way talk, PTZ, floodlights and sirens.
- **Recordings:** a timeline with everything your cameras detected, several cameras side by side and in sync, and an events page with pictures, for one day or several.
- **Groups:** save cameras you often watch together, such as "Front of house", and show only those with one click.
- **Clips and cuts:** save a clip exactly as recorded, or trim, zoom and switch between cameras and save one finished video.
- **Alerts:** desktop alerts for people, vehicles, animals, motion and the doorbell, with a picture. Click one to see it live or watch the recording. The latest ones can also stay next to your live video. If the dogs are out for an hour, that's one row instead of 60, and you can open it to see each sighting.
- **Settings:** change your recorder's and cameras' settings, draw detection zones and privacy masks, and lock it all with a PIN.
- **Updates:** on Linux, new versions come with your system's other updates. On Windows, ReoStation can tell you when there is one.
- **Built-in help:** press F1 for steps and tips about the screen you're on, or search all topics. It works offline.

It works with several recorders at once, and with cameras that don't have one.

Click a picture to see it larger.

<table>
<tr>
<td align="center" width="33%"><a href="docs/images/layouts.webp"><img src="docs/images/layouts.webp" alt="The layout editor, with one camera being resized"></a><br>Arrange your own layout</td>
<td align="center" width="33%"><a href="docs/images/two-recorders.webp"><img src="docs/images/two-recorders.webp" alt="Eight cameras from two recorders, four of them at night"></a><br>Two recorders at once</td>
<td align="center" width="33%"><a href="docs/images/ptz.webp"><img src="docs/images/ptz.webp" alt="A single camera with its controls"></a><br>Pan, tilt and zoom</td>
</tr>
<tr>
<td align="center" width="33%"><a href="docs/images/cutting.webp"><img src="docs/images/cutting.webp" alt="The video editor with a lane for each camera"></a><br>Cut several cameras together</td>
<td align="center" width="33%"><a href="docs/images/light-theme.webp"><img src="docs/images/light-theme.webp" alt="Three cameras playing back in sync, in the light theme"></a><br>Side by side, in light</td>
<td align="center" width="33%"><a href="docs/images/recent-alerts.webp"><img src="docs/images/recent-alerts.webp" alt="Live video of four cameras with a list of the latest alerts and their pictures on the right"></a><br>Latest alerts, repeated ones in one row</td>
</tr>
<tr>
<td align="center" width="33%"><a href="docs/images/zones.webp"><img src="docs/images/zones.webp" alt="The zone editor, with part of the picture striped"></a><br>Draw detection zones</td>
<td align="center" width="33%"><a href="docs/images/several-days.webp"><img src="docs/images/several-days.webp" alt="The events of three days with pictures, and one of them playing"></a><br>The events of several days</td>
<td align="center" width="33%"><a href="docs/images/recorder.webp"><img src="docs/images/recorder.webp" alt="Disk, network and camera status of a recorder"></a><br>Check on your recorder</td>
</tr>
</table>

## Install

For PCs with a 64-bit Intel or AMD processor. Download the file from the [latest release](https://github.com/HomeLabineer/reostation/releases/latest).

### Windows

Open `reostation-…-windows-setup.exe` and follow it. It installs ReoStation for you only and needs no administrator rights.

**Windows will probably warn you** with "Windows protected your PC", because ReoStation isn't signed yet. Click **More info**, then **Run anyway**. If your PC has Smart App Control turned on, Windows may block ReoStation completely. We plan to offer it in the Microsoft Store, which takes care of both.

The Windows version is new. So far it has only been tried in a virtual machine with Windows 11, so please [tell us how it goes](../../issues/new?template=it_works.yml).

To update, open the setup file of the new version. Your settings stay.

### Linux

On Ubuntu and Debian, run the command in the folder you saved the file to.

| System | File | Command |
|---|---|---|
| **Ubuntu 26.04 or newer** | `reostation-…-ubuntu26.04.deb` | `sudo apt install ./reostation-*-ubuntu26.04.deb` |
| **Debian 13** | `reostation-…-debian13.deb` | `sudo apt install ./reostation-*-debian13.deb` |
| **Fedora and others** | Flatpak, nothing to download first | `flatpak install --user https://homelabineer.github.io/reostation/reostation.flatpakref` |

You only do this once: new versions come with your system's other updates. If you don't want that, see [Updates](docs/features.md#updates).

ReoStation runs on Wayland and X11. You can also build it from source: five commands on Fedora, listed in [CONTRIBUTING.md](CONTRIBUTING.md#build).

### First start

Enter your recorder's address, or let it find Reolink devices on your network.

## Tested with

| | On real devices | Only on a simulated one |
|---|---|---|
| **Recorders** | <ul><li>RLN36</li></ul> | <ul><li>Several recorders at once</li></ul> |
| **Cameras** | <ul><li>Duo 2 PoE</li><li>Duo Floodlight PoE</li><li>RLC-520</li><li>RLC-520A</li><li>Video Doorbell PoE</li></ul> | <ul><li>PTZ cameras</li><li>Dual-lens cameras</li><li>Duo 3</li><li>Battery cameras</li><li>Cameras without a recorder</li></ul> |
| **Desktop** | <ul><li>Fedora 45 with KDE Plasma 6.8, on Wayland</li><li>Ubuntu 26.04 with its GNOME desktop, on Wayland</li></ul> | <ul><li>Windows 11, in a virtual machine</li></ul> |
| **Graphics** | <ul><li>Intel Arc integrated graphics (Meteor Lake) with Mesa 26.3 and Intel's media driver</li><li>Intel N150 with Mesa 26.0, with and without Intel's media driver</li></ul> |  |

Not tried at all yet: the Home Hub, AMD and NVIDIA graphics, Windows on a real PC, and Windows 10. If you have one, or anything from the right-hand column, we'd love to [hear how it goes](../../issues/new?template=it_works.yml). It takes a minute.

### Battery cameras

ReoStation can only show a battery camera through a recorder or hub that accepts it. Not every recorder does, so check Reolink's compatibility list first.

We tried an older Argus Pro, and it didn't work:

- **Through a recorder:** our RLN36 refused it with "The device does not support connection to NVR."
- **Directly:** the camera sleeps to save power. Even awake, it had none of the network ports open that ReoStation uses to reach other cameras. It did work in Reolink's own phone app.

We left it there. For one older camera, the juice wasn't worth the squeeze.

Newer battery cameras may do better. If you have one on a recorder or a Home Hub, please [tell us how it goes](../../issues/new?template=it_works.yml).

## Privacy

ReoStation talks to your own devices, and to nothing outside your network unless you ask it to. Two things in it can reach out, both your choice:

- **Checking for updates** asks GitHub for the latest version number. It happens when you click the button, or once a day if you turn that on. It's off by default.
- **Reporting a problem** opens GitHub in your browser. You post the report yourself, after reading it. It leaves out names, addresses and passwords.

On Linux, installing ReoStation adds its update source to your system. The system then looks there for new versions, on GitHub, as it does for all its software. You can [turn that off](docs/features.md#updates).

Your password stays in your desktop's keyring, or in Windows Credential Manager, and nothing on a device changes unless you tell it to.

## Help

- **Something's wrong?** In ReoStation, open About and choose *Report a problem*, then [open an issue](../../issues/new/choose) or write to hello@homelabineer.com.
- **How do I…?** Press F1 in ReoStation, or read the [help](docs/help/README.md) here. See also [all features and known limits](docs/features.md).
- **Support the project:** [leave a tip on Ko-fi](https://ko-fi.com/homelabineer). ReoStation is free either way.
- **Want to help?** Bug reports and ideas are welcome. For code, see [CONTRIBUTING.md](CONTRIBUTING.md#send-a-change) first. What's new is in [CHANGELOG.md](CHANGELOG.md).

## Built with AI

AI wrote nearly all of ReoStation's code and text, directed by HomeLabineer and tested on real cameras.

- **Claude Opus 5.6** (Claude Code): design, code, tests, docs and the demo house
- **Claude Haiku 5.5** (Claude Code): looking things up in protocol documentation
- **Claude Fable 5.2** (Claude Code): an independent review of the code
- **GPT-6.3-Astra** (Codex): independent reviews of the code and the wording

## License and credits

Copyright © 2026 HomeLabineer and contributors.

ReoStation is free software under the [GNU General Public License](LICENSE), version 3 or any later version. You may use, change and share it. If you pass on a changed version, share its source under the same terms. It comes without any warranty.

ReoStation is built with [Qt](https://www.qt.io), [mpv](https://mpv.io) and [FFmpeg](https://ffmpeg.org). Much of what it knows about Reolink's protocol comes from [reolink_aio](https://github.com/starkillerOG/reolink_aio). See [THIRD_PARTY.md](THIRD_PARTY.md).

Not affiliated with Reolink.
