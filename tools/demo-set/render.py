# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Films the world: blender -b --factory-startup -P render.py -- OUT CAMERA [--event delivery] [--time night] [--weather rain] [--frames 0-149]

Then finish.py turns the pictures into what the camera would have recorded.
"""
import argparse
import importlib
import json
import math
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [HERE, os.path.join(HERE, 'events')]
import bpy  # noqa: E402
import numpy as np  # noqa: E402
import world  # noqa: E402

FPS = 15
LOCK = os.path.join(HERE, 'world.lock')


def cameras(name):
    """What to render for this camera: (suffix, camera object, width, height)."""
    from mathutils import Euler, Vector
    place, to, fov, (w, h) = world.CAMS[name]
    out = []
    for suffix, turn in ((('-L', 45), ('-R', -45)) if fov == 'wide' else (('', 0),)):
        c = bpy.data.cameras.new(name + suffix)
        c.sensor_fit, c.clip_start, c.clip_end = 'HORIZONTAL', .01, 400
        o = bpy.data.objects.new(name + suffix, c)
        o.location = place
        if fov == 'wide':  # finish.py joins the two
            c.angle_x = 2 * math.atan(1.12)
            o.rotation_euler = Euler((math.radians(90), 0, math.radians(180 + turn)))
            w = h = 1500
        else:
            c.angle_x = math.radians(fov)
            o.rotation_euler = (Vector(to) - Vector(place)).to_track_quat('-Z', 'Y').to_euler()
        bpy.context.scene.collection.objects.link(o)
        out.append((suffix, o, w, h))
    return out


def boxed(S, objects):
    """Where they are in the picture, 0 to 1, as a camera's own detection would say."""
    from bpy_extras.object_utils import world_to_camera_view
    from mathutils import Vector
    p = []
    for o in objects:
        for v in list(o.data.vertices)[::max(1, len(o.data.vertices) // 400)]:
            q = world_to_camera_view(S, S.camera, Vector(o.matrix_world @ v.co))
            if q.z > 0:
                p.append((q.x, 1 - q.y))
    if not p:
        return None
    p = np.clip(np.array(p), 0, 1)
    a, b = p.min(0), p.max(0)
    return [round(float(x), 4) for x in (*a, *b)] if (b - a).min() > .01 else None


def main():
    a = argparse.ArgumentParser(prog='render.py')
    a.add_argument('out')
    a.add_argument('camera', choices=world.CAMS)
    a.add_argument('--event')
    a.add_argument('--time', default='day', choices=('day', 'night'))
    a.add_argument('--weather', default='clear', choices=('clear', 'grey', 'rain'))
    a.add_argument('--frames', default='0')
    a.add_argument('--step', type=int, default=1)
    a.add_argument('--scale', type=float, default=1)
    a.add_argument('--accept-world', action='store_true', help='the world was changed on purpose')
    a = a.parse_args(sys.argv[sys.argv.index('--') + 1:])
    os.makedirs(a.out, exist_ok=True)

    world.build()
    now = world.fingerprint()
    if a.accept_world:
        open(LOCK, 'w').write(now + '\n')
    elif not os.path.exists(LOCK) or open(LOCK).read().strip() != now:
        sys.exit('The world is not the one the earlier footage was made in. If that is on purpose, use --accept-world and film everything again.')
    place = {o.name for o in bpy.data.objects}
    shape = world.fingerprint(place)
    event = importlib.import_module(a.event) if a.event else None
    there = event.cast() if event else {}
    tick = world.conditions(a.time, a.weather, a.camera)
    views = cameras(a.camera)

    S = bpy.context.scene
    R = S.render
    R.engine = 'BLENDER_EEVEE'
    R.resolution_percentage = round(a.scale * 100)
    R.fps = FPS
    R.image_settings.file_format = 'JPEG'
    R.image_settings.quality = 95
    e = S.eevee
    e.taa_render_samples = 24
    for k in ('use_raytracing', 'use_shadows', 'use_fast_gi'):
        if hasattr(e, k):
            setattr(e, k, True)
    S.view_settings.view_transform = 'AgX'
    S.view_settings.look = 'AgX - Medium High Contrast'
    first, _, last = a.frames.partition('-')
    seen = {}
    for f in range(int(first), int(last or first) + 1, a.step):
        t0 = time.time()
        tick(f)
        if event:
            event.act(f / FPS)
        bpy.context.view_layer.update()
        for suffix, o, w, h in views:
            S.camera, R.resolution_x, R.resolution_y = o, w, h
            for kind, objects in there.items():
                if b := boxed(S, objects):
                    seen.setdefault(f, {})[kind + suffix] = b
            R.filepath = os.path.join(a.out, f'{a.camera}{suffix}-{f:04d}.jpg')
            bpy.ops.render.render(write_still=True)
        print(f'FRAME {f} {time.time() - t0:.2f}s', flush=True)
    if world.fingerprint(place) != shape:
        sys.exit('The event changed the world. It may only add things.')
    json.dump(seen, open(os.path.join(a.out, f'{a.camera}-{first}.json'), 'w'))


main()
