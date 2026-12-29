# Pretend recorder

Answers like a recorder with four cameras and plays the footage of [`tools/demo-set`](../demo-set/README.md), for
tutorials and tests without anyone's cameras. ReoStation connects to it unchanged. It only listens on this computer.

```sh
python3 tools/demo-set/make.py      # once: films and prepares the footage (needs Blender 5 and FFmpeg)
tools/pretend-recorder/try.sh       # starts it and opens ReoStation on it
```

`try.sh` keeps its own settings, layouts, cuts and clips in `footage/app`, away from yours. Delete that folder for a
fresh start. `TIME=night` starts at night; `PORT`, `WEB_PORT` and `RTSP_PORT` pick other ports. What follows `--` goes to
ReoStation, for example `try.sh -- --self-test DIR 2026-12-24T14:32:05 live`.

While it runs, type what the live cameras should show:

| Type | What happens |
|---|---|
| `day`, `night` | The light changes |
| `play delivery` | Someone brings a parcel and rings |
| `play visitor` | Someone walks up at night and rings |
| `play dog` | A dog runs around the backyard |
| `ring` | The doorbell rings |
| `quit` | It ends, and ReoStation loses its connection |

Recordings are always on 2026-12-24, 14:18 to 14:34 and 21:45 to 21:50: the delivery at 14:20:00, the dog at 14:32:10,
the visitor at 21:47:05. `DAYS=3` repeats them on the two days before.

Settings can be changed and stay changed until it ends. Talking is accepted and thrown away. Camera control (PTZ) is
not there yet, and `play` starts and stops people abruptly at the ends of a scene.

The user is `admin` and the password `demo`. `try.sh` hands it over in `REOSTATION_DEMO_PASSWORD`, which ReoStation
only accepts for `127.0.0.1`. A real password belongs in the keyring.

Live video carries the camera's name and the current date and time, written into the picture as real cameras do it (`Stamp`). Name and labels in the camera's settings turns them off or moves them; recordings keep what they were made with.

It can also have trouble. Type `offline 2` and `online 2` for the second camera, `zone 2` for someone crossing a line there, `password WORD` to change the password and throw everyone out, `full 2` when it plays too much already for a recording of the second camera (`full` ends that), and `count` for searches left open and wrong sign-ins. `refuse SetImage 2` makes the second camera say no to picture settings (`refuse` ends that), and `cut SetImage 2` lets it take the next ones, but breaks the line before it can say so. `notalk 2` makes the second camera one without a loudspeaker, so without two-way audio, and `cantalk` ends that.

As on a real recorder, several live streams go side by side on one connection if each has a handle of its own; a new one with the same handle silently takes the place of the old one. `mute 2` stops the pictures of the second camera without a word, `newest` makes it a device that doesn't look at handles, `single` one that refuses a second live stream on a connection, and `break native` or `break rtsp` ends that way of showing live video. `shut` closes the native protocol altogether. `mend` ends all of these, and `drop` hangs up on everyone once. `stick 2` stops the second camera's streams until someone asks for them again, as a recorder may do after a jolt in the network. `gone 20` is a network that is down for 20 seconds: live video stops and nobody can connect, without a word to those who were.
