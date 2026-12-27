# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A walking person, made of simple shapes and moved by hand-written bones. Everything in metres."""
import math
import bpy
import numpy as np

V = lambda *a: np.array(a, float)
unit = lambda v: v / (np.linalg.norm(v) or 1)
ease = lambda t: (lambda k: k * k * (3 - 2 * k))(min(1, max(0, t)))

# Standing, facing +y.
REST = dict(pelvis=V(0, 0, .95), chest=V(0, -.01, 1.28), neck=V(0, -.02, 1.49), head=V(0, .01, 1.64), top=V(0, .01, 1.80))
for s, n in ((-1, 'L'), (1, 'R')):
    REST |= {f'hip{n}': V(.095 * s, 0, .92), f'knee{n}': V(.10 * s, .012, .50), f'ankle{n}': V(.10 * s, -.02, .09), f'toe{n}': V(.115 * s, .17, .04),
             f'shoulder{n}': V(.185 * s, -.01, 1.42), f'elbow{n}': V(.245 * s, -.03, 1.13), f'wrist{n}': V(.265 * s, .02, .88), f'finger{n}': V(.27 * s, .04, .72)}
BONES = [('pelvis', 'chest'), ('chest', 'neck'), ('neck', 'top')]
for n in 'LR':
    BONES += [(f'hip{n}', f'knee{n}'), (f'knee{n}', f'ankle{n}'), (f'ankle{n}', f'toe{n}'),
              (f'shoulder{n}', f'elbow{n}'), (f'elbow{n}', f'wrist{n}'), (f'wrist{n}', f'finger{n}')]


def frame(a, b, side):
    y = unit(b - a)
    x = unit(side - y * np.dot(side, y))
    return np.stack([x, y, np.cross(x, y)], 1)


def blob(parts, voxel=.011, smooth=8):
    """One smooth skin around balls (centre, radii) and tapered limbs (a, b, ra, rb[, flatten])."""
    lo = np.min([np.minimum(p[0], p[1]) - .25 if len(p) > 3 else p[0] - p[1] - .05 for p in parts], 0)
    hi = np.max([np.maximum(p[0], p[1]) + .25 if len(p) > 3 else p[0] + p[1] + .05 for p in parts], 0)
    bm_objs = []
    for p in parts:
        if len(p) == 2:
            bpy.ops.mesh.primitive_uv_sphere_add(segments=32, ring_count=20, radius=1, location=p[0])
            o = bpy.context.object
            o.scale = p[1]
        else:
            a, b, ra, rb = p[:4]
            flat = p[4] if len(p) > 4 else 1
            n, m = 14, 28
            t = np.linspace(0, 1, n)
            rings = []
            f = frame(a, b, V(1, 0, 0))
            for k in t:
                r = ra + (rb - ra) * k
                ang = np.linspace(0, 2 * math.pi, m, endpoint=False)
                rings.append(a + (b - a) * k + np.outer(np.cos(ang) * r, f[:, 0]) + np.outer(np.sin(ang) * r * flat, f[:, 2]))
            v = np.concatenate(rings)
            faces = [(i * m + j, i * m + (j + 1) % m, (i + 1) * m + (j + 1) % m, (i + 1) * m + j) for i in range(n - 1) for j in range(m)]
            faces += [tuple(range(m))[::-1], tuple(range((n - 1) * m, n * m))]
            me = bpy.data.meshes.new('limb')
            me.from_pydata(v.tolist(), [], faces)
            o = bpy.data.objects.new('limb', me)
            bpy.context.collection.objects.link(o)
        bm_objs.append(o)
    bpy.ops.object.select_all(action='DESELECT')
    for o in bm_objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = bm_objs[0]
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    if len(bm_objs) > 1:
        bpy.ops.object.join()
    o = bpy.context.object
    for kind, kw in (('REMESH', dict(mode='VOXEL', voxel_size=voxel)), ('SMOOTH', dict(factor=.6, iterations=smooth))):
        m = o.modifiers.new(kind, kind)
        for k, x in kw.items():
            setattr(m, k, x)
        bpy.ops.object.modifier_apply(modifier=m.name)
    bpy.ops.object.shade_smooth()
    return o


class Person:
    def __init__(self, mats, face_mats, wears=('cap', 'glasses', 'beard'), pointing=True):
        """wears: any of cap, glasses, eyes, beard, hood (down); without a cap there is hair.
        pointing: the right hand has one finger out all the time."""
        R, L = REST, []
        shirt = [(V(0, 0, 1.30), V(.158, .112, .19)), (V(0, 0, 1.12), V(.15, .112, .18)), (V(0, 0, 1.0), V(.16, .118, .09)),
                 (V(0, -.015, 1.43), V(.135, .080, .055)), (V(0, -.012, 1.49), V(.072, .070, .040)), (V(0, -.012, 1.52), V(.064, .064, .016))]
        trousers = [(V(0, -.005, .95), V(.165, .122, .10)), (V(.07, -.03, .90), V(.095, .10, .09)), (V(-.07, -.03, .90), V(.095, .10, .09))]
        skin = [(R['neck'] - V(0, 0, .03), R['head'] - V(0, 0, .04), .058, .056)]
        head = [(V(0, .0, 1.70), V(.078, .098, .095)), (V(0, .028, 1.635), V(.062, .072, .075)), (V(0, .055, 1.585), V(.040, .034, .030)),
                (V(0, .101, 1.655), V(.013, .018, .022)), (V(0, .088, 1.682), V(.010, .018, .030)), (V(0, .083, 1.704), V(.052, .016, .011)),
                (V(0, .090, 1.612), V(.024, .012, .007)), (V(0, .088, 1.600), V(.021, .012, .007)),
                (V(.079, -.004, 1.665), V(.010, .021, .032)), (V(-.079, -.004, 1.665), V(.010, .021, .032)),
                (V(.034, .058, 1.648), V(.030, .026, .030)), (V(-.034, .058, 1.648), V(.030, .026, .030)),
                (V(.030, .035, 1.610), V(.034, .040, .036)), (V(-.030, .035, 1.610), V(.034, .040, .036))]
        shoes = []
        for s, n in ((-1, 'L'), (1, 'R')):
            sh, el, wr, fi = (R[k + n] for k in ('shoulder', 'elbow', 'wrist', 'finger'))
            shirt += [(sh + V(-.012 * s, 0, -.012), V(.056, .058, .056)), (sh, el, .054, .049), (el, V(.053, .053, .053)), (el, wr, .053, .040), (wr, V(.041, .041, .02))]
            skin += [(wr - (fi - wr) * .2, wr + (fi - wr) * .25, .027, .029), (wr + (fi - wr) * .45, V(.022, .040, .050))]
            u = fi - wr
            if n == 'L' or not pointing:
                skin += [(wr + u * .75 + V(0, d, 0), wr + u * 1.2 + V(0, d * 1.1, -.01 * (abs(d) < .02)), .0095, .008) for d in (-.027, -.009, .009, .027)]
                skin += [(wr + u * .35 + V(0, .03, 0), wr + u * .75 + V(-.01 * s, .062, 0), .012, .009)]
            else:  # one finger out, the others folded into the palm
                skin += [(wr + u * .7 + V(0, .026, 0), wr + u * 1.28 + V(-.004, .028, 0), .0105, .0082)]
                skin += [(wr + u * .72 + V(-.004, d, 0), wr + u * .92 + V(-.022, d, 0), .0115, .0105) for d in (.006, -.012, -.029)]
                skin += [(wr + u * .92 + V(-.022, d, 0), wr + u * .72 + V(-.036, d, 0), .0100, .0090) for d in (.006, -.012, -.029)]
                skin += [(wr + u * .30 + V(-.008, .030, 0), wr + u * .68 + V(-.034, .030, 0), .0125, .0100)]
            hp, kn, an, to = (R[k + n] for k in ('hip', 'knee', 'ankle', 'toe'))
            trousers += [(hp, kn, .092, .064), (kn, V(.064, .066, .066)), (kn, an, .064, .056), (an + V(0, 0, .03), an + V(0, 0, -.045), .060, .064)]
            shoes += [(an + V(0, 0, .11), an + V(0, 0, -.05), .036, .040), (an + V(0, -.012, -.035), V(.043, .058, .052)), (an + V(.004 * s, .06, -.045), to + V(0, 0, -.004), .044, .042, .75), (to + V(0, .02, -.005), V(.043, .055, .033))]
        self.parts = []
        for name, parts, mat, vox in (('shirt', shirt, mats['shirt'], .010), ('trousers', trousers, mats['trousers'], .010), ('skin', skin, mats['skin'], .0034),
                                      ('head', head, mats['skin'], .004), ('shoes', shoes, mats['shoes'], .008)):
            o = blob(parts, vox, 16 if name == 'head' else 9 if name == 'skin' else 10)
            o.name = name
            o.data.materials.clear()
            o.data.materials.append(mat)
            self.add(o, name)
        # Cap, glasses, beard: they ride along with the head.
        extra = []
        if 'cap' in wears:
            cap = blob([(V(0, -.004, 1.728), V(.086, .107, .082))], .005, 3)
            v = cap.data.vertices
            for q in v:
                q.co.z = max(q.co.z, 1.722)
            extra.append((cap, face_mats['cap']))
            n = 24
            a = np.linspace(-1.25, 1.25, n)
            inner = np.stack([np.sin(a) * .083, .0 + np.cos(a) * .100, np.full(n, 1.727)], 1)
            outer = np.stack([np.sin(a) * .088, .03 + np.cos(a) * .150, 1.722 - np.sin(a) ** 2 * .012], 1)
            me = bpy.data.meshes.new('brim')
            vv = np.concatenate([inner, outer, inner - V(0, 0, .004), outer - V(0, 0, .004)])
            ff = [(i, i + 1, n + i + 1, n + i) for i in range(n - 1)] + [(2 * n + i, 3 * n + i, 3 * n + i + 1, 2 * n + i + 1) for i in range(n - 1)]
            ff += [(n + i, n + i + 1, 3 * n + i + 1, 3 * n + i) for i in range(n - 1)]
            me.from_pydata(vv.tolist(), [], ff)
            brim = bpy.data.objects.new('brim', me)
            bpy.context.collection.objects.link(brim)
            extra.append((brim, face_mats['cap']))
            extra.append((blob([(V(0, .018, 1.735), V(.0805, .100, .004))], .003, 0), face_mats['cap']))
        else:
            extra.append((blob([(V(0, -.020, 1.728), V(.086, .100, .082)), (V(0, .045, 1.768), V(.066, .052, .032))], .004, 6), face_mats['hair']))
        if 'eyes' in wears:
            for s in (-1, 1):
                extra.append((blob([(V(.033 * s, .086, 1.680), V(.0125, .007, .0085))], .002, 1), face_mats['white']))
                extra.append((blob([(V(.032 * s, .0915, 1.680), V(.0062, .004, .0066))], .0012, 1), face_mats['lens']))
                extra.append((blob([(V(.020 * s, .095, 1.703), V(.046 * s, .088, 1.704), .0032, .0026)], .0016, 1), face_mats['hair']))
            extra.append((blob([(V(-.019, .0985, 1.6065), V(.019, .0985, 1.6065), .0022, .0022)], .0012, 0), face_mats['hair']))
        if 'glasses' in wears:
            for s in (-1, 1):
                extra.append((blob([(V(.034 * s, .092, 1.681), V(.027, .010, .021))], .003, 2), face_mats['lens']))
                extra.append((blob([(V(.060 * s, .090, 1.688), V(.080 * s, .0, 1.682), .0028, .0028)], .0016, 0), face_mats['frame']))
            extra.append((blob([(V(-.012, .104, 1.686), V(.012, .104, 1.686), .003, .003)], .0016, 0), face_mats['frame']))
        extra.append((blob([(V(0, -.035, 1.67), V(.079, .068, .062))], .005, 2), face_mats['hair']))
        if 'beard' in wears:
            beard = blob([(V(0, .050, 1.590), V(.050, .046, .036)), (V(.040, .030, 1.612), V(.030, .046, .036)), (V(-.040, .030, 1.612), V(.030, .046, .036)),
                          (V(0, .091, 1.632), V(.034, .019, .0085))], .003, 6)
            extra.append((beard, face_mats['hair']))
        for o, m in extra:
            o.data.materials.clear()
            o.data.materials.append(m)
            self.add(o, 'head')
        if 'hood' in wears:
            o = blob([(V(.06 * k, -.075 - .02 * (1 - abs(k)), 1.475), V(.065, .050, .050)) for k in (-1, 0, 1)] + [(V(.088 * k, -.07, 1.475), V(.050 * k, .072, 1.425), .040, .022) for k in (-1, 1)], .006, 8)
            o.data.materials.clear()
            o.data.materials.append(mats['shirt'])
            self.add(o, 'shirt')

    def add(self, o, kind):
        n = len(o.data.vertices)
        co = np.empty(n * 3)
        o.data.vertices.foreach_get('co', co)
        co = co.reshape(-1, 3)
        w = np.zeros((n, len(BONES)))
        for i, (a, b) in enumerate(BONES):
            A, B = REST[a], REST[b]
            allowed = dict(shirt=not a.startswith(('hip', 'knee', 'ankle', 'wrist')) and a != 'neck', trousers=a.startswith(('pelvis', 'hip', 'knee')),
                           skin=a.startswith(('neck', 'wrist')), head=a == 'neck', shoes=a.startswith('ankle'))[kind]
            if not allowed:
                continue
            t = np.clip(((co - A) @ (B - A)) / np.dot(B - A, B - A), 0, 1)
            d = np.linalg.norm(co - A - t[:, None] * (B - A), axis=1)
            if a in ('pelvis', 'chest'):
                d = np.maximum(d - (.10 if kind == 'shirt' else .07), .004)
            if a[-1] in 'LR':
                d = d + np.where(co[:, 0] * (1 if a[-1] == 'R' else -1) < -.01, 1, 0)
            w[:, i] = 1 / (d + .004) ** 5
        self.parts.append((o, co, w / w.sum(1, keepdims=True)))

    def pose(self, J, side, root, yaw):
        """J: where the joints go; side: the body's own idea of right, for each bone."""
        c, s = math.cos(yaw), math.sin(yaw)
        W = np.array([[c, -s, 0], [s, c, 0], [0, 0, 1]])
        T = []
        for a, b in BONES:
            r = frame(REST[b], REST[a], V(1, 0, 0)) if False else frame(REST[a], REST[b], V(1, 0, 0))
            p = frame(J[a], J[b], side.get(a, V(1, 0, 0)))
            T.append((W @ p @ r.T, REST[a], W @ J[a] + root))
        for o, co, w in self.parts:
            out = np.zeros_like(co)
            for i, (M, A, P) in enumerate(T):
                k = w[:, i] > 1e-4
                if k.any():
                    out[k] += w[k, i:i + 1] * ((co[k] - A) @ M.T + P)
            total = np.where(w > 1e-4, w, 0).sum(1, keepdims=True)
            o.data.vertices.foreach_set('co', (out / total).ravel())
            o.data.update()

    def walk(self, t, root, yaw, ph, going, base, ground, arms, look=V(0, .065, 0), turn=0.):
        """One moment of walking or standing. ph: steps taken / 2; going: 0 stands, 1 walks; base: height under the feet;
        arms(n, sg, W, bob): wrist, fingers, side of the hand and where the elbow points; look: the head leans; turn: the head turns (left is plus)."""
        c, sn = math.cos(yaw), math.sin(yaw)
        W = np.array([[c, -sn, 0], [sn, c, 0], [0, 0, 1]])
        J, side = {}, {}
        sway = math.sin(ph * math.tau) * .018 * going
        bob = (math.cos(ph * 2 * math.tau) * .014 - .028) * going - .008 + math.sin(t * 1.6) * .002
        J['pelvis'] = V(sway, 0, .95 + bob)
        lean = .035 * going
        J['chest'] = J['pelvis'] + V(-sway * .6, -.01 + lean * .6, .33)
        J['neck'] = J['chest'] + V(-sway * .3, -.01 + lean * .4, .21)
        J['head'] = J['neck'] + V(0, .03, .15)
        ahead = V(0, .03, 0) + look
        J['top'] = J['neck'] + V(ahead[0] * math.cos(turn) - ahead[1] * math.sin(turn), ahead[0] * math.sin(turn) + ahead[1] * math.cos(turn), .31 + ahead[2])
        if turn:
            side['neck'] = V(math.cos(turn), math.sin(turn), 0)
        twist = math.sin(ph * math.tau) * .10 * going
        for sg, n, off in ((-1, 'L', 0.), (1, 'R', .5)):
            hip = J['pelvis'] + V(.095 * sg, sg * twist * .3, -.03)
            p = (ph + off) % 1
            if p < .6:
                k = p / .6
                y, z, pitch = .37 - k * .79, 0, (-.32 * max(0, 1 - k * 6) + .55 * max(0, (k - .68) / .32) ** 1.5)
            else:
                k = (p - .6) / .4
                e = ease(k)
                y, z, pitch = -.42 + e * .79, .075 * math.sin(math.pi * k) + .02 * math.sin(math.pi * k * 2), .55 * (1 - ease(k * 1.7)) - .32 * ease((k - .5) * 2)
            y, z, pitch = y * going, z * going, pitch * going
            w = W @ V(.10 * sg, y, 0) + root
            lift = ground(w[0], w[1]) - base
            if p >= .6 and going > .1:  # over the step, not through it
                lift = max(lift, ground(*(W @ V(.1 * sg, .37, 0) + root)[:2]) - base)
            ankle = V(.10 * sg, y - .02 + math.sin(pitch) * .02, .09 + z + lift + max(0, math.sin(pitch)) * .15)
            knee, ankle = two_bone(hip, ankle, .42, .412, V(.05 * sg, 1, 0))
            J[f'hip{n}'], J[f'knee{n}'], J[f'ankle{n}'] = hip, knee, ankle
            J[f'toe{n}'] = ankle + V(.018 * sg, .19 * math.cos(pitch) + -.05 * math.sin(pitch), -.05 * math.cos(pitch) - .19 * math.sin(pitch))
            sh = J['chest'] + V(.185 * sg, -.01 - sg * twist * .4, .145)
            hold, fingers, side[f'wrist{n}'], elbow = arms(n, sg, W, bob)
            el, wr = two_bone(sh, hold, .30, .262, elbow)
            J[f'shoulder{n}'], J[f'elbow{n}'], J[f'wrist{n}'], J[f'finger{n}'] = sh, el, wr, wr + fingers
        self.pose(J, side, root + V(0, 0, base), yaw)
        return W, bob

def smooth_route(p, n=60):
    """A curve through these places, and how far along each bit of it is."""
    p = [2 * p[0] - p[1], *p, 2 * p[-1] - p[-2]]
    out = []
    for i in range(1, len(p) - 2):
        a, b, c, d = p[i - 1:i + 3]
        for t in np.linspace(0, 1, n, endpoint=False):
            out.append(.5 * (2 * b + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t * t + (3 * b - a - 3 * c + d) * t ** 3))
    out = np.array(out + [p[-2]])
    s = np.concatenate([[0], np.cumsum(np.linalg.norm(np.diff(out, axis=0), axis=1))])
    return out, s


def two_bone(a, target, l1, l2, bend):
    """The middle joint, bent towards `bend`, and the end, as close to the target as it gets."""
    d = target - a
    n = min(np.linalg.norm(d), (l1 + l2) * .9995)
    u = unit(d)
    x = (l1 * l1 - l2 * l2 + n * n) / (2 * n)
    h = math.sqrt(max(l1 * l1 - x * x, 0))
    side = unit(bend - u * np.dot(bend, u))
    return a + u * x + side * h, a + u * n
