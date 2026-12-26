# LXPlot user guide

LXPlot draws lighting plots: the rig seen from above, from the front and from the side, in 3D, with its patch, its structure and its loads, and prints them as a PDF. Fixture types come from GDTF files; scenes go to and from consoles as MVR.

This guide walks through the app. The **?** key lists every shortcut.

## The window

- **The tabs at the top**: **Plot** (the plan you draw on, or one of its views), **3D**, **Preview** (the sheets as they print), **Patch** (the patch list), and the four views together (**4**). **Tab** goes from one to the next; clicking **Plot** again, or **Shift+Tab**, goes to its next view, and a right click on it lists them.
- **On the left**, the fixture library, by maker. Pick a type, then press **Space** on the plan to hang one under the pointer, or drag it there.
- **On the right**, the inspector: what is selected, with everything that can be changed about it. With nothing selected it shows the plan itself: its title, venue and contacts.
- **Open, Recent, Save, Save as…, Export** are at the top right. The gear (⚙) opens this guide, its language and the version.
- Every change can be undone with **Ctrl+Z** and redone with **Ctrl+Shift+Z**.

## The fixture library

- Fixture types are GDTF files. Add them from a file, or from **GDTF Share** with your account: its window searches the share and fetches the files. **Tick the manufacturers' latest** ticks, in one go, the latest revision each maker published of every type you do not have yet (some 4,400 files, 7.4 GB), then **Download** fetches them one after the other.
- The same window lists the newer revisions of the types you have and fetches them; plans that used the old ones move onto the new.
- **An external library** is a folder of .gdtf files looked at without being kept in, a whole catalogue for instance: **⋯ > External library…** picks it, and the buttons over the search switch between **Library** and **External**. A type hung, or picked to replace, from it is copied into the library first; a right click, **Copy into the library**, copies it without hanging it. Its folder is never written to.
- **Only types with a 3D shape**, under the search, leaves out those whose file has no 3D shape (drawn as a guessed box).
- Conventional fixtures come with LXPlot as Generic types: PAR 64, profiles, PCs and blinders.
- An MVR scene opened adds its fixture types to the library.
- A right click on a type places it, or deletes it from the library (not while the open plan uses it).
- A type with no 3D model of its own gets a plain body of its size, and the library says "no 3D shape".

## Drawing the rig

- **P** draws a pipe: a click at each end. With a truss series picked in the panel below the plan, each click lays a section instead, snapping onto the ends of the last one; the panel also has the series' corners. **R** turns a free section, **Esc** stops.
- A pipe becomes a truss when you pick its series in the inspector. The inspector then says which lengths to bring, what they weigh and which coupling kits the joints take.
- **Stands** (Draw, Stand): a tube on a round base, put down with one click. A fixture put on it stands on its top.
- **S** draws shapes: rectangles, ellipses, lines, arrows, boxes (risers and set pieces, with a height) and drapes. A box ticked **Stage** is a deck: what is put down over it stands on it.
- **M** lays a measuring tape.
- **Shift+M** turns the magnet on or off: with it, what you draw or move holds onto what is near.
- A box's **Make its middle the 0** moves the whole plan so the middle of the stage is X 0, Y 0.

## Placing fixtures

- Pick a type in the library, then **Space** hangs it under the pointer: on the pipe or truss chord there, or standing on the floor away from them.
- With **Alt** (or **AltGr**) a fixture goes on the chord under the pointer, a square truss's top one.
- A fixture dragged moves along its pipe, onto another, or onto the floor. In 3D it is dragged too; **Shift** moves it up and down.
- The inspector sets its mode, name, Fixture ID, unit, universe and address, its color, gel and purpose, its exact position and how it is turned.
- **Copy, cut and paste** (Ctrl+C, Ctrl+X, Ctrl+V) take pipes with the fixtures on them. Copies land under the pointer, unnumbered and unpatched.

## Selecting and groups

- A click selects; **Shift** or **Ctrl** adds to the selection or takes out of it. A band dragged over the plan selects all it covers.
- **T** selects every fixture of the same type as those selected.
- **Ctrl+G** groups the selection; a click on any part then takes the whole group. Groups go in groups: Ctrl+G on groups puts them, each whole, in a new one.
- **Ctrl+Shift+G** takes off one level of grouping.
- **Alt+click** picks one thing out of its group.
- **Alt+G** (or AltGr+G) steps through a group of groups: into it, then on to each group and fixture in it; **Alt+Shift+G** goes back up. The inspector shows where you are ("Group 1 › spot truss"), each level a click away, and what is in it.
- A group can be named in the inspector (**Group name**). Its name shows in the patch list, the report and MVR.
- Fixtures picked by a group or a band come in the order of their Fixture IDs.

## Layers and colors

- **Layers** (the panel by the plan) sort fixtures, pipes and shapes. New things go in the current layer.
- A hidden layer is left off the plan, the 3D view and the PDF, so each layer can be printed on its own. **Alt+click** on a layer's eye shows it alone; again shows them all.
- A fixture, pipe, shape or layer can have a **color**: on the plan and the PDF a fixture is outlined in it and filled with a paler tint; in 3D its body and beam take it.

## The venue's drawing (DWG, DXF, PDF)

- **Drawings +** (over the layers), or **Open**, lays a venue's **DXF** or **DWG** under the plan: drawn in grey under everything, in the plan, the PDF and on the 3D view's floor, never picked or moved by a click. A DWG is turned into a DXF by the **ODA File Converter** or LibreDWG's **dwg2dxf**, whichever is installed; without either, save the drawing as a DXF.
- Its window (a click on its name) sets the **units** it is drawn in (the file's own, else guessed from its size: check a known distance with a tape), where its 0 lies and how far it is **turned**, its own colors or grey, and which of **its layers** show.
- **Pick the plan's 0 on the drawing…**: a click on a point of it (the middle of the stage's edge, say) moves the drawing so that point is the plan's 0. The magnet holds on its corners and line ends, for that and for drawing pipes and shapes over it.
- **Pick on the drawing…**: click a line or an outline of the drawing, or a line, rectangle or ellipse drawn on the plan, or drag a band round several (all wholly inside are picked) (**Shift+click** or **Shift+drag** picks more, and **Make them one** joins those picked into one element: a door's swing and its leaf drawn apart become one door, cut out of the wall it lies in; a drawn one is replaced by what it becomes; a line or shape drawn on the plan, selected, shows **Becomes** in its inspector: one click makes it a pipe, a wall, a crash barrier, a drape, a door, a volume, a sub or a line array in its place, **With its settings…** opens this panel), then choose in the panel what it becomes, each with its own settings: a **volume** of the outline (a stage, a riser; underside and height, a stage when ticked), a **wall** along the line or round the outline (thickness, height), a **crash barrier**, **subs** (over a line or an outline: the model, how high), a **line array** (over a line or an outline, across it, facing the audience: its maker's cabinets, how many and its frame's top), a **door** (from a straight line or a door's swing arc: it opens the wall it lies in, a lintel left over it), a **drape** (a line, a wave or a zigzag, end to end; it hangs from the pipe over it) or a **pipe**. A box's role can be changed later in the inspector, and a door's swing turned the other way. A line drawn in pieces makes one wall, not pieces whose joins show in 3D; walls already laid in pieces are made one by selecting them and **Make walls in line one** in the inspector.
- **Line arrays**: L-Acoustics (K1, K2, K3, Kara II, Kiva II) and d&b (GSL, KSL, J, V, Y) cabinets hung from their frame. In the inspector: the cabinets, how many, the frame's top and its site (tipped down at the front), and the angle between each cabinet and the next, only those its rigging allows. It hangs in a J as it really does, in the elevations, in 3D and dashed from above, an arrow the way it faces; its length, its bottom height and its weight (cabinets and frame) are shown. Under a truss it is counted in that structure's loads, its weight where its frame is picked up. Weights are the makers' published ones; a frame marked estimated should be given its real weight from its rigging manual.
- **Subs**: L-Acoustics (K1-SB, KS28, SB28, KS21, SB18) and d&b (SL-SUB, KSL-SUB, J-SUB, B22-SUB, V-SUB) cabinets, side by side and stacked up to four high. Picked on the drawing, picks that touch make one block, as many side by side as fill it, facing the audience. In the inspector: the cabinets, how many side by side and how high, and **Cardioid** (stacked, the second from the floor of each stack faces back; one high, every third along the row); a d&b cardioid sub has its own rear driver. **Flown** (all but the B22-SUB) hangs them in one column under their frame, as a line array: how many, the frame's top, its site, the angles their rigging allows, cardioid (the third of every four from the top turned back), and their weight in the loads of the truss over them; not ticked, they are back on the floor. Shown from above with an arrow the way each fires, in 3D with their grilles, and their weight.
- **Crash barriers**: drawn in 3D as steel sections of a metre: the foot plate the crowd stands on, the panel and its rail, the frames bracing it. Their audience is on the side toward the front of house; **Audience on the other side** in the inspector turns it round.
- Walls go **outside the line**, on it, or **inside** (for an open line: one side or the other; pointing at **Wall** shows where they go, dashed). Lines picked together that meet end to end are one run, so a room drawn line by line has an outside. Walls meeting end to end are **mitred**, one ending on another's side **stops on its face**, those laid before included; a door keeps the corner of the piece it leaves, and the lintel over it is drawn dashed.
- The drawing is kept in the plan's file, its blocks once each, so a plan with a whole venue under it stays small.
- A **PDF** works too, when it is drawn in lines (a plan printed to PDF from CAD), not a scan: its lines are grouped by the PDF's own layers, or by color when it has none. A PDF does not say how big the room is: give its **scale** (1:100, 1:50…) in its window, or **Scale it from a length you know…**: click the two ends of a ruler, a dimension or a wall, then type how long it really is.
- **Make…** beside one of its layers picks every line of that layer at once, then you choose what they become, as with **Pick on the drawing…**: walls, crash barriers, drapes, volumes, doors, subs, a line array or pipes.
- The **Pipes** button beside one of its layers hangs a pipe along every straight line 1 m long or more on that layer at once, numbered from the bottom of the drawing up; lines that already have a pipe are left alone.

## Moving, turning and lining up

- Selected things are dragged, or moved with the arrow keys.
- **R** turns in the view under the pointer: about the vertical on the plan, about the other axes in the front and side views. A group or a truss with its fixtures turns as one about its middle.
- **X**, **Y** and **Z** line the selection up across, up and down stage, or in height.
- **Shift+D** spreads the selected fixtures evenly between two clicks, on the plan or in the front or side view.
- The inspector puts anything at an exact X (across), Y (upstage) and Z (height). Its number fields turn with the arrows or the wheel, ten at a time with Shift.
- Trusses can slope, roll on their length or stand up as towers; their fixtures follow, unless set to keep their aim.

## Views and 3D

- **4** shows the plan, the front (from the audience), the side (from stage left) and 3D together. In the front and side views a drag moves across and up: a pipe changes trim and takes its fixtures.
- **F** fits every view to what is drawn.
- In **3D**, **C** goes through the viewpoints: from above, from the front, from the side, three quarters.
- A plan with tilted structures shows them **as they hang** or **laid flat** (Shift+F), as they are put together on the ground.
- **Simulate** (O) lights the rig from its GDTF files: the programmer beside it sets intensity, pan, tilt, color, gobo, zoom and strobe for the selected fixtures; **W** aims moving heads at a click. Snapshots keep its state in the plan. Nothing goes out on the network.

## Patch and numbering

- The **Patch** tab lists every fixture by universe and address, with its layer and group. A row clicked selects the fixture (Shift or Ctrl for several).
- **Number all…** (inspector, nothing selected) numbers the fixtures; with some selected, only those. Fixtures clicked one by one are numbered in the order they were clicked.
- Patching gives addresses one after the other, in Fixture ID order, each fixture taking its mode's footprint.
- The patch list exports as CSV (Export).

## Hoists and loads

- **H** (or the Hoist tab) hangs a chain hoist where you click on a truss. The inspector sets its working load limit, its place along the truss, its own weight and its chain's (a metre or in all).
- Each hoist hangs from an **anchor**, 10 m above it unless set (X, Y, height, or **Hang plumb**). The anchor stays put when the truss moves, so its chain leans.
- Each structure on hoists is worked out as a frame: what each hoist holds (red past its limit), the bending, shear and sag against the maker's tables, and what each anchor takes, down and sideways.
- A structure hangs where the chains' sideways pulls balance. Drawn elsewhere (both chains leaning the same way), it would swing: **Let it hang**, in the inspector of its pipes or hoists, keeps it where it hangs still, its anchors staying.
- A plain pipe's weight can be given (a metre or in all: 2 kg for 2.5 m is 0.8 kg/m).
- **Trusses as they hang on their chains** (Plot menu) draws them as worked out, their bending made larger.
- This is a guide to be checked by a rigger: loads are static, with no dynamic factor.

## Preview and PDF

- **Preview** shows the sheets as they print, on A3 or A4. **In the PDF** ticks the pages: the plan, laid flat, front, side, the fixture report, weights by position and the load calculation. **Pages** shows them all small: drag one to reorder it, click one to open it, **Esc** goes back to Pages.
- **3D pages**: in the 3D view, **Add to the PDF** takes the view as shown as a page; **Sketch** (K) draws it as a sketch.
- On a drawing page, **Fixture IDs**, **Patch** and **Stage directions** show or hide those labels for that view. Labels are dragged on the sheet where they read best; a right click sets their size.
- **Zoom to an area** prints part of a view at a larger scale; **Free scale** fills the drawing, at the nearest usual scale over what fits (1:47 prints at 1:50).
- **The title block** has the title, venue, date, scale and legend. Drag its side to make it wider (the legend takes more columns), its bottom to make it taller, its corner to scale all of it; double click an edge for its usual size. **Title block on the plan** puts it over the drawing, where you drag it.
- **The legend**: a right click on an entry, **Edit its text…**, changes its type's name, mode, channels and beam, and adds a line of your own, for a type standing in for one GDTF Share does not have. The fixture report takes them too.
- **Contacts**: with nothing selected, tick **Contacts in the title block** in the inspector and add as many as you need, each with role, company, name, phone and email, and a logo shown beside them. **Date in the title block**, just above, shows the date or leaves it out.
- **Export** makes the whole PDF, or two: **lighting only**, and **structure, loads and weights**.

## Files and exchange

- Plans are saved as `.lxplot` files. **Recent** lists the last ten.
- Unsaved work is kept: if LXPlot stops without saving, the next start offers it back (**Recover**, **Throw Away** or **Later**).
- **MVR** scenes open as plans and export for consoles and visualisers: fixtures with patch, IDs and positions, trusses, layers and groups (groups of groups included).
- From a terminal: `lxplot convert plan.lxplot plan.pdf` (with `--lighting` or `--structure` for one part), `lxplot update-library`, `lxplot --version`.

## Shortcuts

**?** shows every shortcut. The most used:

| Keys | Does |
|---|---|
| Space | Hang the chosen fixture type under the pointer |
| P · S · M · H | Pipe or truss · shapes · tape · hoist |
| Ctrl+G · Ctrl+Shift+G | Group · take off a level |
| Alt+G · Alt+Shift+G | Into a group, on · back up |
| Alt+click | One thing out of its group; on a layer's eye, that layer alone |
| R | Turn in the view under the pointer |
| X · Y · Z | Line up |
| Shift+D | Spread between two clicks |
| T | Same type |
| 4 · F | Four views · fit |
| O · W | Simulate · aim with a click |
| Tab | Next tab |
| Shift+Tab | Next plot view (top, front, back, sides, all) |
| Esc | Back to selecting; in a page, back to Pages |
| F1 | This guide |
