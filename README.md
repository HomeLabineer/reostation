<p align="center"><img src="packaging/icon-128.png" width="96" alt=""></p>
<h1 align="center">ReoViewer</h1>
<p align="center">A native Linux app for Reolink cameras and recorders.</p>
<p align="center">Docs (<i>coming soon</i>) · Tutorials (<i>coming soon</i>) · Demo video (<i>coming soon</i>) · <a href="../../issues">Report a problem</a></p>

![ReoViewer's live view with four cameras](docs/images/live.webp)

> **Early beta.** So far it has only been tried with one recorder and five camera models. [Tell us about yours.](../../issues)

## What it does

- **Live view:** ready-made or custom layouts, cameras in their own windows, sound, two-way talk, PTZ, floodlights and sirens.
- **Recordings:** a timeline with everything your cameras detected, several cameras side by side and in sync, and an events page with pictures.
- **Clips and cuts:** save a clip exactly as recorded, or trim, zoom and switch between cameras and save one finished video.
- **Alerts:** desktop alerts for people, vehicles, animals, motion and the doorbell, with a picture. Click one to see it live or watch the recording.
- **Settings:** change your recorder's and cameras' settings, draw detection zones and privacy masks, and lock it all with a PIN.

It works with several recorders at once, and with cameras that don't have one.

| Events | Cutting |
|---|---|
| ![The events page: a night visitor at the door, second by second](docs/images/events.webp) | ![The cutting page with one lane for each camera](docs/images/cut-light.webp) |

*All pictures show our demo house. Nobody lives there.*

## Install

- **Flatpak:** *coming soon*
- **From source:** four commands on Fedora, listed in [CONTRIBUTING.md](CONTRIBUTING.md#build)

ReoViewer runs on Wayland and X11. When it starts, enter your recorder's address, or let it find Reolink devices on your network.

## Tested with

| | On real devices | Only on a simulated one |
|---|---|---|
| **Recorders** | RLN36 | Several recorders at once |
| **Cameras** | Duo 2 PoE, Duo Floodlight PoE, RLC-520, RLC-520A, Video Doorbell PoE | PTZ and dual-lens cameras, Duo 3, battery cameras, cameras without a recorder |
| **Desktop** | Fedora with KDE Plasma | |

Battery cameras need a recorder or a hub. The Home Hub hasn't been tried at all yet. If you have one, or anything from the right-hand column, we'd love to hear how it goes.

## Privacy

ReoViewer only talks to your own devices. Your password stays in your desktop's keyring, and nothing on a device changes unless you tell it to. Problem reports leave out names, addresses and passwords, and you see them before anyone else does.

## Help

- **Something's wrong?** In ReoViewer, open About and choose *Report a problem*, then [open an issue](../../issues).
- **Shortcuts and details:** [keyboard and mouse](docs/keyboard-and-mouse.md) · [all features and known limits](docs/features.md)
- **Support the project:** *coming soon*
- **Want to help?** See [CONTRIBUTING.md](CONTRIBUTING.md). What's new is in [CHANGELOG.md](CHANGELOG.md).

## License and credits

License: *coming soon*.

ReoViewer is built with [Qt](https://www.qt.io), [mpv](https://mpv.io) and [FFmpeg](https://ffmpeg.org). Much of what it knows about Reolink's protocol comes from [reolink_aio](https://github.com/starkillerOG/reolink_aio). See [THIRD_PARTY.md](THIRD_PARTY.md).

Not affiliated with Reolink.
