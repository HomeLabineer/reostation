# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A four-legged animal that stands, trots and gallops. Everything in metres; it faces +y.

shape: what differs from a medium-sized dog, as {joint: place}. Legs are given for the right side.
"""
import math

import bpy
import numpy as np
from person import V, blob, frame, two_bone, unit

DOG = dict(rump=V(0, -.27, .50), chest=V(0, .22, .49), withers=V(0, .31, .55), skull=V(0, .46, .72), nose=V(0, .655, .675),
           tail=V(0, -.35, .53), tail2=V(0, -.50, .52), tail3=V(0, -.64, .57),
           hip=V(.075, -.25, .46), knee=V(.095, -.17, .285), hock=V(.088, -.335, .155), paw=V(.088, -.285, .03), toe=V(.088, -.22, .022),
           shoulder=V(.075, .25, .42), elbow=V(.088, .17, .285), wrist=V(.082, .205, .115), hand=V(.082, .235, .03), finger=V(.082, .30, .022))
LEGS = (('hip', 'knee', 'hock', 'paw', 'toe'), ('shoulder', 'elbow', 'wrist', 'hand', 'finger'))
MIRROR = V(-1, 1, 1)
ease = lambda t: (lambda k: k * k * (3 - 2 * k))(min(1, max(0, t)))


class Animal:
    def __init__(self, coat, dark, collar=None, shape=None):
        r = DOG | (shape or {})
        self.rest = {k: r[k] for k in ('rump', 'chest', 'withers', 'skull', 'nose', 'tail', 'tail2', 'tail3')}
        self.bones = [('rump', 'chest'), ('chest', 'withers'), ('withers', 'skull'), ('skull', 'nose'), ('rump', 'tail'), ('tail', 'tail2'), ('tail2', 'tail3')]
        self.thick = [.12, .11, .07, .06, .05, .02, .015]
        for n, m in (('L', MIRROR), ('R', V(1, 1, 1))):
            for leg in LEGS:
                self.rest |= {k + n: r[k] * m for k in leg}
                self.bones += [(a + n, b + n) for a, b in zip(leg, leg[1:])]
                self.thick += [.055, .03, .02, .02]
        R = self.rest
        p = [(R['rump'] + V(0, .02, -.02), V(.105, .13, .115)), (R['rump'] * .5 + R['chest'] * .5 + V(0, 0, -.022), V(.108, .27, .122)),
             (R['chest'] + V(0, -.01, -.045), V(.112, .165, .150)), (R['withers'] + V(0, -.03, -.05), V(.085, .10, .115)),
             (R['withers'] + V(0, -.03, -.03), R['skull'] + V(0, -.02, -.02), .088, .060),
             (R['skull'], V(.064, .075, .062)), (R['skull'] + V(0, .05, -.018), R['nose'] + V(0, -.015, -.004), .046, .028),
             (R['skull'] + V(0, .06, -.045), R['nose'] + V(0, -.035, -.028), .030, .018),
             (R['rump'] + V(0, -.07, .02), R['tail'], .042, .028), (R['tail'], R['tail2'], .028, .024), (R['tail2'], R['tail3'], .024, .009)]
        for n in 'LR':
            a, b, c, d, e = (R[k + n] for k in LEGS[0])
            p += [(a + V(0, .02, -.03), V(.050, .095, .10)), (a, b, .075, .045), (b, c, .042, .020), (c, d, .021, .021), (d, e, .024, .021)]
            a, b, c, d, e = (R[k + n] for k in LEGS[1])
            p += [(a + V(0, -.01, -.02), V(.045, .075, .10)), (a, b, .058, .036), (b, c, .034, .022), (c, d, .022, .022), (d, e, .025, .022)]
        self.parts = []
        self.add(blob(p, .0075, 7), coat, None)
        s, no = R['skull'], R['nose']
        ears = blob([q for k in (-1, 1) for q in ((s + V(.050 * k, -.02, .038), s + V(.080 * k, .004, -.050), .028, .036, .4), (s + V(.080 * k, .005, -.062), V(.013, .036, .034)))], .004, 4)
        self.add(ears, coat, 3)
        self.add(blob([(no + V(0, .004, .010), V(.020, .015, .015))] + [(s + V(.037 * k, .052, .016), V(.010, .010, .011)) for k in (-1, 1)], .0028, 2), dark, 3)
        if collar:
            a = R['withers'] * .45 + R['skull'] * .55
            u = unit(R['skull'] - R['withers'])
            self.add(blob([(a - u * .010, a + u * .010, .082, .079)], .005, 2), collar, 2)
        self.lengths = {k + n: float(np.linalg.norm(R[k2 + n] - R[k + n])) for n in 'LR' for leg in LEGS for k, k2 in zip(leg, leg[1:])}

    def add(self, o, material, bone):
        o.data.materials.clear()
        o.data.materials.append(material)
        n = len(o.data.vertices)
        co = np.empty(n * 3)
        o.data.vertices.foreach_get('co', co)
        co = co.reshape(-1, 3)
        w = np.zeros((n, len(self.bones)))
        if bone is not None:
            w[:, bone] = 1
        else:
            for i, (a, b) in enumerate(self.bones):
                A, B = self.rest[a], self.rest[b]
                t = np.clip((co - A) @ (B - A) / np.dot(B - A, B - A), 0, 1)
                d = np.maximum(np.linalg.norm(co - A - t[:, None] * (B - A), axis=1) - self.thick[i], 0)
                if a[-1] in 'LR':
                    d = d + np.where(co[:, 0] * (1 if a[-1] == 'R' else -1) < -.005, 1, 0)
                w[:, i] = 1 / (d + .012) ** 4
        self.parts.append((o, co, w / w.sum(1, keepdims=True)))

    @property
    def objects(self):
        return [o for o, *_ in self.parts]

    def pose(self, root, yaw, phase=0., stride=1., going=0., gallop=0., look=(0., 0.), down=0., wag=0., breath=0.):
        """phase: steps taken; stride: metres in one; going: 0 stands, 1 moves; look: head to the left and up, in radians; down: nose to the ground."""
        R, J, side = self.rest, {}, {}
        turn = phase * math.tau
        up = (.014 * (1 - gallop) * math.cos(2 * turn) + .035 * gallop * math.sin(turn + .6) - .022) * going + .003 * breath
        rock = gallop * going * .10 * math.sin(turn - .9)
        for k in ('rump', 'chest', 'withers', 'tail'):
            y, z = R[k][1], R[k][2]
            J[k] = V(0, y, z + up + y * rock - .06 * down * max(0, y))
        neck, muzzle = R['skull'] - R['withers'], R['nose'] - R['skull']
        l, u = look
        # Lowering the head swings the whole neck forward and down.
        a = -1.62 * down + u * .3 - (.35 * gallop + .12) * going + .05 * going * math.sin(2 * turn)
        rx = lambda v, q: V(v[0], v[1] * math.cos(q) - v[2] * math.sin(q), v[1] * math.sin(q) + v[2] * math.cos(q))
        rz = lambda v, q: V(v[0] * math.cos(q) - v[1] * math.sin(q), v[0] * math.sin(q) + v[1] * math.cos(q), v[2])
        J['skull'] = J['withers'] + rz(rx(neck, a), l * .45)
        J['nose'] = J['skull'] + rz(rx(muzzle, -.55 * down + u * .7), l)
        side['withers'], side['skull'] = rz(V(1, 0, 0), l * .45), rz(V(1, 0, 0), l)
        t2, t3 = R['tail2'] - R['tail'], R['tail3'] - R['tail2']
        lift = -.5 * going * gallop - .25
        J['tail2'] = J['tail'] + rz(rx(t2, lift), wag * .55)
        J['tail3'] = J['tail2'] + rz(rx(t3, lift * 1.5), wag * 1.0)
        duty = .5 - .18 * gallop
        half = duty * stride / 2
        for leg, bend, starts in ((LEGS[0], 1, dict(L=(0., 0.), R=(.5, .12))), (LEGS[1], -1, dict(L=(.5, .5), R=(1., .62)))):
            for n, (trot, run) in starts.items():
                q = (phase + trot + (run - trot) * gallop) % 1
                if q < duty:
                    y, z, fold = half - 2 * half * q / duty, 0., 0.
                    heel = ease((q / duty - .7) / .3) * .5
                else:
                    k = (q - duty) / (1 - duty)
                    y, z = -half + 2 * half * ease(k), (.075 + .05 * gallop) * math.sin(math.pi * k)
                    fold = math.sin(math.pi * min(1, k * 1.15)) * .9
                    heel = .5 * (1 - ease(k * 2))
                y, z, tip = y * going, z * going, (fold + heel) * going
                a, b, c, d, e = (k + n for k in leg)
                top = V(R[a][0], R[a][1], R[a][2] + up + R[a][1] * rock - .06 * down * max(0, R[a][1]))
                paw = R[d] + V(0, y, z + .035 * heel * going)
                ankle = paw + rx(R[c] - R[d], tip * (1 if bend < 0 else .8))
                knee, end = two_bone(top, ankle, self.lengths[a], self.lengths[b], V(0, bend, 0))
                paw = end + rx(R[d] - R[c], tip * (1 if bend < 0 else .8))
                J[a], J[b], J[c], J[d], J[e] = top, knee, end, paw, paw + rx(R[e] - R[d], -tip * .7)
        c, s = math.cos(yaw), math.sin(yaw)
        W = np.array([[c, -s, 0], [s, c, 0], [0, 0, 1]])
        X = V(1, 0, 0)
        T = [(W @ frame(J[a], J[b], side.get(a, X)) @ frame(R[a], R[b], X).T, R[a], W @ J[a] + root) for a, b in self.bones]
        for o, co, w in self.parts:
            out = np.zeros_like(co)
            for i, (m, A, P) in enumerate(T):
                out += w[:, i:i + 1] * ((co - A) @ m.T + P)
            o.data.vertices.foreach_set('co', out.ravel())
            o.data.update()
        return {k: W @ v + root for k, v in J.items()}
