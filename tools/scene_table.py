#!/usr/bin/env python3
"""Writes port/source/scenetest_data.h, the cutscene test's list (Options, Debug, Cutscenes): for every
in-engine scene the program that asks for it, the step it stands at, James' place, his items and the game's
flags, as they were when a playthrough on the PC build got there.

  tests/playtest/pt.py chain --debug "scenelog 1" --out <out>
  tools/scene_table.py <out>/box/*/ux0:data/sh2-vita/scenelog.txt

"scenelog 1" (main.c scenelog) adds a line at each program's cutscene request. Scenes the chain does not
come by are made here from the state of one beside them (FROM). Flags are written as the ones that change
from the row before.
"""
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
FLAG_BYTES = 16384 // 8

# chapter, then its rows in the story's order: ProgDemo (prog.h), "@stage" where several stages have it, "+n" /
# "-n" a game flag set or cleared (demo.c picks the scene by it), and the name in the list
LIST = '''
Town East
FIRST_TOILET | The restroom mirror
TENBOU | The observation deck, Mary's letter
HAKABA | Angela at the graveyard
ANGELA_GRAVE_2 | Angela again: are you sure
ANGELA_GRAVE_3 | Angela again: looking for someone
SHADOW | The shadow in the street
FIRST_MONSTER | The first Lying Figure
FIRST_MONSTER_CORPSE | The first Lying Figure's body
FIRST_MONSTER_END | The radio
Apartments
KEY_KICK | Laura kicks the key away
PYRAMID_FIRST | Pyramid Head behind the bars
HOLE | The hand in the hole
HOLE_EMPTY | The hole, empty
CLOCK_OPEN | The clock opens
CLOCK_CLOSE | The clock closes
CLOCK_PUSH | James pushes the clock
CLOCK_FAIL | The clock does not move
DUST | The juice down the chute
NO_FACE_CORPSE | The body at the television
GERO_EDDIE | Eddie in the bathroom
GERO_EDDIE_AFTER +87 | Eddie again, after talking
GERO_EDDIE_AFTER -87 | Eddie again, not talked to
TOBIRA_A | The fire escape, both ways round
TOBIRA_C | The fire escape, back east
WALLET | The wallet in the toilet
KNIFE_ANGELA | Angela and the knife
APART_BOSS | Pyramid Head on the stairs
Town West
LAURA_FENCE | Laura on the wall
MARIA_MEETING | Meeting Maria
MARIA_NOT_HOTEL | Maria: not that hotel
MARIA_BOWLING_1 | Maria waits at the bowling alley
EDDIE_LAURA | Eddie and Laura
EDDIE_PIZZA | Eddie and the pizza
EDDIE_PIZZA_AFTER | Eddie again
MARIA_BOWLING_2 | Maria: Laura ran off
MARIA_ALLEY | Maria in the alley
LAURA_SIDE_ROAD | Laura in the side road
MARIA_UNLOCK_HEAVEN | Maria opens Heaven's Night
JAMES_CANT_GO | James can't go that way
DIG | Digging
LAURA_HOSPITAL | Laura goes into the hospital
Hospital
HOSPITAL_EXIT | Maria at the exit
NEEDLE_ANIMAL -15 | The teddy bear, alone
NEEDLE_ANIMAL +15 | The teddy bear, with Maria
LOST_MARIA | Maria lies down
LOST_MARIA_AFTER +187 | Maria on the bed, first talk
LOST_MARIA_AFTER -187 | Maria on the bed, second talk
FISH_KEY | Fishing in the drain
ROOF_TRIHEAD | Pyramid Head on the roof
FROM_ROOF | The fall from the roof
LAURA_DECEIVE_1 | Laura in the hospital
LAURA_DECEIVE_2 | Laura and the room
LAURA_DECEIVE_3 | Laura locks James in
Hospital Dark
HOSPITAL_BACK_1 | The other hospital, waking
HOSPITAL_BACK_2 | The other hospital, garden
MARIA_MEET_AGAIN | Maria in the basement
EMPTY_SHELF | Moving the shelf
REFRIGERATOR | The refrigerator, with Maria
REFRIGERATOR_ALONE | The refrigerator, alone
ELEVATOR_MARIA | The elevator quiz
MARIA_KILLED | Maria's death
ELEVATOR_DOWN | The elevator, after her
HOSPITAL_EXIT_LOBBY | Out through the lobby
Prison
JUMP1 | The first hole
BOTTOM_OF_WELL | The bottom of the well
JUMP2 | The second hole
EDDIE_KILL_HUMAN | Eddie and the body
JUMP3 | The third hole
5F_START | Landing, morgue
JUMP4 | The fourth hole
6F_START | Landing, below
JUMP5 | The last hole
Labyrinth
7F_START | Landing in the labyrinth
MARIA_ALIVE | Maria behind the bars
WIRE_CUTTER | The wire cutter
ANGELA_SCREAM | Angela's scream
PAPA_ATTACK | The Abstract Daddy
ANGELA_ATTACK | Angela after the fight
HANG_ROPE | The hanged man drops
KAITEN | The handle
MARIA_REDEATH | Maria dead again
EDDIE_BOSS_1 | Eddie, before the fight
EDDIE_BOSS_2 | Eddie, the fight starts
EDDIE_BOSS_3 | Eddie runs
EDDIE_BOSS_4 | Eddie's death
Hotel
LAKE_BOAT_IN | Into the boat
LAKE_BOAT_OUT | Out of the boat
LAURA_PIANO | Laura at the piano
LAURA_PIANO_END | Laura, after the letter
CAN | Opening the can
MUSIC_BOX_WRONG | The music box, wrong order
MUSIC_BOX | The music box
VIDEO | The videotape in room 312
ANGELA_FIRE | Angela in the fire
NOTIFY_DEATH | The headphones
TRIHEAD_BATTLE | The two Pyramid Heads
TRIHEAD_DEAD | The two Pyramid Heads' end
Endings
MARY_BEFORE_BATTLE @48 | Leave: before the fight
MARY_FALL @48 | Leave: Mary falls
END_LEAVE_ROOM | Leave: at her bed
REBIRTH_FOREST | Leave: the cemetery
MARY_BEFORE_BATTLE @50 | In Water: before the fight
MARY_FALL @50 | In Water: Mary falls
END_WATER | In Water: at her bed
MARY_BEFORE_BATTLE @49 | Maria: before the fight
MARY_FALL @49 | Maria: Mary falls
END_MARIA_TOWN | Maria: the park
END_MARIA | Maria: the observation deck
MARY_BEFORE_BATTLE @51 | Rebirth: before the fight
MARY_FALL @51 | Rebirth: Mary falls
END_REBIRTH | Rebirth: the boat
END_DOG | Dog
Born From a Wish
WISH_START | Maria wakes up
WISH_ERNEST_1 | Ernest behind the door
WISH_ERNEST_2 | Ernest: no answer
WISH_CARD | The birthday card
WISH_ERNEST_3 | Ernest again
WISH_LIQUID | The white liquid
END_WISH | The end
'''

# Scenes from another's state: its ProgDemo, then what differs. The program and step are the port's (prog_*.c), the
# places those its program or the one before it gives James.
FROM = {
    'ANGELA_GRAVE_2': ('HAKABA', dict(no=3, step=0x16, pos=(330.8, 2473.0, -1332.3), yaw=-2.3562, on=(36,))),
    'ANGELA_GRAVE_3': ('HAKABA', dict(no=4, step=0x16, pos=(330.8, 2473.0, -1332.3), yaw=-2.3562, on=(36, 37))),
    'GERO_EDDIE_AFTER': ('GERO_EDDIE', dict(no=2, step=0x16, on=(85,))),
    'CLOCK_FAIL': ('CLOCK_PUSH', dict(step=0x21)),
    'HOLE_EMPTY': ('HOLE', dict(no=9, step=0x16, on=(79,), off=(540,))),
    'TOBIRA_C': ('TOBIRA_A', dict(no=5, step=0x18, on=(97,))),
    'EDDIE_PIZZA_AFTER': ('EDDIE_PIZZA', dict(no=3, step=0x16, on=(162, 548))),
    'JAMES_CANT_GO': ('MARIA_UNLOCK_HEAVEN', dict(no=3, step=0x16, pos=(-98843.0, 0.0, 30039.5), on=(166,))),
    'HOSPITAL_EXIT': ('LAURA_DECEIVE_1', dict(no=7, step=0x16, map='', pos=(-19991.2, 0.0, -16315.5), on=(15,))),
    'LOST_MARIA_AFTER': ('LOST_MARIA', dict(no=2, step=0x16, pos=(100265.0, 0.0, 58701.0), yaw=-1.8386, on=(172, 186))),
    'REFRIGERATOR_ALONE': ('REFRIGERATOR', dict(no=2, step=0x18, on=(1956,), off=(15,))),
    'WISH_ERNEST_2': ('WISH_ERNEST_1', dict(no=2, step=0x16, on=(671, 2436))),
    'WISH_ERNEST_3': ('WISH_CARD', dict(no=9, step=0x16, on=(718,))),
}


def read(files, ids):
    logged = {}
    for f in sorted(files):
        for line in open(f):
            t = line.split()
            n = [int(x) for x in t[:12]]
            ev = bytes.fromhex(t[18])
            row = dict(id=n[0], stage=n[1], no=n[2], flag=n[3], step=n[4], work=n[5:9], glb=n[9], weapon=n[11], map=t[12],
                       pos=tuple(float(x) for x in t[13:16]), yaw=float(t[16]),
                       flags={i for i in range(FLAG_BYTES * 8) if ev[i >> 3] >> (i & 7) & 1},
                       items=[(i, c) for i, c in enumerate(ev[FLAG_BYTES:]) if c])
            logged.setdefault((n[0], n[1]), row)
            logged.setdefault(n[0], row)
    return logged


def main():
    ids = [m for m in re.findall(r'^\tDEMO_(\w+),', open(os.path.join(ROOT, 'port/source/prog.h')).read(), re.M)]
    ids = {n: i for i, n in enumerate(ids)}
    logged = read(sys.argv[1:], ids)
    chapters, rows = [], []
    for line in LIST.strip().splitlines():
        if '|' not in line:
            chapters.append(line)
            continue
        what, name = (x.strip() for x in line.split('|'))
        demo, *mods = what.split()
        d = {}
        src = demo
        if demo in FROM and ids[demo] not in logged:
            src, d = FROM[demo]
        key = ids[src]
        for m in mods:
            if m[0] == '@':
                key = (key, int(m[1:]))
        if key not in logged:
            sys.exit('no logged state for %s' % what)
        r = dict(logged[key], **{k: v for k, v in d.items() if k not in ('on', 'off')})
        flags = (set(r['flags']) | set(d.get('on', ()))) - set(d.get('off', ()))
        for m in mods:
            if m[0] == '+':
                flags.add(int(m[1:]))
            if m[0] == '-':
                flags.discard(int(m[1:]))
        r.update(id=ids[demo], demo=demo, name=name, chapter=len(chapters) - 1, flags=flags)
        rows.append(r)
    out = ['// Written by tools/scene_table.py from a playthrough on the PC build: do not edit.', '',
           'static const char* const CHAPTERS[] = {']
    out += ['\t"%s",' % c for c in chapters]
    out += ['};', '', 'static const SceneTest ROWS[] = {']
    toggles, items, prev = [], [], set()
    for r in rows:
        t = sorted(prev ^ r['flags'])
        prev = r['flags']
        toggles += t
        items += r['items']
        out.append('\t{ "%s", %d, DEMO_%s, { %d, %d, %d, %d, { %d, %d, %d, %d } }, "%s", { %.1ff, %.1ff, %.1ff }, %.4ff, %d, %d, %d, %d },' % (
            r['name'], r['chapter'], r['demo'], r['stage'], r['no'], r['flag'], r['step'], *r['work'], r['map'],
            *r['pos'], r['yaw'], r['glb'], r['weapon'], len(t), len(r['items'])))
    out += ['};', '', '// The flags each row changes from the one before', 'static const u16 TOGGLES[] = {']
    out += ['\t' + ' '.join('%d,' % x for x in toggles[i:i + 20]) for i in range(0, len(toggles), 20)]
    out += ['};', '', '// Each row\'s items and how many', 'static const u8 ITEMS[][2] = {']
    out += ['\t' + ' '.join('{ %d, %d },' % x for x in items[i:i + 10]) for i in range(0, len(items), 10)]
    out += ['};', '']
    open(os.path.join(ROOT, 'port/source/scenetest_data.h'), 'w').write('\n'.join(out))
    print('%d scenes, %d flag changes, %d items' % (len(rows), len(toggles), len(items)))


if __name__ == '__main__':
    main()
