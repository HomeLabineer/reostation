# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Someone comes to the door, rings, waits, looks into the camera and leaves again: 26 seconds. Made for the night, works by day."""
import math

import numpy as np
from kit import M, V, mat
from person import Person, ease, smooth_route
from world import BELL, ground

SECONDS = 26
COMING = [(1.0, -12.35), (3.6, -11.6), (4.35, -9.4), (4.3, -7.2), (4.05, -5.0), (3.3, -2.9), (2.0, -2.05), (1.1, -1.75), (.74, -1.25), (.62, -.80)]
LEAVING = [(.62, -.80), (.74, -1.35), (1.25, -1.85), (2.3, -2.2), (3.5, -3.3), (4.2, -5.6), (4.35, -8.2), (4.3, -10.6), (3.2, -12.1), (.2, -12.4), (-4, -12.3)]
SPEED, STRIDE = 1.42, 1.36
WAIT = 7.6  # seconds at the door
AT_DOOR = math.radians(-6)


def plan(dt=1 / 300):
    """Place, heading, speed and steps for every moment."""
    out, t = [], 0.
    s = steps = v = 0.
    yaw = None
    leaving, since = False, None
    (path, length) = smooth_route([V(*p, 0) for p in COMING])
    for _ in range(int(SECONDS / dt) + 2):
        left = length[-1] - s
        if not leaving and left < .004 and since is None:
            since = t
        if since is not None and not leaving and t > since + WAIT:
            leaving, s = True, 0.
            path, length = smooth_route([V(*p, 0) for p in LEAVING])
            left = length[-1]
        at = lambda q: V(*[np.interp(q, length, path[:, i]) for i in range(3)])
        d = at(min(s + .25, length[-1])) - at(max(min(s + .25, length[-1]) - .5, 0))
        want = math.atan2(-d[0], d[1])
        if not leaving:
            k = ease((.7 - left) / .7)
            want = want * (1 - k) + AT_DOOR * k
        if yaw is None:
            yaw = want
        off = (want - yaw + math.pi) % math.tau - math.pi
        turn = max(-2.4, min(2.4, off * 6))  # radians a second
        yaw += turn * dt
        # Turning round comes first, then walking off.
        top = min(SPEED, math.sqrt(max(0, 2 * 1.25 * left))) * (1 - ease((abs(off) - .5) / .9) if leaving else 1)
        v = max(0, min(v + 1.8 * dt, top)) if left > .003 else 0.
        s = min(s + v * dt, length[-1])
        going = max(ease(v / .8), .45 * ease(abs(turn) / 1.2) if leaving else 0)
        steps += max(v, .55 * ease(abs(turn) / 1.2) if leaving else 0) * dt / STRIDE
        out.append((*at(s)[:2], yaw, going, steps))
        t += dt
    return np.array(out), dt, since


TRACK, DT, ARRIVES = plan()
T_RING = ARRIVES + .5


def cast():
    global WHO
    skin = mat('skin', (.62, .38, .27), .5, noise=.05, scale=14, bump=.05, bscale=350)
    b = next(x for x in skin.node_tree.nodes if x.type == 'BSDF_PRINCIPLED')
    b.inputs['Subsurface Weight'].default_value = .15
    b.inputs['Subsurface Scale'].default_value = .01
    WHO = Person(dict(skin=skin, shirt=mat('hoodie', (.17, .27, .32), .95, noise=.10, scale=9, bump=.35, bscale=16), trousers=mat('jeans', (.035, .055, .10), .9, noise=.2, scale=8, bump=.4, bscale=14), shoes=M['curtain']),
                 dict(cap=M['dark'], white=M['paper'], lens=mat('lens', (.012, .012, .014), .06, spec=.8), frame=M['dark'], hair=mat('hair', (.05, .026, .012), .75, bump=.5, bscale=160)), wears=('hood', 'eyes'), pointing=False)
    return dict(people=[o for o, *_ in WHO.parts])


def act(t):
    x, y, yaw, going, steps = (np.interp(t, np.arange(len(TRACK)) * DT, TRACK[:, i]) for i in range(5))
    root = V(x, y, 0)
    base = .03 + .12 * ease((y + 1.75) / .5)
    ring = ease((t - T_RING) / .7) * (1 - ease((t - T_RING - 1.2) / .7))
    # Waiting: a look to one side, one to the other, then into the camera.
    w = t - T_RING - 2.1
    hump = lambda a, b: ease((w - a) / .5) * (1 - ease((w - b) / .5))
    turn = .75 * hump(.2, 1.5) - .65 * hump(1.9, 3.0)
    lean = .05 * hump(3.3, 4.7)

    def arms(n, sg, W, bob):
        swing = -math.cos((steps + (0 if n == 'L' else .5)) * math.tau + .25) * .21 * going
        hold = V(.245 * sg, .03 + swing, .895 + bob + .9 * swing * swing + .02 * max(0, swing))
        fingers, side, elbow = V(-.01 * sg, .035 + swing * .35, -.155), V(1, 0, 0), V(.25 * sg, -1, -.1)
        if n == 'R' and ring:
            reach = W.T @ (BELL - root) - V(0, 0, base) + V(0, -.172, -.092)  # from below, so the camera still sees the face
            hold = hold * (1 - ring) + reach * ring + V(.05, .06, 0) * math.sin(math.pi * ring)
            fingers = fingers * (1 - ring) + V(0, .146, .076) * ring
            side = side * (1 - ring) + V(0, -.46, .89) * ring
            elbow = elbow * (1 - ring) + V(.55, -.35, -1) * ring
        return hold, fingers, side, elbow

    WHO.walk(t, root, yaw, steps, going, base, ground, arms, V(.04 * ring, .02 + .04 * ring + lean, 0), turn)
    return root
