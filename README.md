# Porchlight

A native Linux viewer for Reolink recorders: watch your cameras, look back, and save clips. C++, Qt 6 and libmpv. No Electron, no cloud, no account.

**Status: early beta.** Tested against one recorder (RLN36) on Fedora with KDE. Porchlight only reads from the recorder; it changes no settings.

Not affiliated with Reolink.

## What it does

- Live view with sound, one camera at a time; double-click a camera to fill the page
- Layouts: fitted to each camera's shape, even grid, one large, two large, or your own with every camera's size and position set by hand
- Open one camera for Clear (full quality) or Fluent (lighter) video, and scroll to zoom, drag to look around. Several cameras together always use Fluent
- Recordings by day, on a timeline you can zoom, with sound and 0.25x to 16x speed
- The recorder's own detections (people, vehicles, animals, motion, doorbell) on the timeline and in a list
- Saves clips from one or more cameras into a named folder, in original quality without re-encoding, with optional notes
- Keeps the password in your desktop's keyring, and refuses to sign in if the recorder's certificate changes

## Not there yet

Two-way talk, camera settings, pan/tilt, cloud (UID) connections, alerts, more than one recorder, and packages. Standalone cameras are untested.

## Build

Needs CMake, Ninja, a C++20 compiler, Qt 6, libmpv, FFmpeg, libsecret and OpenSSL. On Fedora with RPM Fusion:

```bash
sudo dnf install cmake ninja-build gcc-c++ qt6-qtbase-devel mpv-devel ffmpeg-devel libsecret-devel openssl-devel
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
| `F` | Full screen |

## Tests

`ctest` covers parsing, encryption and the timeline. `porchlight --self-test DIR 2025-03-12T14:00:00` drives the real app against your recorder and leaves screenshots in `DIR`. Add `-DPORCHLIGHT_SANITIZE=ON` for memory checks.

## Thanks

[reolink_aio](https://github.com/starkillerOG/reolink_aio) (MIT) documented the native protocol in code. See `THIRD_PARTY.md`.
