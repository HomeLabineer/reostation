# Changelog

## 0.34.0 (2026-12-27)

- Recent alerts beside live video, with the best picture of each. Filter by people, vehicles, animals and motion, and click one to play it on the Events page
- ReoStation no longer freezes for seconds when a device can't be reached
- ReoStation tells you when a device's clock is wrong
- Live video no longer stands still after a camera reconnects
- The window no longer grows when you open a camera
- The .deb package brings the drivers that let the graphics chip decode video
- Links to GitHub and Ko-fi on the About page

## 0.33.0 (2026-12-27)

- Leaving locked settings without entering the PIN no longer crashes ReoStation
- After midnight, the calendars in Recordings and Events offer the new day without a restart, and the Events page moves on to it when you come back
- Switching days quickly no longer shows a day's detections on another day
- Turning on detection boxes in live view no longer starts a hidden recording
- If a new cut finds no recordings, your last one is available again right away
- Closing the window asks about unsaved device settings, also without the tray
- Clips from two cameras with the same name no longer replace each other
- ReoStation always connects to your devices directly, never through a proxy
- Quitting while a device is slow to answer can no longer crash

## 0.32.0 (2026-12-27)

- A .deb package for Ubuntu 26.04 and newer, and for Debian 13
- Video is drawn correctly on computers without a graphics driver, such as virtual machines
- The arrows in the calendars are visible on every desktop

## 0.31.0 (2026-12-27)

- Camera groups: save the cameras you picked on the Events page as a group, such as "Front of house", and show only those cameras there or in live view with one click

## 0.30.0 (2026-12-27)

- Open in full screen, for a computer that only shows cameras: a setting, or `reostation --full-screen`. It waits for the recorder without asking questions, and can start when you sign in

## 0.29.0 (2026-12-27)

- Help in the app: press F1 or click *?* for a panel about the screen you're on, or open the searchable Help page with every topic
- The recorder page says *Address*, since a name such as `recorder.local` works, too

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

## 0.8.0 (2026-12-25)

- Pan, tilt and zoom, with saved positions, patrols and speed

## 0.7.0 (2026-12-25)

- Talk through a camera, an alert when someone rings the doorbell, and a new icon

## 0.6.0 (2026-12-25)

- New name: ReoViewer. The versions before were called Porchlight

## 0.5.2 (2026-12-25)

- The detection boxes button stays in sight with several cameras on screen

## 0.5.1 (2026-12-25)

- Drag a camera's name to where you want it, an optional PIN for the settings, and an About page

## 0.4.0 (2026-12-25)

- Settings for ReoStation, the recorder and each camera

## 0.3.4 (2026-12-25)

- A full-screen button, and a switch for camera names

## 0.3.2 (2026-12-25)

- Layouts can be saved without typing a name, and *Last cut* leads back to a cut

## 0.3.0 (2026-12-25)

- Several cameras side by side in recordings, detection boxes, a recorder page, and light and dark themes
- Cutting: trim, split, remove and switch cameras, then save one video

## 0.1.0 (2026-12-25)

- The first beta: live view with layouts and sound, recordings with detections, zoom, and saving clips
