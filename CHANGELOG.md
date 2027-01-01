# Changelog

Every version lists what was **added**, **changed**, **fixed** or **removed**, and anything about **security**.

## 0.48.3 (2027-01-01)

### Changed

- If a recorder's clock is wrong, recent alerts, the timeline below live video and the Recording button of an alert now go by that clock, so they show the right moment. Alerts of several recorders are in the order they happened. ReoStation checks the clocks once an hour, and when you change them in the settings

### Fixed

- With several devices, one that was switched off could keep the others from connecting for 15 seconds or more
- Reports of a problem could contain the names of cameras that couldn't be reached at that moment, of camera groups and of saved clips

## 0.48.2 (2026-12-31)

### Changed

- The log says when the window stood still for more than three seconds

### Fixed

- With several cameras, the window could stop answering for seconds when the layout or its size changed, above all on slower computers
- On Ubuntu and other GNOME desktops, the window couldn't be moved after ReoStation had started in full screen: its title was hidden under the bar at the top

## 0.48.1 (2026-12-31)

### Changed

- When ReoStation has been minimized or out of sight for a minute, live video pauses, and starts again once you can see it. A camera with its sound on keeps playing, so you can go on listening
- A recording keeps up to 40 MB of video in memory for each camera, instead of 150 MB
- The video editor frees its memory 10 minutes after you leave it. Your cut and its undo steps are kept
- If ReoStation starts when you sign in, it also starts again by itself after a crash. This works from your next sign-in, on Ubuntu, Debian and other systems with systemd, but not with the Flatpak
- Saving a cut takes a little less memory
- The log says once an hour how much memory ReoStation uses

### Fixed

- On Ubuntu and Debian, live video slowly used up the computer's memory, until the system closed ReoStation after a day or two
- The sound of a camera broke up while the window was minimized
- Saved event pictures could take up more than the 500 MB they're meant to
- A long day with many alerts slowed down the list beside live video

## 0.48.0 (2026-12-30)

### Added

- *By camera* on the Events page puts the events of each camera together: in sections, or with a column or a row for each camera
- Drag the name of a camera to change the order there. ReoStation remembers the layout and the order

### Changed

- Filter buttons on the Events and Recordings pages show more clearly whether they are on, above all in light mode

### Fixed

- The date on the Events page could be cut off after going back from several days to one

## 0.47.0 (2026-12-29)

### Added

- Contact by email, without a GitHub account: the address is on the About page, and *Report a problem* can start an email

### Changed

- Events in two columns: opening one only moves what is below it in the same column
- The About page links to the new website, reostation.com
- New pictures in the help

## 0.46.0 (2026-12-29)

### Added

- Save the last 30 seconds to 15 minutes of a camera, with a button in live view
- *Copy to other cameras…* in a camera's settings. Select the settings and the cameras; cameras that can't take a setting say so
- Small pictures above the timeline, in recordings and in live view, of what the camera saw where the pointer is. A small arrow opens a whole row of them

### Changed

- *Last cut* is now the *Video editor*, and always in the sidebar. A cut you haven't touched for a day no longer opens by itself: resume or discard it there
- Events use the whole page, in two columns. The player opens when you click one, and closes with `Esc`
- The calendar and detections beside recordings can be hidden, like the other sidebars. The date below the picture opens a calendar, too
- With the row of pictures open, they load before the detections
- If a clip can't be saved, ReoStation says whether nothing was recorded or the recorder is busy. With several cameras, the others are still saved

### Fixed

- A rare crash when you left a page while its video was still loading

## 0.45.0 (2026-12-29)

### Added

- ReoStation for Windows, with an installer. It's new and has only been tried in a virtual machine so far
- *Fit to…* in the layout editor arranges your cameras for your screen, your window or a common shape such as 16:9

### Changed

- A new custom layout gets the shape of your screen, so it fills it in full screen
- *Keep video proportions* is on again each time you customize a layout

### Fixed

- The gap between one large upright camera and the smaller ones

## 0.44.1 (2026-12-28)

### Added

- Help on how updates arrive, and what to do if they don't

## 0.44.0 (2026-12-28)

### Added

- New versions come with your system's other updates, on Ubuntu, Debian and with the Flatpak. You can turn that off

### Changed

- The Flatpak installs from our own repository. If you have an earlier one, switch once with two commands; your settings stay

## 0.43.0 (2026-12-28)

### Added

- Pinch with two fingers on a touchpad to zoom into the picture
- Settings for grouped alerts: turn grouping off, choose which kinds are grouped, and how long a break starts a new row. Under *Advanced*, each camera can have its own choices
- *Group repeated alerts* in the camera menu beside live video and on the Events page, to see every alert for a moment
- Save all sightings of a grouped row as one clip
- New pictures in the help

### Fixed

- Slow two-finger scrolling on a touchpad could fail to start zooming

## 0.42.0 (2026-12-28)

### Added

- One row for a whole visit, beside live video and on the Events page. When a camera keeps seeing the same kind of activity, like the dogs in the yard, that's one row instead of dozens. Open it to see each sighting

## 0.41.0 (2026-12-28)

### Added

- The screen stays on and doesn't lock while live video or a playing recording is in full screen
- Delete your own layout with a button right next to the layout list

### Fixed

- *Hold to talk* no longer shows on cameras without two-way audio

## 0.40.1 (2026-12-27)

### Added

- Help for false alerts that keep coming from the same spot

### Changed

- The buttons that show and hide the sidebars say that a right-click swaps them
- The theme button shows a moon while ReoStation is dark and a sun while it's light, also when it matches your system
- New pictures in the help

## 0.40.0 (2026-12-27)

### Changed

- In Fluent, the live pictures of all cameras come over one connection to the recorder instead of one for each camera. They appear sooner, and the recorder has more room for other apps. If that fails, ReoStation switches to RTSP by itself, and back once it works again
- After a network problem, live video comes back faster, and the last pictures stay on screen until then

## 0.39.0 (2026-12-27)

### Added

- See the events of several days at once: in the calendar, `Ctrl`+click adds a day and `Shift`+click takes a range, up to 14 days

### Fixed

- Events from the last minutes before midnight could be missing if the page stayed open

## 0.38.0 (2026-12-27)

### Added

- Camera groups on the Recordings page: pick cameras or a group below the picture, or save what's on screen as a group

### Fixed

- If the recorder can't play that many recordings at once, the cameras that don't fit say so. Before, they could wrongly say that there's no recording

## 0.37.0 (2026-12-27)

### Added

- Swap the sidebars, in the settings or with a right-click on one of them

### Changed

- Recent alerts are a sidebar of full height now, with a handle at the window's edge like the other one instead of a button above the video. Full screen remembers separately whether they're open
- Help opens on the side opposite the navigation, in the place of the recent alerts while it's open

### Fixed

- Sidebars are dark in full screen with the light theme, too

## 0.36.0 (2026-12-27)

### Changed

- Recent alerts: the menu has the full width and says *Cameras on screen*. Close the list with the button above the video or with `E`
- Code from others is only merged after its author has signed a contributor agreement. See CONTRIBUTING.md

### Fixed

- Saving a motion zone no longer changes the zones for people, vehicles and animals. Some recorders copied it to all of them. If you've saved a motion zone before, check the other three
- The .deb package brings Intel's video driver on Ubuntu, too

## 0.35.0 (2026-12-27)

### Added

- Recent alerts: choose whose alerts you see. Pick the cameras on screen, all cameras, single ones or a group

### Changed

- Recent alerts: one menu for alert types and cameras instead of four buttons, so more alerts fit. Colored lights on it show which types are on
- This list is sorted by what was added, changed or fixed

## 0.34.0 (2026-12-27)

### Added

- Recent alerts beside live video, with the best picture of each. Filter by people, vehicles, animals and motion, and click one to play it on the Events page
- ReoStation tells you when a device's clock is wrong
- Links to GitHub and Ko-fi on the About page

### Changed

- The .deb package brings the drivers that let the graphics chip decode video

### Fixed

- ReoStation no longer freezes for seconds when a device can't be reached
- Live video no longer stands still after a camera reconnects
- The window no longer grows when you open a camera

## 0.33.0 (2026-12-27)

### Fixed

- Leaving locked settings without entering the PIN no longer crashes ReoStation
- After midnight, the calendars in Recordings and Events offer the new day without a restart, and the Events page moves on to it when you come back
- Switching days quickly no longer shows a day's detections on another day
- Turning on detection boxes in live view no longer starts a hidden recording
- If a new cut finds no recordings, your last one is available again right away
- Closing the window asks about unsaved device settings, also without the tray
- Clips from two cameras with the same name no longer replace each other
- Quitting while a device is slow to answer can no longer crash

### Security

- ReoStation always connects to your devices directly, never through a proxy

## 0.32.0 (2026-12-27)

### Added

- A .deb package for Ubuntu 26.04 and newer, and for Debian 13

### Fixed

- Video is drawn correctly on computers without a graphics driver, such as virtual machines
- The arrows in the calendars are visible on every desktop

## 0.31.0 (2026-12-27)

### Added

- Camera groups: save the cameras you picked on the Events page as a group, such as "Front of house", and show only those cameras there or in live view with one click

## 0.30.0 (2026-12-27)

### Added

- Open in full screen, for a computer that only shows cameras: a setting, or `reostation --full-screen`. It waits for the recorder without asking questions, and can start when you sign in

## 0.29.0 (2026-12-27)

### Added

- Help in the app: press F1 or click *?* for a panel about the screen you're on, or open the searchable Help page with every topic

### Changed

- The recorder page says *Address*, since a name such as `recorder.local` works, too

## 0.28.0 (2026-12-27)

### Added

- Errors are now kept in a log file, `~/.local/state/reostation/reostation.log`, so they survive a crash. It holds no passwords and stays under 2 MB. View it from the About page
- After a crash, the problem report also says what happened before it
- ReoStation tells you when it can't save your settings

## 0.27.0 (2026-12-27)

### Changed

- ReoViewer is now called ReoStation, with a new icon. It does a lot more than view

## 0.26.0 (2026-12-27)

### Added

- The calendars on the Events and Recordings pages show a dot under days with recordings and dim the others
- ReoViewer can be built as a Flatpak. Start at sign-in, the single window, crash notes and update advice work inside its sandbox

### Changed

- README: a new demo and a gallery of pictures

## 0.25.1 (2026-12-27)

### Changed

- ReoViewer is now under the GNU General Public License, version 3 or later

## 0.25.0 (2026-12-27)

### Added

- Check for a new version of ReoViewer on the About page, or once a day if you turn that on in the settings. It tells you how to update and never installs anything

## 0.24.0 (2026-12-27)

### Added

- Events: choose any number of cameras from a checklist, or with the buttons in the sidebar. ReoViewer remembers your choice

## 0.23.1 (2026-12-27)

### Changed

- Events: an empty list now says which filters are hiding events

## 0.23.0 (2026-12-27)

### Added

- Restart a single camera. If the recorder can't do it, ReoViewer contacts the camera directly, after checking that it's the right one

### Changed

- Clearer wording throughout the app

### Fixed

- Quitting ReoViewer and starting it again within seconds could crash it and leave no window
- A picture saved right after opening a recording could be missing the time in its name

## 0.22.0 (2026-12-26)

### Added

- Alerts have a picture, and open the recording once the event is over
- Cameras in separate windows, a timeline below the open camera, a default zoom and a volume for each camera
- Play a doorbell's recorded messages
- Return to all cameras after no activity
- Find Reolink devices on the network
- Buttons for all floodlights and all sirens

### Changed

- Battery cameras play only on a click, and Duo 3 video is upright

### Fixed

- An alert right after closing the window to the tray could get lost

### Security

- Devices that only offer outdated encryption are refused

## 0.20.0 (2026-12-26)

### Added

- Pictures of what's on screen, floodlight and siren buttons, start when you sign in, and alerts for offline devices

### Fixed

- Many fixes from three reviews

### Security

- A wrong password is tried only once, so you don't get locked out

## 0.19.0 (2026-12-26)

### Added

- Events page, alerts and the tray, detection zones and privacy masks, Follow, pages, zoom in cuts
- Several recorders, cameras without a recorder, a second lens, problem reports

## 0.8.0 (2026-12-25)

### Added

- Pan, tilt and zoom, with saved positions, patrols and speed

## 0.7.0 (2026-12-25)

### Added

- Talk through a camera, an alert when someone rings the doorbell, and a new icon

## 0.6.0 (2026-12-25)

### Changed

- New name: ReoViewer. The versions before were called Porchlight

## 0.5.2 (2026-12-25)

### Changed

- The detection boxes button stays in sight with several cameras on screen

## 0.5.1 (2026-12-25)

### Added

- Drag a camera's name to where you want it, an optional PIN for the settings, and an About page

## 0.4.0 (2026-12-25)

### Added

- Settings for ReoStation, the recorder and each camera

## 0.3.4 (2026-12-25)

### Added

- A full-screen button, and a switch for camera names

## 0.3.2 (2026-12-25)

### Changed

- Layouts can be saved without typing a name, and *Last cut* leads back to a cut

## 0.3.0 (2026-12-25)

### Added

- Several cameras side by side in recordings, detection boxes, a recorder page, and light and dark themes
- Cutting: trim, split, remove and switch cameras, then save one video

## 0.1.0 (2026-12-25)

### Added

- The first beta: live view with layouts and sound, recordings with detections, zoom, and saving clips
