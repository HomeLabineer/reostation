#!/usr/bin/env python3
"""Turns what `--self-test DIR TIME demo` filmed into the README's short clip: clip.py DIR OUT.gif [seconds to skip]
Adds the pointer, a ring where it clicks, and a caption below the window. Needs Pillow and FFmpeg."""
import subprocess
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

folder, out = Path(sys.argv[1]), Path(sys.argv[2])
skip = float(sys.argv[3]) if len(sys.argv) > 3 else 0
WIDE, BAND, FPS = 960, 54, 10
rows = [r.split('\t') for r in (folder / 'frames.txt').read_text().splitlines()]
font_file = subprocess.run(['fc-match', '-f', '%{file}', 'Noto Sans:semibold'], capture_output=True, text=True).stdout
font = ImageFont.truetype(font_file, 21)
work = folder / 'clip'
work.mkdir(exist_ok=True)
for old in work.glob('*.png'):
    old.unlink()
n = 0
for i, (_, x, y, pressed, says) in enumerate(rows):
    if i < skip * FPS:
        continue
    f = Image.open(folder / 'frames' / f'{i:04d}.bmp').convert('RGB')
    k = WIDE / f.width
    high = round(f.height * k / 2) * 2
    x, y = float(x) * k, float(y) * k
    page = Image.new('RGB', (WIDE, high + BAND), (20, 24, 33))
    page.paste(f.resize((WIDE, high), Image.LANCZOS))
    # Drawn four times as large, or its edges would be rough.
    top = Image.new('RGBA', (160, 160))
    d = ImageDraw.Draw(top)
    if pressed == '1':
        d.ellipse((8, 8, 152, 152), fill=(242, 168, 59, 110), outline=(242, 168, 59, 255), width=8)
    arrow = [(80, 80), (80, 148), (96, 133), (107, 158), (120, 152), (109, 128), (131, 128)]
    d.polygon(arrow, fill=(255, 255, 255, 255))
    d.line(arrow + arrow[:2], fill=(0, 0, 0, 255), width=6, joint='curve')
    top = top.resize((40, 40), Image.LANCZOS)
    page.paste(top, (round(x) - 20, round(y) - 20), top)
    d = ImageDraw.Draw(page)
    d.rectangle((0, high, WIDE, high + 2), fill=(242, 168, 59))
    d.text((WIDE / 2, high + BAND / 2 + 1), says, font=font, fill=(235, 238, 243), anchor='mm')
    page.save(work / f'{n:04d}.png')
    n += 1
last = str(FPS * 1.5 / FPS)  # hold the end for a moment before it starts over
subprocess.run(['ffmpeg', '-v', 'error', '-y', '-framerate', str(FPS), '-i', work / '%04d.png', '-filter_complex',
                f'tpad=stop_mode=clone:stop_duration={last},split[a][b];[a]palettegen=max_colors=256:stats_mode=full[p];[b][p]paletteuse=dither=bayer:bayer_scale=4:diff_mode=rectangle', out], check=True)
print(f'{n / FPS + 1.5:.1f} s, {out.stat().st_size / 1e6:.1f} MB')
