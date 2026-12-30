# The interface

Everything is on the one screen, after the PC's own menus: the title and its menus (`titlemenu.c`,
0x496280, 0x4968c0, 0x496490, 0x497fc0), pause (`pausemenu.c`, 0x407310 / 0x407620), items (`itemmenu.c`,
0x472e80, 0x475230), options (`optmenu.c`, 0x4630c0, 0x467e70), save files
(`savescreen.c`, 0x4537b0), the map (`map.c`), the memo list (`main.c` `memos_draw_top`, 0x499c30, 0x498cf0)
and the puzzles. Texts come from the PC's message files in the player's language. sh23ds's touch screen, its
lists and its drawings are gone.

## Puzzles

A puzzle is the PC's still with the PC's sprites over it (`prog_overlay.c`) and its cursor (0x4a25c0, carsol's
arrow; `p_cursor` in `prog.c`), with no text of the port's. The left stick or the D-pad moves the cursor, Cross
presses what is under it, Circle leaves. The zones are the PC's, cited where each puzzle reads them. The
clock and the safe have no cursor on the PC either: the direction keys turn them. The hotel's shelf opens the
item screen with "Put on shelf" as its first command (`itemmenu_shelf`).

A question's answers and every message are in the PC's message window.

## Memo list

The PC's: the paper at three quarters of its light, the titles centred round the chosen one, the green bar
(0x499c30, 0x498cf0). Cross opens the memo, Circle goes back.

## Options

The PC's pages (`optmenu.c`, 0x4630c0, 0x464eb0, drawn as 0x461600): Options, with Game Options, Advanced Options and
Control Options (`controls.c`) behind its first rows and Brightness Level behind Advanced Options. A changed value is
yellow until it is kept. Options and Advanced Options ask "Change the settings?" as they are left; Game Options leaves
its changes to Options' question. The labels, values and help lines are the PC's texts.

Advanced Options holds everything about the picture, the PC's rows and the port's. Graphics Preset sets the rows from
FPS Cap to Gunshot Light, and shows Custom for any other mix (`optmenu.c` `PRESET`):

| | Performance | Balanced | Quality |
| --- | --- | --- | --- |
| FPS Cap | 60 | 60 | 30 |
| Display Resolution | 720 x 416 | 720 x 416 | 960 x 544 |
| Shadows, Shadow Quality | Off (Hard) | On, Soft Lite | On, Soft Lite |
| Fog, Fog Detail | Complex, Medium | Complex, Medium | Complex, Medium |
| Indoor Fog | Off | Complex | Complex |
| Water Effects | Simple | Original | Original |
| Texture Filter | Bilinear | Bilinear | Bilinear |
| Advanced Filters, Lens Flare | On | On | On |
| Gunshot Light | On | On | On |

The port's own rows, the first run and the buttons' names are translated in `opttext.c`, in the words of the Enhanced
Edition's menus; the Debug page and what is behind it are in English only. The PC's rows are the Enhanced Edition's texts.

Extra Options is the port's: the camera, Heavy Attack, the cheats and, last, Debug.
Rows with nothing to set on the Vita (Vibration, Screen Position, 3D Sound, High Res. Textures) are left out. One
table in `optmenu.c` (`SETTINGS`) holds each setting: page, field, values, help, and when it is dim.

The Movie Menu (`titlemenu.c`, 0x466710) uses the same panel: ten movies at a time, with arrows where the list goes on.

## Text that always fits

Every text on these screens has a box: a width and a number of lines. `font_fit_px` wraps it on
spaces in the big font when that fits, else in the small font, and only when that fails too cuts the
last line with "..." and counts it. `debug.txt` `textcheck 1` lays out every explainer and first-run
choice at start-up, in every language the pack has and with both button layouts, and writes each
cut to `textcheck.txt` with the count at the end; the UI capture fails on any cut.

## First run

Once, after the start-up logos and before the title menu (`setup.c`), on the options' own panel
(`optmenu_panel`): Camera (Original or Behind), then Control Type, skipped after Behind, since that camera
moves James the way the stick points except in scripted shots. The current value starts chosen, so Cross
through keeps the defaults; Circle goes back. Then the buttons as they are bound. It saves `options.txt` with
`setup 1` and `ctlseen 1`; a player with `setup 1` alone sees the buttons' page once. Everything here is in the
Options as well.

## No game data

Before anything else is set up, `nodata.c` checks the game's data folder for a few files every finished pack
has. Without them the game has none of its own art or type, so this screen carries its own. A port-only screen.
It tells three cases apart: nothing of the pack there, the pack one folder off, and some files missing (with the
missing ones listed from `files.txt`, which the packer writes last).
