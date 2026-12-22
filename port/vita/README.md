# The PS Vita build

The game is native Vita code: `port/source/` is the game, and `port/source/vita/` is the only part that
talks to the console, through vitaGL and the Sce libraries. Up to 0.4.1 the game called citro3d and
libctru, the 3DS libraries sh23ds was written for, through a layer that translated them. That layer is
gone (issue #15).

## Build

```sh
port/vita/build.sh          # sh2vita.vpk, in the pinned vitasdk/vitasdk Docker image
port/vita/build.sh clean
```

`tools/host/build.sh` builds the same sources for a Linux PC, to test without a console
([TESTING.md](../TESTING.md)).

## Install

1. Install `sh2vita.vpk` with VitaShell.
2. Copy the pack to `ux0:data/sh2-vita/`, so that `ux0:data/sh2-vita/ui/font.t3x` exists. Make it with
   the packer (`tools/packer/README.md`, Docker or by hand). Saves, `options.txt` and `debug.txt` live
   there too. A pack made for sh23ds has to go through `python3 tools/sh2conv/vitatex.py <pack>` once
   (10 seconds; the 3DS can't read it after).
3. The shaders are compiled on the console at run time: `ur0:data/libshacccg.suprx` must be
   installed (the usual step for vitaGL ports; extract it with ShaRKBR33D).

`ux0:data/sh2-vita/vita_log.txt` records start-up and any shader that fails to compile.

## On the console

`tools/console/vita.sh` updates the game and fetches its logs over Wi-Fi. It needs an FTP server on the
console on port 1337: VitaShell's (set START > Main settings > SELECT button to FTP, press SELECT and stay in VitaShell), or the vitacompanion plugin's, which
stays on in game.

```sh
tools/console/vita.sh ip 192.168.1.50   # once, the address VitaShell shows
tools/console/vita.sh install           # the eboot.bin just built, over the installed game
tools/console/vita.sh pull              # logs into .lr3ds/console/vita-latest/
```

`install` only replaces `eboot.bin`, which is what a code change touches. The first install, a new LiveArea
image or a changed `param.sfo` need the whole VPK: `vita.sh vpk` uploads it to `ux0:data`, and VitaShell
installs it from there. `vita_log.txt` starts over at every launch, so run `pull` before starting the game again.

### Saves from the PC

`python3 tools/pcsave.py <folder with sh2pcsave??.dat> --out <folder>` writes the port's files from slot 10 on
(`save11.dat` ..), leaving slots 0..9 alone. Copy them to `ux0:data/sh2-vita/`: `vita.sh put <file> ux0:/data/sh2-vita/`.

## How it is laid out

| File in `port/source/vita/` | Does |
| --- | --- |
| `sys.c`, `sys.h` | Start-up, the log, time, threads and locks, files (`sys_open`, `DATA_DIR`), buttons, sticks and touch, the system's language, memory |
| `snd.c`, `snd.h` | 24 voices mixed in software into one 48 kHz SceAudioOut port |
| `vmath.c`, `vmath.h` | Vectors and matrices, OpenGL's clip space |
| `texture.c`, `texture.h` | Textures: the pack's `.t3x` files (ETC1, DXT1 and DXT5 stay compressed), uploads, sampling |
| `gfx.c`, `gfx.h` | What the game draws with: buffers, state, targets, the frame and its pace |
| `gfx_program.c`, `gfx_program_list.h` | The Cg programs, put together from the parts a draw needs (`Key`), built on first use and kept in `shader_cache/`. The listed ones are built while the title is up (`gfx_warm`) |
| `gfx_effects.c` | The fog layer's target, the scenes' filters, the soft shadows, stills and screenshots |

- The scene is drawn upright at 960 x 544, straight into the display's buffer. The 2D is laid out in the
  PC's 512 x 448 (`gfx.h`).
- Shaders are compiled through vitashark and handed to vitaGL as programs (`vglShaderGxpBinary`):
  vitaGL's own `glCompileShader` fails on every source with this SDK. `vita_log.txt` logs every failed
  shader with the compiler's messages; with the Debug tab's Diagnostic Log, also every program built and
  the time it took.
- After a change to the shaders or to what is drawn, write the list again:
  `python3 tools/host/suite.py ... --programs port/source/vita/gfx_program_list.h`.
- Controls: `controls_default` and [CONTROLS.md](../CONTROLS.md). ZL / ZR are the rear touch pad's outer
  lower corners.

What works and what is open is in [STATUS.md](../STATUS.md). Vita3K freezes at the first frame of any
vitaGL program, so it can't be used to check the picture.
