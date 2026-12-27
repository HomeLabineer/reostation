# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Someone brings a parcel: 10 seconds, seen by the doorbell, the driveway and the front."""
import math

import bpy
import numpy as np
from kit import M, box, link, mat, put
from person import Person, V, ease, smooth_route, unit
from world import BELL, ground

SECONDS = 10


def van(x, y):
    """Parked with its nose to the house."""
    prof = [(0, .38), (5.25, .38), (5.32, .62), (5.22, 1.0), (4.95, 1.2), (4.2, 2.0), (3.85, 2.28), (3.4, 2.36), (.06, 2.36), (0, 2.2)]
    w = .98
    n = len(prof)
    v = [(x + s * w, y + a, b) for s in (-1, 1) for a, b in prof]
    f = [tuple(range(n)), tuple(range(n, 2 * n))[::-1]] + [(i, i + n, (i + 1) % n + n, (i + 1) % n) for i in range(n)]
    o = link('van', v, f, 'van')
    b = o.modifiers.new('b', 'BEVEL')
    b.width, b.segments, b.limit_method, b.angle_limit = .07, 4, 'ANGLE', .5
    n_ = np.array([0, .80, .75]) / 1.097
    P = lambda sx, a, z, d=.012: (x + sx, y + a + n_[1] * d, z + n_[2] * d)
    link('windscreen', [P(-.86, 4.93, 1.225), P(.86, 4.93, 1.225), P(.78, 4.24, 1.96), P(-.78, 4.24, 1.96)], [(0, 1, 2, 3)], 'glass')
    for s in (-1, 1):
        q = x + s * (w + .004)
        link('side window', [(q, y + 4.72, 1.28), (q, y + 3.55, 1.28), (q, y + 3.55, 1.98), (q, y + 4.08, 1.98)], [(0, 1, 2, 3)], 'glass')
        link('stripe', [(q, y + .1, .92), (q, y + 4.9, .92), (q, y + 4.98, 1.04), (q, y + .1, 1.04)], [(0, 1, 2, 3)], 'amber')
        link('panel', [(q, y + .1, .42), (q, y + 5.15, .42), (q, y + 5.22, .62), (q, y + .1, .62)], [(0, 1, 2, 3)], 'dark')
        for a in (3.42, 2.05):
            box(q - .002, y + a, .66, q + .002, y + a + .012, 2.2, 'dark')
        for a in (.95, 4.3):
            for r, d, m in ((.40, .985, 'dark'), (.335, 1.0, 'tyre'), (.20, 1.012, 'metal'), (.07, 1.02, 'dark')):
                bpy.ops.mesh.primitive_cylinder_add(vertices=40, radius=r, depth=.22, location=(x + s * (d - .11), y + a, .345), rotation=(0, math.pi / 2, 0))
                bpy.context.object.data.materials.append(M[m])
        box(x + s * 1.0 - .11, y + 4.35, 1.22, x + s * 1.0 + .11, y + 4.45, 1.48, 'dark', .03)
        box(x + s * .75 - .16, y + 5.1, .82, x + s * .75 + .16, y + 5.31, 1.0, 'lamp', .03)
        box(x + s * .75 - .10, y - .012, 1.0, x + s * .75 + .10, y + .02, 1.4, 'red', .01)
        c = bpy.data.curves.new('sign', 'FONT')
        c.body, c.size, c.align_x = 'PARCEL', .52, 'CENTER'
        t = bpy.data.objects.new('sign', c)
        t.location, t.rotation_euler = (q + s * .004, y + 1.72, 1.35), (math.pi / 2, 0, s * math.pi / 2)
        c.materials.append(M['navy'])
        put(t)
    box(x - .55, y + 5.15, .66, x + .55, y + 5.325, .92, 'dark', .02)
    box(x - .9, y + 5.1, .40, x + .9, y + 5.40, .60, 'dark', .04)
    box(x - .26, y + 5.39, .44, x + .26, y + 5.41, .56, 'paper')


# --- the delivery, in seconds
ROUTE = [V(4.35, -9.6, 0), V(4.3, -7.4, 0), V(4.05, -5.0, 0), V(3.3, -2.9, 0), V(2.0, -2.05, 0), V(.95, -1.75, 0), V(.52, -1.25, 0), V(.42, -.82, 0)]


PATH, LEN = smooth_route(ROUTE)
at = lambda s: V(*[np.interp(s, LEN, PATH[:, i]) for i in range(3)])
SPEED, STRIDE = 1.45, 1.36
STOP = LEN[-1]


def travelled(t):
    slow = 1.1  # seconds to come to a halt
    cruise = (STOP - SPEED * slow / 2) / SPEED
    if t < cruise:
        return SPEED * t
    k = min(t - cruise, slow)
    return SPEED * cruise + SPEED * k - SPEED * k * k / (2 * slow)


def heading(s):
    d = at(min(s + .25, STOP)) - at(max(min(s + .25, STOP) - .5, 0))
    y = math.atan2(-d[0], d[1])
    return y * (1 - ease((s - STOP + .7) / .7)) + math.radians(-6) * ease((s - STOP + .7) / .7)


def act(t):
    person, parcel = WHO, PARCEL
    s = travelled(t)
    root, yaw = at(s), heading(s)
    going = 1 - ease((s - STOP + .45) / .45)
    base = .03 + .12 * ease((root[1] + 1.75) / .5)
    ring = ease((t - T_RING) / .55) * (1 - ease((t - T_RING - 1.1) / .5))

    def arms(n, sg, W, bob):
        hold = V(.165 * sg - .13 * ring, .345 - .03 * ring, 1.08 + bob * .6 - .05 * ring)
        fingers = V(-.045 * sg, .16, .015)
        if n == 'R':  # this hand rings
            bell = W.T @ (BELL - root) - V(0, 0, base) + V(0, -.005, 0)
            reach = bell - V(.0, .175, .012)
            hold = (hold + V(.13 * ring, 0, 0)) * (1 - ring) + reach * ring + V(.10, 0, .03) * math.sin(math.pi * ring)
            fingers = fingers * (1 - ring) + V(0, .165, .008) * ring
        palm = V(0, 0, 1) if n == 'L' else unit(V(0, 0, 1) * (1 - ring) + V(-1, 0, .3) * ring)
        return hold, fingers, -palm, V(.55 * sg, -.35, -1)

    W, bob = person.walk(t, root, yaw, s / STRIDE, going, base, ground, arms, V(.05 * ring, .03 + .035 * (1 - ring) * ease(1.2 - going), 0))
    q = W @ V(-.15 * ring, .44 - .03 * ring, 1.195 + bob * .6 - .05 * ring) + root + V(0, 0, base)
    parcel.location, parcel.rotation_euler = q, (0, 0, yaw)


T_RING = 8.2


def cast():
    """Puts everyone in place. Returns what a camera would recognise."""
    global WHO, PARCEL
    van(6.35, -12.2)
    skin = mat('skin', (.47, .26, .17), .5, noise=.07, scale=14, bump=.06, bscale=350)
    b = next(x for x in skin.node_tree.nodes if x.type == 'BSDF_PRINCIPLED')
    b.inputs['Subsurface Weight'].default_value = .15
    b.inputs['Subsurface Scale'].default_value = .01
    p = Person(dict(skin=skin, shirt=mat('shirt', (.42, .20, .035), .9, noise=.10, scale=9, bump=.35, bscale=16), trousers=mat('trousers', (.022, .03, .045), .9, noise=.2, scale=8, bump=.4, bscale=14), shoes=M['dark']),
               dict(cap=mat('cap', (.02, .032, .05), .9, bump=.2, bscale=300), lens=mat('lens', (.012, .012, .014), .06, spec=.8), frame=M['dark'], hair=mat('hair', (.03, .018, .01), .8, bump=.6, bscale=200)))
    parcel = box(-.16, -.11, -.11, .16, .11, .11, 'card', .004, 'parcel')
    for o in (box(-.03, -.112, -.1115, .03, .112, .1115, 'tape'), box(.05, -.07, .110, .14, .04, .1118, 'paper')):
        o.parent = parcel
    WHO, PARCEL = p, parcel
    return dict(people=[o for o, *_ in p.parts], vehicle=[bpy.data.objects['van']])
