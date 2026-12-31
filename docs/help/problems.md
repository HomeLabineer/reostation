# Problems and fixes

What to try when something doesn't work.

## Common problems

- **Can't connect?** Check that the recorder is on and that its address hasn't changed. Your router may give it a new one after a restart. To enter it, open **Settings**, choose **ReoStation**, and click **Change…** next to the device.
- **The password is rejected?** Click **Enter password…** in the message at the bottom of the window. If it's gone, open **Settings**, choose **ReoStation**, and click **Change…** next to the device. ReoStation stops trying after a rejection, so you don't get locked out.
- **The pictures stand still, or a camera has none?** Wait a moment. When the connection drops, the last pictures stay, and ReoStation reconnects by itself. If that doesn't help, see [Restart a camera](camera-settings.md).

<!-- more -->

## Connecting

- **The security certificate has changed?** That's expected after you reset or replace a device. If you did, check **I reset or replaced this device and trust its new certificate** and connect again. If you didn't, something else may be answering at that address, so don't continue. If you don't see that box, click **Change…** next to the device in **Settings**, enter its password and click **Connect**.
- **It only supports outdated encryption?** The device's firmware is very old. Update it in the Reolink app or from reolink.com, then try again.
- **Too many people or programs signed in?** Close one of them, or wait. Old ones can take up to an hour to expire.
- **It works at home but not elsewhere?** ReoStation needs to reach your home network. See the end of [Connect your recorder](connect.md).

## Watching

- **Several cameras look blurry?** Together they always play in Fluent. Open one camera and choose **Clear**.
- **The detection boxes button is gray?** Boxes need a single camera, so open one first.
- **No sound?** Rest the pointer on the camera and click its speaker. If the speaker is gray, that camera has no sound.
- **The video starts over when you open the window?** It pauses when the window has been minimized or out of sight for a minute. A camera you're listening to keeps playing.
- **Nobody hears you?** Check that your microphone is connected and chosen in your system's sound settings.

## Recordings and events

- **No recording at this time?** The camera may only record when something moves. The timeline shows where there is video.
- **The times are off?** ReoStation shows the times your recorder writes down, and tells you if its clock doesn't match this computer. Open **Settings**, choose **Recorder** or your recorder's name, and look under **Clock**: turn on **Set the clock automatically**, and check the time zone and daylight saving time. Older recordings keep their time.
- **An event is missing?** Turn on more filters at the top of the Events page, above all **Motion**.
- **A clip is shorter than you selected?** The recorder sent less video, probably because there's a gap in the recording.

## Alerts

- **No alerts?** While you're using ReoStation, alerts appear inside its window, and not for cameras you're already watching. Otherwise, check that ReoStation is running, that alerts are on, that it isn't quiet hours, and that your system allows notifications.
- **No tray icon on GNOME?** Install the AppIndicator extension.

## Updates

- **How do I get a new version?** On Ubuntu, Debian and with the Flatpak, it comes with your system's other updates. Restart ReoStation afterwards. On Windows, download the new setup file, quit ReoStation with `Ctrl+Q` and open the file. The About page shows which version you have.
- **Nothing comes?** Click **Check for updates** on the About page. If there's a new version, it shows how to get it. Did you install ReoStation before version 0.44? Then install the latest one by hand once.
- **Windows warns about the setup file?** ReoStation isn't signed yet. Click **More info**, then **Run anyway**. Only open files from ReoStation's own page on GitHub.
- **After an upgrade to a new Ubuntu version,** ReoStation's updates are off. Open `/etc/apt/sources.list.d/reostation.sources` as an administrator and change `Enabled: no` to `yes`.

## Still stuck?

1. Open the About page with the button at the bottom of the sidebar.
2. Click **Report a problem…**. The report leaves out names, addresses and passwords.
3. Read it, then click **Copy and write email**. If you have a GitHub account, you can click **Copy and open GitHub** instead.
4. Paste the report into the email or the form, and say what happened.

Our address is hello@homelabineer.com. Anyone can read what you post on GitHub.

The About page also has **View log…**, which shows the errors ReoStation wrote down. That log can contain camera names and addresses, so share the report instead.
