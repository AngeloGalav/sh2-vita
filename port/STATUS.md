# sh2-vita status

Goal: Silent Hill 2 Director's Cut (PC) running natively on the PS Vita from the player's own game data,
with the Enhanced Edition's fixes folded in where they apply.

Last updated 2026-12-22: the game draws, sounds and reads through native Vita code, the citro3d / libctru
layer is gone (issue #15), and the menus follow the language (issue #16). Neither has run on a console yet.

## Where it stands

Every part of the game is in. On the PC build of the same sources the whole game plays by script from New
Game to each of the six endings and through Born From a Wish; on a console it has been played from saves
all through, not yet from start to end in one go. What is left: console runs of what is marked "Not run
on a console", and a tail of PC behaviours that are not ported or only approximated (listed under "Gaps"
with the code that holds each one). The subsystem notes (PROGRAMS, ENEMIES, CUTSCENES, MOVIES, SOUND,
EE_FIXES, PERFORMANCE, CONTROLS) hold the detail. How to run the tests is in TESTING.md.

The game's code comes from sh23ds, the New 3DS port. "3DS" and "Azahar" (a 3DS emulator) in the older
entries here and in the subsystem notes tell where something was measured or tried at the time.

## How it is built

| Piece | Where | Notes |
| --- | --- | --- |
| The game | `port/source/`, its Vita side in `port/source/vita/` | C, on vitaGL and the Sce libraries. `port/vita/build.sh` (VitaSDK in Docker) makes `sh2vita.vpk` (`vita/README.md`) |
| Asset converter | `tools/sh2conv/` (`pack.py` is the step list) | Reads the user's `Silent Hill 2` folder (`gameversion.py` checks the DC exe's MD5, names any other release and compares the data folder's file sizes), writes the SD pack; `tools/make_pack.sh` runs it natively, `tools/packer/` in a Docker image (ghcr.io/ankushkun/sh23ds-packer) and `site/packer.html` in the browser (Pyodide, ffmpeg.wasm and `tools/texenc`, see `tools/packer-web/README.md`) |
| Tests on a PC | `tools/host/`, `tests/playtest/` | The same sources built for Linux: the picture suite, the playthrough scripts, the check of placed models and pickups (TESTING.md) |
| Decomp tooling | `tools/*.py`, `sh2-3ds-port-kit/` | PS2 beta DWARF names and types for the Ghidra project, PC to PS2 name mapping (`docs/RESEARCH.md`) |
| Website | `site/` | sh23ds's; the fork publishes none |

Pack layout: `bg/<area>/<room>.s3m` (geometry), `.s3l` (collision), `tex/<id>.t3x` (ETC1/ETC1A4, the
PC's 512 px, mipmaps), `area.idx`; `chr/<folder>/<model>.s3c` + `.s3a` + `tex/`; `demo/`, `movie/`, `sound/`,
`events/`, `fog/`, `pic/`, `map/`, `effect/`.

## Working

### World and rendering

- All 17 areas (16 in `data/bg` plus the DC-only `ma`): geometry, ETC1 textures at the PC's 512 px
  sampled down to 256 and no further (the PC samples one level, 0x459320; the whole mip chain of the
  atlases lined the ground; `VISUALS.md`), decals (drawn after
  the characters, as the PC's ordering table does, so a chain-link fence in front of them covers
  them), the transparent pass, map part switches with their flags (traffic lights, the clock room, stairwell lights;
  `stageparts.c`), stage-placed models such as the lobby music box and its figure boxes (`stagemdl.c`),
  set up as the PC's stay objects (0x554710): turned half round on top of their own turn and the
  items scaled by kind (the keys up to 3 times), so the flashlight shows at the 205 mannequin's collar.
- The town, forest and lake stream their tiles: touching tiles within 7000 units stay resident, the
  primary tile follows James, and the area-wide `<area>GB.cam` roads load first, as on the PC.
- Lighting as on the PC (`envlight.c`, `tools/sh2conv/LIGHTING.md`): the per-room DrawEnvData record,
  three directional lights per vertex, the material modes, the fog curve, clip planes, clear colour,
  James' flashlight as a fragment spotlight, brightness 1..7.
- Character lighting (`chrlight.c`): the room's parallel lights plus each character's strongest point and
  spot lights by the PC's influence formula, kept inside the GPU's 8-bit light range; a character near
  a record light brighter than twice that range (ap50's red one on Pyramid Head, rr33's lamp) is lit at
  a quarter and multiplied by four, as the PC's shader adds its lights unclamped.
- The fog particle layer (`fog.c`, from the PS2 Fog module in the DC exe): drifting sprites, the screen
  layer, the `.fcl` areas, wind, the density grid, James pushing the fog, the wall test and blow points.
  It runs where 0x476ff0 runs it (`main.c` `fog_here`): the open areas while light, and the maps 0x476870
  lists; before, it ran wherever its file had areas, the town at night too.
- The PC's five European languages (English, French, German, Italian, Spanish) with its Language
  row in Options; the game follows the console's language, as the PC takes the system's (0x4f6cc0), until another is chosen.
- Back faces culled as on the PC (D3DCULL_CW, 0x406ef0), for the map and for model parts with the cull
  flag, so cameras that stand outside a room see through its outer walls.
- Open areas stream, stand on and warp to only the blocks the PC's grid tables name (0x494ef0, tables
  0x88e568 to 0x88e7f0; `main.c` `k_grid`). The floating trunks by the cemetery lake (GitHub #4) were
  `ca02`, a grove no cell names, which the port had streamed as a neighbour of ca13.
- Map columns (poles, tree trunks: the `.cld` columns) push James, Maria, enemies and the boat as
  0x522de0 does.
- Stencil shadow volumes from the `.kg1` models in James' flashlight, and drop shadows (`shadow.c`).
- Blood (`blood.c`): hit sprays, drops, floor stains, pools and bloody footprints; the noise effect
  (`noise.c`); the PC's font (`font.c`).

### Camera, controls and movement

- The PC camera module in C (`game/view/sh2cam.c`, 86 of 100 functions, see its `PORTING_NOTES.md`),
  driven by the rooms' `.cam` roads: chase, settle, fixed and locus cameras, the road-driven field of
  view, View Control (search view held or toggled).
- James' locomotion from the PC (`move.c`): turning on the spot, walk, back, strafe, three run speeds with
  stamina, the quick turn, idles, with the PC's speeds and transitions; clip crossfades in the PC's three
  modes; head turning toward targets; Rotational and Directional control styles.
- Two complete button layouts (New 3DS with the C-Stick, ZL and ZR; Old 3DS) and a Buttons page that
  remaps them (`controls.c`, `CONTROLS.md`).
- The PC's pad reading (0x52e110) and Analog run; run3 only out of doors and the 1.3x walk turn in the
  0x8bcce0 rooms (0x556490); the weapon comes up only from standing (0x557100).
- Lock-on as on the PC: the candidate list, the lock kept while any candidate is in clear sight, Target
  left and right (0x54f100), PlayerCheckAimingToEnemy turning (0x5568c0); walking, backing off,
  strafing and running under the weapon by grip flag (0x6cf7cc) with the upper body on its own clip;
  the PC camera gets James' candidates and lower status.
- A port-only behind camera (`tpcam.c`, Options > Extra Options > Camera: Original or Behind, also asked on the first run): orbit with the
  C-Stick (the D-Pad on an Old 3DS, a drag on the touch screen on both), the Look key recentres,
  over the shoulder when aiming, camera-relative movement; scenes and scripted shots keep the PC camera.
  It stops in front of the room's drawn geometry too (`camray.c`), not only the collision's walls.
- Collision from the `.cld` with the PC's floor and wall rules (James climbs stairs to the highest floor
  within a step; the ceiling list does not push). A frame's move goes in steps of at most 60 units and
  never crosses a wall (`walk_move`), so a run on a slow frame no longer takes James through a thin wall;
  if he still ends up somewhere he can't walk out of, a second of holding the stick takes him back to
  the last open place he stood (`unstick_update`).

### Story, events and programs

- Stage events (`events.c`): the PC's EventCheck order, triggers, flags, door warps, locked / jammed /
  unlock results, item pickups, save points, the needs-light bit.
- Stage programs (`prog*.c`, `PROGRAMS.md`): every `ev_prog` entry a player can reach in stages 2..58,
  all puzzles (with their overlay sprites), questions, item use and combining, elevators, the endings'
  score and decision, all six endings, the results screen and rank, clear data, the eight secret items,
  New Game+ with the extra riddle level, and Born From a Wish (four of its programs reconstructed, since
  the PC keeps stages 57 and 58 encrypted).
- Stage init, room and per-frame code where the story needs it (`prog_stagefn.c`): the well wall, the
  labyrinth lift and cube room, the hotel's last corridor, Maria in the day room bed, the prison cell bars.
- The lake boat, rowed with the PC's controls (`boat.c`).
- Items with their names and texts, the map (`map.c`) with owned maps, markers and floors, the memo list
  with stills and overlays, healing as on the PC.
- Ten save files on the PC's save and load screens (save v6; older saves load), Continue picks the one
  with the most play time.

### Combat and characters

- Characters' transparent parts (hair, fringes, eyelashes: the `.mdl`'s transparent primitives) drawn
  blended after the opaque ones (0x504a50).
- James' weapons: handgun, shotgun and rifle (aim, lock-on and switching as on the PC, ammo from items),
  plank, steel pipe, great knife, chainsaw, Hyper Spray (`combat.c`); the stomp, holds with the struggle
  meter, the PC's damage values and health per difficulty.
- Every enemy and boss (`enemy.c`, `ENEMIES.md`): Lying Figures, Mannequins, nurses, creepers on floors,
  walls and ceilings (round corners), Pyramid Head's scripted encounters and fights, the Abstract Daddy,
  Eddie, the Flesh Lips, Mary, the Mandarin; regeneration, hard-mode ambushes, the PC's path search.
  Their sight and pace take the PC's light row (lit place, dark with or without the light), and every
  change of anime crossfades over 8 frames as 0x538920 mode 4 does.
- Maria as a companion (`maria.c`) and as the Born From a Wish player with her revolver and knife.
- Item pickups as on the PC: their models lie in the rooms (0x490080), `EventItemConditionCheck`
  (0x48cb20) decides which exist (35 town pickups only at night, flag 251), and in a dark room James
  needs the flashlight to take one (0x48e520) unless a room light shows it (0x507e00, `chrlight_lit`:
  the strongest light the model is drawn with over 0.1, as the drink at Wood Side's stairs). A
  port-only reach assist (`events.c`) takes the nearest pickup or Action point event within 650 units
  and 60 degrees of his facing, with no wall between, when a press meets nothing under the PC's own 400
  units and 30 degrees from 50 ahead (0x48b980); the light and height tests stay. Packs from
  before the condition was packed use a table of those pickups' flags. The item audit
  (`tests/playtest/audit.py items`) takes every pickup in Azahar. Save points say James' line about the
  red square once in the game (flag 5, 0x48c680), not once per save point.
- The parts models swap (0x50dfc0): one right and one left hand of James' eighteen by weapon and state,
  the flashlight on his chest once he has it (0x52f6a0, in scenes 0x540d80), Maria's in Born From a Wish
  (0x549050). Packs from before the converter kept the pose index still get James' gameplay model right.

### Cutscenes, movies and sound

- All 128 in-engine cutscenes (`demo.c`, `CUTSCENES.md`): scene cameras, motion data, face morphs, scene
  lights, voices clock-synced, subtitles, chained and branching scenes, START to skip.
- Every FMV (`movie.c`, MPEG-1 through pl_mpeg and Y2R), including the endings, credits, boss movies and
  the title's attract movie; half-size movies for the Old 3DS if packed.
- Music: ADX and AIX with every layer at its gain, per-stage pages and area fades as on the PC, the
  stages' `bgm_control` (all 25, the scene and story pages and the fixed mixes at 0x8a9eb8), the
  programs' page sets and the duck under scenes; a music file that can't be read is tried again and
  named on the touch screen, as is a missing `dspfirm.cdc`; sound
  effects with the PC's tables, distance curve, doors and footsteps per floor (`SOUND.md`); BGM and SE
  volume options. Music, voices and movies are brought to one loudness per kind from the pack's
  measurements, through a peak limiter, effects up to 6 dB louder (3DS-only, `SOUND.md` "Levels").

### Screens and interface

- The PC's start-up logos, title with its logo pulse, scenario and level screens, Movie Menu, attract
  mode, game over, every setting of the PC's options screens (Bullet Adjust after a clear) on
  the PC's own pages, and the port's own on Extra Options.
- A first run (`setup.c`, the port's own): after the logos, once, Camera, then Control Type (skipped after Behind),
  then the buttons, on the options' panel.

### Platform and performance

- Native code on vitaGL: the scene upright at 960 x 544, one program per kind of draw, characters' lights
  summed without a register's limit as 0x8a2ed8 does, textures in the pack's compressed formats.
- Music decoded on its own thread (core 2 when allowed), tiles, models and sound read on worker threads,
  room changes in about 250 ms in Azahar, audio read ahead in 64 KB pieces (`PERFORMANCE.md`).
- Every Enhanced Edition fix that applies, always on (`EE_FIXES.md`); the packer reads installed EE packs
  (`tools/sh2conv/EE_PACKS.md`).
- The packer runs in Docker, natively or in the player's browser (`site/packer.html`): the same
  converters, with nothing uploaded; checked file by file against the native packer.
  The Docker image builds from a Windows clone too (issue #12: git's CRLF line endings broke
  `#!/bin/sh`, "build.sh: not found"): `.gitattributes` keeps `*.sh` in LF and the Dockerfile strips CRs.

## Testing

Details and commands are in TESTING.md. In short, as of 2026-10-27 (a fresh native pack and the
tree after the players' reports):

- Smoke run 12 of 12, teleport chain 17 of 17 (the critical path, all six endings, Born From a Wish),
  and the walk on foot w01 to w11 with no failure, all in Azahar; the walk and the endings also pass
  on beginner, hard and extra riddle levels (17 of 17 each). Nothing of these fixes has run on a
  console yet.

- 2026-10-31, the controls: one layout on both consoles (L aim, R quick turn, the D-Pad look, next
  weapon, quick heal, map; no D-Pad walking), Quick heal (the cancel sound when it can't), the play
  page's Attack / Check hint, Look as a toggle by default, Aim and Action pressed together attacking
  as the weapon is ready, and a Controls page that ends the first run. One Button (A alone attacking
  an enemy ahead) was tried and taken out the same day: an enemy behind room 205's flashlight kept
  it from being picked up (console). Playtest scripts press game keys whatever is bound. Azahar only.
- 2026-10-31, enemy timing against the PC (`enemy.c`): the rolls and counters the PC makes once a
  call (wanders, retargets, idle noises, the communication queue, the size easing, the hit-back) now
  count the PC's 30 fps calls, so they no longer run twice as often at 60 fps; the Lying Figure spits
  at a fifth of the chance below hard when James has no rounds (0x4c4010, 0x4a6340) and its crawl grab
  lands once a pass (0x4c5800, +0x10 bit 0x200), the two causes of attacks coming back to back; the
  stand waits are the PC's whole loops (0x4c42c0, 0x4c1400, the nurse's 0x4ba000); Mannequins have
  their full health (x0.7 only for status 9, 0x4c15c0) and their own walk rate (0x4c11d0); the health
  spread covers only the kinds 0x4a5b50 spreads, with the building multipliers of 0x4a5860. Damage
  and James' attack power already matched; an adjacent Mannequin still swings about every 2.4 s, as
  on the PC. Azahar only.
- 2026-10-31, James' combat timing against the PC (`combat.c`, `move.c`): a blow that meets an
  enemy plays back only on Normal and Hard and never off a downed one (0x5350d0), from the PC's own
  rebound entries (the plank's 366 / 372, the pipe's 412 / 418, the heavy swings' and the lunge's;
  0x52fae0), so a hit recovers in 0.6 s, not 0.85; the next swing after the follow-through waits for
  its end (0x5569b0) with the Enhanced Edition's 0.3 s tap buffer; a handgun or revolver press from
  frame 9 of a shot queues the next (0x544ac0, 0x558bd0); the walk's clip rate at part tilt is the
  PC's fixed offset (0x54bd70, 0x54c0e0, the 2D movers); stamina counts 60 Hz refreshes, 10 s of
  running (0x54cf10). Movement speeds, turn rates and attack power already matched. Azahar only.
- 2026-10-31, characters keep apart (`enemy_push_apart`, clCollectCharaALL 0x525ed0) and close blows
  land (the PC's sweep from bone 0, 0x543b10); the stomp plays 11021 (0x549e20), not the pipe's
  11040. Only the Lying Figure, Mannequin, nurse and creeper have push columns (the others keep the
  port's one-sided stop; Maria and the boat are not in the push); enemy columns stand on the feet,
  not the root bone (within 70); James dying in a hold keeps radius 0 without the PC's killing-attack
  test (54, 61); the Lying Figure's hit cylinder is still the port's wider one. Azahar only.
- 2026-10-31, the lens flare (`lensflare.c`, kari_shLensFlareEffect_Draw 0x510040, shLensFlareExec
  0x511db0): round James' lamp and room 205's spot, with the PC's Lens Flare option (0xa36000, on);
  `effect/lensflare.t3x` from the packer's ui step. Port stand-ins: the lamp's visibility is a ray
  through the triangles of the rooms (camray) and of every model drawn (`chr_ray_set`) in place of the PC's depth readback (0x511170), no flare in
  cutscenes or for the mirror's James (0x546280), and its rates follow dt. On Soft it is drawn on the
  screen after the soft pass, with no depth test (drawn into the pass's scene texture it came out as a
  dark disc on a New 3DS). The map shadow models
  (`.kg2`) and placed props cast flashlight shadows (shadows step); the barred gates of Wood Side
  throw theirs. Azahar only; console run pending.
- 2026-10-31, room 205's light (`main.c` room_spot, `LIGHTING.md`): the flashlight lying on the
  mannequin lights the back wall in place of James' beam until it is taken, lights James too, and
  casts his shadow (`hhh_jms.kg1`, the PC's pairing) and his weapon's on the wall; James' beam is the
  PC's formula (cookie, N.L, doubled, lamp on his hand, no 1.2). Compared in Azahar with the PC's
  footage of the room; console run pending.
- 2026-10-31, a door's black screen froze a New 3DS twice (Wood Side 2F hall to room 205, Soft at 2x).
  The watchdog's `stall.txt` stopped at the first frame after the room load, waiting for the GPU:
  `gpu_sync` (C3D_FrameSync) only waited for a refresh, and the hall's 18.6 ms of GPU work outlasted
  it, so the old room's buffers were freed and refilled while the GPU still drew them. `gpusync.h`
  now waits for the GPU's queue. Console run pending.
- 2026-10-30, the soft pass from a texture target, drawn with the movie's program (`VISUALS.md`): two
  versions froze a New 3DS on their first frame of Soft (Sharp played); this one keeps the frame one
  command list and draws with two vertex attributes like every other draw. Azahar with the
  console's saves and options, 2D, 3D and 2x, smoke run 12 of 12 on both models. On the console Soft
  plays; the whole filter looked out of focus there, so Soft now keeps half of it (`softness`).
- 2026-10-30, the Picture and the 2x2 step (`VISUALS.md`): the copy matches Sharp, the ladder climbs to
  2x2, 3D and the Old 3DS model run `1x soft`, smoke run 12 of 12 on both models. Azahar cannot show
  the filter (its renderer samples without filtering). Not run on a console.
- 2026-10-29, textures at the PC's sizes and the supersampling (`VISUALS.md`): smoke run 12 of 12 on both models on
  a pack converted again at the new sizes, doors within 0.1 s of the old pack's black screen on a
  5 MB/s card, the Old 3DS model drawing the new pack as it drew the old. Not run on a console.

Earlier results, as of 2026-10-18:

- Smoke run: 12 of 12 scenarios on both console models (0.1.2, rerun during the clean-up), and on a
  pack the browser packer made.
- Browser packer: the whole game in about 7 minutes with three workers in Chrome; the result matches
  the native packer's file by file within the expected encoder differences (tools/packer-web/README.md).
- Warp autotest: all 570 door and warp destinations load on both models, with textures, camera roads
  and, except the lake (which has no collision on the PC either), a floor.
- Playthrough suite (`tests/playtest/`): on 0.1.2 the teleport chain, all six endings and Born From
  a Wish pass. The walk on foot passed in full on the build before 0.1.2's console fixes (and on
  beginner, hard and extra riddle all but one step of `w10`), but on 0.1.2 it breaks in the forest in
  `w02`; see Gaps.
- Frame rate in Azahar: no frame over 33 ms after a room load in any of 229 rooms on the New 3DS model
  (60 fps target, slowest 18.9 ms) or 228 on the Old 3DS model (30 fps target).
- Real consoles: 0.1.1 ran once on a console; 0.1.2 fixes what it showed (characters too dark, cutscene
  audio stutter, left and right swapped, the flashlight button before the flashlight). Those fixes are
  unconfirmed, nothing has been measured on a console, and nothing has run on an original 3DS.

## Gaps

Ordered by weight. Each line names where the work starts.

### To do on the Vita, from console tests

**Waiting for a console test** (everything listed here before, up to a85dcbe, worked in the test of the build installed 2026-12-26;
these are the eight faults that test found):

| Test | Where | Changed in |
| --- | --- | --- |
| One teddy bear, not two over each other | the needle scene, with Maria and without | `stagemdl.c` |
| James has one flashlight, in his hand and lit | "Eddie and the body", Laura locking him in, Angela's hole (two), Maria lost | `demo.c` |
| No halo of James' lamp through a door, a wall or a body; it still shows when the lamp is in view | "Eddie runs", any scene, in play | `chr.c`, `lensflare.c` |
| The creepers and nests sit where the PC has them: both side walls, near wall and floor | the room before the prison, after the battery | `enemy.c` |
| The keypad's right and wrong sounds, the flashlight's still its own | the room before the prison | `sfx.c` |
| The ladders' and shafts' sounds stop as the new room shows | ladders, holes | `sfx.c` |
| The water has the PC's dark colour and is no longer see-through | labyrinth, Strange Area, flooded hotel, last boss | `water_in.c` |
| The well's wall gives way at the blow, with the weapon still up; doors and other events met with the weapon up | well, everywhere | `main.c` |
| James stays in the picture down the long stairs; he is a little slower on slopes and stairs, as on the PC | Historical Society to the prison, stairs everywhere | `main.c` |
| The light behind the chosen word fades out at both ends | title menu | `titlemenu.c` |
| The touch pads do nothing (asked for by the user); strafing has no button until one is bound | everywhere, Options > Control Options | `sys.c`, `controls.c` |
| Nothing of the game shows between two scenes, or between a scene and the next room; the radio quiz, Angela's scream and Laura's piano start with the room in view, not black | falling into the well, everywhere scenes follow each other | `main.c`, `demo.c` |
| Keys, plates, tools and papers lie flat where they were on their edge; the boat rolls about its own axis | every room with something to pick up, the lake | `stagemdl.c`, `boat.c` |
| The music box plays: the table turns with the boxes and the key on it, the little doors and the crank move; with a wrong order the crank turns | hotel lobby | `stagemdl.c`, `prog_hotel.c` |
| The refrigerator stands shut until Maria and James open it, and open afterwards | hospital, Nowhere side | `stagemdl.c`, `motion.py` (new `chr/item/b_rei_shut.s3a`, `b_rei_open.s3a`) |
| Set camera shots while James stands there: the letter in the newspaper box, the pipe on the car, the statue, the doghouse, the monument, the porch with the wrench (night); Maria at the barrier | both halves of the town, Born From a Wish | `prog_stagefn.c` |
| The Mannequin in room 205 lies in the dark and gets up as James takes the flashlight; by day in the west of the town others leap over the hedges at him, and one drops from a wall at night | Wood Side 205, the road to the park | `enemy.c`, `prog_apart.c` |
| The Hyper Spray costs James health down to 0 on normal and hard | anywhere, once it is found | `combat.c` |
| The prison's two unseen creepers: steps and mutters from behind the bars of two cells, never seen; they can be shot | the prison's cells (`ps25`, `ps29`) | `enemy.c` |
| The Hyper Spray by the rank of the last cleared game (0x539dd0): crawling Lying Figures up to 20 points, dazed ones below 100, death from 100; dazed Mannequins and Pyramid Heads strike the nearest enemy | the spray, New Game+ | `enemy.c`, `prog.c` |
| Enemies' blows hurt the other enemies they meet | two or more enemies close together | `enemy.c` |
| Eddie fights as on the PC: all ten states, cover behind the meat, reloads, difficulty in everything he does | both fights with Eddie | `enemy.c` |
| Guns flash and smoke, and throw their cartridges; blood, footprints and the burning stairs the right way up | any shot, any hit, the hotel's burning stairs | `gunsmoke.c`, `blood.c` |
| Water drips and it rains | the labyrinth, the flooded hotel, the hospital's courtyard | `drip.c` |
| The television breaks, with splinters and dust | the scene with Angela and the Abstract Daddy | `tvglass.c` (new `effect/glass.t3x`) |
| Maria looks about, tires after a run, cowers near enemies, steps aside, stumbles when run into, turns her head, reels by the blow | the town, the hospital, the labyrinth | `maria.c` |
| Options and Movies on the original's pages; Extra Options holds the rest, Debug at its end | title, pause | `optmenu.c`, `titlemenu.c`, `controls.c` |

The pack changed: `sheet/dls/p_panelrun_btn.t3x` and `effect/psground02`, `gesui01`, `bar00` and `apstair00.t3x`, and `chr/item/b_rei_shut.s3a` and `b_rei_open.s3a` and `effect/glass.t3x` are new,
so a release needs a repack and has to say so.

Next: the enemies not yet compared line by line with the PC (the Mandarin first), and `stageparts.c`'s traffic lights:
their 3100 may be 60ths of a second (0x4479b0), not milliseconds, which would make the cycle 51.7 s. Not verified.

- A release build (`RELEASE=1`, every `v*` tag in CI) has no cutscene list and no Performance page (`optmenu.h` `DEV_PAGES`).
- The world is drawn straight into the display's picture (`gfx_begin`; the Performance page's Direct to Screen until 2026-12-30, liked on a console and kept).
- Extra Options, Debug, Performance: switches for ways to draw faster and a compare that alternates them with the game as it is
  (`PERFORMANCE.md`). 18 programs the cutscenes use are now made at the title with the rest. The log of 2026-12-24 has 114
  stalls of 0.1 to 0.9 s with nothing named in them, most of them a scene's load by where they fall; not shortened yet.
  Seen on the PC build. Not run on a console.
- The flashlight looked off in cutscenes. The 26 scenes with lights of their own (Pyramid Head on the stairs) lit
  their characters with those alone; now they come on top of the room's and the flashlight (0x508a90, 0x47e100).
  The lamp's halo had been left out of scenes (0x5383a0 runs it), and James gets his lamp's own light from the front
  (0x508060), in play too. Seen on the PC build. Not run on a console.
- Leave's last scene (Laura and James in the cemetery) played over the town: the converter's floor search gave
  its door the town's cb03. It is ca10 now, the block 0x494ef0 finds there (`events.c` for existing packs, and
  `sh2rooms.py` searches the forest alone for group 1, no other door changes). Seen on the PC build. Not run on a console.
- The cutscene list (`scenetest.c`, the port's own; DEBUGGING.md): all 119 rows play and come back to the list on
  the PC build. Not run on a console.
- The citro3d / libctru layer is gone (issue #15): `port/source/vita/` draws, sounds and reads natively. The
  same picture on the PC build (88 scenes, 122 frames: under 0.52 % of the pixels differ, but for the two
  saves below). Works on a console, but for the next line.
- Parts of the level missing with a white background behind James (console, 2026-12-22; the street before the
  hospital): the native renderer drew a map of over 65535 bytes of vertices from one buffer with an offset, which
  the GPU keeps in 16 bits. Maps of more than 65536 vertices (cc44, cc45, cd11, ma49, ob01) have a buffer per
  batch (`room.c`), and `gfx.c` never passes an offset that does not fit. The PC build now cuts offsets the same
  way and says so. Works on a console.
- Maria gone after a scene (console, 2026-12-22; after Laura goes into the hospital, until its door): programs
  placed James alone. They place her too now, where the PC does (`maria_put`; 0x593800, 0x5928e0, 0x592c90,
  0x592fd0, 0x593100, 0x5911c0, 0x590ab0, 0x5881a0). Works on a console.
- Models that did not load stayed away for the whole stage, without a word: they are tried again every two
  seconds, `vita_log.txt` names them and their textures, up to 48 placed models are kept (20), and Maria waits
  for a floor instead of being left out (`stagemdl.c`, `maria.c`, `chr.c`). Not run on a console.
- Props vanished just before a scene (console, 2026-12-22; the pizza box): whether James had taken a placed
  model (`gone`) was never set at the start, and a leftover in memory hid it while a program ran
  (`stagemdl.c`). Works on a console.
- Props of a scene far from James were missing, and his room's far ones in play: the port drew those within
  14000 of him. Indoors all of his room's are there now, as 0x490820 puts them down (Eddie and Laura's pizza
  is 28000 from the bowling alley's door); in the open areas the big ones have 0x490080's own reach (0x8c0f38),
  and a scene counts from its camera as well (the port's own). Works on a console.
- The three music box figures (hotel) blinked out while their tune loaded: 472 hides them, and what keeps them
  for the tune began with it (`prog_hotel.c`). Not run on a console.
- NEW GAME is yellow on the title once a game has been finished (0x4960d0, 0x1dbeb85), or with a clear data save
  among the files (the port's own, for files copied from a PC). Only with the lettering's sheet, as on the PC: its
  text menu (0x496280) has no yellow. Approximated: the blue is lowered where the PC raises red and green, which
  the Enhanced Edition's white lettering would clip. Not run on a console.
- A line round the flashlight's pool on the floor in the black rooms (console, 2026-12-22; the west apartments):
  the PC's own cookie runs straight into zero (1 - r^2 / h^2, 0x5b6360), and with next to no room light its edge
  shows. It eases out from the middle on now, the port's own (`gfx_program.c`; a tenth of it was not enough on a console). Not run on a console.
- White flash while an area loads (issue #18): one cause found by reading. On stepping onto another map tile its
  light record was used as it is for one frame, for the clear colour and the clip planes: the stage's own light
  code (0x47be40, then Stage_Data +0x34) ran only while drawing. It runs before the projection now, in every play
  and lighting frame. Not run on a console, and not shown to be all of the issue's flash.
- The well's wall gives only at its soft part (0x8d68d8, two quads round (-50000, -29018)); it took blows
  anywhere in the room. The weapon sounds and plays back there (0x5350d0), off every wall on hard, which is how
  the player finds the place. Gap: the great knife's and the chainsaw's own entries for it are not played. The fade to the
  door is 1.2 s each way, the port's own (the PC's 3.0 felt too long). Not run on a console.
- No fade while James breaks the well's wall (issue #20): programs waited where the PC calls FadeStart (0x4ee620)
  and asks whether it is done (0x4ee820). `p_fade` takes the PC's length: the well (0x586160) three seconds
  out and in, the 6th layer's door 1.2 s, the cube room 0.3 s on the way in and out. Not run on a console.
- The camera went back to James while he speaks at the fire escape (issue #19): the PC keeps a scene's last picture
  (0x4a0560) under the message after it until 0x51d170; the port ended the scene. `p_demo_hold` keeps it, there
  (0x595d90) and for the clock, both holes in the wall, the fridge, the fish key and the needle's bear. The fire
  escape's second scene cuts in without a fade, as on the PC. Not run on a console.
- Menus in the game's language (issue #16; `titlemenu.c`, 0x496280, 0x4968c0, 0x496490, 0x497fc0): the title,
  scenarios and levels are the Enhanced Edition's sheets of each language, in the original lettering
  (start01f, g, i, s; `ui.py`, needs a repack or the four `ui/titleitems_?.t3x`; without them the English sheet, and without that the PC's text);
  pause, save files and results take the PC's own texts, and the results' last line names the Vita's Cross
  button. Still English: the first run's pages and the rows of the options that are the port's own. The sheets
  work on a console.
- Saves of a finished game show the results and then the title (0x402d00 case 0x11, 0x401fc0, 0x447650), in
  place of loading into the ending's room. Not run on a console.
- The stages' swinging and moving lights ran at twice their speed: the light's 30 fps timers were stepped
  again for the decals (`main.c` `lighting_frame`). Not run on a console.
- Characters near several strong lights were held at the 3DS's 8-bit light registers' limit; they sum as
  0x8a2ed8 now (`chrlight.c`). Not run on a console.
- The Debug HUD draws again, and `dumpframe` and the scripts' shots write a picture (they were empty on the
  Vita). Frame Burst in the Debug page writes the next frames shown. Not run on a console.
- The fog's memory was freed twice on leaving the game (`fog_exit`), and past the layer's limit of shader
  programs a draw used another's. Both gone. Not run on a console.
- Movies: fill the 16:9 display at their own shape, the rest cut off, as the EE's FullscreenVideos (Auto, which plays as Fill). Works on a console.
- Attacks: every attack came out heavy. The plank forced the heavy swing on a target on the floor within 1400
  units, the port's own choice, which also caught Lying Figures crawling; taken out (0x533ff0 goes by the press
  alone). Works on a console.
- Examine on the item screen (0x46a850, 0x46c300, 0x472e80) and the screen 15% larger (`MENU_ZOOM`, not the PC's) work on a
  console; the coins' backs on the top riddle level are still to be seen. Examine on the letters, books, boards and the birthday
  card (kind 9) shows them full screen with their text, then the item screen again (0x471590 0x472266..0x4723e0); Mary's
  letter is blank from flag 626 on. Works on a console.
- Game over as on the PC (0x498780, 0x496ee0, the 0x496c90 table), on black; on the 3DS the port's own version stays. Works on a console.
- FMV subtitles: taken from sh23ds upstream (8b0de2f): the PC's tables (`movsubs.c`, 0x43de10), drawn with the game's message text; the stage's music goes on under a movie and keeps real time under the pause menu. Works on a console.
- Levels jittered (the picture turned in jerks; the hospital, the labyrinth most, the town a little): `gamecam_update`
  made the view with a look-at from the eye to the eye plus the look direction, and a unit vector added to a
  coordinate of 140,000 keeps 1/64 of itself in a float, so the direction came back in steps of up to a degree (a turn
  of 2 mrad a frame stood still in 109 frames of 199, measured on a PC). The view is made from the camera's axes now.
  The camera's own values were smooth all along, which is why the traces (`gamecam_trace_dump`, SELECT + D-pad up;
  the frame burst, SELECT + D-pad down) showed nothing; the frame times, the collision, the textures and the swap's
  timing were all tried and are not it. Works on a console: the jitter is gone. Kept from the hunt: View Control Normal on the Vita, the
  map's textures down to 64 (no more lines on the far ground), James turning through the frame between a walk and the
  turn on the spot.
- Finishing blow: Action alone on one lying on the floor kicks or stomps it (the EE's tap and hold), as the game plays; the port had wanted Aim held. Works on a console.
- Button hints: the Vita drops the lines of keys from stage programs' panels and legends ("D-pad: floor  A: press"). Not run on a console.
- Save screen: on the Vita the picture fills the width at its own shape, still, as the Enhanced Edition shows it on a wide screen (it was spread over the width with a mirrored strip and a slow drift). Works on a console.
- Input: the flashlight switch waits while a message, a question, a stage program or a scene holds James (it took Circle presses meant for those). On a console Circle then did nothing at all: which of the waits stays on is not found by reading. With `perflog 1` each ignored press now writes its reason to `perf.txt` (`flashlight  press ignored: ...`), and a Back press when a saved binding has taken Circle from the flashlight says so (the defaults moved from Items to the flashlight on 2026-10-31). Open until that log is read.
- A black wall in Wood Side's 3F hall that James walked through (reported from play, 2026-11-24): map ap62, which no room of the PC's loads (0x88e210), streamed in as a neighbour by its huge bounds; so did ru65 by the hotel's flooded elevator. Neither is streamed now (`main.c` `k_grid`). Checked on the host that no other indoor map touches one it is not loaded with. Not run on a console.
- Questions (asked for, 2026-11-24): the PC's bar behind the chosen answer (0x4817a0, 0x481720, 0x4813b0), Yes and No at its places and in the game's language (common messages 0, 1), and a list of answers a line each (the tombstone's boards). Not run on a console.
- Death (asked for, 2026-11-24): the port's red veil is gone; the last frame goes to black over two seconds with the sound stopped, then the game over (0x48ecb0, 0x4ee620(1, 2.0), 0x559100). Stand-in: the world is drawn standing still where the PC keeps a copy of the frame. The red flash of a blow (3DS-only) stays, but not for the one that kills. Not run on a console.
- Memos: the text's position was wrong while reading them, and every note's and document's read in play: the converter dropped the display codes of 0x47ff50. Kept now as marks (`sh2mes.py`, `draw_message_top`): the block in the middle of the screen or at its own height, lines centred one by one, the colours (documents bluish, names of things green; 0x47eca0), the blotted-out words of the swamp's monument (0x47e7b0). Repack, or copy events/s??.msg, events/memo.msg and the languages'. Not run on a console.
- Sound events: the stages' sounds at a room's load (Stage_Data +0x3c: 0x59fe40, 0x59d1b0, 0x593c90, 0x58bff0, 0x582ee0,
  0x57e840, 0x57dab0, the endings') and the forest's and the hospital's timed ones (0x59fec0, 0x58c040) are in
  (`prog_stagefn.c`). Per-frame sounds now in too (`frame_sounds`, `room_enter`): stage 25 room 0x55 (0x589fa0, until 224), 26 room 0x47 (0x588bf0: it drifts at 1000 a second), 28 room 0x5d (0x587c40: 0x9c73, louder the lower James is), 32 room 0x72 (0x5847f0), 41 room 0x9f (0x57a4a0: 541 and a line across the room, 542; it runs along x) and 42 room 0xa3 (0x578950: once, 550, walking north past a spot faster than 0.4 m/s). Not run on a console. Still missing: stage 12 room 0x21 (0x596660: two sounds' fades and flag 526 when one ends) and stage 30 room 0x65 (0x587780: 0x4278 fades in while a 0x1f7d3e4 bit is off); those stages' model and light switches are not sounds. Some already heard on a console (the dog's bark); the rest not checked.
- A gunshot lights the room and the characters for five frames (0x509f40, 0x47a540, 0x508060; `combat_shot_light`), with
  the port's own row Gunshot Light to turn it off. Works on a console.
- Yes/No questions (the hotel elevator, "Jump down?"): on the Vita the question's last page now shows once, where messages are, with its answers in a row under it (`p_choice`, the PC's ff f6 box). Works on a console.
- Font: on the Vita the glyphs have the Enhanced Edition's shape (its 20 x 32 cell on a 4:3 picture), about 29% taller than the 16:9 layout made them, about their cell's middle (`GLYPH_TALL`), and all of it 10% smaller (`GLYPH_SIZE`, the pen's steps too); line spacing stays the PC's. Works on a console.
- James does not turn his head towards objects of interest, only towards enemies (reported from play, 2026-11-13). The original's does as well. James' head does not turn to the things of interest as the original's does (reported from play; the port turns it in `main.c` `s_look_yaw` / `s_look_pitch` and `chr.c`, which STATUS above counts as done). What picks the target, how far and how fast the PC turns it is not compared yet. Later.
- The hotel's flooded elevator (stage 43, room 0xb8) looked shut while James could walk in: the PC opens its door (model 0x519, bones 0 and 1 moved 250 apart along z) on entering while flag 479 is off (0x577600, 0x577690) and closes it during the ride (0x5777f0 states 0x1b..0x1d: after 6 s and 4 s more, faster by 250 a second up to 200); the port drew it closed all along. The wall 0x8cb7a0 faces into the car, on the PC too: it keeps James in, not out. Now the door opens, closes on the PC's curve and 479 comes once it is shut (stand-in: the PC's state 0x1d also waits for flag 502 or a press and fades). Not ported: model 0x200 id 0xe5 shown on entering and hidden after the ride. The employee elevator (stage 41, rr67) and every other hotel door have their wall in the .cld (checked on the host). Not fixed on a console (2026-11-12): the doors still look closed and James still walks through them; more bugs around this elevator to be reported. Found (2026-11-23): the sign. The PC reads and sets a placed model's bones after the stay object's half turn (0x554710), so `stagemdl_bone_move`'s x and z went in the wrong way round; and 250 is the door shut, 0 open (it opens when the car arrives). Both corrected. The employee elevator's door (stage 41 room 0x9d, model 0x556, 0x57a410 / 0x57a4a0 / 0x57a790: 300 open, shut and opened at 300 a second) was never moved at all and is in now, with James' turn to 60 degrees and the overweight buzzer (0x44c4 every 1.5 s while 401). Not run on a console.
- Audio crackle, from play: at the end of a sound effect, or in music with strong bass. The Vita mixer (now `port/source/vita/snd.c`, the port's own) dropped a channel to silence from its last sample when its sound played out or was stopped, and shaped each sample alone past 3/4 of full scale (the console log counted up to 86 samples a second past full scale). Now a stopped channel fades from its last sample over 128 samples (2.7 ms, `DECLICK`), and a limiter turns the whole mix down when a grain's peak would pass 24000 (down over 64 samples, back up over half a second); the per-sample soft clip stays as the last guard. Not fixed on a console (2026-11-12): the crackle is unchanged in music (White Noise, the forest's). The mixer's end of the chain is not where it comes from; next suspects were the packer's audio conversion (resampling, ADPCM) and the stream's own decode. Found (2026-11-24): the streams' own limiter (`levels_limiter`), from the levels lift. It turned every block of 32 samples down at once: on the pack's forest music (lifted 7.4 dB) 80 steps a second, 25 of them over 1 dB and up to 5.9 dB, and clicks (+3 dB over 5 kHz in the apartments'). Now the gain goes down in a line 6 ms ahead of the peak, at most 0.65 dB per 32 samples and ramped, and peaks stay at 24576 as before (checked on the host with the pack's tracks). Not run on a console.
- West Apartments 2F: the floor was all white with dark rectangles, the frame rate about 27 (reported from play). The Enhanced Edition's ap64.map adds a window texture as id 2191, which is ap72's floor (the save point's room); the pack keeps one file per id in an area, so ap72's floor was drawn with the window texture (a DXT5 twice the size of the floor's DXT1). `tools/sh2conv/convert.py` now gives a texture that clashes with another map's id an id of its own (2191 | 0x10000 for ap72); a scan of every area found no other clash. Repack (or copy bg/ap/ap72.s3m and bg/ap/tex/0001088f.t3x). Works on a console (floor and frame rate).
- A blow moves James by his damage motion and its frame (0x559100: 0.96, 0.3, 1.2 or -0.3 m/s; a nurse's hit 214 units, measured with sh2-nx); not run on a console. The push below is left for the stages without the motion and Maria. A blow pushes James: stand-in (`combat.c` `push_start` / `push_update`). The PC's damage states 0x547900 / 0x54db90 set a backward speed for the motion's first 10 frames of frame time (0x4479d0, kept in 0x1d82494 / 0x1d824a8 by 0x548f30 / 0x54f0b0) times `sh2jms.shock` (0x1fbacec: the PS2 beta's shPlayerWork, hp 0x1fbace0 .. spray_time 0x1fbacf0), and nothing writes that field after 0x533ab0 clears the 0x4a4-byte block (no store in the DC or v1.0): the PC's push is 0. The blow's own shock, its attack's sp in sh2_attack_list (0x6ec568), lands in `jms + 0x120` and 0x5350d0 clears it unread. Asked for from play, the port slides James away from the attacker for those 10 frames at 45 units a second per point of the attack's sp (the enemies' 42..65 from 0x6ec568: 150 units for sp 10, about 260 for Pyramid Head's 17.5; none for sp 0), through the room's walls. Works on a console.
- Enemies strike again and again without waiting to be close (reported from play). Lying Figure: the PC's chase and back-off (0x4c5070, 0x4c5230) keep a walk that is already playing but start its loop count (+10) again at 0, and the spit wants a whole loop first; the port kept the wander's count, so a figure that saw James while wandering spat at once. Fixed (`scu_chase`, `scu_backward`). Compared and the same as the PC: the figure's attack and repeat (0x4c63f0, 0x4c40a0), the Nurse's attack (0x4ba970: hesitation, swing pick, swing again while in reach), the Mannequin's chase and circle (0x4c2950, 0x4c2a90: they keep the count), and the three sight tables' attack ranges (0x892e18 Nurse 1500 at 5 degrees / 900 at 30, 0x8931b8, 0x8930f0), measured from the centre (+0x90) as the port does. On a console (2026-11-12) the report was not about the Lying Figure (which never spat at once): every enemy, Mandarins most and Nurses too, strikes again right after an attack without the PC's pause between attacks. Whether the difficulty settings (action level) feed the wait is the first thing to check. Open.
- Light shadows of props and map pieces had a broken shape at times, until James moved (reported from play). A corner farther from the light than the room's shadow length (SHADOW_ENV leng, 2500..10000) was pulled only a unit past itself, so a prop reaching past that length got a volume stretched at its near corners and not at its far ones. Change made without a capture (asked for): each map and prop volume now stretches every corner by one length, just past its farthest corner, when that stays inside the far plane (`shadow.c` `uniform_len`; the port's own). Characters' volumes are as before. If a broken shadow remains, a screenshot with `shadowdebug 1` shows its volume in red. On a console (2026-11-12) the red volumes all draw right; the broken shadows (bowling alley) are not red, so they come from other geometry than the map and prop volumes. Open.
- Lying Figure, Mannequin, Nurse: stepping back after an attack played a burst of footsteps (the walk played backward counted as a wrap every frame); `step_passed` tells the two apart. Not run on a console.
- Enemy hit sounds as 0x543210 picks them, by attack and kind (Eddie had the Lying Figure's; most had a subset of their set). Works on a console.
- Pyramid Head's knife is hidden in the apartment closet scene (sankaku; red.mdl part 3), from the console test; the PC's own way isn't traced. Works on a console.
- NPCs in play (not in scenes): one table in `stagemdl.c` places Maria in the day room and behind the labyrinth bars
  (0x582bd0), Angela at the grave (her flag is 512, it was read as 320), Laura on the wall with the letter (0x593d70), Maria
  at the park's rail (0x592830), Eddie by the toilet, with the pizza and dead (0x59d120, 0x591dd0, 0x57f480); eight new
  motions in the pack (motion.py). Eddie with the pizza works on a console, the others are not run. A scene that switches
  such a character off (0x49fb20 case 2) leaves it to the motion the stage gave it, taken from the bowling alley's talk,
  where Eddie went missing while James spoke; works on a console. They all run on one clock, so a pair stays in step
  (Eddie's pizza drifted out of his hands after a scene had held one of the two). Stand-in: while a scene moves one of
  a room's placed characters the others wait on their first frame (the pizza went on looping in the air under the
  scene's Eddie). Not run on a console. Stand-in: in `bp_edi_a` Eddie and Laura start shown
  (the script shows them 3 s in; what draws them before on the PC isn't traced). 0x593fa0 and the two props 0x591a40
  puts down after its scene (0x431, 0x42f) are not ported.
- Door arrivals, all 570 checked on the host (each destination through the open-area tile choice of `warp_area_tile`, then `col_floor` of the chosen room within 600): all land on floor but stage 22 event 4 (the scripted hospital warp, `col_spawn` moves James 7000 units, as `tools/sh2conv/EVENTS.md` already lists) and the two lake-boat warps' 255 to 315 unit steps (stairs or slopes, taken as the PC's). No other Wood Side-like case is left. Not run on a console.
- Scene characters: the PC draws every character of a scene for the whole scene; the script's show and hide (0x49fb20) write a flag (0x950be4) that nothing in the exe reads. The port hid each one until its show command, so Maria was missing outside the bowling alley (bowl_mae_1, reported from play) and Eddie and Laura had a stand-in in bp_edi_a. Now all are drawn (`demo.c`). Works on a console (Maria outside, Eddie and Laura). A character the stage's code placed is no longer drawn in the scene's stead while the script has it off: the PC's scene takes that chara over (0x4a0b30 looks it up by kind and id with 0x537950 and creates one only when there is none; 0x4a0f30 writes its place and turn every frame, 0x49f7e0 its motions), so it is the scene's for the whole scene (`demo_takes_chara`), and the placed ones it leaves alone keep their own motion. The old rule kept Maria at the park's rail in her waiting pose through most of her meeting (mar_deai_c frames 0..730, mar_deai_e 0..966; reported from play), and is what took Eddie's pizza from his hands (bp_edi_c has it off throughout); Laura in hp_lau, lau_damasu and lau_damasu_1 had the same. Not run on a console.
- From the 2026-11-12 console test, not looked at yet:
  - Map "too dark to see": in Born From a Wish every time, and in some places of the main scenario with the flashlight on. The PC's map key (EventMain 0x48ecb0) also opens in Born From a Wish (gChapterID 1) and when 0x507e00 finds James lit (flag 625, map 0xb00bd, or James in the list 0x507f00 fills while he is drawn, with a light over 0.1); the port had only the dark room, the flashlight and room 0xaa. `map_readable` in `main.c` has them (the touch screen's small map too) but the last: tried with `chrlight_lit` (every room light at his feet), the map opened in nearly every dark room on a console (2026-11-13), so it is out until 0x507f00's callers (0x50bfb0, 0x50c010) are traced. Not run on a console since. That let Born From a Wish reach the no-map case, where the port opened the town map under "I don't have a map of this area." at once; the PC (0x49de50 states 3, 4) shows the message alone and opens the town map (flag 24; map 3 in this chapter) only once it is closed. On the Vita only the message shows, asked for from play (2026-11-13); the dark-room check works on a console.
  - Born From a Wish: two Marias at the start (the scene's, moving, and a still one by the window): a scene with the player in it hides the playing body, but only James' kinds (0x100..0x103) counted; Maria's 0x106 now does in this chapter (`demo.c` `player_kind`; geki, no_answer). No reflection in the mirror of the opening scene (room 0xd5, `R_BFAW_MARIA_ROOM`): the scene drew the mirror copy for James' kinds only; Maria's now too, and she takes the player's character lights. Both work on a console (2026-11-13). Maria's step attack wanted R held with X: the free stomp (Action alone, Hold to Stomp's tap and hold) left her out; now she stomps with what she stomps with when aiming (bare hands, the gun, not the knife). Not run on a console.
  - Hotel basement elevator (stage 43): after leaving the items in the cupboard James still has his weapons (empty), the letter and the rest after the ride; stepping in while carrying items does not sound the overweight alarm.
  - Elevator panels: the 3DS's plain menu, with no cursor, in place of the PC's panel. Now the PC's cursor (0x4a25c0, carsol's sprite) over the picture in the hospital's (0x58c820, 0x5885f0: the car's own floor does nothing, the open button opens where it stands) and the hotel's two (0x579460, 0x577540). The stick or the D-pad moves it, Cross presses, Circle leaves; it starts in the middle (the PC's under the mouse). Not run on a console.
  - Revelation scene (hotel, the video tape; tomatta): the armchair was turned the wrong way in the scene only. It is a map piece (0x5c before the tape, 0x5d after, `stageparts.c` 0x578950 on flag 475), and the port set 475 at the end of the program; 0x577fa0 state 6 sets it, 625 and the television's picture (0x558) between the tape and the scene (seen in sh2-nx). Kind 0x412 (b_d02), which the notes took for the chair, is the room's door. On a console (2026-11-24) still turned in the scene: the part switches (`stageparts.c`) ran only in play; a scene's frame runs them now (`prog_scene_tick`). Works on a console.
  - The camera zooms in hard when James steps onto a sidewalk in the town (not when an enemy is near, as first reported). Checked (2026-11-24): the port's camera was built on the host and given James' walks recorded in sh2-nx (five town saves, and four spots where a scan of both towns finds the hardest jumps). It follows the original's within 1 to 50 units and cuts at the same places, e.g. stage 14 at x 19,850, z 80,300 from 3,795 to 2,386 units in the original (3,744 to 2,386 in the port): the next street's camera road begins there. James' height on the kerbs agrees as well. Nothing to change.
  - Mandarins attack without a pause between attacks. The PC's crawl (0x4acc00) keeps bit 4 of +0x10 while a strike has not landed (0x4a5fe0 sets it, 0x4a6000 clears it) and turns away for 180 ticks (3 s) of plain crawling after a strike that landed, or after tracking with no strike pending; its count of strikes in a row (+0xd1) clears on any other decision. The port had neither, so a landed strike was followed by another at once. Ported (`EF_STRIKE`, `arm_update`). Of the other states that read the bit, all are bosses' and the moths' but none of the common enemies'. On a console (2026-11-13) they still stayed on James and kept striking: the port gave the strike clips (anime 4, 5) the crawl step's stride, about 590 units each, so every strike carried it after him. The PC holds the body to the planted hand (0x4a6e40), which stays down through a strike; now only the steps (2, 3) move it. Still on a console (2026-11-13): it slid along with James at his speed and struck more than before. The cause was the port's stop for kinds without a push column (`move_exec`): a step towards James put it back on a ring 370 from him, so it followed him and stayed in its 1000 strike reach. The PC's enMoveExec never looks at James and the Mandarin hangs under the floor; it is out of that stop now. Tested on a console (2026-11-13): much better, still not the PC's; nothing more to test for now, open for later. Checked: the turn towards its target matches (0x4a6d60: frame time x 0.05236 x 60, as `walk_to`). Next to look at: the Turn state (0x4ace40) and its trigger 0x4ac460 (another Mandarin within 1000 and ahead: +0xd5), which the port does not have, and 0x4aa960's steering round walls (the port's `steer`).
  - Shadows in the bowling alley: the Debug page's Shadow Volumes row has Volumes (red stencil volumes), Drop (the lit rooms' drop shadows in red) and None (no shadows). On a console (2026-11-13) only None takes the dark shapes away, so they are `shadow.c`'s. Volumes not showing them red does not clear the stencil volumes: they count on depth fail, and a volume's sides behind a wall darken without being seen. The row now also has No Map (8), No Props (9) and No Chars (10, James too), one source off each. On a console (2026-11-13) No Map takes the broken shapes away, No Props changes nothing: they are the map's own volumes (bw01 casts from its lamp, 0x5ac0a0: (15850, -1500, 18650) straight down, cone 0.707, leng 3000, range 5000, the same in the port; the rules 0x5ab8d0 have nothing for glb 7, as the port). Not c04977f: the shapes were there before it (console, 2026-11-13). The Vita's shadow program (`port/vita/compat/c3d_shaders.c` SHADOW) transforms and maps depth as the room's does. Also compared and the same as the PC: the light is picked per loaded map piece (0x5a6bc0 hands each .kg2's own id to 0x5ac0a0), and the gate 0x5a8370 (dark room; flashlight or the room's own light). Found with a host test (shadow.c built on the PC against the pack's bw .kg2, 400 flashlight places per map piece, every volume checked for edges without their reverse): bw01's volumes were closed, bw05's and bw09's open in a third to a half of the places, nearly all of them strips. The strips join their runs with repeated corners and some triangles have a zero normal (counted lit, as the PC's `0 <= dot`); the port found a strip's open edges by index and guessed each wall's winding from the third corner, so walls went missing or faced inward, and the depth-fail count leaked into dark patches that moved with the light. The PC counts open volumes on depth pass and never needed them closed. Now `strip()` pairs the caps' edges by position, walls the rest under their cap edge, and skips zero-area triangles; `poly_volume` builds its winding the same way (`emit_raw`, `side_wall`). The host test finds no open edge in any of the three pieces. Not run on a console.
  - Shadows at the edge of the flashlight's beam came out black and hard-edged (reported from play, 2026-11-13). The PC darkens every pixel inside a volume at once through the stencil (0x442d30); the beam's own edge is soft, so a shadow reaching past it stood out. The cone the shadows are culled by is the PC's (the room record's +0x8c angle, cosine by 0x47be40, 0x47e000, as the port). The Enhanced Edition draws them soft (EnableSoftShadows, DrawSoftShadows): the shadowed pixels into a mask, shrunk, blurred four times with four diagonal half-texel taps, laid over as black at the opacity. Now the same on the Vita (`vita_soft_shadow` in `port/vita/compat/c3d_gl.c`, called by `shadow_draw`; the debug modes keep the plain quad). The System tab's Shadow Quality (the port's own) picks Hard (the PC's quad), Soft Lite (a quarter size, one pass) or Soft (half size, the EE's four passes, the default). On a console (2026-11-13) the soft settings cost time and drew no shadow: the mask read the stencil from a second target sharing the view's depth and stencil, which the GPU had not loaded there. The mask is now written into the view's own alpha on the view itself (nothing reads that alpha afterwards). Works on a console (2026-11-13).
  - Shadows ran past the lit part of the beam (reported from play: the beam's cone and the shadows' should be closer). The PC culls the casters by the light's whole cone (0x444b20) and darkens a volume's pixels alike, while its beam (the cookie 1 - tan^2 / tan^2 cone) is near nothing at the rim. Now, before the volumes are counted, `shadow.c` `beam_clip` sets the stencil base of every pixel outside the cone at a share of its tangent (0.95 by default, about a tenth of the beam's light at the edge; 0.85 was a little narrow on a console; the Debug page's Shadow Cone sets 80 % .. 110 %; the port's own) to 0, as the characters' are, so no shadow shows there. Skipped with the eye inside the cone, for the parallel light and in the debug modes. Works on a console (2026-11-13).
  - Maria had no shadow, and James passed through her often (reported from play, 2026-11-13). Shadows: the player model's hull was loaded once at start-up (hhh_jms.kg1); the swap to Maria in Born From a Wish loaded her own empty one, and back to James his. Now every swap pairs them as CharaDataLoadExec (0x493260) does: hhh_jms.kg1 (0x7d8688), chr2/mar/hhh_mar.kg1 (0x7d8ec8). The companion Maria (lll_mar) casts none on the PC (its .kg1 is empty, no record points at it); the port gives her hhh_mar.kg1 and casts it (`maria.c`, the port's own). Push: her column went in where she ended the frame with no move, so a run that carried her past James' centre was pushed out on his far side; it now starts where she stood and takes her move, as the enemies' (`enemy_push_apart`, `s_mwas`). On a console (2026-11-13) the push works; the companion's shadow shows but is a little corrupted (hull and lll_mar's bones not matched yet; left for later).
  - Random freezes (a player's report, 2026-11-13): the game stops for good anywhere, no buttons, no error; not reproduced. Read for a cause and none found for certain: the reader's wake (`ctru.c` LightEvent keeps its state, no lost signal), every stream queue signals it and every failed read ends J_DONE, the audio locks go one way round (s_lock then s_req_lock), and the mixer retires a buffer from its list before marking it done. Hardened: `ndspChnWaveBufAdd` (Vita mixer) leaves out a buffer already in any channel's list, which re-linked would point at itself and spin with the lock held (Debug page Sound Buffer Guard, on by default). The watchdog (`perf.c`) is now on for everyone, not only with the performance log (Debug page Freeze Watchdog, on by default; both rows shown on a console): a main loop still for 3 s writes its last steps to stall.txt in the game's data folder (a long load that recovers writes one too), and the stream waits leave a step of their own. A console freeze's stall.txt (2026-11-13, edi_korosu, frame 28846, about 16 minutes in) stopped after `r_swap1`, in the 30 fps pacing of `C3D_FrameEnd` (`port/vita/compat/c3d_gl.c`): it waited for the vblank count to pass the last swap's by 2 with no bound, so a count reading below it (a wrap or a reset) spun forever. Now it waits at most the two refreshes, counted unsigned. Works on a console (30 minutes, no freeze).
  - Players' reports on alpha 3 (GitHub issues 4, 7, 8; 2026-11-23), none run on a console:
    - The labyrinth lift (stage 34 room 0x78, reported as the prison's elevator: "it does not go down"). The ride ran and ended, but nothing moved: the PC slides the shaft (map piece ps67) up 45600 past the car (0x47d710), and the corridor at the bottom, with the only door out, is in that piece. The port drew the top corridor for ever, so nobody saw the exit (a player's save had 312..315 all set). `room_shift` (`room.c`, drawn and culled in `main.c` `draw_room_at`, `camray.c`) moves it; the gate's leaves were mirrored onto each other, so the open gate looked shut (the half turn above); its sounds (0x4653..0x4656), the leaves' shake and the camera's (`vcSetCamNoise`) are in. About 62 s, checked with the code run on the host at 30 and 60 fps. Not ported: the pad's vibration, 0x79b830.
    - Map "too dark" for the rest of the game after the battery room (stage 30): flag 272 (the battery dead from the Spiral Key to the dry cell's use) only blocked the map, and the light went on working, so players left without the dry cell. Now the light is out while it is dead (0x48c840), with the PC's "I pressed the switch, but nothing happens." The port's own: only in stage 30 with the room still locked and the dry cell in hand, so older saves get the map back.
    - The safe's bullets (and the hospital's seven, stage 25) could be taken only while it was shut: `EventItemConditionCheck` (0x48cb20) was read the wrong way round for types 2 and 3.
    - Button bindings were saved but never read back: controls.txt's own first line stopped the reader.
    - The clock in room 208 (issue 5): its ticking (0x3e83, 14 s) was started on every turn of the hands and never stopped. Now as the PC: heard while the hands move, stopped on leaving.
    - The red light in the corridor behind the bars (issue 5): 0x59c090 gives ap50 its fifth light only while Pyramid Head is there (69 and not 70) and ap42 its one from 69 on; the port had both always. `chrlight_points`.
    - Pyramid Head's way out of the stairwell (issue 8): he walked into the walls and gave up on each point after 8 s. From the third point on the PC takes him through them, his height with him; he also walks, turns and swings for the 5 s before, and waits for James to be off the flight. `red_leave`.
    - Drops (issue 8, the pool in Wood Side's courtyard): 0x52eb40 lets James fall to a floor up to 1500 below; the port stopped him at 160. `fall_update` in `main.c`, everywhere. The falling state's clip (0x18: 111, or 112 when he goes backwards) is in too (James only), not run on a console.
    - The action level never reached the enemies or James' health and combat (issue 9): `enemy_set_difficulty` ran only at boot, so every game played Normal there. Set on New Game, Born From a Wish and load now. Easy and Beginner games get James' 200 health.
    - Enemies against the PC (issue 9; four read-only comparisons of every common kind with the decompile): no attack starts while James is in his damage motion or for 2 s after (0x542e00; not the Mandarin or creepers), in place of his second of immunity; a new anime stands on its first frame for 4 PC frames (0x551820); the open areas go by glb, not stage number (0x494d80, 0x4a5a60); lit by the flashlight is its small sphere (0x542cd0); other enemies block sight and attacks (0x524cb0). Lying Figure: the acid's real reach (0x544440), status 8 silent and not to be hit until it wakes, no standing up under a car, face down it crawls off within a second or so, crawlers do not home and are not stomped, bodies placed dead (13, 14) are dead. Mannequin: no leash indoors. Nurse: rates by health and light, shorter and narrower swings, hesitation. Mandarin: its strikes carry it as its steps do, the Turn state (0x4ace40), strikes reach 600 on their frames only. Creepers: stomped on the move, stand still for it, hit 300 wide, no push, distances between centres, killed by the spray. Pyramid Head: no tracking in the long swing below hard, swing rate, endurance wait, push column. James: the weapon comes up on the move (0x557100); kicks and stomps only with it down (0x5569b0).
    - Pyramid Head's way out again (measured with sh2-nx, https://github.com/cutarev/sh2-nx): he waits 2.5 s, not 5 (0x4c0b00 takes the timer down twice), takes up to 10 s to the first point (the port gave up after 4) and goes by the stairs' floor, not a straight line. 40 s in all. Not run on a console.
    - Creepers: at no health one lies 300 ticks more, each blow starting them again, and a kick or stomp ends it at once (0x4ae3e0); from easy on a blow calls those within 5000 to the spot (0x4a7e60, kind 3, 180 ticks, 300 at no health; 0x4afb90 runs there until it fades). Not run on a console.
    - James' death: 0x5350d0 tests the health before it takes the blow off, so at 0 he lives on to the next one (on beginner none kills; Pyramid Head's long swing sets -1 first; none kills during his damage motion) (measured with sh2-nx, https://github.com/cutarev/sh2-nx). Not run on a console.
    - Heavy swings and lunges step James ahead and back (0x558830), the raise of the plank, the knife and the rifle ahead and their lowering back (0x558200, 0x5586b0), standing only (measured with sh2-nx, https://github.com/cutarev/sh2-nx): the plank's heavy 200 ahead, 200 back. The light swings take the next press 2 to 4 frames after their last hit frame (0x544ac0), with the EE's 0.3 s before. Not run on a console.
    - James' head: 0x542300 takes every 0x7xx model lying about (keys and coins too, not only pickups) from 600 over his chest to 1000 under it, and the people the room's code placed; the port asked the pickups' list alone (`stagemdl_look_points`). Not run on a console.
    - The Mandarin's strikes, watched in sh2-nx with James held 350 ahead: 17 frames each, chained or broken by a step, at most one hit a strike, on one of its frames; as the port has them. Not watched: a stomp on the move.
    - The Mandarin's strikes held James for ever (console, 2026-11-24): the port's hit on most frames, 600 round it. 0x544730's segment, logged in sh2-nx over 157 strikes, comes over the floor on one frame of 5254 and nine of 5255, always right of the body (`arm_strike`), so most miss. Works on a console.
    - Maria vanished while the hospital's lift ran (console, 2026-11-24): she was left out whenever a program held James. Now only from a scene on until she is updated again; before that she stands and waits (`maria_event_tick`). Works on a console.
    - The cry in Woodside's corridor (0x59b3c0) and Angela's scream (0x580c00): James plays the stage's motion 20002 (`p_motion`, `combat_event_motion`), which the port left out. Works on a console.
    - The pick-up motion (20001, bent down on its 9th frame, 0x53ad70, until the message closes): the pickups (0x48c3a0, `pickup_prog`) and EvSubItemGet (0x4a1fb0) for what lies at most 100 above his feet, its model going as the message closes; and the 16 programs that play it (the diary, the family picture, the drain, the cover on the floor...). Not for Maria in Born From a Wish (no stage motions of hers are loaded). Works on a console.
    - The puzzles' texts (clock, safe, coins, boxes, keypads) stood at the top left in the small font; they are drawn as the game's messages now, at the bottom (`panel_pc`). Works on a console.
    - Pyramid Head behind the bars reported too far from them (2026-11-24): checked against sh2-nx, he stands at (-99400, 31650) in both, James stops at 28,755 there and 28,825 in the port, and the camera's place and zoom are the same. The owner confirmed he is right (2026-11-24).
    - The save screen's James (and Maria) were too thin (console, 2026-11-24): the Enhanced Edition's file is 4:3 but holds the picture squeezed to 3/4 of its width (against the 2001 one), and its Start00Scaling draws it 853 by 480; the port kept it 4:3 and cut its top and bottom. Drawn 853 by 480 at first (too wide, console), now 853 by 512 as in sh2-nx in widescreen. Works on a console.
    - Found by the same comparison and not ported: the flinch and knock-down tables' rarer attacks (0x4a7490, 0x4a7620); push columns and reach of the bosses; attacks on other enemies; the Mandarin turning about its planted hand.
    - Checked against the running original (sh2-nx's Linux build with a memory probe, 2026-11-23): the lift's times, the pool's fall, aiming on the move, the nurse's 2 s lull, hesitation, swing length and wide column all match. Corrected from it: the Mandarin's clips have no 4-frame hold and it roams (no turn back at 2500), the arrival gate keeps its closing speed, the lift's "stays open" flag is 653 (the port used 605), the fall carries James ahead and holds him 52 frames. Not checked yet: the acid's reach, Pyramid Head's exit, stomps on the move, the Mandarin's strikes. Open lead: 0x559100 moves James by the damage clip (0.3 to 1.2 m/s), which the port's push stands in for.
    - Buttons as sh3-vita's (asked for, 2026-11-23): L the camera behind James (Look), the D-Pad moves him, quick turn, next weapon and quick heal unbound. Guard (0x533e60) with R and Square held, standing: a tenth of the damage and the guarded flinch; the PC's is on the run key with the weapon down.
  - From the 2026-12-23 console test:
    - Lines along the floor's tiles: the port samples the map textures' mipmaps (the PC does not, 0x459320), and at a small level a tile's edge blended with its neighbour in the atlas. Each tile's texture coordinates are drawn in to its own first clean texel as the room loads (`room.c` islands_inset, the port's own), and the smallest level sampled is 128, was 64. No repack. Not run on a console.
    - Enemies walking about got stuck in corners. Three stand-ins: the way round an obstacle was a simplified search, it looked for walls 300 above the floor (over railings and crates), and the body was pushed out of walls all round, which a corner catches. Now enSetPath (0x4aa960) with its probe 50 above the feet (0x4aa490: walls, poles, other enemies, the rectangles of 0x4a8010 that no enemy enters), and enMoveExec's wall test (0x4a9e60), which looks only ahead. Pyramid Head's wander (0x4bce90) heads for the point 1500 ahead of him, not a fixed one. On the host, each placed enemy of 12 stages walking 25 s: 134 standing samples before, none now. The port's own: a clear heading found in the wide search is kept for the kind's time (the PC takes it for one frame, and a boxed-in body then turns to and fro). The Abstract Daddy keeps the push (the PC's enMoveExec leaves his kind out). Not run on a console.
    - The states of the Lying Figure, Mannequin, nurse and both Pyramid Heads compared with the PC's line by line. Changed: a Lying Figure that cannot get back to its place within 5 s takes where it stands as the new one (0x4c4b30) and lies in ambush from its alert state too (0x4c4f50); a nurse keeps her course while she looks for a way round (0x4ba3f0); the hotel pair's flanking, corner guard and run of swings follow 0x4bd230, 0x4bd780, 0x4bc6b0 and 0x4be060. Left out: 0x4a6280's bit on James, which nothing in the exe sets; the stairwell Pyramid Head's wander (0x4bf620, 0x4bf980), which no room uses. Not run on a console.
    - The creepers were too aggressive. After a bite one runs off sideways until it is out of range (0x4afd00), but in the port anything within 500 of its way sent it back to James at once (the PC's: a wall within 250). The bite was tested for as long as it stands (up to a second) and reached 450; the PC tests it once, on its first frame (0x544870). Those listed to climb (status 2: the prison's swarm) run up the wall their way ends at (0x4af6f0) and down again; the port kept them on the floor round James. A hurt one in a swarm room does not call the others (0x4ae3e0). Not run on a console.
    - The Abstract Daddy: James walked through him (he had no push column; now radius 400 and weight 3, 0x4b6390, and none while he holds James), and James flinched on a loop in his hold. The five holds (Abstract Daddy, Pyramid Head, Flesh Lip, Mary, her moths; 0x533d00) now play James' own motions from the stage's file: caught, held in step with the enemy's, let go or killed (0x52fae0 case 0x19, 0x559100), with James put where each holds him (0x556220). The lunge is tested from his head bone (0x53db30, 420 to 850 ahead), and his walk is the PC's: turns about on the spot past a quarter turn, stops, keeps 300 off the walls (0x4b5fc0), goes straight on in the labyrinth without giving chase (0x4b6980) and turns his back when another holds James. Not ported: the shadow under a fallen one (0x4b5b20), and the state of a blow while he guards (Confuse, 0x4b7680). Not run on a console.
  - Players' reports on 0.2.1 (GitHub issues 10, 11; 2026-11-24). This batch and the ones below dated 2026-11-24 were run on a console by the owner (2026-11-25), who found only the moths wrong (fixed); not every item was looked at by itself:
    - Pyramid Head and the Mannequins, the jump across the fire escape (James hovers; sh23ds #20): `demos.py` guesses an offset beside the motion table's and took the smoother of the two, so a motion could be its neighbour's data. The setters add the table's offset to the file (0x540f60, 0x53cef0), which goes first now. Of all scenes' motions four were wrong: 1048 (tobira_b, the way over: 1047's), 6105 (sankaku, the second Mannequin: 6102's), 3531 (fire_agl, Angela: two bytes early) and 3012 (hagureru, Maria: the start of the file, another motion's). The magazine's 10069 was left out, as its file ends 25 frames early; it has the 855 it holds. Repack, or copy demo/{fire_agl,hagureru,sankaku,tobira_b}.dem.
    - sankaku's motions are the only ones with the loop flag, 1331 frames for 1336: the port wrapped and gave Pyramid Head and the Mannequins their first pose for five frames. 0x550d00 stops on the last frame; so does `demo.c` now.
    - Eddie in the bathroom too dark: the room has only James' flashlight. The beam hung on the hidden player; in a scene it hangs on the scene's James (0x536190: kind 0x103, 0x102), for every scene with one (`demo_lamp_james`). Twelve programs also switch the flashlight on first (0x48c8b0), as this one does; added. Checked on the host that the lamp points at Eddie within the cone. Not ported: the lamp lying about as an object (0x5367e0, the player's 0x8000 bit, kinds 0x418 / 0x705).
    - Room 105's dresser (the coins) missing: its part 0x4e has variants 1 (drawer open, flag 142) and 2 (shut) only, and the port never listed it: the Enhanced Edition's hook for 109's hint was read as replacing the PC's list, but it is at the function's end (0x598843) and comes on top. All of the exe's calls to 0x4a2a80 are covered by `stageparts.c` (checked by id).
  - Audit after those reports (2026-11-24): the 327 stage programs and the 130 stage functions decompiled and compared with the port by script, for the flags, sounds, messages, items, places, music, characters, map parts, shadows, walls and frame-timed actions they have; the pack's references (textures, models, motions, voices, sounds) all resolve. Found and put in:
    - What programs do at a frame of their scene (`s_cues`): the clock's, the chute's and the tape's sounds, the can opener (stand-in), the hospital turning in its scenes (213, 214) rather than after, 722, 531 in Maria's ending, the radio late in the revelation.
    - The last corridor (0x43eac0 and its three copies): Mary and the boss trade places frame by frame (`mary_swap`); both were drawn one over the other. The blur starts at each ending's own frame.
    - Characters the stages leave in place: Angela through the Abstract Daddy's fight and on the burning stairs, Mary in the last corridor, Laura in the hospital's storeroom, the door after Laura locks James in. Repack, or copy chr/agl/agl_{papa,fire}.s3a, chr/mry/mry_wait{,_maria}.s3a, chr/lau/lau_hospital.s3a.
    - Event cameras outside scenes (0x51ced0, `gamecam_event`): the closet until its key is taken, the stairwell after Pyramid Head, the cube, the flooded elevator (0x577690, 0x5777f0), the park and James' thoughts after Maria's death (0x591fb0, 0x592430). The cube's models turn to the rings now, in place of a text panel.
    - Walls: the door on the sixth layer (309), the last boss' platform and stairs (503, 504, 507), four of Born From a Wish's town. Repack, or copy events/stagewalls.bin.
    - Motion blur of scenes 0x3f, 0x43, 0x44, 0x47 and 0x57; map parts in scenes 0x44 and 0x47 and Angela's knife scene; a shadow off in the closet's room; the map's marks of stages 44 to 46; BGM page 0x1b after the Abstract Daddy; James' turn after Eddie's second scene; the stairwell's water (0x3e95).
    - The stages' fog and light functions (Stage_Data +0x34, `stageenv.c`), in play and in scenes: the town's low sun and its fog, South Vale's dusk in the 300 seconds after Maria (0x1f7d9dc, in the save; a save from before has the evening), Maria's meeting shot by shot, the forest's opening, the lake, the burning stairs' swinging lights, the last bosses' two sets of room colours by the camera's height, the light that follows the camera in the labyrinth and the stairwell, the hotel's. The far plane only moves out (port's own). Not ported: the reflection light (0x47ad10, a specular one), the event spots of stage 44 and 56, stage 12's lamp. Motion blur of scenes 0x23, 0x35, 0x37, 0x3d, 0x53. Room 312's soft picture (0x579150; its strength a stand-in). Not ported: the closet's (0x599b30, mode 5: near and far blur).
    - Scenes have shadows: the lamp's volumes in the dark rooms (the lamp is the scene's James'), the drop shadows in the lit ones, with the scenes' exceptions (0x5aeb90, 0x5add90). Stand-ins: James casts none under a lamp, and the bones left out (0x5ae060), the reach by scene (0x5ac5d0, 0x5ac740) and the other lights (0x5ad1e0) are not ported.
    - The closet scene: the first Mannequin is out of it while James hides (0x599ab0), from frame 359 as the Enhanced Edition has it, and his shots light the room (0x545810).
    - The moths of Wood Side's room 202 (0x59bba0, 0x4ab430, 0x4abf40; reported from play): five pairs round the hole in the wall, drawn to the beam. All moths, Mary's too, are one draw of cut-out quads (`enemy_moths_draw`). Works on a console.
    - The pulled ropes hang lower and come back (0x5803c0, flag 365), the manacles' bars rise (367), the boards turn in the tombstone (0x572b20), the trap room's noise (0x4278, 0x587690), the bowling ball (0x591a40) and the door (0x43b / 0x572) in their scenes.
    - Found and not ported: pad vibration (0x4f4930); nothing else of weight. The stairwell's shot has its light (0x5964e0).
  - Not checked yet: per-room footsteps, Maria's voices in Born From a Wish, the arrivals (rebirth, hospital elevator car, boat, dog ending).
- A coin's back on the item screen shows for a moment and the frame closes (0x474410 cases 0xc, 0xd: it stays only on the top riddle level, so this may be the PC's own; to be compared).
- A green line round the trees' leaves (reported from play). The PC's map textures have one level; the Vita samples them down to 64, and a smaller level blends an atlas cell with its neighbours: measured on the pack, the leaf cells' edges are 0 to 3% over alpha 0 at the full size and about all of it from the next level on, in the leaves' own green (`vitatex.py` dilate). The map's alpha now comes from the full size (`c3d_gl.c` cut0), the colour from the smaller levels as before. Works on a console.
- Some animation errors in play. Later.
- The light is wrong in some levels. Later.
- Extra Options, Debug (the port's own, `optmenu.c`, `main.c` `debug_apply`): Debug HUD, Performance Log, Shadow Volumes, Diagnostic Log, Map Test, Fog Test and Save Camera Trace (the SELECT test combinations are gone); debug.txt's switches still work, either turns one on. Diagnostic Log gates the Vita's once-a-second statistics and the audio thread's report (`vita_diag_log`), so by default nothing is written to the card during play. Works on a console, with Shadow Volumes, Map Test and Fog Test.
- Map screen: a player reported the game freezing on opening the map after a long session. Not found by reading: the map frees its textures on closing, the reader's wake-up keeps its signal on the Vita (`LightEvent`), and `stream_take_file` waits only while the reader still has the file. The map's texture read and upload now leave steps for the watchdog (`perf_crumb` "map: ..." in `map.c`), so a freeze with `perflog 1` names its step in `stall.txt`. Open.
- Map screen: a change of map goes to black and back over 0.2 s each way (`MAP_XFADE`, asked for). Works on a console.
- Map screen: the arrows to the other maps and James' own from the PC's sheet (0x49ce40, 0x49d9d0; `map/carsol.t3x`, new in
  Vita packs), the D-pad's presses change maps, the stick only moves the view (the PC's stick also changes maps; asked for on the Vita). Works on a console.
- Flashlight and character spots: the layer's spot direction was negated, so the beam lit behind the lamp (`C3D_LightSpotDir`). Fixed; the flashlight's direction confirmed on a console.
- Labyrinth water: rooms 0x80, 0x85, 0x7a, 0x7c, 0x7e, 0x82 got a still see-through surface over the PC's areas; since then the PC's own (section 3, "Water inside"), and the still one is Water Effects: Simple. James and Maria's columns now push each other (her weight taken as James'). Flashlight sounds from the EE's WAVs when the pack has them. All work on a console.
- Angela at the grave in play (stage 4, 0x59fd30, `stagemdl.c`): new `chr/agl/agl_grave_*.s3a` in the pack (motion.py). Works on a console.
- PC saves: `tools/pcsave.py` converts `sh2pcsave??.dat` (0x44d780, 0x455220) to save files, from slot 10 on; the Vita lists 75 slots. Loads on a console; the room comes from the position, Maria's place and the radio aren't carried over.
- Mirror scene's blur (first toilet): the PC's two strengths and passes (0x479840 mode 8), works on a console. The second is laid half and half where the PC blends by the frame's alpha (stand-in), and level 0 isn't used.

### 1. Real hardware

- A small frame rate drop on entering Brookhaven's 1F after Laura (issue #17, v0.4.1, a Vita 1000): cause
  not found. A program compiled at its first use would stop the game there once; those are now built while
  the title is up (`gfx_warm`). To be measured with the Diagnostic Log.

### 2. Playthrough

- The easy action level and the other riddle and action combinations have never been run.
- Puzzles are solved with preset answers; the Maria escort and damage counters are set by the ending
  scripts rather than built up.

### 3. PC logic not ported or approximated

- Blood and the burning stairs (`blood.c`, `roomfx.c`): since the native renderer their sheets were read upside down,
  so a hit threw squares of four blobs from the footprints' half instead of drops. Fixed; not run on a console.
- Right stick on the PS Vita (`main.c`, `search_view`): it moves the game's search camera through James' head
  (0x535720, as the Enhanced Edition's RestoreSearchCamMovement), with no button held first, which is the
  port's. Letting go ends it.
- Item screen on the PS Vita (`itemmenu.c`, 0x475230): the bars' brightness per row is a guess. The status
  panel is 0x46f180's (the still's beat, the tints, the strips cut from the still; a strip's two lines show one row of
  it); not run on a console. Adjust volume shows the level as a number (stand-in for 0x46ee90's blocks).
- Puzzles, choices, the memo list and the first run had sh23ds's touch-screen lists laid over the picture (reported
  from play: the hospital's keypad had a menu and no cursor). Now every puzzle the PC plays with its cursor has it, on the
  PC's zones: coins (0x8e324c), keypad (0x8db7f8), box (0x8db7bc, 0x8db7d0), quiz (0x589820), trunk (0x579db0), the
  prison panel (0x586350, with its lit keys and lamps, which need the pack's new `sheet/dls/p_panelrun_btn`; an older pack
  shows the three numbers as text), elevators and tombstone. The panel's right and wrong sounds were swapped. The clock
  and safe have none on the PC. The memo list is 0x499c30 / 0x498cf0's, the choices are in the PC's window, the
  hotel shelf is the item screen with "Put on shelf" (while it is up, Options, Memo and Map cannot be opened: the
  port's), and the first run uses the options' panel. Not run on a console.
- Fog on the PS Vita (`port/source/vita/gfx_effects.c`): the sprites are drawn at half size and without
  the PC's depth test, so a sprite also lays over what stands in front of it. Chosen on a console: it
  covers the far half-loaded geometry that showed through with the test, and costs less. The test
  is the Debug page's Map Test (it was SELECT + L). The test everywhere but the open areas, with 0x476ff0's
  places, was tried (2026-11-24, room 312 and the parking lot's first scene) and taken back by the owner.
  Instead, since 2026-12-08 the Vita has no fog layer inside: of 0x476870's maps only the observation deck (ob01)
  keeps it, so the fog no longer comes through the walls of apartment 209, the hotel's and the other listed
  rooms (the owner's choice; stand-in). System > Indoor Fog > Complex brings it back on those maps, drawn at
  full size with GL's depth test (`gfx_fog_layer_depth`), so the walls hide it; the half size's test against the
  depth as a texture left white dots all over those rooms on a console. Both run on a console, 2026-12-08.
- Vertex copies on the PS Vita (up to 0.4.1; the native renderer draws from the game's buffers without copies): a buffer the layer had copied for the GPU went with its block only when it began at the block's start. The maps past 65536 vertices (the town's cc44, cc45 and cd11, ma49, ob01) bind each batch at its own vertex, so those copies outlived the tile and could be drawn for whatever the heap put at that address next. Now every copy made from inside a freed block goes with it. Found while looking for the white flashes in the distance in the fogged town (#13, item 04); whether it is their cause is not known. Not run on a console.
- Controls (`move.c`, `combat.c`, `main.c`): the arms' aim pitch and the shotgun's three aim heights
  (0x535a90); the swing lunges (0x558830 per-frame speeds) and the combo window (0x544ac0);
  0x1fba908/0x1fba904 bit 0x40 freeing the gait mid-attack (the port keeps it for the whole attack);
  the 2D type's turn toward the last stick direction
  after release (0x546760 runs every frame); the auto-ready distance uses the feet (the PC uses James'
  0xa0); the back-off turn reversal option (0x1dbec01). The camera's slots hold enemies only (no Maria or items) and drop dying ones at once (dead_timer 1.5 s);
  every live enemy counts as active (status bit 0x400); the look line (0x527850) is `col_clamp_ray`
  at chest height. The behind camera's rates and distances are the port's own.
- A wall's facing is tested in the ground plane against its footprint; the PC uses the full plane at
  the column's height (feet minus 50 for James), which differs only for the 17 of 11,324 pushing .cld
  walls that lean more than a degree. The playtest planner (`playnav.c`) treats walls as two-sided.
- Map transparent parts are drawn in file order; the PC sorts each pass by a depth key (0x5b4ac0, qsort
  with 0x5b4ab0) whose key function (0x56e3b0) is encrypted. Both write depth with the alpha test
  (0x5b4f10), so it only matters where two transparent parts overlap. Map mode set 2 (0x5b2f20,
  alpha test off) is not modelled.
- The stages' per-frame walls (`stagewalls.c`, `clAddDynamicWall` 0x5228e0: the town's barricades and
  street ends, the forest, the lake edge and story-flag walls in fifteen stages, read from
  `events/stagewalls.bin`) and the rooms' walls stop James only from their front, as the PC's do
  (0x522b50; packs made before S3L and stagewalls.bin version 2 keep two-sided walls); the PC tests
  the previous frame's list where the port tests the current one. `clAddDynamicFloor` (0x522910) is not
  ported (stage 7 room 0x18, stage 34), nor four near-flat planes in stage 21's lists.
- The television Angela throws down (`tvglass.c`, 0x581090, 0x4efc90): 300 splinters and sixteen puffs of dust. The
  PC draws half of each splinter from the wrong numbers (0x4f20c0); the port draws the half that is meant. Needs a
  new pack (`effect/glass.t3x`); without it only the dust shows. Not run on a console.
- Falling water (`drip.c`, 0x401480, 0x4ee510, 0x4ee060): four units of drops in ten rooms of the labyrinth and eight of
  the flooded hotel with the sound 0x427b, and the courtyard's rain, which grows with its sound after 214. Drawn as
  the Enhanced Edition's streaks (RainParticles). The endings' own (0x4ee470, 0x4edcc0) is not ported. Not run on a console.
- Gunshots (`gunsmoke.c`, 0x4efd70, 0x4efdb0): the flash and the three puffs of smoke, for James, Maria, Eddie and the
  closet scene, in place of two crossed quads. The PC's per-frame fades run at the Enhanced Edition's 60 steps a
  second. Not run on a console.
- Pyramid Head behind the bars (stage 7, `enemy.c` `red_bars_glow`) has two touches of the port's
  own over the PC's light on him (ap50's red record light, ported): a red point light behind him as
  seen from the camera, which catches his outline, and a soft red haze behind him (`roomfx.c`
  `roomfx_glow`, one additive quad that the bars, walls and fog cut). Both only while he stands
  there.
- Getting James out of a place he can't leave (`main.c` `unstick_update`) is the port's own. The
  autotest's stuck scan still finds 4 at the worst frame time (ma41, and three in ca12 and ps149
  that start inside solid blocks).
- In 3D the fog's sprites are held to 3 screens of area per eye (`fog.c` `stereo_thin`, the
  `fog_fill_3d` knob): the far ones are all drawn, the large near ones each with a chance that keeps
  the total, at their alpha over that chance up to twice. On the fogged roads that is about a third
  of the area 2D draws, so the near fog is patchier and slightly thinner than in 2D. The PC draws one
  view.
- Enemy spawn conditions (`condition_ok`, 0x48f5b0) are all ported; stage 43's Lying Figure (id 0xe5) waits for
  the elevator's water to go (0x577600). Not run on a console.
- Stage 17 has no program table (`prog_hospital.c`, `{ 1, NULL }`); stage 4's game mode switch
  (0x59fcd0) is not ported (`prog_town.c`). Two other NULL entries are an empty function and code no
  event runs.
- Stage room code still missing (`prog_stagefn.c`): stage 12's fade (526), stage 22's ambient sounds
  (216), stage 28 room 0x5d's ambience, stage 36's room code (365, model 0x41c), Laura's model in
  stage 14 (0x104, motion 0xb55, and 0x408), stage 32 room 0x72's timer and room 0x68's sound, the
  labyrinth lift's sounds (0x4655 / 0x4656) and its gate shake. None gates the critical path.
- Enemies (`enemy.c`): creepers on sloped walls (the port climbs the collision's upright ones). Holds assume the PC ran them at 30 fps.
- The Lying Figure's acid is bile green (`mist.c`); the PC's is the poison texture's tan through grey
  0x80 (0x4a3d00), a yellowish haze.
- Stomping a body James killed, again and again until he walks 1000 units away (`enemy.c`
  `enemy_corpse_stompable`): the port's choice; the PC never offers a dead body (0x542a10).
- Maria (`maria.c`): turning her head to items, lying down in the resting rooms (type 1 stands), appear points in
  streamed town tiles, being drawn behind the pause menu. In Born From a Wish, her hurt motions and voice by
  damage state (0x549a10) and her ground speeds from the PC's table.
- Music (`bgm.c`): situation pages 2 and 3 (0x515690: James under 0.2 health, an enemy within 6000 units; 19
  stages have areas for them) count every live enemy as active (the PC asks +0x148 & 0x400), but nests and
  Pyramid Head in stage 7; the menus that stop the game duck it to 0.5 (gEventIndex 5..9). Neither run on a
  console. Scenes duck by DramaDemoNumber. Stage 15 still waits for flag 159 instead
  of `DAT_01F837D0`. EvProgMariaMeetingStandby's held page 0xd is asked for when EvProgMariaMeeting
  starts. Stage 10's `bgm_control` reads its room test live, where the PC sets it at room init
  (0x598700). The ending programs' page 0x2b and the page-0 sets in their results are not ported. The
  0.7 scene duck is from SOUND.md's formula (the function that applies it, 0x56e3b0, is encrypted).
- Movies (`movie.c`): A or START always skip, where the PC has its own skip rules (0x43ded0) and treats
  `gero` apart. Subtitles only over the nine movies a story program hands a table (`movsubs.c`).
- The hospital elevator's radio quiz plays as a voice track over the game view; the PC also turns the
  0x4a43 elevator hum down to 0.7 meanwhile (0x588e60 case 10).
- Flag 625 (set late in the hotel) turns James' flashlight off for good on the PC (0x48c840, 0x50a7d0); the port keeps it working.
- Cutscenes (`demo.c`): what hides the lamp's halo is a ray, not the depth buffer; transparent cluster maps are not morphed; agl_himei is a best fit. Born From a Wish: 0x49fe30 is the
  subtitle manager's set (table, first message, voice), not a BGM change; Maria's voices 0xeaf1, 0xeaf2
  and 0xeaf3 (0x571860, 0x571880, 0x5718a0) now play with their subtitles (`prog_wish.c`). Not run on a
  console. Not ported: 0x571a30's stop of the voice in room 199 and the sound 0x3f4 around 0x5718a0's voice.
- Sound: per-room footsteps (0x54a9a0) are in (`sfx.c` `step_id`: rooms 0x78, 0x2a, 0x46, 0x3e, 0xb8 and the boxes of 0x92, 0x99, 0xa0, 0xa3), not run on a console; walking in water (0x534530, `water_road`) is not tracked; a few
  unconfirmed sound labels (`ENEMIES.md`); the entry sounds of Born From a Wish are not positional.
- EvProgUseDryCell (0x586f40) spawns the creeper room's rows after the item message, where the PC
  creates them before it, and the PC's 0x148 bit 0x400 on them is not ported.
- Stage 7 room 208 (0x59bca0): the per-frame volume of sound 16000 is left to the distance curve.
  The televisions' pictures (models 0x557 and 0x558 with 0x50b340's bit) take the film grain's texture
  (0x50d680, `noise_screen`, unlit here). Works on a console. They showed their own grey gradient.
- Maria's wall column ignores the 150 height the PC uses when 0x1fb3b4c is set.
- Characters (`chr.c`): transparent parts (hair, fringes) are drawn after the opaque ones in file
  order, where the PC sorts their triangles far to near across the model (0x503e10). Opaque parts are
  not alpha-tested, where the PC tests above 0 (0x4ffa30), because ETC1A4 keeps only 4 bits of alpha.
- Fog sprites: the fade from centre to edge comes from the procedural texture unit instead of the
  vertex colour (the PC's 0x488a80 fan); the same image, chosen to avoid the flat white blocks consoles
  showed with Complex fog. Console confirmation pending.
- Untextured map materials (texture id 0) draw black, as the PC's empty stage-0 texture does; how the
  PC's loader resolves id 0 is assumed, not traced.
- Column collision (`.cld` columns: poles, trunks) pushes characters as 0x522de0 does; the camera does
  not test columns (clCheckHitEyeVectorBGColumn).
- The endings' stairwell collapse (0x440470) and walls (0x440ad0) are ported but untested while
  climbing; the effect task 0x4ee470 that 0x4ed6f0 frees is not ported.
- Languages: Japanese is not packed. The PC's options never offer it (0x4630c0 cycles 1..5) and its
  locale default never picks it (0x4f6cc0); its text needs about 1,800 full-width glyphs per font. The
  port's own texts (touch prompts, the tab names, the explainer's lines and the port's rows, the first
  run, the save screen's lines, the map legend) stay English; the PC's setting and value names come
  translated from the game. Not ported per language: the save screen's date order (0x44f4d0), the
  Italian and Spanish offset of its level text (0x452890), the options value column (0x463b33) and
  the UFO ending's captions (0x5785d0).
- Room effects (`roomfx.c`): only rooms 0xaa and 0x0e of the AutoPost table (0x8942c8) are ported.
  The lake's light is drawn 1000 units from the eye instead of in screen space; the sign of its spin
  and its order against the fog layer are assumed.
- Water (`water.c`): the fade to grey 70 is the GPU's fog with a table of the PC's line, where the PC
  fades per vertex (0x4d45e0, 0x4d2fe0); the Old 3DS rebuilds the water's vertices 15 times a second;
  the light override 0x945938 (0x47af80) is not read. Classes 22 and 23 (the boat mask, 0x4e0640 /
  0x4e02b0) and the emitters 54 and 55 are not ported.
- Water inside (`water_in.c`): Effect2 classes 27 and 29 to 41, with the waves of James' steps, the texture
  and the lamp's reflection, in the PC's colours (the Enhanced Edition's, HotelWater.cpp, are see-through). The flooded elevator waits
  for it (flag 502). Advanced Options, Water Effects: Original or Simple (the still surface, in the labyrinth
  only; also what a pack without `effect/psground02`, `gesui01`, `bar00` and `apstair00.t3x` shows there, so
  repack). Not ported: class 2's splashes at the feet (0x4c7780), class 28 (0x4e7480, no room posts it), the
  elevator scene's skip and fade (0x4ee620). Not run on a console.
- Shadows only from the flashlight (or a room's spot): none from event lights, and the scenes' have stand-ins (see the audit after 0.2.1).
  Besides characters (16 a frame, sh2shd_add_char 0x5a5c70) the PC casts from up to four loaded maps'
  shadow models, the `.kg2` next to each map (0x512e40, sh2shd_add_map 0x5a4ed0, 0x5a8630), with
  per-map clip kinds and lengths (sh2shd_get_shadow_env_bg 0x5ac0a0: the 3F bars cast every
  geometry, 8000 long), and from stage-placed props with a `.kg1` (kinds 0x4xx and 0x5xx, never the
  pickups); all ported (`shadow.c`, `stagemdl.c`, `stageparts.c` for the stage code's switches).
  Not ported: the maps' volumes under room 312's parallel light (0x5a54d0, 0x445030), the cone
  narrowing to cos 0.5 for weapon shadow kinds 0x805..0x808 (0x5a6bc0), the cutscene shadow env
  (0x5ac5d0, 0x5ae060), the light kinds of 0x5ad1e0 for props (they take the flashlight spot like the
  enemies), and the own-light rooms other than ap42 and 312 with the flashlight off. The map volumes
  are the port's closed, depth-fail ones, started 4 units behind their face and capped at 4096
  triangles a frame; a volume that does not fit is dropped whole, and no far cap goes past the
  camera's far plane less 300 (`shadow_view`): on a console, far caps clipped there and caps cut off
  at the budget left hard dark wedges flickering over the walls of room 205 (2026-10-31). 0x5aad70's two room lights are ported (`shadow_frame`):
  room 312 (rr91) casts from far above (light kind 4, as a parallel light), ap42 with the flashlight
  off from its lamp. The kind 4 volumes are the port's own (the PC's are 0x444a70's cases 3 and 4),
  0x5a5860 (apartments) is not ported, and neither light has been seen casting in Azahar. James'
  shadow comes from `hhh_jms.kg1` (the PC's pairing, 0x493260) with his own light (0x5acaf0): the
  drop shadow and room 205's spot are ported; the self shadows under his flashlight (kinds 1 to 3,
  0x5aa4b0, a planar volume falling under him) and the per-map overrides of 0x5acaf0 are not. Room
  205's spot casts in the port as the PC's footage shows, though 0x5a8370 read alone would clear it.
- Pickups (`events.c`): in a dark room the PC also lets James take an item that a light near it shows
  (0x507e00 keeps a list of lit objects); the port waits for the flashlight. A stack of an item holds
  255 in the port (a byte per item in the save), where ItemGet caps it at 999, which only Bullet Adjust
  x3 reaches.
- The controls (`controls.c`, `CONTROLS.md`): one default layout for every button both consoles
  have (L aim, R quick turn, the D-Pad look, next weapon, quick heal and map; the Circle Pad alone
  moves James), where the PC binds keys of its own and its direction keys walk him; View Control
  defaults to Switch. Quick heal (D-Pad left) has no PC key, and an Action press during the raise is
  kept for the moment the weapon is ready (`s_raise_press`). The first run ends on a Controls page
  (`setup.c`), shown once to players who had made the choices before it.
- James' damage and death (`combat.c` `damage_motion`): 0x534700's table picks the clip by attack, by
  a killing blow and by a blow from behind, from the stage's own `jms_stg_*.anm`. `die_range` and anime
  121 remain only for attacks or stages with no such clip, and for Maria (0x549a10 is not ported), and
  the attacker-kind 0x204 case of 0x534700 uses the blow's direction. Not run on a console. A blow during the motion takes its
  health and nothing more, as 0x5350d0; `s_invuln` (a second) is left only where he struggles free of a hold.
- Model parts (`combat_set_parts`, `demo.c`): James' left hand reads the port's states for the PC's
  upper-body ones, so walking into a wall counts as walking, being held as DAMAGE, a reload as ATTACK,
  every scene as EVENT with a non-standing motion, and the plank's two-handed frames 8..21 count from the
  start of the port's heavy swing clip; his status bit 0x8000, which also hides the flashlight, isn't
  kept. Pyramid Head's one part (pose 3) always shows, where 0x53d3d0 hides it in his setup state 0xc
  and in some events. Packs made before the converter kept the pose index get the parts of every
  swapping model (`lll`, `hll`, `hhl`, `hhh` James and `lxx_mar`) from a layout table.
- Options (`optmenu.c`): the PC's pages (0x461600, 0x464eb0) without the rows that set nothing on the Vita
  (Vibration, Screen Position, 3D Sound, High Res. Textures), with the port's rows for the picture and its presets on Advanced Options, and a page of the port's, Extra Options. The first
  run (`setup.c`) and three rows that each stand for two settings (Movement with the Enhanced Edition's toggle,
  Noise Effect with its PS2 style, Heavy Attack for hold to stomp and the light and heavy swings) are the port's.
- The map screen (`map.c`) fills the top screen's width where the PC fills its 4:3 middle, a fifth of
  the zoomed-out sheet out of sight at a time (`PROGRAMS.md` "Map screen").
- Stills fill the top screen's width where the PC shows them 4:3, losing a tenth of their height at
  the top and at the bottom; a puzzle's sprites scale with them (`PROGRAMS.md` "Pictures").

### 4. Renderer features the port does not have

`VISUALS.md` orders these by what they show against their GPU cost. Water, specular (set to 0 in
`chr.c`), rain and smoke particles, 3D trees,
event lights such as the swinging hotel lamp outside cutscenes. EE_FIXES.md lists the EE options waiting
on each. The lake (Effect2 class 42, 0x4d5210) and the cemetery lake (class 43, 0x4d3c20)
surfaces are drawn (`water.c`), and so is the indoor water (classes 27 to 41, `water_in.c`). The burning stairs' flames and smoke (Effect2 classes 46 to 49 and 52) and the
lake's guiding light (class 56) are ported in `roomfx.c`; the lake's water classes 22, 23 and 42
around the boat are not.

The 2D filters on the Vita (`port/source/vita/gfx_effects.c`, `main.c` `filters_frame`, option Filters) are cut
down: motion blur at half size (0x478de0), and one quarter-size soft layer standing in for modes 5, 6
and 8 (0x4791e0, 0x477a60), so no separate near and far blur and no glow pass. Hooked: stage 2 scene 1,
stage 5 scenes 6 and 7, stage 7 scene 10, the hospital's turn, Mary's corridor. Not hooked: 0x4a7d80's
enemy states, 0x5994c0, 0x578e00, 0x5817d0, 0x583650, 0x587140, 0x5841b0. Not run on a console.

The radio (`radio.c`, 0x48cbc0): the switch and level are kept in the save since 2026-11-24; `RadioNoise`'s
story states (0x48c9d0) are not ported, and a body's 0.8 in its death throes (0x4a6ce0) is left out.
Not run on a console.

James' reflection (`demo.c` `demo_mirror`, 0x546550, 0x546110): the rooms with a wall mirror only, by
reflecting his whole model where the PC mirrors his position and yaw; no copy of his lamp (0x546280). The
floors 0x546550 gives a plane have no copy of him on the PC either (0x493430 loads it for rooms 1, 0x24 and
0xd5 only). His weapon is in the mirror too since 2026-12-05 (0x48fed0, kind 0x820 + weapon;
`combat_draw_weapon_mirrored`). Not run on a console.
In scenes the stage program makes the mirror copies (kind + 0x20 through 0x48fcc0, placed by 0x541060,
0x540890, 0x53b990): the scene draws them for exactly those kinds (`demo.c` `mirror_kind`). Angela's
knife scene (0x598180, room 109, #14) had James alone in the mirror; Angela, the knife and the photo are
in it now, and in Born From a Wish's opening (0x5740c0) the gun with Maria. Not run on a console.

### 5. Smaller things

- An item with no 3D model shows nothing on the item screen (no picture fallback).
- The text console shows for a moment at boot before the touch screen starts.
- The EE packs are tested only on a synthetic copy built in the packs' layout, never on the real packs.
- The cube room's arms sit 75 units lower than the PC's added floors.
- "There's no use for just this." for items that do not combine is a guess at the PC's message.

## Decomp status

- Ghidra project `~/ghproj/sh2dc`: imports named behind SecuROM, 6,620 functions, module tags, 28,104 PS2
  types (one category per source file, layouts verified: `_VC_ROAD_DATA` 128, `_CL_CLDHEADER` 372,
  `SubCharacter.pos` at +0x1C).
- Names: 30 from assert line numbers (`data/dc/ps2_assert_labels.json`), plus order alignment within files
  (`tools/align_names.py`). Alignment is only trusted between consecutive anchors: PC `vc_main.c` is
  partly reordered compared to the PS2 beta (`vcExecCamera` moved to the end).
- The work goes subsystem by subsystem, with the PC address of every ported function in a comment.
