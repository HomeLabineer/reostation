# ReoViewer

A native Linux viewer for Reolink recorders: watch your cameras, look back, and save clips. C++, Qt 6 and libmpv. No Electron, no cloud, no account.

**Status: early beta.** Tested against one recorder (RLN36) on Fedora with KDE. ReoViewer changes nothing on the recorder or cameras unless you press Save in the settings.

Not affiliated with Reolink.

## What it does

- Live view with sound, one camera at a time; double-click a camera to fill the page
- Layouts: fitted to each camera's shape, even grid, one large, two large, or your own with every camera's size and position set by hand
- Push to talk through a camera or doorbell: open it and hold the button or V. An alert when someone rings, with one click to answer
- Pan, tilt, zoom, saved positions and patrols, for cameras that have them. **Experimental:** only tested against a simulated camera so far
- Camera names on the pictures: on or off, and dragged where you want them while customising a layout
- An optional PIN in front of the settings
- Open one camera for Clear (full quality) or Fluent (lighter) video, and scroll to zoom, drag to look around. Several cameras together always use Fluent
- Recordings by day, on a timeline you can zoom, with sound and 0.25x to 16x speed
- Recordings from several cameras side by side, kept at the same moment, with everyone's sound together or each camera muted on its own
- Boxes around the people, vehicles and animals the camera recognised, live and in recordings (one camera, Clear video)
- The recorder's processor and network load, disks, and each camera's model and video settings. Reolink recorders don't report memory or uptime
- Settings of the recorder and of each camera: names and labels, picture, video quality, lights, detection, recording hours, alerts, clock, email, FTP and network services. Only what each device says it offers is shown, and ReoViewer checks that a change was kept
- Light and dark, or whatever the desktop uses
- The recorder's own detections (people, vehicles, animals, motion, doorbell) on the timeline and in a list
- Saves clips from one or more cameras into a named folder, always in Clear, without re-encoding, with optional notes
- Cuts: trim with the exact picture in view, split and remove parts, and switch between cameras or show them side by side, on a lane per camera. Saves every camera's originals without re-encoding, or one finished video. Works on a local copy of up to 30 minutes, and remembers the last cut
- Keeps the password in your desktop's keyring, and refuses to sign in if the recorder's certificate changes

## Not there yet

Zooming or blurring in cuts. Settings for detection zones, privacy masks, hours that differ by day, users, the recorder's address, disks, firmware and restarts. Two-way talk, pan/tilt, cloud (UID) connections, alerts, more than one recorder, and packages. Standalone cameras are untested.

## Build

Needs CMake, Ninja, a C++20 compiler, Qt 6, libmpv, FFmpeg, libsecret, libpulse and OpenSSL. On Fedora with RPM Fusion:

```bash
sudo dnf install cmake ninja-build gcc-c++ qt6-qtbase-devel mpv-devel ffmpeg-devel libsecret-devel pulseaudio-libs-devel openssl-devel
```

```bash
cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build
```

```bash
cmake --install build --prefix ~/.local
```

It uses Wayland, and X11 where there is no Wayland.

## Mouse and keys

| Do this | To |
|---|---|
| Scroll, drag on a picture | Zoom to the pointer, move around (`Esc` resets) |
| Click the timeline | Go to that time |
| Scroll, drag on the timeline | Zoom, move along |
| Shift+drag, or `I` and `O` | Pick a range |
| `S` | Save the range (or 30 s either side of now) |
| `Space`, arrows, `N`, `P`, `M` | Pause, 10 s steps, next/previous detection, sound |
| `B` | Detection boxes on or off |
| `T` | Camera names on the pictures on or off |
| `C` | Cut the range |
| `Ctrl+1` to `Ctrl+4` | Live, recordings, recorder, last cut |
| `Ctrl+,` | Settings |
| `F` or `F11`, `Esc` | Full screen (also a button on the live and recordings pages), back |

While cutting:

| Do this | To |
|---|---|
| Drag the yellow ends, or `I` and `O` | Set where it starts and ends |
| `S`, then `Delete` | Split here, remove the chosen part (click its scissors to bring it back) |
| Click a part in a lane | Show that camera there, or all in the top lane |
| `J` `K` `L`, `,` `.` | Back, stop, play (again for faster); one picture back or forward |
| Scroll, Shift+scroll on the lanes | Zoom, move along |
| `Ctrl+Z`, `Ctrl+Shift+Z` | Undo, redo |

## Tests

`ctest` covers parsing, encryption and the timeline. `reoviewer --self-test DIR 2025-03-12T14:00:00` drives the real app against your recorder and leaves screenshots in `DIR`. Add `live`, `recordings`, `split`, `cut`, `look` or `save` to run one part. Go easy on it: many quick starts can use up a recorder's playback places. Add `-DREOVIEWER_SANITIZE=ON` for memory checks.

## Thanks

[reolink_aio](https://github.com/starkillerOG/reolink_aio) (MIT) documented the native protocol in code. See `THIRD_PARTY.md`.
