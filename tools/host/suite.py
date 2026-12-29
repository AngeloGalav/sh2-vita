#!/usr/bin/env python3
"""Runs the PC test build (tools/host/build.sh) over many places of the game at once and compares its frames.

  tools/host/suite.py <binary> <out dir> <pack dir> [--saves DIR] [--only NAME,..] [--jobs N] [--against DIR] [--programs FILE]

Each scenario gets its own data folder in <out dir>/box, with the pack's folders linked read-only by
use: the game writes only its own files, beside them. A scenario is debug.txt's lines, the pad and the
frames to keep. --saves adds one scenario per save<n>.dat of that folder. --programs writes the
shader programs the scenes used, the commonest first, as port/source/vita/gfx_program_list.h wants them.
--against compares every frame
with an earlier run's <out dir> and lists those that differ, the worst first.
"""
import argparse
import collections
import concurrent.futures as cf
import os
import re
import shutil
import subprocess
import sys

NG = 'pt newgame\npt idle 60\npt noenemies 0\n'
# name, debug lines, pad, frames, shots
SCENES = [
    ('title', '', '', 200, '60,190'),
    ('levels', '', '110-111:cross,150-151:cross', 260, '140,190'),
    ('options', '', '100-101:down,120-121:cross,170-171:cross,220-221:circle,240-241:down,250-251:cross,290-291:circle,300-301:down,304-305:down,308-309:down,312-313:cross', 360, '160,210,280,350'),
    ('prologue', 'newgame 1\n', '60-62:start', 400, '200,300,390'),
    ('toilet', 'flag 32 1\nspawn er01 -19250 0 21250 90 2\n', '100-160:ls=0/1', 220, '40,90,150,200'),
    ('deck', 'flag 32 1\nspawn ob01 20848 0 -8369 90 2\n', '', 160, '60,150'),
    ('apart', 'spawn ap06 -49648 0 -66025 90 2\n', '', 160, '60,150'),
    ('jammed', 'spawn ap38 -19625 0 99081 180 2\n', '100-103:cross', 200, '60,140'),
    ('savepoint', 'flag 32 1\nspawn er05 9850 0 10281 0 2\n', '100-101:cross,130-131:cross,160-161:cross,190-191:cross', 260, '90,120,150,180,250'),
    ('items', 'flag 32 1\nitem 1 2\nitem 4 1\nitem 18 1\nspawn er05 9850 0 10281 180 2\n', '100-101:triangle,140-141:right,170-171:cross', 230, '130,160,200'),
    ('pause', 'flag 32 1\nspawn er05 9850 0 10281 180 2\n', '100-101:start,130-131:down', 180, '90,125,170'),
    ('map', 'flag 32 1\nflag 25 1\nspawn ap06 -49648 0 -66025 90 2\n', '100-101:square', 180, '125,170'),
    ('creeper', 'spawn ap06 -49648 0 -66025 90 2\nitem 4 1\nitem 18 1\nenemy 202 -49000 -66025 0\nenemy 200 -48000 -66025 0\n', '', 200, '60,120,190'),
    ('boat', 'stage 38\nspawn cd01 -14970 3592 -98254 -90 2\nboat -12338 -70000 0\n', '', 200, '60,190'),
    ('results', 'results 1\n', '', 160, '60,150'),
]


def demos(pack):
    """One scenario for each cutscene that plays from a story spot: name and where it runs."""
    out = []
    for name, at in (('first_toilet', 'er01 -19520 0 20430 -90'), ('haka_agl', 'ca11 3475 2318 -1034 0')):
        for t in (100, 300, 600, 900):
            out.append(('demo_%s_%d' % (name, t), 'flag 32 1\nspawn %s 2\ndemo %s %d\n' % (at, name, t), '', 130, '70,120'))
    return out


def run(binary, out, pack, sc, env):
    name, lines, pad, frames, shots = sc[:5]
    box = os.path.join(out, 'box', name)
    shutil.rmtree(box, ignore_errors=True)
    data = os.path.join(box, 'ux0:data', 'sh2-vita')
    os.makedirs(os.path.join(data, 'pt'))
    for f in os.listdir(pack):
        p = os.path.join(os.path.abspath(pack), f)
        if os.path.isdir(p):
            os.symlink(p, os.path.join(data, f))
        elif not f.endswith('.dat'):
            shutil.copy(p, data)
    if env.get('HOST_DIAG'):
        with open(os.path.join(data, 'options.txt'), 'a') as o:
            o.write('\ndiaglog 1\n')
    if len(sc) > 5:
        shutil.copy(sc[5], os.path.join(data, 'pt', 's.sav'))
    open(os.path.join(data, 'debug.txt'), 'w').write('logos 0\nsetup 0\n' + lines)
    pics = os.path.join(out, 'raw', name)
    shutil.rmtree(pics, ignore_errors=True)
    os.makedirs(pics)
    e = dict(os.environ, HOST_FRAMES=str(frames), HOST_SHOTS=shots, HOST_OUT=os.path.abspath(pics),
             LIBGL_ALWAYS_SOFTWARE='1', LP_NUM_THREADS='2', MESA_SHADER_CACHE_DISABLE='true', **env)
    if pad:
        e['HOST_PAD'] = pad
    with open(os.path.join(box, 'log.txt'), 'w') as log:
        try:
            r = subprocess.run([os.path.abspath(binary)], cwd=box, env=e, stdout=log, stderr=log, timeout=45).returncode
        except subprocess.TimeoutExpired:
            r = 'timeout'
    text = open(os.path.join(box, 'log.txt'), errors='replace').read()
    vlog = os.path.join(data, 'vita_log.txt')
    if os.path.exists(vlog):
        text += open(vlog, errors='replace').read()
    bad = sorted(set(l.strip()[:160] for l in text.splitlines()
                     if re.search(r'GL error|missing (tex|file|model)|cannot|failed|no memory|not found', l)))
    return name, r, bad


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('binary'); ap.add_argument('out'); ap.add_argument('pack')
    ap.add_argument('--saves'); ap.add_argument('--only'); ap.add_argument('--against')
    ap.add_argument('--programs')
    ap.add_argument('--jobs', type=int, default=12)
    ap.add_argument('--env', action='append', default=[])
    a = ap.parse_args()
    from PIL import Image, ImageChops, ImageDraw
    scenes = SCENES + demos(a.pack)
    if a.saves:
        for f in sorted(os.listdir(a.saves)):
            m = re.fullmatch(r'save(\d+)\.dat', f)
            if m:
                scenes.append(('save%s' % m[1], 'pt autoskip 0\npt noauto 1\npt load s\npt wait 60\n', '', 170, '165',
                               os.path.join(a.saves, f)))
    if a.only:
        scenes = [s for s in scenes if any(re.fullmatch(o, s[0]) for o in a.only.split(','))]
    env = dict(x.split('=', 1) for x in a.env)
    if a.programs:
        env['HOST_DIAG'] = '1'
    fail = 0
    with cf.ThreadPoolExecutor(a.jobs) as ex:
        for name, r, bad in ex.map(lambda s: run(a.binary, a.out, a.pack, s, env), scenes):
            if r != 0 or bad:
                print(name, 'exit', r, *bad[:4], sep='\n    ' if bad else ' ')
            fail += r != 0
    if a.programs:
        used = collections.Counter()
        for s in scenes:
            log = os.path.join(a.out, 'box', s[0], 'ux0:data', 'sh2-vita', 'vita_log.txt')
            used.update(set(re.findall(r'program ([0-9a-f]+) built', open(log, errors='replace').read())))
        with open(a.programs, 'w') as o:
            o.write('// Written by tools/host/suite.py --programs: Key.bits, the commonest in its scenes first\n')
            for k, n in sorted(used.items(), key=lambda x: (-x[1], int(x[0], 16))):
                o.write('0x%s,\n' % k)
        print(len(used), 'programs')
    pics = []
    for s in scenes:
        d = os.path.join(a.out, 'raw', s[0])
        for f in sorted(os.listdir(d)):
            im = Image.open(os.path.join(d, f)).convert('RGB')
            p = os.path.join(d, f[:-4] + '.png')
            im.save(p, compress_level=1)
            os.remove(os.path.join(d, f))
            pics.append((s[0] + ' ' + f[1:-4], p))
    per = 24
    for i in range(0, len(pics), per):
        sheet = Image.new('RGB', (4 * 480, 6 * 286))
        dr = ImageDraw.Draw(sheet)
        for k, (n, p) in enumerate(pics[i:i + per]):
            x, y = k % 4 * 480, k // 4 * 286
            sheet.paste(Image.open(p).resize((478, 271)), (x, y))
            dr.text((x + 4, y + 272), n, fill=(255, 255, 0))
        sheet.save(os.path.join(a.out, 'sheet%d.png' % (i // per)))
    print('%d scenarios, %d failed, %d frames' % (len(scenes), fail, len(pics)))
    if a.against:
        rows = []
        for n, p in pics:
            q = p.replace(os.path.join(a.out, 'raw'), os.path.join(a.against, 'raw'))
            if not os.path.exists(q):
                rows.append((999, n, 'no frame to compare'))
                continue
            d = ImageChops.difference(Image.open(p).convert('RGB'), Image.open(q).convert('RGB')).convert('L')
            h = d.histogram()
            px = sum(h[9:])
            rows.append((100.0 * px / (960 * 544), n, 'mean %.3f' % (sum(i * c for i, c in enumerate(h)) / (960 * 544))))
        rows.sort(reverse=True)
        same = sum(r[0] == 0 for r in rows)
        print('%d of %d frames without a pixel more than 8 levels off' % (same, len(rows)))
        for r in rows[:40]:
            if r[0]:
                print('  %6.2f%%  %-28s %s' % r)
    return fail


if __name__ == '__main__':
    sys.exit(1 if main() else 0)
