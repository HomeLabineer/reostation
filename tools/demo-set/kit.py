# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Shapes and materials that the world and the events are made of."""
import math

import bpy
import numpy as np

V = lambda *a: np.array(a, float)
rng = np.random.default_rng(7)  # for the world only; events bring their own


def put(o):
    bpy.context.scene.collection.objects.link(o)
    return o


# --- materials
def mat(name, color, rough=.7, metal=0, noise=0, scale=5, bump=0, bscale=60, spec=.5, second=None, emit=0, detail=6):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    n, l = m.node_tree.nodes, m.node_tree.links
    b = next(x for x in n if x.type == 'BSDF_PRINCIPLED')
    b.inputs['Base Color'].default_value = (*color, 1)
    b.inputs['Roughness'].default_value = rough
    b.inputs['Metallic'].default_value = metal
    b.inputs['Specular IOR Level'].default_value = spec
    if emit:
        b.inputs['Emission Color'].default_value = (*color, 1)
        b.inputs['Emission Strength'].default_value = emit
    if noise or bump:
        co = n.new('ShaderNodeTexCoord')
    if noise:
        t = n.new('ShaderNodeTexNoise')
        t.inputs['Scale'].default_value = scale
        t.inputs['Detail'].default_value = detail
        r = n.new('ShaderNodeValToRGB')
        r.color_ramp.elements[0].position, r.color_ramp.elements[1].position = .3, .7
        r.color_ramp.elements[0].color = (*[c * (1 - noise) for c in color], 1)
        r.color_ramp.elements[1].color = (*(second or [min(1, c * (1 + noise)) for c in color]), 1)
        l.new(co.outputs['Object'], t.inputs['Vector'])
        l.new(t.outputs[0], r.inputs[0])
        l.new(r.outputs[0], b.inputs['Base Color'])
    if bump:
        t = n.new('ShaderNodeTexNoise')
        t.inputs['Scale'].default_value = bscale
        t.inputs['Detail'].default_value = 5
        p = n.new('ShaderNodeBump')
        p.inputs['Strength'].default_value = bump
        p.inputs['Distance'].default_value = .02
        l.new(co.outputs['Object'], t.inputs['Vector'])
        l.new(t.outputs[0], p.inputs['Height'])
        l.new(p.outputs[0], b.inputs['Normal'])
    return m


M = {}


def materials():
    M.update(
    siding=mat('siding', (.52, .58, .60), .6, noise=.06, scale=2, bump=.15, bscale=40), trim=mat('trim', (.82, .82, .80), .5, noise=.04, scale=3),
    concrete=mat('concrete', (.27, .255, .235), .9, noise=.28, scale=1.6, bump=.35, bscale=90, detail=12), asphalt=mat('asphalt', (.075, .075, .08), .92, noise=.3, scale=2.5, bump=.6, bscale=160, detail=12),
    soil=mat('soil', (.075, .125, .03), 1, noise=.35, scale=1.2), glass=mat('glass', (.02, .025, .03), .04, spec=.9), pane=mat('pane', (.021, .025, .03), .04, spec=.9), door=mat('door', (.25, .055, .04), .35, noise=.08, scale=4),
    garage=mat('garage', (.74, .74, .72), .5, noise=.03), roof=mat('roof', (.075, .07, .07), .95, noise=.45, scale=9, bump=.8, bscale=30), brick=mat('brick', (.30, .13, .09), .9, noise=.35, scale=12, bump=.5),
    metal=mat('metal', (.6, .6, .6), .3, 1), dark=mat('dark', (.02, .02, .022), .5), tyre=mat('tyre', (.018, .018, .018), .85, bump=.3), van=mat('van', (.80, .81, .82), .22, noise=.03, scale=1),
    amber=mat('amber', (.86, .38, .035), .3), navy=mat('navy', (.018, .032, .055), .35), lamp=mat('lamp', (.9, .9, .85), .1), red=mat('red', (.45, .01, .01), .2),
    bark=mat('bark', (.13, .09, .06), .95, noise=.4, scale=9, bump=1, bscale=25), leaf=mat('leaf', (.055, .14, .025), .6, noise=.5, scale=1.3, second=(.12, .24, .04)),
    bush=mat('bush', (.03, .09, .02), .6, noise=.5, scale=2.5, second=(.07, .16, .03)), blade=mat('blade', (.21, .34, .07), .7, noise=.35, scale=.7, second=(.33, .47, .11)),
    card=mat('card', (.42, .27, .14), .85, noise=.1, scale=8, bump=.1), tape=mat('tape', (.50, .36, .20), .25), paper=mat('paper', (.85, .85, .82), .6), doormat=mat('mat', (.06, .045, .035), 1, bump=1, bscale=200),
    brass=mat('brass', (.6, .4, .15), .25, 1), curtain=mat('curtain', (.55, .52, .46), .9), mulch=mat('mulch', (.09, .045, .025), 1, noise=.5, scale=20, bump=1, bscale=50),
        wood=mat('wood', (.20, .115, .06), .75, noise=.35, scale=6, bump=.3, bscale=30), fence=mat('fence', (.27, .20, .14), .85, noise=.3, scale=3, bump=.4, bscale=35), water=mat('water', (.02, .06, .07), .05),
        drop=mat('drop', (.75, .78, .82), .2, emit=.12), steel=mat('steel', (.05, .05, .055), .35, .6))


# --- shapes
def link(name, verts, faces, m, smooth=False):
    me = bpy.data.meshes.new(name)
    me.from_pydata(np.asarray(verts, float).tolist(), [], faces)
    me.materials.append(M[m] if isinstance(m, str) else m)
    o = bpy.data.objects.new(name, me)
    put(o)
    if smooth:
        me.shade_smooth()
    return o


def box(x0, y0, z0, x1, y1, z1, m, bevel=0, name='box'):
    v = [(x, y, z) for x in (x0, x1) for y in (y0, y1) for z in (z0, z1)]
    o = link(name, v, [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)], m)
    if bevel:
        b = o.modifiers.new('b', 'BEVEL')
        b.width, b.segments = bevel, 3
    return o


def quads(name, centre, u, v, m):
    """Many small quads at once: leaves."""
    n = len(centre)
    p = np.stack([centre - u - v, centre + u - v, centre + u + v, centre - u + v], 1).reshape(-1, 3)
    me = bpy.data.meshes.new(name)
    me.vertices.add(4 * n)
    me.vertices.foreach_set('co', p.ravel())
    me.loops.add(4 * n)
    me.loops.foreach_set('vertex_index', np.arange(4 * n))
    me.polygons.add(n)
    me.polygons.foreach_set('loop_start', np.arange(n) * 4)
    me.update(calc_edges=True)
    me.materials.append(M[m])
    o = bpy.data.objects.new(name, me)
    put(o)
    return o


def foliage(name, blobs, count, size, m):
    r = np.array([b[1] for b in blobs])
    pick = rng.choice(len(blobs), count, p=r ** 2 / (r ** 2).sum())
    d = rng.normal(size=(count, 3))
    d /= np.linalg.norm(d, axis=1, keepdims=True)
    c = np.array([b[0] for b in blobs])[pick] + d * r[pick, None] * rng.uniform(.72, 1.06, (count, 1)) * [1, 1, .85]
    u = np.cross(d + rng.normal(size=(count, 3)) * .7, rng.normal(size=(count, 3)))
    u /= np.linalg.norm(u, axis=1, keepdims=True)
    v = np.cross(u, d)
    s = size * rng.uniform(.6, 1.2, (count, 1))
    return quads(name, c, u * s * .5, v * s, m)


def tree(x, y, h=7, seed=0):
    bpy.ops.mesh.primitive_cylinder_add(vertices=14, radius=.17, depth=h * .6, location=(x, y, h * .3))
    bpy.context.object.data.materials.append(M['bark'])
    g = np.random.default_rng(seed)
    foliage('tree', [((x + g.normal() * h * .14, y + g.normal() * h * .14, h * (.68 + g.normal() * .09)), h * g.uniform(.13, .2)) for _ in range(11)], 15000, .085, 'leaf')


def grass(x0, y0, x1, y1, n):
    c = np.stack([rng.uniform(x0, x1, n), rng.uniform(y0, y1, n), np.zeros(n)], 1)
    a = rng.uniform(0, math.tau, n)
    h = rng.uniform(.035, .085, n)
    side = np.stack([np.cos(a), np.sin(a), 0 * a], 1) * .0045
    lean = np.stack([rng.normal(0, .025, n), rng.normal(0, .025, n), h], 1)
    p = np.stack([c - side, c + side, c + lean], 1).reshape(-1, 3)
    me = bpy.data.meshes.new('grass')
    me.vertices.add(3 * n)
    me.vertices.foreach_set('co', p.ravel())
    me.loops.add(3 * n)
    me.loops.foreach_set('vertex_index', np.arange(3 * n))
    me.polygons.add(n)
    me.polygons.foreach_set('loop_start', np.arange(n) * 3)
    me.update(calc_edges=True)
    me.materials.append(M['blade'])
    put(bpy.data.objects.new('grass', me))


def boards(x0, x1, z0, z1, y=0, step=.16, m='siding'):
    v, f = [], []
    z = z0
    while z < z1 - .01:
        t = min(z + step, z1)
        i = len(v)
        v += [(x0, y - .022, z), (x1, y - .022, z), (x1, y - .004, t), (x0, y - .004, t), (x0, y, z), (x1, y, z)]
        f += [(i, i + 1, i + 2, i + 3), (i + 4, i + 5, i + 1, i)]
        z += step
    link('siding', v, f, m)


def window(x, z, w, h, y=0, m='glass'):
    box(x - w / 2 - .09, y - .06, z - h / 2 - .09, x + w / 2 + .09, y + .02, z + h / 2 + .09, 'trim', .008)
    box(x - w / 2, y - .066, z - h / 2, x + w / 2, y, z + h / 2, m)
    box(x - .02, y - .075, z - h / 2, x + .02, y, z + h / 2, 'trim')
    box(x - w / 2, y - .075, z - .018, x + w / 2, y, z + .018, 'trim')
    box(x - w / 2 - .14, y - .10, z - h / 2 - .13, x + w / 2 + .14, y + .02, z - h / 2 - .08, 'trim', .008)


def boxes(name, all_, m):
    """Many plain boxes as one thing: x0, y0, z0, x1, y1, z1 each."""
    v, f = [], []
    for x0, y0, z0, x1, y1, z1 in all_:
        i = len(v)
        v += [(x, y, z) for x in (x0, x1) for y in (y0, y1) for z in (z0, z1)]
        f += [tuple(i + k for k in q) for q in ((0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3))]
    return link(name, v, f, m)


def cylinder(x, y, z, r, h, m, sides=28):
    bpy.ops.mesh.primitive_cylinder_add(vertices=sides, radius=r, depth=h, location=(x, y, z + h / 2))
    bpy.context.object.data.materials.append(M[m])
    return bpy.context.object
