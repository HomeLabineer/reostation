# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""The place: one made-up house, its neighbours and four cameras. It never changes by itself.

Tutorials reuse the same footage for years, so nothing here may move. What happens goes into
events/, light and weather into conditions(). fingerprint() notices a change that slipped in.
"""
import hashlib
import math

import bpy
import numpy as np
from kit import M, V, boards, box, boxes, cylinder, foliage, grass, link, materials, put, quads, tree, window

BELL = V(.80, -.05, 1.33)
EAVE = 2.6
# place, looking at, how wide it sees (degrees), picture size. "wide" is two views joined to one of 180 degrees.
CAMS = dict(
    doorbell=((BELL[0], -.075, BELL[2] + .05), (BELL[0] - .12, -3, 1.18), 88, (1200, 1600)),
    driveway=((8.95, -.42, 2.72), (1.9, -7.4, .1), 98, (2560, 1440)),
    front=((-2.45, -.42, EAVE), (-2.45, -10, EAVE), 'wide', (3840, 1080)),
    backyard=((1.0, 8.28, EAVE), (1.0, 17.5, .1), 104, (3840, 2160)),  # a PTZ camera looks at a part of this
)


def ground(x, y):
    """How high one stands here."""
    if -1.3 < x < 1.35 and -1.42 < y < 0:
        return .15
    if (3.6 < x < 8.9 and -14.3 < y < 0) or (-1 < x < 3.6 and -2.6 < y < -1.4) or -13 < y < -11.6 or (-2.6 < x < 4.6 and 8 < y < 11.6):
        return .03
    return -.08 if -21.5 < y < -14.4 else 0


# --- the place
def front():
    link('lawn', [(-400, -13, 0), (400, -13, 0), (400, 300, 0), (-400, 300, 0)], [(0, 1, 2, 3)], 'soil')
    link('verge', [(-400, -400, -.02), (400, -400, -.02), (400, -21.5, -.02), (-400, -21.5, -.02)], [(0, 1, 2, 3)], 'soil')
    link('street', [(-400, -21.5, -.08), (400, -21.5, -.08), (400, -14.4, -.08), (-400, -14.4, -.08)], [(0, 1, 2, 3)], 'asphalt')
    for y in (-14.4, -21.7):
        box(-400, y, -.2, 400, y + .2, .03, 'concrete', .02)
    box(-400, -13, -.1, 400, -11.6, .025, 'concrete')
    for x in np.arange(-30, 30, 1.5):
        box(x, -13, .02, x + .02, -11.6, .0265, 'dark')
    box(3.6, -14.3, -.1, 8.9, 0, .03, 'concrete', .01)
    for y in (-3.6, -7.2, -10.8):
        box(3.6, y, .02, 8.9, y + .025, .0315, 'dark')
    box(6.24, -14.3, .02, 6.265, 0, .0315, 'dark')
    box(-1.0, -2.6, -.1, 3.6, -1.4, .03, 'concrete', .01)
    box(1.3, -2.6, .02, 1.32, -1.4, .0315, 'dark')
    box(-1.3, -1.45, -.1, 1.35, 0, .15, 'concrete', .02)
    box(-.55, -.95, .15, .45, -.35, .165, 'doormat', .005)
    grass(-16, -11.6, 3.58, -2.65, 440000)
    grass(-16, -2.65, -1.02, -1.02, 90000)
    grass(-1.02, -2.65, 3.58, -2.6, 1500)
    grass(8.95, -11.6, 18, 0, 170000)
    grass(-16, -14.2, 3.58, -13, 60000)
    grass(8.95, -14.2, 18, -13, 30000)
    grass(-26, -26, 28, -21.7, 160000)
    box(1.36, -1.38, 0, 3.58, -.05, .05, 'mulch', .02)
    # house
    boards(-7, -.62, .15, 3.0)
    boards(.62, 3.75, .15, 3.0)
    boards(-.62, .62, 2.35, 3.0)
    boards(8.55, 9.2, .15, 3.0)
    boards(3.75, 8.55, 2.45, 3.0)
    box(-7, .0, -.1, 9.2, 8, 3.0, 'siding')
    box(-7.02, -.05, -.1, 3.7, .1, .15, 'brick')
    box(-.62, -.05, .15, -.48, .05, 2.35, 'trim', .006)
    box(.48, -.05, .15, .62, .05, 2.35, 'trim', .006)
    box(-.62, -.05, 2.2, .62, .05, 2.36, 'trim', .006)
    box(-.48, -.02, .15, .48, .03, 2.2, 'door', .004)
    for x in (-.24, .24):
        for z0, z1 in ((.4, 1.05), (1.2, 2.0)):
            box(x - .16, -.032, z0, x + .16, 0, z1, 'door', .012)
    box(.36, -.09, 1.08, .42, -.02, 1.14, 'brass', .02)
    window(-3.9, 1.65, 1.9, 1.3, m='pane')
    window(2.3, 1.75, 1.1, 1.1)
    box(3.75, -.05, 0, 3.9, .05, 2.45, 'trim', .006)
    box(8.4, -.05, 0, 8.55, .05, 2.45, 'trim', .006)
    box(3.75, -.05, 2.3, 8.55, .05, 2.46, 'trim', .006)
    for i in range(4):
        box(3.9, -.02, .03 + i * .57, 8.4, .03, .03 + i * .57 + .56, 'garage', .006)
        for k in range(6):
            box(4.0 + k * .73, -.028, .1 + i * .57, 4.62 + k * .73, 0, .51 + i * .57, 'garage', .012)
    a, b, r = 3.0, 5.2, 4.0
    link('roof', [(-7.5, -.55, a - .12), (9.7, -.55, a - .12), (9.7, r, b), (-7.5, r, b), (-7.5, 8.5, a - .12), (9.7, 8.5, a - .12)], [(0, 1, 2, 3), (3, 2, 5, 4)], 'roof')
    box(-7.5, -.60, a - .22, 9.7, -.54, a - .08, 'trim')
    box(-7.5, -.56, a - .20, 9.7, .02, a - .17, 'trim')
    box(-7.4, -1.0, 0, -1.5, -.05, .05, 'mulch', .02)
    foliage('bushes', [((x, -.62 + g, .38), r) for x, g, r in ((-6.5, 0, .44), (-5.6, .05, .40), (-4.7, -.03, .43), (-3.8, .02, .38), (-2.9, 0, .42), (-2.1, .03, .36), (2.0, .02, .33), (2.8, 0, .36))], 26000, .032, 'bush')
    # across the street
    for x, c, w in ((-22, 'brick', 13), (-3, 'curtain', 14), (17, 'siding', 13)):
        box(x, -42, 0, x + w, -34, 3, c)
        y = -34
        link('roof', [(x - .5, y + .5, 2.9), (x + w + .5, y + .5, 2.9), (x + w + .5, y - 4, 5.2), (x - .5, y - 4, 5.2), (x - .5, y - 8.5, 2.9), (x + w + .5, y - 8.5, 2.9)], [(0, 1, 2, 3), (3, 2, 5, 4)], 'roof')
        for k in (.18, .45):
            box(x + w * k - .8, y, .9, x + w * k + .8, y + .06, 2.2, 'pane' if k < .3 else 'glass')
            box(x + w * k - .9, y, .8, x + w * k + .9, y + .04, 2.3, 'trim')
        box(x + w * .68, y, 0, x + w * .95, y + .05, 2.3, 'garage')
        box(x + w * .66, -34, -.02, x + w * .97, -21.6, .01, 'concrete')
    for i, (x, y, h) in enumerate(((-9.5, -8, 6.5), (-16, -27, 9), (-1.5, -27, 8), (14, -26, 9), (26, -29, 10), (-28, -30, 10), (15.5, -7, 6), (-5, -47, 12), (8, -48, 13), (20, -46, 12), (-18, -47, 12), (32, -45, 12))):
        tree(x, y, h, i)
    box(1.75, -14.1, 0, 1.87, -13.98, 1.05, 'trim')
    box(1.68, -14.3, 1.0, 1.94, -13.8, 1.28, 'dark', .05)


def house(x, y, w, d, wall, turn=False):
    """A plain neighbour; turn: it shows us its side."""
    box(x, y, 0, x + w, y + d, 3, wall)
    e = .5
    if turn:
        r = [(x - e, y - e, 2.9), (x - e, y + d + e, 2.9), (x + w / 2, y + d + e, 4.9), (x + w / 2, y - e, 4.9), (x + w + e, y + d + e, 2.9), (x + w + e, y - e, 2.9)]
        for yy in (y, y + d):
            link('gable', [(x, yy, 3), (x + w, yy, 3), (x + w / 2, yy, 4.86)], [(0, 1, 2)], wall)
    else:
        r = [(x - e, y - e, 2.9), (x + w + e, y - e, 2.9), (x + w + e, y + d / 2, 4.9), (x - e, y + d / 2, 4.9), (x + w + e, y + d + e, 2.9), (x - e, y + d + e, 2.9)]
    link('roof', r, [(0, 1, 2, 3), (3, 2, 4, 5)], 'roof')
    for k in (.2, .7):
        for yy in (y, y + d):
            box(x + w * k - .8, yy - .05, .95, x + w * k + .8, yy + .05, 2.2, 'glass')
            box(x + w * k - .9, yy - .035, .85, x + w * k + .9, yy + .035, 2.3, 'trim')


def back():
    link('back wall', [(-7, 8.01, 0), (9.2, 8.01, 0), (9.2, 8.01, 3), (-7, 8.01, 3)], [(3, 2, 1, 0)], 'siding')
    box(-7.5, 8.46, 2.72, 9.7, 8.54, 2.9, 'trim')
    box(-2.6, 8, -.1, 4.6, 11.6, .03, 'concrete', .01)
    for x in (-.2, 2.2):
        box(x, 8, .02, x + .02, 11.6, .0315, 'dark')
    box(-2.6, 9.8, .02, 4.6, 9.82, .0315, 'dark')
    grass(-10, 11.65, 12, 24, 620000)
    grass(-10, 8.05, -2.65, 11.65, 75000)
    grass(4.65, 8.05, 12, 11.65, 75000)
    # fence, all the way round
    slats, rails = [], []
    g = np.random.default_rng(11)
    for a in np.arange(-10, 12, .15):
        slats.append((a, 24, .04, a + .137, 24.02, 1.8 + g.normal() * .008))
    for x in (-10, 12):
        for a in np.arange(8, 24, .15):
            slats.append((x - .01, a, .04, x + .01, a + .137, 1.8 + g.normal() * .008))
        rails += [(x - .05, 8, z, x + .05, 24, z + .08) for z in (.35, 1.4)] + [(x - .06, a, 0, x + .06, a + .1, 1.86) for a in np.arange(8, 24.1, 2.3)]
    rails += [(-10, 23.94, z, 12, 24, z + .08) for z in (.35, 1.4)] + [(a, 23.9, 0, a + .1, 24, 1.86) for a in np.arange(-10, 12, 2.3)]
    boxes('fence', slats, 'fence')
    boxes('fence rails', rails, 'fence')
    # shed
    box(6.6, 19.4, 0, 9.9, 22.6, 2.1, 'fence')
    link('roof', [(6.4, 19.1, 2.05), (6.4, 22.9, 2.05), (8.25, 22.9, 3.0), (8.25, 19.1, 3.0), (10.1, 22.9, 2.05), (10.1, 19.1, 2.05)], [(0, 1, 2, 3), (3, 2, 4, 5)], 'roof')
    link('gable', [(6.6, 19.4, 2.1), (9.9, 19.4, 2.1), (8.25, 19.4, 2.93)], [(0, 1, 2)], 'fence')
    for x0 in (7.5, 8.27):
        box(x0, 19.35, .05, x0 + .74, 19.42, 1.85, 'door', .008)
    for x0, x1 in ((7.42, 7.5), (9.01, 9.09)):
        box(x0, 19.33, .05, x1, 19.42, 1.93, 'trim')
    box(7.42, 19.33, 1.85, 9.09, 19.42, 1.93, 'trim')
    # picnic table
    parts = [(-.3 + i * .15, 13.6, .72, -.16 + i * .15, 15.5, .76) for i in range(5)]
    for s in (-.72, .92):
        parts += [(s - .13, 13.6, .42, s + .0, 15.5, .46), (s + .01, 13.6, .42, s + .14, 15.5, .46)]
    for y in (13.95, 15.05):
        parts += [(-.85, y, .36, 1.05, y + .05, .42), (-.28, y, .66, .44, y + .05, .72), (-.45, y - .02, 0, -.35, y + .03, .70), (.52, y - .02, 0, .62, y + .03, .70)]
    boxes('table', [(a - 3.2, b, c, d - 3.2, e, f) for a, b, c, d, e, f in parts], 'wood')
    # grill
    for x in (3.55, 4.15):
        cylinder(x, 9.3, .03, .02, .75, 'steel', 10)
    box(3.45, 9.05, .75, 4.25, 9.55, .95, 'steel', .03)
    box(3.45, 9.08, .95, 4.25, 9.52, 1.2, 'steel', .10)
    box(3.5, 9.0, 1.0, 4.2, 9.03, 1.03, 'metal', .01)
    # for the animals to come: water, a feeder, a dog house, beds to dig in
    cylinder(4.9, 15.2, 0, .10, .62, 'concrete', 16)
    cylinder(4.9, 15.2, .62, .36, .09, 'concrete')
    cylinder(4.9, 15.2, .70, .31, .015, 'water')
    cylinder(-1.2, 19.6, 0, .025, 1.75, 'steel', 10)
    box(-1.4, 19.4, 1.75, -1.0, 19.8, 1.78, 'wood')
    box(-1.32, 19.48, 1.78, -1.08, 19.72, 2.02, 'glass', .01)
    link('roof', [(-1.46, 19.36, 2.0), (-1.46, 19.84, 2.0), (-1.2, 19.84, 2.2), (-1.2, 19.36, 2.2), (-.94, 19.84, 2.0), (-.94, 19.36, 2.0)], [(0, 1, 2, 3), (3, 2, 4, 5)], 'wood')
    box(-9.3, 11.6, .05, -8.3, 12.9, .75, 'wood', .01)
    link('roof', [(-9.45, 11.5, .72), (-9.45, 13.0, .72), (-8.8, 13.0, 1.15), (-8.8, 11.5, 1.15), (-8.15, 13.0, .72), (-8.15, 11.5, .72)], [(0, 1, 2, 3), (3, 2, 4, 5)], 'roof')
    box(-8.31, 11.95, .06, -8.29, 12.55, .58, 'dark')
    for y0 in (17.4, 20.0):
        box(-9.4, y0, 0, -7.6, y0 + 1.9, .28, 'wood')
        box(-9.33, y0 + .07, .2, -7.67, y0 + 1.83, .285, 'mulch')
        foliage('vegetables', [((-9.0 + (k % 3) * .5, y0 + .4 + (k // 3) * .55, .38), .15) for k in range(9)], 2600, .035, 'bush')
    tree(-5.4, 21.2, 7, 21)
    foliage('hedge', [((x, 23.3, .5), .55) for x in np.arange(1.2, 5.6, .8)], 14000, .04, 'bush')


def around():
    house(-31, .5, 12, 8.5, 'brick', True)
    house(21.5, -.5, 12, 9, 'curtain', True)
    for x, w, c in ((-24, 12, 'curtain'), (-5, 13, 'brick'), (14, 12, 'siding')):
        house(x, 40, w, 8, c)
    for i, (x, y, h) in enumerate(((-18, 14, 9), (17.5, 13, 8), (-13, 31, 10), (3, 33, 9), (15, 30, 11), (24, 27, 10), (-26, 27, 11), (-36, -7, 9), (37, -6, 9))):
        tree(x, y, h, 40 + i)
    g = np.random.default_rng(5)  # a line of woods, so the world doesn't just stop
    a = np.linspace(0, math.tau, 150, endpoint=False)
    foliage('woods', [((math.cos(k) * 95 + g.normal() * 3, math.sin(k) * 95 + g.normal() * 3, 2.5 + g.uniform(0, 2)), g.uniform(4.5, 7)) for k in a], 90000, .75, 'leaf')
    for x, y, s in ((-9.0, -14.05, 1), (17, -22.0, -1), (-34, -14.05, 1)):  # street lamps
        cylinder(x, y, 0, .07, 6.2, 'steel', 12)
        box(x - .05, min(y, y - s * 1.7), 6.15, x + .05, max(y, y - s * 1.7), 6.25, 'steel')
        box(x - .13, y - s * 1.7 - .25, 6.08, x + .13, y - s * 1.7 + .25, 6.2, 'lamp', .02)
    box(-.98, -.12, 1.85, -.82, -.02, 2.1, 'lamp', .02)  # porch light


def build():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    materials()
    front()
    bell()
    back()
    around()


def bell():
    box(BELL[0] - .033, -.045, BELL[2] - .085, BELL[0] + .033, -.0, BELL[2] + .085, 'dark', .012)
    bpy.ops.mesh.primitive_cylinder_add(vertices=32, radius=.014, depth=.01, location=(BELL[0], -.046, BELL[2] - .03), rotation=(math.pi / 2, 0, 0))
    bpy.context.object.data.materials.append(M['lamp'])


def fingerprint(only=None):
    """Changes when anything in the world does. only: just the shapes and places of these."""
    h = hashlib.sha256(repr(sorted((k, str(v)) for k, v in CAMS.items())).encode())
    for o in sorted(bpy.data.objects, key=lambda o: o.name):
        if only is not None and o.name not in only:
            continue
        co = np.empty(len(o.data.vertices) * 3, np.float32)
        o.data.vertices.foreach_get('co', co)
        h.update(o.name.encode() + np.round(np.array(o.matrix_basis).ravel(), 4).astype(np.float32).tobytes() + np.round(co, 3).tobytes() + str([m.name for m in o.data.materials]).encode())
    for k in sorted(M) if only is None else ():  # weather may make things wet
        for n in M[k].node_tree.nodes:
            h.update((k + n.name + ' '.join(f'{i.name}={np.round(np.array(i.default_value), 4).tolist() if hasattr(i.default_value, "__len__") and not isinstance(i.default_value, str) else i.default_value}'
                                            for i in n.inputs if hasattr(i, 'default_value'))).encode())
    return h.hexdigest()[:16]


# --- light and weather; free to grow, it only adds
def sky(elevation=42, azimuth=215):
    w = bpy.data.worlds.new('w')
    bpy.context.scene.world = w
    w.use_nodes = True
    n, l = w.node_tree.nodes, w.node_tree.links
    t = n.new('ShaderNodeTexSky')
    for k in ('MULTIPLE_SCATTERING', 'NISHITA', 'HOSEK_WILKIE'):
        try:
            t.sky_type = k
            break
        except TypeError:
            pass
    if hasattr(t, 'sun_disc'):
        t.sun_disc = False
        t.sun_elevation = math.radians(elevation)
        t.sun_rotation = math.radians(azimuth)
    bg = next(x for x in n if x.type == 'BACKGROUND')
    # Clouds, drawn on the sky itself.
    co = n.new('ShaderNodeTexCoord')
    ns = n.new('ShaderNodeTexNoise')
    ns.inputs['Scale'].default_value, ns.inputs['Detail'].default_value = 2.2, 9
    mp = n.new('ShaderNodeMapping')
    mp.inputs['Scale'].default_value = (1, 1, 3.2)
    r = n.new('ShaderNodeValToRGB')
    r.color_ramp.elements[0].position, r.color_ramp.elements[1].position = .5, .72
    mx = n.new('ShaderNodeMix')
    mx.data_type = 'RGBA'
    l.new(co.outputs['Generated'], mp.inputs[0])
    l.new(mp.outputs[0], ns.inputs['Vector'])
    l.new(ns.outputs[0], r.inputs[0])
    l.new(r.outputs[0], mx.inputs[0])
    l.new(t.outputs[0], mx.inputs[6])
    mx.inputs[7].default_value = (5, 5.2, 5.6, 1)
    l.new(mx.outputs[2], bg.inputs[0])
    bg.inputs[1].default_value = .105
    s = bpy.data.lights.new('sun', 'SUN')
    s.energy, s.angle, s.color = 5.0, .009, (1, .94, .85)
    o = bpy.data.objects.new('sun', s)
    o.rotation_euler = (math.radians(90 - elevation), 0, math.radians(-38))
    put(o)


def lamp(kind, name, at, energy, color=(1, 1, 1), size=.1, look=None, angle=150):
    from mathutils import Vector
    d = bpy.data.lights.new(name, kind)
    d.energy, d.color = energy, color
    if kind == 'SPOT':
        d.spot_size, d.spot_blend = math.radians(angle), .6
    d.shadow_soft_size = size
    o = bpy.data.objects.new(name, d)
    o.location = at
    if look is not None:
        o.rotation_euler = (Vector(look) - Vector(at)).to_track_quat('-Z', 'Y').to_euler()
    return put(o)


def shader(name):
    return next(n for n in M[name].node_tree.nodes if n.type == 'BSDF_PRINCIPLED').inputs


def conditions(when='day', weather='clear', camera='driveway'):
    """Sets the light. Returns what to call before each picture, with its number."""
    S = bpy.context.scene
    if when == 'day':
        sky()
        S.view_settings.exposure = .1
        if weather != 'clear':
            n, l = S.world.node_tree.nodes, S.world.node_tree.links
            bg = next(x for x in n if x.type == 'BACKGROUND')
            for k in list(bg.inputs[0].links):
                l.remove(k)
            bg.inputs[0].default_value, bg.inputs[1].default_value = (.60, .66, .72, 1), .75
            bpy.data.lights['sun'].energy, bpy.data.lights['sun'].angle = .5, .9
            S.view_settings.exposure = .15
    else:
        w = bpy.data.worlds.new('night')
        S.world = w
        w.use_nodes = True
        bg = next(x for x in w.node_tree.nodes if x.type == 'BACKGROUND')
        bg.inputs[0].default_value, bg.inputs[1].default_value = (.010, .013, .02, 1), .6
        for x, y, s in ((-9.0, -14.05, 1), (17, -22.0, -1), (-34, -14.05, 1)):
            lamp('SPOT', 'street lamp', (x, y - s * 1.7, 6.0), 900, (1, .75, .45), .15, (x, y - s * 1.7, 0), 140)
        lamp('POINT', 'porch light', (-.9, -.2, 1.97), 12, (1, .8, .55), .05)
        i = shader('pane')
        i['Emission Color'].default_value, i['Emission Strength'].default_value = (1, .66, .33, 1), 1.6
        place, to, *_ = CAMS[camera]
        # The camera's own infrared light; what comes out is turned grey afterwards.
        lamp('SPOT', 'infrared', V(*place) + (V(*to) - V(*place)) / np.linalg.norm(V(*to) - V(*place)) * (.05 if camera == 'doorbell' else .35) + V(0, 0, -.04 if camera == 'doorbell' else -.22), dict(doorbell=38, driveway=800, front=750, backyard=1300)[camera], look=to, angle=165 if camera != 'front' else 178, size=.03)
        S.view_settings.exposure = 1.6
    if weather != 'rain':
        return lambda f: None
    for k in ('concrete', 'asphalt', 'roof'):
        shader(k)['Roughness'].default_value = .22
    n = 14000
    place = V(*CAMS[camera][0])
    out = unit2(V(*CAMS[camera][1]) - place)
    r = quads('rain', np.zeros((n, 3)), np.ones((n, 3)), np.ones((n, 3)), 'drop')

    def fall(f):
        g = np.random.default_rng(1000 + f)
        d = g.uniform(.8, 1, (n, 1)) ** 1 * np.sqrt(g.uniform(.03, 1, (n, 1))) * 16
        a = g.uniform(-1.5, 1.5, (n, 1))
        side = V(-out[1], out[0], 0)
        c = place + (out * np.cos(a) + side * np.sin(a)) * d
        c[:, 2] = g.uniform(-.1, 5.5, n)
        c[(c[:, 1] > -.62) & (c[:, 1] < 8.6), 2] = -5  # not under the roof
        u = np.cross(c - place, V(0, 0, 1))
        u /= np.linalg.norm(u, axis=1, keepdims=True)
        w = .00055 * np.sqrt(d + .5)
        v = np.stack([np.full(n, .012), np.zeros(n), g.uniform(.06, .12, n)], 1)
        r.data.vertices.foreach_set('co', np.stack([c - u * w - v, c + u * w - v, c + u * w + v, c - u * w + v], 1).ravel())
        r.data.update()
    return fall


unit2 = lambda v: V(v[0], v[1], 0) / math.hypot(v[0], v[1])
