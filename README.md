# LXCAD

![LXCAD](docs/screenshot.png)

![The rig in 3D](docs/screenshot-3d.png)

Lighting plans from GDTF fixture types. Draw pipes, hang fixtures on them, number and patch them, then send the plan to the console as an MVR scene (grandMA3, Vectorworks, Capture and others read it), print it as an A3 PDF at a standard scale with a legend, or export the patch list as CSV.

- **Fixture types** come from `.gdtf` files: added by hand, downloaded from [GDTF Share](https://gdtf-share.com) with your account, or taken from the MVR scenes you open. They live in `~/.local/share/lxcad/library`. Each type's modes, DMX footprints, weight, power and beam come from its description, and its plan symbol is the outline of its glTF models seen from above, with a body tipped on its yoke set level so the plan shows its whole length, as plots draw it (from the size of its parts where it has none, so even files with only `.3ds` models get one).
- **Updates** of the library come from GDTF Share too: its window lists the newer revisions of the types you have (the maker's own when it publishes them, never an older one, never your own files) and fetches them with one click, or `lxcad update-library` does it from the terminal with the saved login. The revisions they replace go to `library/old`, and plans that used them move onto the new ones.
- **MVR scenes** open as plans: fixtures with their patch, IDs and positions, and trusses rebuilt as pipes from their 3D models. Fixture types trimmed down by other software (Capture leaves out their dimensions) are drawn from a complete file of the same fixture when the library has one.
- **Conventional fixtures** come with it, as Generic types in the library: PAR 64 CP60, CP61 and CP62, profiles of the 614 (1 kW, 16-35°) and 714 (2 kW, 15-40°) kind, 1 kW and 2 kW PCs, and 2-lite and 4-lite blinders (molefays of 650 W PAR36 DWE lamps, a beam out of each, all on one dimmer channel, facing the front). Each has 3D models (the PAR's can and colour frame, the profile's lamp house, shutters and zoom barrel, the PC's lens, the blinder's cells and lamps, and the yoke and clamp) and is one dimmer channel with its weight, power and beam, hung from its yoke and, but for the blinders, tipped 45° toward the front, as it is usually focused. They are copied into the library when LXCAD starts, unless a file of that name is there already; `tools/make-conventionals.py` writes them.
- **The rig in 3D** shows each fixture with the glTF models from its GDTF file (boxes of the right size where it has only .3ds ones) Its beams show while simulating (below). Loading the models needs `assimp`.
- **Colors** pick fixtures out: on the plan and in the PDF a fixture given one is outlined in it and filled with a paler tint of it; in 3D its body and beam take it. Pipes, trusses, shapes, boxes, drapes and tapes take one of their own the same way (inspector), on the plan, the sheet and in 3D. A layer can have a color too, which what is in it takes when it has none of its own (in 3D, boxes and drapes keep their black and grey unless given their own). The PDF legend draws each symbol in its fixtures' color. The palette has neutrals and browns, twelve hues in a light, a plain and a dark tone, and **+** for any color typed as `#rrggbb`.
- **Layers** group fixtures and pipes. New ones go in the current layer; a hidden one is left off the plan, the 3D view and the PDF, and nothing snaps onto its pipes, so each layer can be printed on its own (Alt-click shows one alone). They are written to MVR as its layers and read back from it. The patch list and its CSV export show each fixture's layer.
- **Labels** can be dragged off their place: a pipe's name and trim, a fixture's ID bubble and its patch (5 cm steps, Shift freely). A moved label keeps a dotted line back to what it belongs to, follows it when it moves, and is saved and printed where it was put; the right-click menu or the inspector puts them back. A pipe's name and trim can also be left off the plan (inspector).
- **3D viewpoints**: Top (straight down, in perspective, upstage at the top as on the plan), Front, Side and ¾, as buttons over the 3D view and its pane among the four views, or C in turn.
- **Four views** (4, or the Views tab): the plan, the front (from the audience), the side (from stage left) and 3D. In the front and side views a click picks (a fixture or its Fixture ID bubble), a band picks several, a drag moves across and up (pipes change trim and take their fixtures; boxes and drapes their base), and R or Alt with the wheel turns in that view's plane. Each fixture's silhouette comes from its GDTF parts, without beams (the 3D pane of the views has none either), and a truss seen end on shows its true section: a triangle truss is a triangle.
- **Turning on every axis**: R turns in the view under the pointer. Loose fixtures turn each where it is; a group, a truss with its fixtures or a mixed selection turns as one about its middle. Fixtures have a tilt and a roll besides their rotation (inspector), and trusses a roll about their own length (a square truss on its edge), which their fixtures follow, unless set to keep their aim when the truss turns.
- **Trusses in 3D**: a truss can slope, stand up as a tower, or roll on its length. Turning a set in the front or side view tips every truss in it, corners included, so a frame stays a frame, and its fixtures go round with it. Tipped trusses show in the plan by their outline from above; sections are laid only onto level ones.
- **Floor fixtures** stand the right way up, the beam up, their base on the floor: any fixture placed or dropped away from a pipe, or ticked so in the inspector. They never snap onto a pipe they are dragged under.
- MVR carries the whole orientation of each fixture and each truss's roll, both ways.
- **Spread and align**: Shift+D (or the inspector, or the right-click menu) spreads the selected fixtures evenly between two clicks, in the order they come along that line: on the plan they keep their height and hang on a pipe under them; in the front or side view they take the heights between the two points. X, Y and Z line the selection up across, up and down stage, or in height, on the middle of what is selected; pipes take their fixtures along.
- **Groups** (Ctrl+G, Ctrl+Shift+G to take apart): fixtures, pipes and shapes picked and moved together; a click on any part, or a band touching it, takes the whole group, and Alt+click takes one thing out of it. A group can be named (inspector, **Group name**); its name shows in the patch list, can be a column of the report, and names its GroupObject in MVR. Copies of a group are a group of their own. MVR exports carry them as GroupObjects (one in each layer a group has things in, under the same name, joined again when LXCAD reads its own file back), and a scene from another program comes in with its groups, a group inside a group making one.
- **Which way a fixture faces**: its plan symbol has a small wedge on its front, the side its GDTF file draws facing the viewer, so a fixture turned with R shows where it points; the inspector lists its connectors as the file names them (POWER IN: PowerconTRUE1, DMX IN: XLR5). GDTF says which plugs a fixture has, not where on its body they are.
- **In 3D**, a fixture is dragged to move it: across at its own height, onto a pipe or a truss chord it is dropped on, or up and down with Shift (it then stays at that height, off its pipe). Undo puts it back.
- **Truss** from a maker's catalogue turns a pipe into a structure: pick its series in the inspector, or lay it a section at a time with Draw pipe (P), whose panel shows the series in use and opens a list narrowed by maker and by shape: choose the series and the section's length in the panel below the plan, and each click puts one down, snapping onto the ends of the same truss so the sections bolt end to end (R turns a free section, Shift lays it without the magnet, Esc stops). The same panel has the series' corners (45°, 60°, 90°, 120°, 135°, and a T or a cross where the maker has one): a corner snaps onto an open end, turns toward the pointer, and the next sections carry on from its legs (ASD: SZ 290, SX 290, SC 390, SD 250, SR 5030 and the rest, sections, tubes and corners checked against alusd.com's sheets, whose corner sizes run along the outside edge; Stacco: 150, 300 U, 300 E, 300, 400 U, 500, 500/800 steel and the rest, tubes and corners checked against stacco.com's sheets, whose 2D corner sizes run to the outside chord's axis; Prolyte: H30V, H30D, H30L, X30V, X30D, H40V, H40D, H40R, S36V, S36R, S52V, sections and corners measured on Prolyte's STEP drawings; lengths and weights from the makers' data sheets). Stacco's 500 triangles are drawn as their sheet shows them: ø 30 diagonals (ø 26.9 in steel) on the two sloping faces only, a V every 700 mm from the top chord, and ø 50 cross tubes on the open bottom face, 2, 2, 3 or 4 a length; their corner blocks run 322.5 mm from the node along each leg. The plan draws it at its real width: its chords as tubes, the diagonals of its top face crossed with those of the bottom one, a rung at each node and, at each joint between the straight lengths it is built from, the maker's coupling on every chord (ASD's conical hubs and their two pins, Prolyte's CCS6 or CCS7 conical couplers and spigots, the cast forks of the 500 triangles and their pin laid flat across them, so it cannot drop out), its corners as mitred blocks; the 3D view builds it tube by tube as the plan draws it, one mesh a run. Fixtures dropped on a truss hang from the nearer of its bottom chords, under an 80 mm clamp (a pipe's under its own 48 mm), and follow it when its height or series changes. Each length is drawn on its own, in the plan, the front and side views (tube by tube, as the plan), the 3D view and the PDF: its chords stop at the joint, its end frame stands just inside its coupling, and the two halves of the coupling meet with a seam, so where one piece ends and the next begins shows. The inspector says which lengths to bring (8.5 m of SZ 290 is 2 × 4 m and 1 × 0.5 m) and what they weigh, how many joints the selection has (between lengths, and where a length meets a corner) with the kit each one takes and its weight (ASD's MZ 290, MX 290, MD 250… from its junctions sheet; Prolyte's coupler, spigots and R-springs from its catalogue; Stacco's pins, unweighed), and its size outside to outside; the positions report lists the kits with the rest of each position's structure. MVR exports carry it as a box of its section, read back as the same series.
- **Fixture types** are listed by maker, under a heading each; a click on a heading folds it away. A right click on a type places it or deletes it from the library (its file goes to the trash; not while the open plan uses it).
- **Shapes** (Draw, S): rectangles, ellipses, lines and arrows for the stage edge, the set and notes; boxes for risers and set pieces, with a height (their top is written on them unless the inspector leaves it off, and the 3D view stands them up); and drapes for legs, borders and backdrops, drawn as a wave along their line: one drawn along a pipe hangs from it to the floor, and the 3D view (and the PDF's 3D page) hangs it as black cloth in folds. Two clicks each, on a 5 cm grid (Shift off it), one after another until Esc. They lie under the pipes and fixtures, take their own color or their layer's, and move, turn, copy, print and hide with it; the inspector sets their size, turn, height and fill. A box ticked **Stage** in the inspector is a stage or a deck: fixtures put down on the floor over it, and stands, stand on its top, and follow it when its height changes or when they are moved off it.
- **Slope on its axis**: a selection or a group holding straight pipes shows its slope as the view it turns in shows it, read on one of them (the longest there, or the one picked under it, a truss for instance): from above its angle from X, from the front its slope from X, from the side its slope from Y, -90 to 90°; typing an angle turns all of it as one in that view, fixtures and all. Under it, how low and how high its pipes and trusses reach, their outside with slope and roll (stands left out): from the stage under them (else the highest one) and from the floor.
- **Stands** (Draw, Stand): an ASD EX 50 tube on an EML 50N round base (500 mm, 23 kg), put down with one click. A fixture put down on its base stands on its top the right way up, as on the floor, and moves with it; the inspector sets its top from 1.25 to 2.5 m above what it stands on. The plan draws its base under the fixture, with its name and top beside it; the 3D view and the PDF's 3D page stand it up.
- **Measuring tapes** (M) are laid with a click at each end, like pipes, and read from 0 where they start, or from their middle out to both ends: a numbered tick every metre or so (closer as you zoom in) and smaller ones between. They print, move, copy and hide with their layer.
- **The plan's 0**: a box's **Make its middle the 0** (in the inspector) moves the whole plan so the middle of the stage is X 0, Y 0; heights stay from the floor.
- **Number fields** in the inspector are turned up and down while in them: the arrows, the mouse wheel or two fingers on the trackpad, a centimetre (or one) a step, ten with Shift; the plan follows once the turning stops, one undo step for it. A field given the focus scrolls into view.
- **Position**: the inspector puts anything selected at an exact X (across), Y (upstage) and Z: a fixture's height, a pipe's trim, a box's base, a drape's hem; tapes and flat shapes by their middle, in X and Y.
- **The preview** tab shows the sheet as it prints, on A3 or A4, before exporting the PDF. **In the PDF** ticks which pages it has, in this order: the **Plan** from above, the **Front** elevation (from the audience) and the **Side** elevation (from stage left), pages taken from the 3D view and the fixture **Report**; the tabs above show the pages ticked, and the choice is kept with the plan. On the plan, front and side pages, **Fixture IDs** and **Patch** show or hide those labels on that view alone (an elevation shows the patch under each fixture when ticked). Labels are dragged on each of these views where they read best, each view keeping its own places (in paper millimetres, so a zoom keeps them by what they name); a right click sets their size; on the report page, **Columns** picks what it lists: ID, type, mode, channels, patch, X, Y, Z, layer, pipe, group name, gel, purpose, power and weight. **Stage directions** writes upstage, downstage, stage left and right round that view (also on screen; for the plan, in its right-click menu too). An elevation page has the same title block, stands on the bottom of the sheet with the floor, and is scaled so the whole rig fits; its rig is drawn as the 3D page draws it (each fixture from its GDTF models, the truss tube by tube, flat shaded with black outlines) but square on, with the grid, heights, pipe names and Fixture IDs over it. As Capture prints it, fixtures are filled with their full color and outlined in black (a heavier line round the whole fixture, its parts and lenses finer inside, a fixture with many lenses drawn as one circle round them), each patch is in bold, and every tube of a truss or pipe is drawn white in a black outline at its true width, the upper ones over the lower (the plan on screen draws them the same way, hollow on its dark ground); the title block, as tall as what is in it, has the title, date, scale and legend. **Title block on the plan** gives the drawing the whole sheet (so it can print at a larger scale) with a smaller title block over it, on white, that is dragged on the preview to where it is out of the way; its place is kept with the plan. The plan, front and side pages each have their own: on or beside the drawing, and where. **Zoom to an area** prints only part of the plan, or of the front or side elevation (each view keeps its own): drag a box round it on the sheet and it fills the drawing at the largest standard scale it fits (down to 1:10), kept with the plan until **Whole plan** (**Whole view** on an elevation). **Free scale** (each view its own) fills the drawing with the view or the area exactly, at whatever scale fits rather than a standard one; the title block then reads "Scale about 1:…". A click on a fixture or pipe there selects it, Shift+click (also on a label) adds it to the selection or takes it out, and a right click on a label makes its text bigger or smaller on the sheet (with the same label of the rest of the selection); a right click on a legend entry moves it up or down the list, an order kept with the plan. A measuring tape is picked on its line or on its ticks and numbers. Lines print finer on A4 than on A3. Its labels (Fixture IDs, patches, pipe names) can be dragged where they read best on paper: the sheet keeps its own places for them, so the plan on screen is left as it was ("Put the labels back" in the inspector resets both). **3D pages** are taken from the 3D view: **Add to the PDF** puts the view as it is shown into the PDF as a page of its own, at print size (A4 at 300 dpi), lit as on screen or, with **Sketch** (K) on, as a sketch (colors kept, greys and blacks softened, under ink outlines on white) with the detail set under it, from **Simple** (outlines, thick) to **Detailed** (every crease, fine lines); the selection and the other marks of the screen are left out. Each is a picture kept in the plan's file, a page in the PDF before the reports, moved or taken out in **Pages**. Plans from before 2.0 keep their drawn 3D page. Its **Fixture report** pages, printed after the 3D page in the PDF, list every fixture shown by Fixture ID: type, mode, channels, patch, and X, Y and Z.
- **Simulation** (O, or **Simulate** over the 3D view) lights the rig from its GDTF files: each fixture's channels, its pan and tilt joints, its dimmer, shutter and strobe, its color mixing (RGBW, CMY), color and gobo wheels (the gobos' own pictures, projected where the beams land), its zoom and iris. The **Programmer** beside it sets the selected fixtures' intensity, pan, tilt, color, gobo, zoom and strobe, and shows the DMX they would get; **Aim with a click** (W) turns the selected moving heads to point where the 3D view is clicked. Beams stop on the floor or on top of a stage box, and their pools of light lie there. **Snapshots** keep the programmer's state in the plan, recalled with a click, renamed with a double click. Nothing goes out on the network.
- **Copy and paste** (Ctrl+C, Ctrl+X, Ctrl+V) take pipes along with the fixtures on them. Copies land under the pointer, in the current layer, unnumbered and unpatched.
- **Plans** are saved as `.lxcad` files (JSON). Plans from before the app was renamed (Rig Plan, `.rigplan`) still open, and keep their name when saved; its settings, library and recovery copies move to LXCAD's folders the first time it starts. **Recent** lists the last ten plans and scenes opened or saved.
- **Unsaved work is kept**: a few seconds after each change, a copy goes to `~/.local/share/lxcad/recovery`. If LXCAD stops without saving (a crash, a power cut), the next start offers it back: **Recover** opens it as it was, unsaved (saving writes over the plan's own file), **Throw Away** deletes it, **Later** keeps it for the next start. A plan saved, or closed with Don't Save, leaves no copy.

Robert Juliat's own 3D models can be turned into fixtures for your library:
download their CAD kit (robertjuliat.fr, Téléchargements, "Fichiers CAO 2D & 3D")
and run `tools/import-robert-juliat.py RJ_CAD_Files.zip`. It makes the 611SX, 613SX and 614SX,
the 710SX2, 711SX2, 713SX2 and 714SX2 profiles and the 306LF Lutin, 310HF and
329HF Fresnels, each hung from its yoke with its body tipped 45°, with the
weight, power and angles of its datasheet. The kit stays yours: its files are
Robert Juliat's and are not shipped with LXCAD. It needs `assimp` for the
.3ds models and `pip install cadquery-ocp` for the ones only there as STEP.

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
| R, Shift+R | Rotate 90° (tapes turn about their 0) |
| Alt + scroll | Turn freely, a degree at a time on a trackpad or 15° a wheel notch; Shift for 15° steps |
| R held + wheel | The same with a mouse (a touchpad is switched off while a letter key is held) |
| Arrows | Move the selection 10 cm; with Shift, 1 m; with Alt, 1 cm (in the front and side views, up and down move it in height) |
| D | Spread the selected fixtures along their pipe |
| T | Select all of the same type |
| Ctrl+A | Select everything |
| N | Number fixtures: in the order they were clicked (Shift+click to add each), else downstage pipe first, left to right; patching (A) follows the clicks too, else the Fixture IDs |
| A | Patch fixtures from a universe.address |
| U | Unpatch |
| L | Show or hide addresses |
| Tab | Plan, patch list or 3D |
| 3 | The rig in 3D (F faces it again) |
| M | Lay a measuring tape |
| K | The sketch look in 3D |
| O | Simulate: the programmer, the rig lit from its DMX |
| W | Aim the selected fixtures with a click (simulating) |
| F | Fit the plan in the window |
| / | Search the library |
| I | Add `.gdtf` files |
| G | GDTF Share |
| Ctrl+Z, Ctrl+Shift+Z | Undo, redo |
| Ctrl+N, Ctrl+O, Ctrl+S | New, open, save |
| Ctrl+Shift+S | Save under another name (also **Save as…** in the top bar) |
| Ctrl+E | Export MVR |
| Ctrl+P | Export PDF |
| Ctrl+Shift+E | Export the patch list as CSV |
| ? or F1 | Shortcuts |
| Q | Quit |

## Command line

```sh
lxcad [file]                      # open a .lxcad, an .mvr, or add a .gdtf
lxcad info <file.gdtf>... [--json] # modes, footprints, weight, power, size
lxcad convert <in> <out>          # .lxcad or .mvr in; .lxcad, .mvr, .pdf or .csv out
```

## Building

```sh
bin/build   # into build/
bin/test    # build, then run the tests offscreen
cmake --install build --prefix ~/.local
```

Needs Qt 6 (base, declarative, svg, wayland), libarchive, qt6-quick3d with assimp for the 3D view, and `secret-tool` from libsecret to remember the GDTF Share login.

### macOS

```sh
brew install qt libarchive pkg-config cmake
packaging/macos/build.sh --test   # build-macos/LXCAD.app and LXCAD-<version>-<arch>.dmg
```

The same app, with the Mac's own open and save dialogs, the GDTF Share login kept in the Keychain, and the system's language (English or French). Without Omarchy it takes its default dark colors. The app is signed ad hoc, not with a Developer ID, so the first time it is opened with a right click > Open. `.github/workflows/macos.yml` builds the disk image for Apple silicon and Intel on GitHub's Mac runners.

### Windows

```sh
bin/build-windows   # dist/LXCAD-<version>-windows-x64.zip, and -setup.exe with NSIS
```

Cross-built on Linux under Wine with Qt 6 for MinGW (base, declarative, svg, quick3d, shadertools, quicktimeline), Qt's MinGW toolchain and CMake and Ninja for Windows, unpacked in `~/.cache/lxcad-win/{qt,tools,cmake}`. The same app, with Windows' open and save dialogs, the GDTF Share login kept in the Credential Manager, GDTF and MVR archives read and written by Qt's own zip code (no libarchive), and the system's language. Commands (`LXCAD.exe convert …`) print to the console they are typed in. The installer adds a Start menu entry, can open `.lxcad` plans with LXCAD and add a desktop shortcut; it is not code-signed, so SmartScreen asks once (More info > Run anyway).

- **Plot views**: F fits every view of the plot (top, front, back, sides, all four, the 3D one back home). Shift+P, or the Plot tab's right-click menu, gives the paper view: black ink on white, whatever the theme. In the front, back and side views fixtures are drawn from their GDTF 3D models as those views see them (traced once per type, view and orientation), outlined like the top view's symbols; a type without models keeps its parts' boxes.
- **Heights from the stage**: under a pipe's Z trim, the same trim above the stage under it (else the highest stage), typed either way. The Plot menu's "Truss heights in the elevations" (and the drawings' "Truss heights" box) writes each structure's lowest and highest point by its name in the front, back and side views; the positions report gives them by each position. The paper view is kept between runs and puts the four views' 3D on paper too.
- **Hoists and loads** (H, or the Hoist tab): a click on a truss hangs a chain hoist there, with its working load limit (500 kg unless set) and its place along the pipe in the inspector. Each structure with hoists is worked out as a 3D frame (src/structure.cpp): Timoshenko beams, each truss's bending stiffness from its chords (aluminium, 3 mm walls for 40-58 mm tubes), its shear and torsion from its lacing; its own weight from its published lengths, its couplings, its corners (estimated from its weight a metre where not published) and the fixtures on it. Hoists hold their point and let it turn; one that would have to push goes slack and the rest are worked out again. The inspector and the positions report give what each hoist holds (in red past its limit), the largest bending moment and shear against what the maker's load tables allow (Prolyte Catalogue 2026 for X30, H30, H40, S36 and S52; ASD's data sheets for all its series; Stacco publishes none, so its trusses get no ratio), and the largest sag. A guide, to be checked by a rigger: loads are static, no dynamic factor, and plain pipes are taken as aluminium ø 48.3 × 4.
