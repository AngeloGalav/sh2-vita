#!/usr/bin/env python3
"""Runs playtest scripts (port/source/playtest.c) on the PC test build (tools/host/build.sh).

  tests/playtest/pt.py <script> ...     these, one after the other
  tests/playtest/pt.py chain            the critical path by teleport: c01..c10, then the six endings and
                                        Born From a Wish side by side
  tests/playtest/pt.py walk             the same on foot: w01..w10, w11 beside them
  tests/playtest/pt.py boss             the boss fights, from the chain's saves

  --pack DIR     the converted game (default pack-vita/3ds/sh2-vita)
  --out DIR      the runs' folder (default .host/playtest): logs/<name>.log, the saves the scripts make and
                 load in pt/, frames in shots/<name>/
  --bin FILE     default .host/sh2
  --level R A [CLEAR]    riddle and action level (and clear data, "7 1 2") for chain and walk, with an --out
                 of their own
  --debug LINE   one more line for debug.txt, e.g. "scenelog 1"
  --minutes N    the longest a script may take (10)

Scripts are looked up in tests/playtest/scripts, else taken as paths. One passes when it reaches its end
without a FAIL line.
"""
import argparse
import concurrent.futures as cf
import os
import re
import shutil
import signal
import subprocess
import sys
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
LOCAL = ('debug.txt', 'options.txt', 'ptlog.txt', 'perf.txt', 'autotest.txt')      # the player's own, not the pack's
ENDINGS = ['e_maria', 'e_water', 'e_leave', 'e_dog', 'e_ufo', 'e_rebirth']


def source(name, a, walk):
    p = os.path.join(ROOT, 'tests', 'playtest', 'scripts', name + '.pt')
    text = open(p if os.path.exists(p) else name).read()
    if a.level and re.match(r'(w01|w11|c01.*|c11.*)$', name):
        text = 'riddle %s\naction %s\n' % tuple(a.level[:2]) + text
        if len(a.level) > 2:
            text = text.replace('pt prog clear 0 0 0', 'pt prog clear ' + a.level[2])
    if walk and name.startswith('e_'):
        text = re.sub(r'(?m)^pt load c', 'pt load w', text)
    return ''.join(l + '\n' for l in text.splitlines() if not l.startswith('#'))


def run(name, a, walk=False):
    text = source(name, a, walk)
    name = os.path.splitext(os.path.basename(name))[0]
    box = os.path.join(a.out, 'box', name)
    shutil.rmtree(box, ignore_errors=True)
    data = os.path.join(box, 'ux0:data', 'sh2-vita')
    os.makedirs(data)
    for f in os.listdir(a.pack):
        p = os.path.join(os.path.abspath(a.pack), f)
        if os.path.isdir(p) and f != 'pt':
            os.symlink(p, os.path.join(data, f))
        elif os.path.isfile(p) and not f.endswith('.dat') and f not in LOCAL:
            shutil.copy(p, data)
    os.symlink(os.path.abspath(os.path.join(a.out, 'pt')), os.path.join(data, 'pt'))
    with open(os.path.join(data, 'debug.txt'), 'w') as f:
        f.write('logos 0\nsetup 0\n' + (a.debug + '\n' if a.debug else '') + text)
    env = dict(os.environ, HOST_FRAMES='100000000', HOST_SHOTS='', HOST_SLEEP='300', LIBGL_ALWAYS_SOFTWARE='1',
               LP_NUM_THREADS='2')
    t0, ended = time.time(), False
    ptlog = os.path.join(data, 'ptlog.txt')
    with open(os.path.join(a.out, 'logs', name + '.out'), 'w') as o:
        p = subprocess.Popen([os.path.abspath(a.bin)], cwd=box, env=env, stdout=o, stderr=o)
        while p.poll() is None and time.time() - t0 < a.minutes * 60:
            time.sleep(0.3)
            if os.path.exists(ptlog) and '# end of script' in open(ptlog, errors='replace').read():
                ended = True
                break
        crash = p.poll()
        if crash is None:
            p.kill()
            p.wait()
    log = open(ptlog, errors='replace').read() if os.path.exists(ptlog) else ''
    ended = ended or '# end of script' in log
    open(os.path.join(a.out, 'logs', name + '.log'), 'w').write(log)
    shots = os.path.join(a.out, 'shots', name)
    shutil.rmtree(shots, ignore_errors=True)
    for f in os.listdir(data):
        if f.startswith('frame_'):
            os.makedirs(shots, exist_ok=True)
            shutil.move(os.path.join(data, f), shots)
    fails = [l for l in log.splitlines() if ' FAIL ' in l]
    how = 'finished' if ended else 'crashed (%s)' % (signal.Signals(-crash).name if crash < 0 else crash) if crash else \
        'stopped early'
    print('%s: pass %d fail %d, %s (%d s)' % (name, log.count(' PASS '), len(fails), how, time.time() - t0), flush=True)
    for l in fails[:5] or ([] if ended else log.splitlines()[-2:]):
        print('    ' + l, flush=True)
    return ended and not fails


def chain(names, a, walk):
    for n in names:                               # each loads the save the one before made
        if not run(n, a, walk):
            return False
    return True


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('names', nargs='+')
    ap.add_argument('--pack', default=os.path.join(ROOT, 'pack-vita', '3ds', 'sh2-vita'))
    ap.add_argument('--out', default=os.path.join(ROOT, '.host', 'playtest'))
    ap.add_argument('--bin', default=os.path.join(ROOT, '.host', 'sh2'))
    ap.add_argument('--level', nargs='+')
    ap.add_argument('--debug')
    ap.add_argument('--minutes', type=float, default=10)
    a = ap.parse_args()
    for d in ('logs', 'pt'):
        os.makedirs(os.path.join(a.out, d), exist_ok=True)
    scripts = sorted(f[:-3] for f in os.listdir(os.path.join(ROOT, 'tests', 'playtest', 'scripts')))
    if a.names in (['chain'], ['walk']):
        walk = a.names == ['walk']
        path = [s for s in scripts if re.match('w' if walk else 'c', s)]
        with cf.ThreadPoolExecutor(8) as ex:
            wish = ex.submit(run, path[-1], a, walk)
            ok = chain(path[:-1], a, walk)
            if ok:
                ok = all(list(ex.map(lambda n: run(n, a, walk), ENDINGS)))
            ok = wish.result() and ok
    elif a.names == ['boss']:
        with cf.ThreadPoolExecutor(6) as ex:
            ok = all(list(ex.map(lambda n: run(n, a), [s for s in scripts if s[0] == 'b'])))
    else:
        ok = chain(a.names, a, False)
    sys.exit(not ok)


if __name__ == '__main__':
    main()
