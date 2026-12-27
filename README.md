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
- Events: what the cameras recognised on a day, each with three pictures zoomed in on it, or one for every second, and a player beside them. The pictures are kept in `~/.cache/reoviewer/events` (500 MB at most)
- Labels with name, date and time on the pictures. They are only on your screen; the settings tell how that differs from what the cameras write into the picture themselves, and which of them already do
- Pages: spread the cameras over several pages, from the layout list or in a layout of your own, and turn them by hand or every few seconds
- The recorder's users, disks, firmware, restart and network address, and a doorbell's automatic answer
- Recording and alert hours, also different ones for each day of the week
- Detection zones and privacy masks, drawn on the camera's picture in its settings
- Several recorders at once, with their cameras side by side in live views, layouts, recordings, events and cuts. One that is off is tried again until it answers
- Cameras without a recorder, by their own address, with the recordings on their memory card. If a camera's web access is still off, ReoViewer offers to turn it on
- A report for bug reports, without names, addresses and passwords, to read before it goes anywhere (About, or `reoviewer --diagnostics`)
- One camera in a window of its own (W), as many as you like
- The last hours of the open camera on a timeline below it; a click opens the recording
- A camera can open zoomed in on the spot that matters, and ReoViewer can go back to all cameras when nobody has touched it for a while
- A volume for each camera, if you want one apart from the system's
- Plays a doorbell's recorded messages on demand
- Finds Reolink devices on your network when you add one. No password is sent for that
- Battery cameras only play when you click them, for three minutes at a time, so watching doesn't empty them
- PTZ cameras: turn, zoom, focus, saved positions, patrols, a home position and tracking. A second lens is shown as a camera of its own (not tried on real PTZ cameras yet)
- Pictures of what you see, live or recorded, in full quality
- Buttons for a camera's light and siren, and for all floodlights or all sirens at once, with a choice of which cameras take part. They ask first, can be turned off and can want a PIN
- Tells when a camera or recorder goes offline and when it is back; can start with the desktop, in the tray
- Follow: the large picture of a layout goes to whichever camera sees something. Someone at the door comes first, then people, vehicles, animals and plain motion
- Alerts from your desktop when a camera sees a person, vehicle, animal or any motion, chosen per camera, with quiet hours and a small picture. A click shows it live, or once it is over, its recording. Off until you turn them on in the settings
- Can keep running in the tray for alerts, without loading any video. Starting ReoViewer again brings its window back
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

Connecting by Reolink ID (UID), blurring in cuts, changing passwords, and packages. Battery cameras only work through a recorder or hub. PTZ cameras, second lenses, battery cameras, the Duo 3 and cameras without a recorder have only been tried on a pretend one.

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
| `Page Up`, `Page Down` | On the live page: the page before, the next page |
| `Ctrl+P` | Save a picture of what is on screen |
| `A` | On the live page: follow the camera that sees something |
| `W` | The open camera in a window of its own (`Ctrl+W` closes that) |
| `T`, `D` | Camera names, date and time on the pictures on or off |
| `C` | Cut the range |
| `Ctrl+1` to `Ctrl+4` | Live, recordings, recorder, last cut |
| `Ctrl+5` | Events. `Up` and `Down` play the next one, `Right` and `Left` open and close a row, `Space` pauses, `R` opens it in Recordings, `S` saves it |
| `Ctrl+,` | Settings |
| `Ctrl+Q` | Quit, also when closing the window only hides it |
| `Ctrl`+`B` | Hide or show the sidebar. A window and full screen each remember their own |
| `F` or `F11`, `Esc` | Full screen (also a button on the live and recordings pages), back |

While cutting:

| Do this | To |
|---|---|
| Drag the yellow ends, or `I` and `O` | Set where it starts and ends |
| `S`, then `Delete` | Split here, remove the chosen part (click its scissors to bring it back) |
| Click a part in a lane | Show that camera there, or all in the top lane |
| `J` `K` `L`, `,` `.` | Back, stop, play (again for faster); one picture back or forward |
| Scroll, Shift+scroll on the lanes | Zoom, move along |
| `Z`, mouse wheel | Zoom this part of the video; drag the picture to the right spot |
| `Ctrl+Z`, `Ctrl+Shift+Z` | Undo, redo |

## Tests

`ctest` covers parsing, encryption and the timeline. `reoviewer --self-test DIR 2025-03-12T14:00:00` drives the real app against your recorder and leaves screenshots in `DIR`. Add `live`, `pages`, `recordings`, `events`, `follow`, `alerts`, `zones`, `care`, `two`, `split`, `fold`, `cut`, `look`, `buttons`, `extras`, `side`, `old` or `save` to run one part. Go easy on it: many quick starts can use up a recorder's playback places. Tests run through its `try.sh` open no window, unless `SHOW=1` is set. `tools/pretend-recorder/` is a recorder to try all this on without real cameras, and `desktop.py` in there stands in for the desktop's notifications, which `alerts` needs. `zones` and `care` change settings, so they run only against the pretend recorder, and `buttons`, `guard` and `certificate` try the light, siren and PIN, and what goes wrong sooner or later. `two` wants `RECORDERS=2`, which makes `try.sh` start a second one. `single` wants `SINGLE=3`, a camera on its own. Add `-DREOVIEWER_SANITIZE=ON` for memory checks.

## Thanks

[reolink_aio](https://github.com/starkillerOG/reolink_aio) (MIT) documented the native protocol in code. See `THIRD_PARTY.md`.
