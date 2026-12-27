#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Films everything and turns it into what the pretend recorder serves: make.py [--scale .5] [--only-film]

Everything lands in footage/ (not in git). What is there already is not filmed again.
"""
import argparse
import datetime
import glob
import json
import os
import subprocess
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'footage')
FPS = 15
DAY = '2026-12-24'
CAMERAS = [  # in the recorder's order; like: whose settings in tests/data/recorder.json it answers with
    dict(id='doorbell', name='Doorbell', like=7, model='Demo Doorbell'),
    dict(id='driveway', name='Driveway', like=4, model='Demo Camera'),
    dict(id='front', name='Front Yard', like=4, model='Demo Wide Camera'),
    dict(id='backyard', name='Backyard', like=4, model='Demo Camera'),
]
# What happens: when, how many pictures, and who sees it. ring: seconds until the bell is pressed.
SCENES = [
    dict(id='delivery', time='day', at='14:20:00', frames=150, cameras=['doorbell', 'driveway', 'front'], ring=8.7),
    dict(id='dog', time='day', at='14:32:10', frames=195, cameras=['backyard']),
    dict(id='visitor', time='night', at='21:47:05', frames=390, cameras=['doorbell', 'driveway', 'front'], ring=12.4),
]
RECORDED = [('14:18:00', '14:34:00', 'day'), ('21:45:00', '21:50:00', 'night')]
KINDS = dict(people='people', vehicle='vehicle', dog_cat='dog_cat')


def run(*a, **k):
    subprocess.run([str(x) for x in a], check=True, **k)


def film(scene, time, camera, first, last, scale):
    to = f'{OUT}/renders/{scene}'
    side = '-L' if camera == 'front' else ''
    if all(os.path.exists(f'{to}/{camera}{side}-{f:04d}.jpg') for f in range(first, last + 1)) and glob.glob(f'{to}/{camera}-[0-9]*.json'):
        return
    event = [] if scene.startswith('empty') else ['--event', scene]
    run('blender', '-b', '--factory-startup', '-P', f'{HERE}/render.py', '--', to, camera, *event, '--time', time, '--scale', scale,
        '--frames', f'{first}-{last}', stdout=subprocess.DEVNULL)
    print('filmed', scene, camera, first, last, flush=True)


def finish(scene, time, camera):
    to = f'{OUT}/finished/{scene}'
    if not os.path.exists(f'{to}/{camera}-boxes.json'):
        run('python3', f'{HERE}/finish.py', f'{OUT}/renders/{scene}', camera, '--plain', '--to', to, *(['--night'] if time == 'night' else []))


def size(path):
    from PIL import Image
    return Image.open(path).size


def encode(source, name, wide, small, camera=None, start=None, frames=None):
    """Both streams of one stretch, as bare H.264 with a mark before every picture. With start: name and clock in the picture."""
    out = {}
    for stream, (w, h) in (('main', wide), ('sub', small)):
        path = f'media/{name}-{stream}.h264'
        out[stream] = path
        if os.path.exists(f'{MADE}/{path}'):
            continue
        still = '%' not in source
        # A quiet stretch is one picture, prepared once and repeated; only the clock moves.
        f = [f'hqdn3d=8:6,scale={w}:{h}:flags=area,format=yuv420p,loop=-1:1,setpts=N/{FPS}/TB,fps={FPS}'] if still else [f'hqdn3d=3:2:4:4,scale={w}:{h}:flags=area,format=yuv420p']
        if start:
            size_ = round(max(w / 62, min(h / 34, w / 26)))
            look = f'fontfile={FONT}:fontsize={size_}:fontcolor=white:borderw={max(1, size_ // 14)}:bordercolor=black'
            epoch = int(start.replace(tzinfo=datetime.timezone.utc).timestamp())
            f += [f"drawtext={look}:x={size_ * .7:.0f}:y={size_ * .5:.0f}:text='{camera['name']}'",
                  f"drawtext={look}:x={size_ * .7:.0f}:y=h-{size_ * 1.7:.0f}:text='%{{pts\\:gmtime\\:{epoch}\\:%m/%d/%Y %I\\\\\\:%M\\\\\\:%S %p}}'"]
        run('ffmpeg', '-v', 'error', '-y', '-framerate', FPS, '-i', source, '-frames:v', frames, '-vf', ','.join(f),
            '-c:v', 'libx264', '-preset', 'ultrafast' if still and start else 'veryfast', '-crf', 23 if stream == 'main' else 26, '-bf', 0,
            '-x264-params', f'keyint={2 * FPS}:min-keyint={2 * FPS}:scenecut=0:aud=1:repeat-headers=1:threads=4', '-f', 'h264', f'{MADE}/{path}.part.h264')
        os.rename(f'{MADE}/{path}.part.h264', f'{MADE}/{path}')
    return out


def sound(i, time):
    """A minute of birds by day or crickets at night, a little different at each camera, as AAC."""
    path = f'media/sound-{i}-{time}.aac'
    if not os.path.exists(f'{MADE}/{path}'):
        n = [c['id'] for c in CAMERAS].index(i)
        if time == 'day':
            what = '+'.join(f'.10*sin(2*PI*({f + 130 * n}+{w}*sin(2*PI*{v}*t))*t/1)*lt(mod(t+{n * 1.7},{every}),{long})' for f, w, v, every, long in ((2600, 3, 11, 5, .35), (3400, 2, 17, 7.5, .22)))
        else:
            what = f'.05*sin(2*PI*{4100 + 170 * n}*t)*gt(sin(2*PI*{26 + n}*t),0)*lt(mod(t+{n * .4},1.2),.6)'
        run('ffmpeg', '-v', 'error', '-y', '-f', 'lavfi', '-i', f"aevalsrc='{what}':s=16000:d=60", '-f', 'lavfi', '-i', f'anoisesrc=color=pink:a=.02:r=16000:d=60:seed={n + 1}',
            '-filter_complex', 'amix=2:normalize=0', '-ac', 1, '-c:a', 'aac', '-b:a', '32k', '-f', 'adts', f'{MADE}/{path}')
    return path


def boxes(scene, camera):
    return json.load(open(f'{OUT}/finished/{scene}/{camera}-boxes.json'))


def detections(found, start, ring=None):
    """Like a recorder lists them: at least 15 seconds each, by what was recognised."""
    out = []
    for f in sorted(map(int, found)):
        t = start + datetime.timedelta(seconds=f // FPS)
        kinds = {KINDS[k] for k in found[str(f)]}
        if out and (t - out[-1]['last']).total_seconds() < 8:
            out[-1]['last'] = t
            out[-1]['types'] |= kinds
        else:
            out.append(dict(start=t, last=t, types=kinds | {'md'}))
    if ring is not None and out:
        t = start + datetime.timedelta(seconds=int(ring))
        out.append(dict(start=t, last=t, types={'visitor'}))
    return [dict(start=d['start'].isoformat(), end=max(d['last'], d['start'] + datetime.timedelta(seconds=15)).isoformat(), types=', '.join(sorted(d['types']))) for d in out]


def main():
    global FONT
    a = argparse.ArgumentParser()
    a.add_argument('--scale', default='.5')
    a.add_argument('--only-film', action='store_true')
    a.add_argument('--now', metavar='FOLDER', help='film nothing: make a smaller set there from what is filmed already')
    a = a.parse_args()
    global MADE
    MADE = a.now or OUT
    os.makedirs(f'{MADE}/media', exist_ok=True)
    jobs = [(f'empty-{t}', t, c['id'], 0, 0, a.scale) for t in ('day', 'night') for c in CAMERAS]
    for s in SCENES:
        jobs += [(s['id'], s['time'], c, f, min(f + 97, s['frames'] - 1), a.scale) for c in s['cameras'] for f in range(0, s['frames'], 98)]
    if a.now:
        for s in SCENES:
            s['cameras'] = [c for c in s['cameras'] if len(glob.glob(f"{OUT}/renders/{s['id']}/{c}{'-L' if c == 'front' else ''}-[0-9]*.jpg")) == s['frames']]
    else:
        with ThreadPoolExecutor(3) as pool:
            list(pool.map(lambda j: film(*j), jobs))
    if a.only_film:
        return
    parts = [(f'empty-{t}', t, c['id']) for t in ('day', 'night') for c in CAMERAS] + [(s['id'], s['time'], c) for s in SCENES for c in s['cameras']]
    with ThreadPoolExecutor(4) as pool:
        list(pool.map(lambda j: finish(*j), parts))

    font = subprocess.run(['fc-match', '-f', '%{file}', 'monospace:bold'], capture_output=True, text=True, check=True).stdout
    FONT = font.replace(':', '\\:')
    at = lambda t: datetime.datetime.fromisoformat(f'{DAY}T{t}')
    second = datetime.timedelta(seconds=1)

    def camera(c):
        i = c['id']
        still = lambda t: f'{OUT}/finished/empty-{t}/{i}-final-0000.jpg'
        moving = lambda s: f'{OUT}/finished/{s}/{i}-final-%04d.jpg'
        w, h = size(still('day'))
        w, h = w // 2 * 2, h // 2 * 2
        small = (640, round(640 * h / w / 2) * 2) if w > h else (480, 640)
        if w > 3 * h:
            small = (1024, round(1024 * h / w / 2) * 2)
        go = lambda *x, **k: encode(*x, **k)
        out = dict(c, main=[w, h], sub=list(small), live={}, scenes={}, sound={t: sound(i, t) for t in ('day', 'night')}, recordings=[], detections=[])
        for t in ('day', 'night'):
            out['live'][t] = dict(go(still(t), f'{i}-{t}', (w, h), small, frames=4 * FPS), frames=4 * FPS)
        for s in SCENES:
            if i in s['cameras']:
                out['scenes'][s['id']] = dict(go(moving(s['id']), f'{i}-{s["id"]}', (w, h), small, frames=s['frames']), frames=s['frames'], boxes=boxes(s['id'], i))
        for begin, end, t in RECORDED:
            now = at(begin)
            for s in [s for s in SCENES if at(begin) <= at(s['at']) < at(end)] + [None]:
                until = at(s['at']) if s else at(end)
                if i not in (s or dict(cameras=[i]))['cameras']:
                    continue
                n = int((until - now) / second) * FPS
                if n:
                    out['recordings'].append(dict(go(still(t), f'{i}-{now:%H%M%S}', (w, h), small, c, now, n), start=now.isoformat(), frames=n, time=t))
                if s:
                    n = s['frames'] // FPS * FPS
                    found = boxes(s['id'], i)
                    out['recordings'].append(dict(go(moving(s['id']), f'{i}-{until:%H%M%S}', (w, h), small, c, until, n), start=until.isoformat(), frames=n, boxes=found, time=t))
                    out['detections'] += detections(found, until, s.get('ring') if i == 'doorbell' else None)
                    now = until + datetime.timedelta(seconds=n // FPS)
        print('ready', i, flush=True)
        return out

    with ThreadPoolExecutor(2) as pool:
        cams = list(pool.map(camera, CAMERAS))
    json.dump(dict(fps=FPS, cameras=cams, scenes=[{k: s[k] for k in s if k in ('id', 'time', 'frames', 'ring')} for s in SCENES]), open(f'{MADE}/footage.json', 'w'))


main()
