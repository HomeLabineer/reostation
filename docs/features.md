# Features and known limits

The long list. It will move to the docs website later.

## Live

- Layouts: fit to video proportions, an even grid, one or two large views, pages, or your own with every camera's size and position. Labels can be moved, too.
- **Follow** puts the camera with activity into the largest view. The doorbell comes first, then people, vehicles, animals and motion.
- One camera can play in Clear (full quality) or Fluent (uses less bandwidth). Several cameras together always play in Fluent.
- Live video comes over Reolink's own protocol. In Fluent, all cameras of a recorder share one connection; Clear has one of its own. RTSP is still used for a second lens, and steps in for Fluent as long as the other way fails.
- When the network drops, the last pictures stay on screen, and live video comes back by itself.
- Zoom in with the mouse wheel or by pinching on a touchpad, and save that zoom as a camera's default view.
- Open cameras in separate windows, as many as you like.
- **Recent alerts** beside the video: the latest alerts with their best picture, from the cameras on screen or from cameras and groups you choose, filtered by people, vehicles, animals and motion. Click one to play it on the Events page. When a camera keeps seeing the same kind of activity, that is one alert, which opens to show each one. You can choose the kinds, also for each camera, and the length of the break, or turn it off. All of it can be saved as one clip. Off until you turn it on.
- Swap the navigation and the recent alerts with a right-click on either sidebar or its arrow.
- Show the last four hours below an open camera. Click a moment to open its recording.
- Listen to one camera at a time, with a separate volume for each camera if you want one.
- Save the last 30 seconds to 15 minutes of an open camera, from what the recorder recorded.
- Hold to talk, for up to two minutes at a time, or play one of the doorbell's recorded messages.
- Turn on one floodlight or all of them, and sound one siren or all of them. ReoStation asks first, and can require your PIN. Each button can be turned off.
- Return to all cameras after no activity.
- PTZ: move, zoom, focus, saved positions, patrols, a home position and tracking. A second lens shows up as its own camera.
- Battery cameras play only when you click them, for three minutes at a time.

## Recordings, events and clips

- A timeline for each day with the recorder's own detections, at 0.25x to 16x speed.
- Small pictures above the timeline, here and in live view, show what was recorded where the pointer is. A whole row of them can be opened, as many as fit, each above its time. They are kept with those of events.
- Several cameras side by side, in sync, with sound from all of them or only some. How many play at once depends on the recorder; those that don't fit say so.
- Boxes around people, vehicles and animals, for a single camera in Clear.
- Events of one day or of up to 14 at once: pick more in the calendar with `Ctrl` or `Shift`, and each day gets a heading.
- Events from all cameras or only the ones you pick; the choice is remembered. **By camera** puts those of each camera together: in sections, or with a column or a row for each. Drag the cameras into the order you like.
- Camera groups, such as "Front of house": save the cameras you picked on the Events or Recordings page, then show only them there or in live view with one click. A group can have cameras of several recorders.
- Events with a start, best and end picture, or one for every second. The pictures are kept in `~/.cache/reostation/events`, or `%LOCALAPPDATA%\reostation\cache\events` on Windows, 500 MB at most.
- Clips are always saved in Clear, exactly as recorded, with optional notes.
- Cuts of up to 30 minutes: split, remove parts, zoom, switch cameras or show them side by side. Save each camera's original parts, or one finished video. Your last cut is kept until you start another one or discard it.
- Pictures of anything on screen, in full quality.

## Alerts

- Off until you turn them on. Choose what each camera alerts you to, and set quiet hours.
- A click within 30 seconds shows the camera live, later it opens the recording. The alert has buttons for both.
- Minimized or out of sight, live video pauses after a minute. A camera with its sound on keeps playing.
- Runs in the tray without loading video, and can start when you sign in. GNOME needs the AppIndicator extension for the tray.
- Tells you when a camera or recorder goes offline and when it's back.

## A screen that only shows cameras

- Under Settings > ReoStation, turn on *Start ReoStation when I sign in* and *Open in full screen*. ReoStation then comes up with your last layout and keeps trying until the recorder answers.
- `reostation --full-screen` does it once. `Esc` or `F` leaves full screen.
- The screen stays on and doesn't lock while live video or a playing recording is in full screen. Otherwise your desktop's own power settings decide.

## Settings

- Names, picture, video quality, lights, detection, recording and alert hours, clock, email, FTP and network. You only see what your device offers, and ReoStation checks that each change was kept.
- Copy settings from one camera to others. Cameras that can't take one say so, and each change is checked.
- Detection zones and privacy masks, drawn on the camera's picture.
- Users, disks, firmware, network address and restart. A single camera on a recorder can be restarted, too.
- An optional PIN for the settings.

## Devices

- Several recorders together, and cameras without one, with the recordings on their memory card.
- ReoStation tells you once if a device's clock is more than 30 seconds off from your computer's, since recordings and events carry the device's time. Recent alerts, the timeline below live video and the Recording button of an alert still find the right moment. It never sets the clock itself.
- If a device's certificate changes, ReoStation refuses to sign in until you say it's fine. It also refuses devices that only offer outdated encryption.
- That check covers ReoStation's web connection to the device. Video arrives over Reolink's other connections, which have no certificate, so only use ReoStation on a network you trust.

## Updates

- Check for a new version by hand on the About page, or once a day. The daily check is off until you turn it on in the settings.
- ReoStation only tells you, with the command that fits how you installed it. It never downloads or installs anything itself.
- On Linux, new versions come with your system's other updates. The .deb adds a signed update source for that, and so does the Flatpak.
- To turn that off on Ubuntu or Debian, change `Enabled: yes` to `no` in `/etc/apt/sources.list.d/reostation.sources`, or delete the file. With the Flatpak, run `flatpak mask io.github.homelabineer.ReoStation`.
- To say no before you install the .deb, run `echo path-exclude=/etc/apt/sources.list.d/reostation.sources | sudo tee /etc/dpkg/dpkg.cfg.d/no-reostation-source` first.
- After an upgrade to a new Ubuntu version, the source is off, like all sources that aren't Ubuntu's own. Change `no` back to `yes`.
- On Windows, open the setup file of the new version. `reostation-…-windows-setup.exe /S` installs without asking anything.

## Help

- Press `F1` or click *?* for a panel about the screen you're on. It opens opposite the navigation, stays open while you work and follows you to other pages.
- The Help page has every topic and a search. The same text is in [docs/help](help/README.md).

## When something goes wrong

- *Report a problem* on the About page writes a report you can read and then send by email or paste into an issue. It leaves out names, addresses and passwords.
- Errors go into `~/.local/state/reostation/reostation.log`, or inside `~/.var/app/io.github.homelabineer.ReoStation` with the Flatpak. On Windows it's `%LOCALAPPDATA%\reostation\reostation.log`. The log never holds passwords, but may name cameras and addresses. It stays on your computer and under 2 MB.

## Known limits

- No connection by Reolink ID (UID). Away from home, connect to your own network in a secure way first, such as a VPN, a tailnet (Tailscale and the like) or a proxy or tunnel that passes on ports 9000 and 443, and 554 for cameras that need RTSP. Don't open the recorder's ports to the internet.
- Battery cameras only work through a recorder or a hub.
- Passwords can't be changed here. Use the Reolink app.
- On Windows, alerts have no picture and no buttons. A click opens the camera live, or the recording if the alert is older. The setup file isn't signed yet, so Windows warns about it.
- Uninstalling on Windows leaves your settings in `%APPDATA%\reostation` and `%LOCALAPPDATA%\reostation`, and your password in Credential Manager.
