# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""The dog runs a lap round the backyard, sniffs at the bird bath and looks up: 13 seconds, for the backyard camera."""
import math

import numpy as np
from animal import Animal, ease
from kit import M, V, mat
from world import CAMS, ground

SECONDS = 13
# From the dog house, past the table, round to the bird bath.
ROUTE = [(-8.1, 12.25), (-4.6, 12.0), (-1.3, 12.5), (.7, 14.4), (1.5, 16.8), (2.9, 17.9), (4.05, 17.2), (4.25, 15.95)]


def curve(p, n=80):
    p = [np.array(q, float) for q in p]
    p = [2 * p[0] - p[1], *p, 2 * p[-1] - p[-2]]
    t = np.linspace(0, 1, n, endpoint=False)[:, None]
    out = [.5 * (2 * b + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t ** 2 + (3 * b - a - 3 * c + d) * t ** 3) for a, b, c, d in zip(p, p[1:], p[2:], p[3:])]
    out = np.concatenate(out + [p[-2][None]])
    return out, np.concatenate([[0], np.cumsum(np.linalg.norm(np.diff(out, axis=0), axis=1))])


PATH, LEN = curve(ROUTE)
at = lambda s: V(np.interp(s, LEN, PATH[:, 0]), np.interp(s, LEN, PATH[:, 1]), 0)
stride = lambda v: .35 + .32 * v


def run(dt=1 / 300):
    """Where it is and how many steps it has taken, for every moment."""
    s = phase = v = 0.
    out = []
    for _ in range(int(SECONDS / dt) + 2):
        out.append((s, v, phase))
        left = LEN[-1] - s
        want = min(2.0 + 2.3 * ease((s - 5.2) / 2), math.sqrt(max(0, 2 * 1.9 * left)))
        v = max(0, min(v + 3 * dt, want)) if left > .002 else 0
        s, phase = s + v * dt, phase + v * dt / stride(v)
    return np.array(out), dt


TRACK, DT = run()
T_STOP = float(np.argmax(TRACK[:, 0] > LEN[-1] - .03) * DT)


def cast():
    global DOG
    DOG = Animal(mat('coat', (.36, .19, .07), .9, noise=.30, scale=5, bump=.10, bscale=420), M['dark'], M['red'])
    return dict(dog_cat=DOG.objects)


def act(t):
    s, v, phase = (np.interp(t, np.arange(len(TRACK)) * DT, TRACK[:, i]) for i in range(3))
    d = at(min(s + .3, LEN[-1])) - at(min(s + .3, LEN[-1]) - .6 if s > .3 else 0)
    yaw = math.atan2(-d[0], d[1])
    root = at(s)
    after = t - T_STOP
    sniff = ease((after - .3) / .7) * (1 - ease((after - 2.9) / .6))
    see = ease((after - 3.1) / .7)
    to = V(*CAMS['backyard'][0]) - root
    aside = (math.atan2(-to[0], to[1]) - yaw + math.pi) % math.tau - math.pi
    look = (max(-1.1, min(1.1, aside)) * see + .16 * sniff * math.sin(t * 2.3), .30 * see + .05 * sniff * math.sin(t * 9))
    happy = .25 + .5 * see + .1 * ease(v)
    return DOG.pose(root + V(0, 0, ground(root[0], root[1])), yaw, phase, stride(v), ease(v / .9), ease((v - 2.5) / 1.3), look, sniff,
                    happy * math.sin(t * (9 + 5 * see)), math.sin(t * 5))
