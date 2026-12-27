# Demo set

A made-up house with four cameras, for tutorials and tests. No real place, person or plate is in it.

| File | What it is |
|---|---|
| `world.py` | The place, the four cameras, and light and weather. **The place never changes**, so old and new footage fit together |
| `world.lock` | Fingerprint of the place. `render.py` stops if it no longer matches |
| `events/` | What happens: one file each. An event only adds things; `render.py` stops if it moved anything of the world's |
| `person.py`, `animal.py`, `kit.py` | A walking person; a four-legged animal (a dog, or others by other sizes); shapes and materials |
| `render.py` | Films it (needs Blender 5) |
| `make.py` | Does all of it: films what is missing and makes the footage for the [pretend recorder](../pretend-recorder/README.md) |
| `finish.py` | Lens, picture noise, night vision, clock, and the boxes a camera would draw |

```sh
blender -b --factory-startup -P render.py -- out driveway --event delivery --frames 0-149
blender -b --factory-startup -P render.py -- out backyard --time night --weather clear
python3 finish.py out driveway --start 2026-12-24T14:20:00
```

Cameras: `doorbell` (tall), `driveway`, `front` (180 degrees), `backyard` (3840 x 2160; a pretend PTZ camera shows part of it).
Time: `day`, `night`. Weather: `clear`, `grey`, `rain`.

Boxes: `finish.py` draws one only when someone is big enough and stands out from what is behind them, as a real camera
would, and writes them with how sure it is to `CAMERA-boxes.json`. `--boxes` also draws them into the picture.

## A new event

A file in `events/` with `SECONDS`, `cast()` (add the props; return `{kind: [objects]}` for the detection boxes) and
`act(t)` (put everything where it is at `t` seconds). `world.ground(x, y)` tells how high the ground is. Use a random
generator of its own, so it comes out the same every time.
