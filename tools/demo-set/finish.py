# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Turns rendered pictures into what the camera would have recorded: finish.py OUT CAMERA [--night] [--start 2026-12-24T14:20:00]"""
import argparse
import datetime
import glob
import json
import math
import os
import re

import numpy as np
from PIL import Image, ImageDraw, ImageFont

WIDER = 1.12  # the two halves see a little more than they need; as in render.py
TOP = .11     # how far above level the wide picture reaches
BEND = .10
NAMES = dict(doorbell='Doorbell', driveway='Driveway', front='Front Yard', backyard='Backyard')
SIZES = dict(doorbell=(1200, 1600), driveway=(2560, 1440), front=(3840, 1080), backyard=(3840, 2160))


def sample(im, x, y):
    """Colours at fractional places."""
    h, w = im.shape[:2]
    x, y = np.clip(x, 0, w - 1.001), np.clip(y, 0, h - 1.001)
    i, j = x.astype(int), y.astype(int)
    a, b = (x - i)[..., None], (y - j)[..., None]
    return (im[j, i] * (1 - a) + im[j, i + 1] * a) * (1 - b) + (im[j + 1, i] * (1 - a) + im[j + 1, i + 1] * a) * b


def wide(left, right, size):
    """Two views of 90 degrees become one of 180, bent like a two-lens camera's."""
    w, h = size
    n = left.shape[0]
    a = (np.arange(w) + .5) / w * math.pi - math.pi / 2
    t = np.linspace(TOP, TOP - math.pi * h / w, h)[:, None]
    out = np.empty((h, w, 3), np.float32)
    for im, half, turn in ((left, a < 0, -math.pi / 4), (right, a >= 0, math.pi / 4)):
        b = a[half] - turn
        x = (np.tan(b) / WIDER + 1) / 2 * n
        y = (1 - t / np.cos(b) / WIDER) / 2 * n
        out[:, half] = sample(im, np.broadcast_to(x, y.shape), y)
    return out


def curve(r2, k, shape):
    """Barrel shape, scaled so that the corners still show something."""
    return (1 + k * r2) / (1 + k * (1 + shape * shape))


def moved(box, camera, suffix):
    """A box in the rendered picture, 0 to 1, as a box in the finished one."""
    w, h = SIZES[camera]
    t = np.linspace(0, 1, 9)
    x = np.concatenate([box[0] + (box[2] - box[0]) * t] * 2 + [np.full(9, box[0]), np.full(9, box[2])])
    y = np.concatenate([np.full(9, box[1]), np.full(9, box[3])] + [box[1] + (box[3] - box[1]) * t] * 2)
    if suffix:
        b = np.arctan((x * 2 - 1) * WIDER)
        up = (1 - y * 2) * WIDER * np.cos(b)
        x = (b + (-math.pi / 4 if suffix == '-L' else math.pi / 4)) / math.pi + .5
        y = (TOP - up) / (math.pi * h / w)
    else:
        x, y = x * 2 - 1, (y * 2 - 1) * h / w
        a, b = x.copy(), y.copy()
        for _ in range(12):  # there is no neat way back
            s = curve(a * a + b * b, BEND, h / w)
            a, b = x / s, y / s
        x, y = (a + 1) / 2, (b * w / h + 1) / 2
    x, y = np.clip(x, 0, 1), np.clip(y, 0, 1)
    out = [round(float(v), 4) for v in (x.min(), y.min(), x.max(), y.max())]
    return out if min(out[2] - out[0], out[3] - out[1]) > .004 else None


class Spotter:
    """Decides, like a camera would, whether it recognises something: only if it is big enough and stands out.

    From night recordings of a real doorbell: about 0.25 s until the first box, a new box every 0.1 s, 60-95 % sure
    while in plain view, 30-50 % just before losing someone. How small and how dark is still enough is an estimate.
    """

    EVERY = 2  # frames
    SURE, LOST = 60, 30  # percent

    def __init__(self, seed):
        self.g = np.random.default_rng(seed)
        self.sway, self.hits, self.last, self.box = 0., 0, None, None

    def confidence(self, im, box):
        h, w = im.shape[:2]
        x0, y0, x1, y1 = box[0] * w, box[1] * h, box[2] * w, box[3] * h
        bw, bh = x1 - x0, y1 - y0
        cut = lambda a, b, c, d: im[max(0, int(b)):max(0, int(d)) + 1, max(0, int(a)):max(0, int(c)) + 1].reshape(-1, 3)
        inside = cut(x0 + bw * .28, y0 + bh * .15, x1 - bw * .28, y1 - bh * .15)
        beside = [cut(x0 - bw * .7, y0, x0 - bw * .1, y1) if x0 > bw * .2 else None, cut(x1 + bw * .1, y0, x1 + bw * .7, y1) if x1 < w - bw * .2 else None]
        beside = [b for b in beside if b is not None and len(b)]
        if not len(inside):
            return 0
        apart = min((np.linalg.norm(np.median(inside, 0) - np.median(b, 0)) / 3 ** .5 for b in beside), default=40)
        clear = np.clip((apart - 3) / 15, 0, 1)
        big = np.clip((max(bh / h, bw / w) - .03) / .06, 0, 1)
        return 95 * min(clear, big)

    def look(self, f, im, box):
        """The box to draw at this picture, with how sure it is, or None. Call for every picture in turn."""
        fresh = self.last is None or f - self.last > 3
        if not fresh and f % self.EVERY:
            self.last = f
            return self.box
        self.last = f
        self.sway = .8 * self.sway + self.g.normal(0, 3)
        c = self.confidence(im, box) + self.sway if box else 0
        self.hits = self.hits + 1 if c >= self.SURE else 0
        if c < self.LOST or not (self.box or self.hits > 1 or (fresh and self.hits)):
            self.box = None
        else:
            j = self.g.normal(0, .012, 4) * np.array([box[2] - box[0], box[3] - box[1]] * 2)
            self.box = [round(float(np.clip(b + d, 0, 1)), 4) for b, d in zip(box, j)] + [int(np.clip(c, self.LOST, 97))]
        return self.box


def bend(im, k):
    h, w = im.shape[:2]
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    x, y = (x - w / 2) / (w / 2), (y - h / 2) / (w / 2)
    s = curve(x * x + y * y, k, h / w)
    return sample(im, (x * s + 1) * w / 2, y * s * w / 2 + h / 2)


def main():
    a = argparse.ArgumentParser()
    a.add_argument('out')
    a.add_argument('camera', choices=NAMES)
    a.add_argument('--night', action='store_true')
    a.add_argument('--start', default='2026-12-24T14:20:00')
    a.add_argument('--fps', type=int, default=15)
    a.add_argument('--boxes', action='store_true', help='draw them, to check')
    a.add_argument('--plain', action='store_true', help='without name and clock: make.py adds those')
    a.add_argument('--to', help='another folder for the finished pictures')
    a = a.parse_args()
    a.to = a.to or a.out
    os.makedirs(a.to, exist_ok=True)
    font = next(f for f in glob.glob('/usr/share/fonts/**/*Mono*Bold.*tf', recursive=True) if 'Oblique' not in f and 'Italic' not in f)
    start = datetime.datetime.fromisoformat(a.start)
    side = '-L' if a.camera == 'front' else ''
    boxes = {}
    for path in sorted(glob.glob(f'{a.out}/{a.camera}-[0-9]*.json')):
        for f, kinds in json.load(open(path)).items():
            for kind, box in kinds.items():
                suffix = kind[-2:] if kind[-2:] in ('-L', '-R') else ''
                kind = kind.removesuffix(suffix)
                if b := moved(box, a.camera, suffix):
                    if old := boxes.setdefault(int(f), {}).get(kind):  # on the seam
                        b = [min(old[0], b[0]), min(old[1], b[1]), max(old[2], b[2]), max(old[3], b[3])]
                    boxes[int(f)][kind] = b
    spotters = {k: Spotter(i) for i, k in enumerate(sorted({k for b in boxes.values() for k in b}))}
    seen = {}
    for path in sorted(glob.glob(f'{a.out}/{a.camera}{side}-[0-9]*.jpg')):
        f = int(re.search(r'(\d+)\.jpg$', path)[1])
        load = lambda p: np.asarray(Image.open(p).convert('RGB'), np.float32)
        im = load(path)
        if side:
            r = load(path.replace('-L-', '-R-'))
            full = SIZES['front']
            im = wide(im, r, [round(v * im.shape[0] / 1500) for v in full])
        else:
            im = bend(im, BEND)
        g = np.random.default_rng(f)
        h, w = im.shape[:2]
        if a.night:
            y, x = np.mgrid[0:h, 0:w]
            im = np.repeat((im @ np.array([.4, .4, .2], np.float32))[..., None], 3, 2)
        im = im + g.normal(0, 5 if a.night else 2.2, (h, w, 1 if a.night else 3))
        p = Image.fromarray(np.clip(im, 0, 255).astype(np.uint8))
        d = ImageDraw.Draw(p)
        for kind, s in spotters.items():
            if b := s.look(f, im, boxes.get(f, {}).get(kind)):
                seen.setdefault(f, {})[kind] = b
        t = start + datetime.timedelta(seconds=f / a.fps)
        size = round(max(w / 62, min(h / 34, w / 26)))
        pen = dict(font=ImageFont.truetype(font, size), fill='white', stroke_width=max(1, size // 14), stroke_fill='black')
        if not a.plain:
            d.text((size * .7, size * .5), NAMES[a.camera], **pen)
            d.text((size * .7, h - size * 1.7), t.strftime('%m/%d/%Y %I:%M:%S %p'), **pen)
        if a.boxes:
            for b in seen.get(f, {}).values():
                d.rectangle([b[0] * w, b[1] * h, b[2] * w, b[3] * h], outline=(242, 169, 59), width=max(2, w // 640))
        p.save(f'{a.to}/{a.camera}-final-{f:04d}.jpg', quality=93)
    json.dump(seen, open(f'{a.to}/{a.camera}-boxes.json', 'w'))


main()
