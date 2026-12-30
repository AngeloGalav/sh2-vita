# Debugging sh2-vita

How to start the game in a particular state, on the console or in the PC build. The test
suites built on these are in [TESTING.md](TESTING.md).

## The cutscene list

From the title: Extra Options, Debug, Cutscenes. Every in-engine scene by chapter, 119 rows with the endings' and
either-or variants (`scenetest.c`). Cross plays the row, Square plays it without the movies of its sequence, L and R change the
chapter. The scene's own program runs from the step that asks for it, with the flags, items and place a
playthrough had there, so its filters, music and messages come too. START skips it, SELECT goes back to the list
at any time, and the list comes back at its end on the same row. Nothing is saved. Enemies killed on the way are
not part of the state, and the weapon is mostly the plank. The row is not in the pause menu's Options.

The rows' data (`scenetest_data.h`) is made by `tools/scene_table.py` from a playthrough with `scenelog 1`: make
it again when a program's steps change.

## The debug file

A text file at `ux0:data/sh2-vita/debug.txt` changes how the game starts, one setting per line. Delete
it to play normally.

| Line | What it does |
| --- | --- |
| `spawn <map> <x> <y> <z> <yaw> <mode>` | start in a room, e.g. `spawn er01 -19250 0 21250 90 2` (mode 2 plays as James, other modes open the room viewer) |
| `stage <n>` | the stage to start the spawn in (otherwise taken from the room) |
| `flag <n> <0\|1>` | set a game flag before the spawn |
| `item <id> <count>` | give an item before the spawn |
| `spray <-1..2>` | the Hyper Spray's strength, else by the last clear's rank |
| `hp <n>` | start with this much health |
| `action <0..3>` / `riddle <0..3>` | action and riddle difficulty |
| `enemy <kind> <x> <z> <yaw> [status] [height]` | place an extra enemy, kind in hex (`enemy 202 ...` is a creeper) |
| `wish` | Born From a Wish flags (with `stage 53` for its spawn) |
| `boat [x z yaw]` | start rowing on the lake (stage 38) at this place, e.g. `spawn cd01 -14970 3592 -98254 -90 2` with `boat -12338 -70000 0`; yaw in radians, default the PC's embark place (0x8cf698) |
| `demo <name> <seconds>` | play a cutscene from this point |
| `scenetest <row>` | play that row of the cutscene list (from 0), without its movies |
| `scenelog 1` | write the game's state at every cutscene request to `scenelog.txt`, for `tools/scene_table.py` |
| `movie <name>` | play a movie |
| `newgame 1` | run New Game without pressing anything |
| `results 1` / `itemget <id>` | open the results screen, after counting these item pickups |
| `debughud 1` | start with the debug lines over the game |
| `perfcompare 1` | start with the Performance page's Compare on (`PERFORMANCE.md`) |
| (Extra Options, Debug) | the same switches from the menu, no file needed: Debug HUD, Performance Log (`perflog`), Shadow Volumes (`shadowdebug 1`), Diagnostic Log (the Vita's statistics in `vita_log.txt`, off by default), Map Test and Fog Test, Frame Burst (writes the next frames shown as pictures), and Save Camera Trace (On writes the camera's last minute to `camtrace.txt` and goes back to Off). A switch is on when either the menu or `debug.txt` turns it on |
| `viewer 1` | add the room viewer to the title's menu |
| `logos 0` | skip the start-up screens |
| `setup 0` / `setup 1` | never or always show the first run (`setup.c`). Without the key it shows once, while `options.txt` has no `setup 1`, unless `debug.txt` skips the logos or starts a test (`spawn`, `demo`, `movie`, `newgame`, `autotest`, `pt` lines). With `setup 1` in `options.txt` but no `ctlseen 1`, the Controls page shows alone, once |
| `sdthrottle <KB/s> [open ms]` | simulate a slower memory card |
| `dumpframe <n>` | save frame *n* as `frame_<n>.bmp` and its stats as text |
| `mapcull 0` | the map sent whole |
| `perflog 1` / `memlog 1` / `memtest <n>` | frame time breakdown, memory use, a memory stress test |
| `tpcam <n>` | the behind camera's check: 1 logs to perf.txt, once a second, how many frames its eye had the room's geometry between it and James; 2 the same with its rays against that geometry off, as the camera was before them |
| `stalltest <frame>` | holds the main loop 5 s at that frame of play, to check the watchdog (with `perflog 1` it writes `stall.txt`, see below) |
| `die <frame>` / `hurt <frame> <percent>` | a blow at that main-loop frame: a killing one, or one taking that share of James' health (the death and game over, the hit flash) |
| `mapmips 1` | sample the whole chain of the map textures' mipmaps (by default down to the 128 level: the PC makes its map textures with one level, and the smaller ones draw lines along the ground's quad edges) |
| `streamsync 1` | load streamed tiles on the main thread, to compare with the worker |
| `autotest warps <first> <count>` | load every door and warp destination in turn and log the result |
| `pt <command>` | a playtest script line, logged to `ptlog.txt`; the commands are listed in [`playtest.c`](source/playtest.c) |
| `rendermode <n>` / `batch <n>` / `freeze 1` / `ambient <percent>` | renderer experiments |

The playtest commands include `ev <n>`, `use <item>`, `combine <a> <b>`, `press <buttons>`,
`answer <k>`, `cursor <x> <y>` (the cursor over a still put there, then Cross), `kill`, `attack`, `expect flag <n> <0|1>`, `save` / `load <name>` and `fast 1`;
`riddle <levels> <command>` runs the command only on those riddle levels (`riddle 2,3 press A`). With
`walkmode 1`, `ev <n> [@stage]` walks James there through the doors, and `walkto <x y z>`,
`blocked <x y z>`, `collect`, `fight [s] [radius] [flag n]` and `cube <outer> <inner>` work on foot.
`where` logs James' position. `pickup <i>` takes the stage's pickup `i` the way a player does (James
placed where its height window and the walls allow, facing it, then A) and logs whether it was taken,
whether a room light shows it and, when refused, which test refused it; `tests/playtest/audit.py items`
runs it for every pickup of every stage (TESTING.md).

## On the PC

`tools/host/build.sh` builds the game for Linux and `tools/host/suite.py` runs scenes in it with no window
([TESTING.md](TESTING.md)). To run it by hand, make a folder with `ux0:data/sh2-vita/` in it (links to the
pack's folders and copies of its `.txt` files), put `debug.txt` there and start it from that folder:

```sh
HOST_FRAMES=300 HOST_SHOTS=100,290 HOST_OUT=/tmp HOST_PAD=120-121:cross LIBGL_ALWAYS_SOFTWARE=1 /path/to/.host/sh2
```

gdb works on it. Vita3K freezes at the first frame of any vitaGL program.

## When a console freezes

With `perflog 1` a watchdog thread watches the main loop. When the loop stops for 3 seconds it adds
to `stall.txt` in the pack folder: how long, the frame, the last second's timings and memory, and
the loop's last 32 steps (the frame's parts, each door step, frame begin and end) with their time
before the last one. The last step names where the main thread stopped: `frame begin: waits for the
GPU` is a GPU hang, a door step is the room load. No `stall.txt` after a freeze means the whole
process stopped (a crash leaves a `.psp2dmp` in `ux0:data`). The PS button pauses the loop too, so a stop while the
LiveArea was open is not a freeze.
