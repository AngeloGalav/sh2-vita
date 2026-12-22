# Testing sh2-vita

Three kinds of test, all but the last on a Linux PC: pictures of fixed scenes, scripts that play the
story, and a check of everything the stages place. A build counts as tested only once it has run on a
real Vita.

## The PC build

`tools/host/build.sh` compiles the game's own sources with `tools/host/host.c` and `tools/host/include/`
in place of VitaSDK and vitaGL (EGL, desktop GL, Mesa's software renderer) and writes `.host/sh2`. Its
options are environment variables, listed at the top of `host.c`: how many frames, which to save, the
buttons to press and when, the console's language.

It can't show the Vita's speed, its GPU's precision, the shaders as SceShaccCg compiles them, memory
card times or the real sound output.

The game data is the converted pack; the tools look for it in `pack-vita/3ds/sh2-vita`.

## Pictures (every change)

```sh
tools/host/build.sh
python3 tools/host/suite.py .host/sh2 <out> pack-vita/3ds/sh2-vita [--saves <folder with save*.dat>] [--against <earlier out>]
```

One run per scene (title, menus, prologue, rooms, scenes, the boat, the results) and one per save file.
It fails on a crash, a GL error or a missing file, writes contact sheets, and with `--against` says how
much each frame differs from an earlier run's. `--only <regex>` picks scenes. Look at the sheets: the
suite can't tell a wrong picture from a right one.

`--programs port/source/vita/gfx_program_list.h` writes the list of shader programs the scenes used.

## The story (story, program, combat or loading changes)

`port/source/playtest.c` plays scripts of `pt` lines; the scripts are in `tests/playtest/scripts/`.

| Command | What it plays | Time |
| --- | --- | --- |
| `tests/playtest/pt.py chain` | the critical path by teleport (`c01`..`c10`), the six endings, Born From a Wish (`c11`) | about 1 minute |
| `tests/playtest/pt.py walk` | the critical path on foot (`w01`..`w10`, James walks to every trigger), the endings, `w11` | about 10 minutes |
| `tests/playtest/pt.py boss` | the boss fights with James' own weapons, from the chain's saves; the driver plays crudely and loses most of them | long |
| `tests/playtest/pt.py c06_hospital` | single scripts | |

Each chapter loads the save the one before made, so run a chain once before single chapters. `--level 2 3`
sets the riddle and action level. A script passes when it reaches its end with no `FAIL` line. Run the walk
with nothing else going: on a loaded machine the loading threads shift where James stands, and `w03` can
lose its way.

The walker steers James the 3D way, so play takes Rotational Style while it steers. Puzzles are played
with answers set by debug keys, and the ending scripts set the Maria escort and damage counters.

## Models and pickups

```sh
tests/playtest/audit.py models --exe "<game folder>/sh2pc.exe"   # a picture of every placed model, with sheets
tests/playtest/audit.py items  --exe "<game folder>/sh2pc.exe"   # every pickup taken, without and with the flashlight
```

The exe has to be the Director's Cut's own (md5 f3f5360298b6d0f6f2e09cf24a0925d1).

## Doors

`autotest warps <first> <count>` in `debug.txt` loads door and warp destinations in turn (570 of them)
and logs missing textures, missing camera roads and load times to `autotest.txt`. Add `perf` to measure
each room, `stuck` for the stuck scan (PROGRAMS.md, "Autotest").

## Last results, 2026-12-22 (the native renderer, PC build)

- Pictures: 88 scenes and 122 frames, no failure; all but two within 0.52 % of the pixels of the build
  before it. The two are finished games' saves, which show the results now.
- The chain: 17 scripts, no failure.
- The walk: `w01` to `w11` with no failure in the game. `w08`'s two cube steps failed on the script's side (it waited
  for a panel the Vita no longer has); fixed and checked in the cube room alone, `w08` not run again whole.
- Models: 429 placed, 394 pictured and looked through, none wrong. The other 35 have no place to stand by.
- Pickups: all 199 that lie in a new game taken, 119 without the flashlight and 80 with it. The other 46 come
  later in the story.
- Boss scripts: the ones run end as they did before the change, some of them lost by the driver.

## Browser packer (converter or packer-page changes)

`site/packer.html` runs the converters in Pyodide (tools/packer-web/README.md). Three checks, all on the
real game folder:

- `tools/texenc/check.py <pack>`: every texture of a native pack (built with its png folders) re-encoded
  by `t3x.py` + texenc against tex3ds's file.
- `node tools/packer-web/run.mjs "Silent Hill 2" <out>` then `compare.py <out> <native pack>`: the
  whole engine in Node, compared file by file.
- `node tools/packer-web/e2e.mjs "Silent Hill 2" <dir>`: the page in headless Chrome.

## On a console

`tools/console/vita.sh install` puts a build on the console and `pull` fetches the logs
([vita/README.md](vita/README.md#on-the-console)). The Options' Debug tab has the test views: Debug HUD,
Performance Log (`perf.txt`), Diagnostic Log (`vita_log.txt`), Shadow Volumes, Map Test, Fog Test, Frame
Burst and Save Camera Trace. What waits for a console run is marked "Not run on a console" in STATUS.md.
