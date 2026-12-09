# Rig Plan

![Rig Plan](docs/screenshot.png)

Lighting plans from GDTF fixture types. Draw pipes, hang fixtures on them, number and patch them, then send the plan to the console as an MVR scene (grandMA3, Vectorworks, Capture and others read it), print it as an A3 PDF at a standard scale with a legend, or export the patch list as CSV.

- **Fixture types** come from `.gdtf` files: added by hand, downloaded from [GDTF Share](https://gdtf-share.com) with your account, or taken from the MVR scenes you open. They live in `~/.local/share/rigplan/library`. Each type's modes, DMX footprints, weight, power and beam come from its description, and its plan symbol is drawn from the size of its parts, so even files with only `.3ds` models get one.
- **MVR scenes** open as plans: fixtures with their patch, IDs and positions, and trusses rebuilt as pipes from their 3D models. Fixture types trimmed down by other software (Capture leaves out their dimensions) are drawn from a complete file of the same fixture when the library has one.
- **Plans** are saved as `.rigplan` files (JSON).

Powered by GDTF.

## Shortcuts

| Key | Action |
| --- | --- |
| Click, drag | Select, move; drag on empty space to select several |
| Wheel | Zoom; right or middle drag pans |
| Space | Hang the chosen fixture type under the pointer |
| P | Draw a pipe (Shift for any angle) |
| Esc | Back to selecting |
| Del | Delete |
| Ctrl+D | Duplicate |
| R, Shift+R | Rotate 90° |
| Arrows | Nudge 10 cm; with Shift, 1 m |
| D | Spread the selected fixtures along their pipe |
| T | Select all of the same type |
| Ctrl+A | Select everything |
| N | Number fixtures (downstage pipe first, left to right) |
| A | Patch fixtures from a universe.address |
| U | Unpatch |
| L | Show or hide addresses |
| Tab | Plan or patch list |
| F | Fit the plan in the window |
| / | Search the library |
| I | Add `.gdtf` files |
| G | GDTF Share |
| Ctrl+Z, Ctrl+Shift+Z | Undo, redo |
| Ctrl+N, Ctrl+O, Ctrl+S | New, open, save |
| Ctrl+E | Export MVR |
| Ctrl+P | Export PDF |
| Ctrl+Shift+E | Export the patch list as CSV |
| ? or F1 | Shortcuts |
| Q | Quit |

## Command line

```sh
rigplan [file]                      # open a .rigplan, an .mvr, or add a .gdtf
rigplan info <file.gdtf>... [--json] # modes, footprints, weight, power, size
rigplan convert <in> <out>          # .rigplan or .mvr in; .rigplan, .mvr, .pdf or .csv out
```

## Building

```sh
bin/build   # into build/
bin/test    # build, then run the tests offscreen
cmake --install build --prefix ~/.local
```

Needs Qt 6 (base, declarative, svg, wayland), libarchive, and `secret-tool` from libsecret to remember the GDTF Share login.
