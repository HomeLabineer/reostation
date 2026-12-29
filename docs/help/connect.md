# Connect your recorder

Add your recorder once, and all its cameras show up on their own.

## How it works

1. Open **Settings**, choose **ReoStation** at the top of the list, then click **Add recorder or camera…**. The first time, ReoStation asks for this by itself.
2. Enter the recorder's address, or click **Find…** and pick it from the list. The list shows addresses, not names.
3. Enter the username and password of the recorder itself. The username is usually `admin`.
4. Click **Connect**.

## Good to know

- **Does a name work instead of an IP address?** Yes, if your network knows it, such as `recorder.local`. It keeps working when the address changes.
- **Where does the password go?** Into your desktop's keyring, or into Windows Credential Manager. Never into a file.
- **Do I add each camera?** No. Cameras on a recorder are added automatically. Only add a camera yourself if it has no recorder.
- **It asks to turn on web access?** New Reolink cameras come with it turned off. ReoStation needs it for settings and the calendar, so click **Turn on HTTPS**.

<!-- more -->

## If Find doesn't list your device

- **Is it on another network?** Enter the start of its address, such as `192.168.20`, and click **Find…** again.
- **Nothing found at all?** Check that the device is on and connected, then enter its address by hand. You can look it up in your router or in the Reolink app.

## Change or remove a device

In **Settings**, under **Recorders and cameras**, each device has a **Change…** and a **Remove…** button. Removing one only removes it from ReoStation. Nothing changes on the device itself.

## Away from home

ReoStation can't connect with a Reolink ID (UID). Connect to your home network in a secure way first, such as a VPN or a tailnet, then use the same address as at home. Don't open the recorder's ports to the internet.
