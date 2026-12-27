# Changelog

## Unreleased

- A .deb package for Ubuntu 26.04 and newer, and for Debian 13
- Video is drawn correctly on computers without a graphics driver, such as virtual machines
- The arrows in the calendars are visible on every desktop

## 0.28.0 (2026-12-27)

- Errors are now kept in a log file, `~/.local/state/reostation/reostation.log`, so they survive a crash. It holds no passwords and stays under 2 MB. View it from the About page
- After a crash, the problem report also says what happened before it
- ReoStation tells you when it can't save your settings

## 0.27.0 (2026-12-27)

- ReoViewer is now called ReoStation, with a new icon. It does a lot more than view

## 0.26.0 (2026-12-27)

- The calendars on the Events and Recordings pages show a dot under days with recordings and dim the others
- ReoViewer can be built as a Flatpak. Start at sign-in, the single window, crash notes and update advice work inside its sandbox
- README: a new demo and a gallery of pictures

## 0.25.1 (2026-12-27)

- ReoViewer is now under the GNU General Public License, version 3 or later

## 0.25.0 (2026-12-27)

- Check for a new version of ReoViewer on the About page, or once a day if you turn that on in the settings. It tells you how to update and never installs anything

## 0.24.0 (2026-12-27)

- Events: choose any number of cameras from a checklist, or with the buttons in the sidebar. ReoViewer remembers your choice

## 0.23.1 (2026-12-27)

- Events: an empty list now says which filters are hiding events

## 0.23.0 (2026-12-27)

- Restart a single camera. If the recorder can't do it, ReoViewer contacts the camera directly, after checking that it's the right one
- Clearer wording throughout the app
- Fixed: quitting ReoViewer and starting it again within seconds could crash it and leave no window
- Fixed: a picture saved right after opening a recording could be missing the time in its name

## 0.22.0 (2026-12-26)

- Alerts have a picture, and open the recording once the event is over
- Cameras in separate windows, a timeline below the open camera, a default zoom and a volume for each camera
- Play a doorbell's recorded messages
- Return to all cameras after no activity
- Find Reolink devices on the network
- Battery cameras play only on a click, Duo 3 video is upright, and devices with outdated encryption are refused
- Buttons for all floodlights and all sirens
- Fixed: an alert right after closing the window to the tray could get lost

## 0.20.0 (2026-12-26)

- Pictures of what's on screen, floodlight and siren buttons, start when you sign in, and alerts for offline devices
- A wrong password is tried only once, so you don't get locked out
- Many fixes from three reviews

## 0.19.0 (2026-12-26)

- Events page, alerts and the tray, detection zones and privacy masks, Follow, pages, zoom in cuts
- Several recorders, cameras without a recorder, a second lens, problem reports

## 0.1.0 to 0.8.0 (2026-12-24 to 2026-12-25)

- The first beta, under the name Porchlight until 0.6.0: live view, recordings, clips, cutting, layouts, settings, talk and PTZ
