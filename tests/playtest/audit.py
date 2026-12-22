#!/usr/bin/env python3
"""Every model the stages place, and every pickup, on the PC test build (tools/host/build.sh).

  tests/playtest/audit.py models [stage ...]   a picture of each line of events/stagemdl.txt from close by,
                                               its flags set so that it shows ("pt view")
  tests/playtest/audit.py items [stage ...]    each pickup taken the way a player does ("pt pickup"): without
                                               the flashlight (the dark-room rule, 0x48e520 / 0x507e00), then
                                               the ones left with it

  --exe FILE     the game's sh2pc.exe, with its data folder beside it (rooms and pickups are read from it)
  --pack, --out, --bin, --minutes    as pt.py has them (out: .host/audit)
  --flags "251"  story flags set first, for the pickups that only lie later

Writes <out>/models.tsv with models/<stage>_<line>.jpg and a sheet per stage, or <out>/items.tsv. The stages run
side by side; Born From a Wish's (53 to 58) start as Born From a Wish.
"""
import argparse
import concurrent.futures as cf
import glob
import json
import os
import re
import subprocess
import sys

import pt

sys.path.insert(0, os.path.join(pt.ROOT, 'tools', 'sh2conv'))
WISH = range(53, 59)


def start(stage, a):
    return ['pt fast 1', 'pt god 1', 'pt noenemies 1', 'pt autoskip 1', 'pt prog clear 0 0 0',
            'pt wish' if stage in WISH else 'pt newgame', 'pt idle 120'] + ['pt flag %s 1' % f for f in a.flags.split()]


def play(name, lines, a):
    p = os.path.join(a.out, name + '.pt')
    open(p, 'w').write('\n'.join(lines) + '\n')
    pt.run(p, a)
    return open(os.path.join(a.out, 'logs', name + '.log'), errors='replace').read()


def models(stage, lines, a):
    from PIL import Image, ImageDraw
    sc, order, rows = start(stage, a) + ['pt item 18 1'], [], []
    # flag 721 ends Born From a Wish: what waits for it goes last
    for n, p, room in sorted(lines, key=lambda l: int(l[1][5]) == 721):
        if not room.get('map'):
            rows.append((stage, n, p[1], p[3], '', 'no room'))
            continue
        x, y, z = (float(v) for v in p[6:9])
        off, on = int(p[4]), int(p[5])
        sc += ['pt flag %d 1' % on] * (on > 0) + ['pt flag %d 0' % off] * (off > 0)
        sc += ['pt goto %s %.0f %.0f %.0f 0 %d' % (room['map'], x, room.get('floor_y', y), z, stage),
               'pt view %.0f %.0f %.0f' % (x, y, z)]
        order.append((n, p, room['map']))
    name = 'models_%02d' % stage
    log = play(name, sc, a)
    shots = sorted(glob.glob(os.path.join(a.out, 'shots', name, 'frame_*.bmp')),
                   key=lambda f: int(re.search(r'frame_(\d+)', f).group(1)))
    ims = []
    for (n, p, m), r in zip(order, re.findall(r'view: (shot|no place)', log)):
        if r == 'shot' and shots:
            im = Image.open(shots.pop(0)).convert('RGB')
            im.save(os.path.join(a.out, 'models', '%02d_%03d.jpg' % (stage, n)), quality=80)
            im = im.resize((480, 272))
            ImageDraw.Draw(im).text((4, 4), '%d: %s %s %s' % (n, p[1], p[3], m), fill=(255, 255, 0))
            ims.append(im)
        rows.append((stage, n, p[1], p[3], m, r))
    for k in range(0, len(ims), 20):
        sheet = Image.new('RGB', (480 * 4, 272 * ((len(ims[k:k + 20]) + 3) // 4)))
        for i, im in enumerate(ims[k:k + 20]):
            sheet.paste(im, (i % 4 * 480, i // 4 * 272))
        sheet.save(os.path.join(a.out, 'sheet_%02d_%d.jpg' % (stage, k // 20)), quality=80)
    return rows


def items(stage, its, a):
    sc = start(stage, a)
    for light in (0, 1):
        sc += ['pt item 18 1'] * light                       # the light is switched on already
        for it in its:
            room = it.get('room') or {}
            if room.get('map'):
                sc += ['pt goto %s %.0f %.0f %.0f 0 %d' % (room['map'], it['pos'][0], room.get('floor_y', it['pos'][1]),
                                                          it['pos'][2], stage), 'pt pickup %d' % it['index']]
    res = {}
    for m in re.finditer(r'pickup (\d+): (.*)', play('items_%02d' % stage, sc, a)):
        if not m.group(2).startswith(('James at', 'refused')):
            res.setdefault(int(m.group(1)), []).append(m.group(2))
    return [(stage, it['index'], it['gives_item'], it.get('pickup_model', ''), '%.0f %.0f %.0f' % tuple(it['pos']),
             (it.get('room') or {}).get('map', ''), *(res.get(it['index'], []) + ['', ''])[:2]) for it in its]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('what', choices=('models', 'items'))
    ap.add_argument('stages', nargs='*', type=int)
    ap.add_argument('--exe', default=os.path.join(pt.ROOT, 'Silent Hill 2', 'sh2pc.exe'))
    ap.add_argument('--pack', default=os.path.join(pt.ROOT, 'pack-vita', '3ds', 'sh2-vita'))
    ap.add_argument('--out', default=os.path.join(pt.ROOT, '.host', 'audit'))
    ap.add_argument('--bin', default=os.path.join(pt.ROOT, '.host', 'sh2'))
    ap.add_argument('--flags', default='')
    ap.add_argument('--minutes', type=float, default=10)
    a = ap.parse_args()
    a.level = None
    a.out = os.path.abspath(a.out)
    for d in ('logs', 'pt', 'models', 'events'):
        os.makedirs(os.path.join(a.out, d), exist_ok=True)
    ej = os.path.join(a.out, 'events', 'events.json')
    if not os.path.exists(ej):
        subprocess.run([sys.executable, os.path.join(pt.ROOT, 'tools', 'sh2conv', 'events.py'), '--exe', a.exe,
                        '--out', os.path.dirname(ej)], check=True)
    ev = json.load(open(ej))['stages']
    work = {}
    if a.what == 'models':
        from events import Rooms
        rooms = Rooms(os.path.join(os.path.dirname(os.path.abspath(a.exe)), 'data'))
        glb = {s['id']: s.get('glb_crd') for s in ev}
        for n, line in enumerate(open(os.path.join(a.pack, 'events', 'stagemdl.txt'))):
            p = line.split()
            if len(p) >= 12:
                st = int(p[0])
                work.setdefault(st, []).append((n, p, rooms.tag(glb.get(st), *map(float, p[6:9]), any_height=True)))
    else:
        work = {s['id']: s['items'] for s in ev if s.get('items')}
    todo = [s for s in sorted(work) if not a.stages or s in a.stages]
    with cf.ThreadPoolExecutor(max(1, os.cpu_count() // 3)) as ex:
        rows = [r for rs in ex.map(lambda s: (models if a.what == 'models' else items)(s, work[s], a), todo) for r in rs]
    with open(os.path.join(a.out, a.what + '.tsv'), 'w') as f:
        f.write('\t'.join(('stage', 'line', 'model', 'id', 'room', 'result') if a.what == 'models' else
                          ('stage', 'index', 'item', 'model', 'pos', 'room', 'without_flashlight', 'with_flashlight')) + '\n')
        for r in rows:
            f.write('\t'.join(map(str, r)) + '\n')
    if a.what == 'models':
        print('%d models, %d pictured' % (len(rows), sum(r[-1] == 'shot' for r in rows)))
    else:
        t = [any('TAKEN' in c and 'NOT TAKEN' not in c for c in r[6:]) for r in rows]
        print('%d pickups, %d taken' % (len(rows), sum(t)))


if __name__ == '__main__':
    main()
