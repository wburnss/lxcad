import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Lxplot

ApplicationWindow {
    id: win
    width: 1280
    height: 800
    minimumWidth: 900
    minimumHeight: 560
    visible: true
    title: (plan.dirty ? "• " : "") + plan.displayName + " — LXPlot"
    color: theme.background

    // The sketch's detail, seen as it will go in the PDF: from outlines only
    // (Simple) to every crease (Detailed). Shared by the 3D views.
    component SketchDetail: ColumnLayout {
        id: sketchDetail
        property color textColor: win.overMuted
        property real sliderWidth: 140
        // The room the two words take beside the slider.
        readonly property real labelsWidth: simpleWord.implicitWidth + detailedWord.implicitWidth + 2 * detailRow.spacing
        spacing: 0
        RowLayout {
            id: detailRow
            spacing: 4
            Label {
                id: simpleWord
                text: qsTr("Simple")
                font.pixelSize: 12
                color: sketchDetail.textColor
            }
            Slider {
                Layout.preferredWidth: sketchDetail.sliderWidth
                from: 0.5
                to: 4
                stepSize: 0.1
                snapMode: Slider.SnapAlways
                value: win.sketchStrength
                focusPolicy: Qt.NoFocus
                onMoved: win.sketchStrength = Math.round(value * 10) / 10
                ToolTip.visible: hovered || pressed
                ToolTip.text: qsTr("Detail %1").arg(win.sketchStrength.toLocaleString(Qt.locale(), "f", 1))
                ToolTip.delay: 300
            }
            Label {
                id: detailedWord
                text: qsTr("Detailed")
                font.pixelSize: 12
                color: sketchDetail.textColor
            }
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: 4
            // By hand: from straight lines (0) to a rough pen sketch (2).
            Label {
                text: qsTr("Hand-drawn")
                font.pixelSize: 12
                color: sketchDetail.textColor
            }
            Slider {
                objectName: "sketchHand"
                Layout.preferredWidth: sketchDetail.sliderWidth * 0.6
                from: 0
                to: 2
                stepSize: 0.1
                snapMode: Slider.SnapAlways
                value: win.sketchHand
                focusPolicy: Qt.NoFocus
                onMoved: win.sketchHand = Math.round(value * 10) / 10
                ToolTip.visible: hovered || pressed
                ToolTip.text: win.sketchHand > 0 ? qsTr("Hand-drawn %1").arg(win.sketchHand.toLocaleString(Qt.locale(), "f", 1)) : qsTr("Straight lines")
                ToolTip.delay: 300
            }
            // Black and white: the faces in greys, for a page printed without colour.
            CheckBox {
                objectName: "sketchMono"
                text: qsTr("Black and white")
                checked: win.sketchMono
                focusPolicy: Qt.NoFocus
                font.pixelSize: 12
                topPadding: 0
                bottomPadding: 0
                implicitHeight: 28
                Material.foreground: sketchDetail.textColor
                onToggled: win.sketchMono = checked
            }
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: 4
            // Hatching: the faces' tone in pen strokes, from none (0) to all of it (1).
            Label {
                text: qsTr("Hatching")
                font.pixelSize: 12
                color: sketchDetail.textColor
            }
            Slider {
                objectName: "sketchHatch"
                Layout.preferredWidth: sketchDetail.sliderWidth * 0.6
                from: 0
                to: 1
                stepSize: 0.1
                snapMode: Slider.SnapAlways
                value: win.sketchHatch
                focusPolicy: Qt.NoFocus
                onMoved: win.sketchHatch = Math.round(value * 10) / 10
                ToolTip.visible: hovered || pressed
                ToolTip.text: win.sketchHatch > 0 ? qsTr("Hatching %1").arg(win.sketchHatch.toLocaleString(Qt.locale(), "f", 1)) : qsTr("No hatching")
                ToolTip.delay: 300
            }
        }
    }

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property var plan: backend.plan
    readonly property color muted: theme.colors.dark_foreground || Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.6)
    readonly property color panel: theme.colors.dark_background || Qt.darker(theme.background, theme.light ? 1.04 : 1.25)
    readonly property color line: theme.colors.selection || Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.15)
    readonly property color danger: theme.colors.red || "#e05555"

    // 0 shows the plan, 1 the patch list, 2 the rig in 3D.
    // 0 the plan, 1 the patch, 2 3D, 3 the preview, 4 four views: the plan, front, side and 3D.
    property int mode: 0
    // The spread tool: two clicks, on the plan or in the front or side view.
    function startSpread() {
        if (plan.selectionInfo.fixtures === undefined || plan.selectionInfo.fixtures < 2) {
            backend.say(qsTr("Select two fixtures or more to spread them"), true)
            return
        }
        if (win.mode !== 4) win.mode = 0
        win.tool = "spread"
        planArea.pipeStarted = false
    }
    // The view the Plot tab shows whole: "top", "front", "back", "side" (from the
    // audience's right) or "sideLeft"; all four views at once are mode 4.
    property string plotView: "top"
    // The plot's views as on paper: black ink on white, whatever the theme.
    readonly property bool paperView: backend.paperView
    readonly property color viewBackground: paperView ? "white" : theme.background
    readonly property color viewInk: paperView ? "black" : theme.foreground
    readonly property color viewMuted: paperView ? "#808080" : win.muted
    // F: every view of the plot shown fitted to what is in it, the 3D one back home.
    function fitViews() {
        if (win.mode === 2) {
            if (stageLoader.item) stageLoader.item.home()
            return
        }
        if (win.mode === 4) {
            planView.fit()
            frontPane.fit()
            sidePane.fit()
            if (quadStage.item) quadStage.item.home()
            return
        }
        if (win.soloElevation) soloPane.fit()
        else planView.fit()
    }
    // Whether the plot was last seen as all four views, for the Plot tab to go back to.
    property bool plotAll: false
    onModeChanged: if (mode === 0 || mode === 4) plotAll = mode === 4
    readonly property var viewNames: ({ top: qsTr("Top"), front: qsTr("Front"), back: qsTr("Back"),
                                        sideLeft: qsTr("Side left"), side: qsTr("Side right") })
    readonly property bool soloElevation: win.mode === 0 && plotView !== "top"
    onPlotViewChanged: activeView = plotView
    // The view under the pointer, which R turns in: "top", an elevation or "3d".
    property string activeView: "top"
    readonly property bool elevationActive: ["front", "back", "side", "sideLeft"].indexOf(activeView) >= 0
    readonly property string turnView: (win.mode === 4 || win.soloElevation) && elevationActive ? activeView : "top"
    readonly property var turnPane: turnView === "top" ? null : win.soloElevation ? soloPane
                                  : turnView === "front" ? frontPane : turnView === "side" ? sidePane : null
    // The beams show in 3D only as the simulator lights them.
    readonly property bool showBeams: backend.simulator.active
    // The 3D views as a line drawing (lighter: fixtures as boxes, no models).
    property bool sketch3d: false
    // The top view with its tilted structures laid level, as put together on the ground.
    property bool topFlat: false
    // Alt or AltGr (reported apart on Linux) held: a fixture goes on the chord
    // under the pointer, the top one of a pair one over the other.
    function chordKey(modifiers) { return (modifiers & (Qt.AltModifier | Qt.GroupSwitchModifier)) !== 0 }
    // The sketch's detail, 0.5 outlines only to 4 every crease.
    property real sketchStrength: 2
    // The sketch in greys only (SketchDetail), for the screen and its pictures in the PDF.
    property bool sketchMono: false
    // How much the sketch looks drawn by hand, 0 to 2 (SketchDetail).
    property real sketchHand: 0
    // How much the sketch's faces are hatched, 0 to 1 (SketchDetail).
    property real sketchHatch: 0
    // Text over the 3D view: ink on the sketch's paper, else the theme's.
    readonly property color overInk: sketch3d ? "#23262d" : theme.foreground
    readonly property color overMuted: sketch3d ? "#6b6a66" : muted
    // On the preview: every page small, to put them in order or take some out.
    property bool sheetOverview: false
    // On a drawing's page: dragging moves the drawing in its frame (a double click there turns it on and off).
    property bool sheetMoving: false
    // "select", "place" (the library's fixture type goes where you click), "pipe", "tape" or "shape".
    property string tool: "select"
    // The drawing under the plan the "drawingZero" and "drawingPick" tools work on.
    property string drawingUuid: ""
    // Volumes made from the drawing's outlines: how tall, and whether they are stages.
    property real extrudeTall: 1000
    property real extrudeBase: 0
    property bool extrudeStage: false
    // What is picked on the drawing ("drawingPick"): Plan.underlayElementAt's, or empty;
    // and how the things made of it are, each kind's own.
    property var picked: ({})
    // All that is picked, Shift adding to it; `picked` is the last of them.
    property var picks: []
    // A wall is laid outside the line (1), on it (0) or inside it (-1).
    property int wallSide: 1
    property real wallThick: 200
    property real wallTall: 4000
    property real barrierDeep: 1000
    property real barrierTall: 1200
    // The model the Draw tool puts down with a click (Plan.propModels).
    property string propModel: "person"
    property string subModel: "la-ks28"
    property int subStack: 1
    // A line array made from a line or an outline: whose cabinets, how many, its frame's top.
    property string arrayModel: "la-k2"
    property int arrayCount: 12
    property real arrayTop: 10000
    property real doorTall: 2100
    function clearPick() {
        win.picked = ({}); win.picks = []
        planView.outline = []; planView.outlineOpen = false; planView.outlines = []; planView.footprints = []
    }
    // Picks this element, or adds it to what is picked; lights them all.
    function pick(e, adding) {
        if (e.points === undefined) { if (!adding) win.clearPick(); return }
        const same = (a, b) => a.source !== undefined ? a.source === b.source : JSON.stringify(a.points) === JSON.stringify(b.points)
        let list = adding ? win.picks.filter(p => !same(p, e)) : []
        if (!adding || list.length === win.picks.length) list.push(e)
        win.picks = list
        win.picked = list.length > 0 ? list[list.length - 1] : ({})
        win.showPicks()
    }
    // Picks all these (a band's), or adds them to what is picked.
    function pickAll(list, adding) {
        const same = (a, b) => a.source !== undefined ? a.source === b.source : JSON.stringify(a.points) === JSON.stringify(b.points)
        let all = adding ? win.picks.slice() : []
        for (const e of list)
            if (e.points !== undefined && !all.some(p => same(p, e))) all.push(e)
        win.picks = all
        win.picked = all.length > 0 ? all[all.length - 1] : ({})
        win.showPicks()
    }
    // Lights what is picked: the last strongest, a joined one by each of its parts.
    function showPicks() {
        const partsOf = p => p.parts !== undefined ? p.parts.map(q => ({ points: q.points, open: q.closed !== true }))
                                                    : [{ points: p.points, open: p.closed !== true }]
        planView.outline = win.picked.points || []
        planView.outlineOpen = win.picked.closed !== true
        let lit = []
        for (const p of win.picks) lit = lit.concat(p === win.picked && p.parts === undefined ? [] : partsOf(p))
        planView.outlines = lit
        planView.footprints = []
    }
    // All picked made one element.
    function joinPicks() {
        if (win.picks.length < 2) return
        const e = plan.joinElements(win.picks)
        if (e.points === undefined) return
        win.picks = [e]
        win.picked = e
        win.showPicks()
    }
    // The selected lines and shapes, picked to become something else.
    function pickSelection() {
        const shapes = plan.selection.map(u => plan.shapeElement(u)).filter(e => e.points !== undefined)
        if (shapes.length === 0) return
        win.drawingUuid = ""
        win.mode = win.mode === 4 ? 4 : 0
        win.plotView = "top"
        win.tool = "drawingPick"
        for (let i = 0; i < shapes.length; ++i) win.pick(shapes[i], i > 0)
    }
    // What the selected lines and shapes can become (the inspector's choice), as the pick panel's kinds.
    function selectionKinds() {
        const shapes = plan.selection.map(u => plan.shapeElement(u)).filter(e => e.points !== undefined)
        if (shapes.length === 0) return []
        const closed = shapes.some(p => p.closed === true), straight = shapes.some(p => p.straight === true)
        return ["pipe", "wall", "barrier", "drape", "door", "volume", "sub", "array"].filter(k =>
            k === "wall" || k === "barrier" || k === "array" || k === "sub" || ((k === "pipe" || k === "drape" || k === "door") ? straight : closed))
    }
    // The selected lines and shapes made into `kind` with the pick panel's settings, in their place; what is made selected.
    function turnSelectionInto(kind) {
        const tool = win.tool
        win.pickSelection()
        if (win.picks.length === 0) return
        const made = extrudePanel.make(kind) || []
        win.tool = tool === "drawingPick" ? tool : "select"
        for (let i = 0; i < made.length; ++i) plan.select(made[i], i > 0)
    }
    // The pick tool, from the plan's menu: the lines and shapes selected, else what is under `at`.
    function pickFromMenu(at) {
        const shapes = plan.selection.map(u => plan.shapeElement(u)).filter(e => e.points !== undefined)
        if (shapes.length > 0) { win.pickSelection(); return }
        win.drawingUuid = ""
        win.mode = win.mode === 4 ? 4 : 0
        win.plotView = "top"
        win.tool = "drawingPick"
        const tolerance = 8 * 1000 / planView.pxPerMeter
        let e = plan.shapeElementAt(at.x, at.y, tolerance)
        if (e.points === undefined) e = plan.underlayElementAt(at.x, at.y, tolerance)
        win.pick(e, false)
    }
    // Standing a section up ("standDrawing"): 0 its floor point on the drawing,
    // 1 where that point is on the plan, 2 which way it runs.
    property int standStep: 0
    property point standFrom
    property point standAt
    // Scaling a drawing from a length ("measureDrawing"): 0 its first point, 1 its second, 2 how long it really is.
    property int measureStep: 0
    property point measureFrom
    property point measureTo
    function openDrawing(uuid) { drawingDialog.openFor(uuid) }
    // The shape the Draw tool puts down: "rect", "ellipse", "line", "arrow", "box", "drape", "stand", "note" or "dimension".
    property string drawShape: "rect"
    property string placeType: libraryPane.currentFileName
    property string placeMode: libraryPane.currentMode
    // Drawing truss: the series and the length of the section laid at each click,
    // and which way a free section points (degrees, R turns it).
    property string drawTruss: ""
    property real drawLength: 0
    property real drawAngle: 0
    // Or a corner of the series: its angle and legs (0: a straight section).
    property real drawCorner: 90
    property int drawWays: 0
    readonly property bool assembling: tool === "pipe" && drawTruss !== ""
    // Single-key shortcuts stay off while a field has the keyboard or a dialog is up.
    // Out of a text field (it commits as it loses the focus), so the keys work the plan again.
    function leaveFields() {
        if (activeFocusItem !== null && activeFocusItem.hasOwnProperty("cursorPosition")) contentItem.forceActiveFocus()
    }
    // The magnet's mark goes with the tool.
    onToolChanged: { planView.snapShown = false; planView.outline = []; win.standStep = 0; win.measureStep = 0; win.picked = ({}); win.picks = []; planView.outlineOpen = false; planView.outlines = []; planView.footprints = []; if (planView.pipePreview && !planArea.pipeStarted) planView.pipePreview = false }
    onDrawShapeChanged: planView.snapShown = false
    Connections { target: backend; function onMagnetChanged() { planView.snapShown = false } }
    // Alt+G or AltGr+G: into a group of groups, then on; with Shift, back up.
    Connections { target: backend; function onGroupStep(up) { plan.stepGroup(up) } }
    readonly property bool typing: (activeFocusItem !== null && activeFocusItem.hasOwnProperty("cursorPosition"))
                                   || shareDialog.opened || numberDialog.opened || patchDialog.opened || quitDialog.opened
    // What to do once the plan is saved or its changes are dropped.
    property string afterSave: ""

    function carryOn(action) {
        if (action === "quit") Qt.quit()
        else if (action === "new") backend.newPlan()
        else if (action === "open") backend.chooseOpen()
        else if (action.startsWith("open:")) backend.openPath(action.slice(5))
        else if (action.startsWith("recover:")) backend.recovery.recover(action.slice(8))
    }
    // Asks first when there is unsaved work.
    function guarded(action) {
        if (plan.dirty) { afterSave = action; quitDialog.open() }
        else carryOn(action)
    }
    function placeAtPointer() {
        if (placeType === "") return
        const p = planArea.pointerInside ? planView.toPlan(planArea.pointerX, planArea.pointerY)
                                         : planView.toPlan(planView.width / 2, planView.height / 2)
        plan.addFixture(placeType, placeMode, p.x, p.y)
    }

    Connections {
        target: backend
        function onSaved(then) { if (then !== "") win.carryOn(then) }
    }
    onClosing: (close) => { if (plan.dirty) { close.accepted = false; guarded("quit") } }

    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "F1"; enabled: !guide.opened; onActivated: guide.open() }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: win.guarded("quit") }
    Shortcut { sequence: "Ctrl+Q"; onActivated: win.guarded("quit") }
    Shortcut { sequences: [StandardKey.New]; onActivated: win.guarded("new") }
    Shortcut { sequences: [StandardKey.Open]; onActivated: win.guarded("open") }
    Shortcut { sequences: [StandardKey.Save]; onActivated: backend.save() }
    Shortcut { sequence: "Ctrl+Shift+S"; onActivated: backend.saveAs() }
    Shortcut { sequence: "Ctrl+E"; onActivated: backend.chooseExport("mvr") }
    Shortcut { sequence: "Ctrl+P"; onActivated: backend.chooseExport("pdf") }
    Shortcut { sequence: "Ctrl+Shift+E"; onActivated: backend.chooseExport("csv") }
    Shortcut { sequences: [StandardKey.Undo]; enabled: !win.typing; onActivated: plan.undo() }
    Shortcut { sequences: ["Ctrl+Shift+Z", "Ctrl+Y"]; enabled: !win.typing; onActivated: plan.redo() }
    Shortcut { sequence: "Space"; enabled: !win.typing; onActivated: win.placeAtPointer() }
    Shortcut { sequence: "P"; enabled: !win.typing; onActivated: { if (win.mode !== 4) win.mode = 0; win.tool = "pipe"; planArea.pipeStarted = false } }
    Shortcut { sequence: "M"; enabled: !win.typing; onActivated: { win.mode = 0; win.tool = "tape"; planArea.pipeStarted = false } }
    // H hangs hoists: a click on a truss, seen from above.
    Shortcut { sequence: "H"; enabled: !win.typing; onActivated: { win.mode = win.mode === 4 ? 4 : 0; win.plotView = "top"; win.tool = "hoist"; planArea.pipeStarted = false } }
    Shortcut { sequence: "S"; enabled: !win.typing; onActivated: { win.mode = 0; win.tool = "shape"; planArea.pipeStarted = false } }
    Shortcut { sequence: "V"; enabled: !win.typing; onActivated: win.tool = "select" }
    Shortcut { sequence: "Shift+M"; enabled: !win.typing; onActivated: backend.magnet = !backend.magnet }
    Shortcut {
        sequence: "Escape"; enabled: !win.typing
        onActivated: {
            if (simPanel.aiming) simPanel.aiming = false
            else if (zoomArea.checked) zoomArea.checked = false
            else if (noteTool.checked) noteTool.checked = false
            else if (win.sheetMoving) win.sheetMoving = false
            // A page opened from Pages: back to them all.
            else if (win.mode === 3 && !win.sheetOverview) win.sheetOverview = true
            else if (win.tool === "shape" && (planArea.pipeStarted || soloPane.started || frontPane.started || sidePane.started)) {
                planArea.pipeStarted = false; planView.pipePreview = false
                for (const pane of [soloPane, frontPane, sidePane]) pane.cancelDraw()
            }
            else if (win.tool === "drawingPick" && win.picked.points !== undefined) win.clearPick()
            else if (win.tool === "heights") { win.tool = "drawingPick"; for (const pane of [soloPane, frontPane, sidePane]) pane.cancelDraw() }
            else if (win.tool === "spread") { win.tool = "select"; planArea.pipeStarted = false; planView.pipePreview = false; frontPane.cancelSpread(); sidePane.cancelSpread() }
            else if (win.tool !== "select") { win.tool = "select"; planArea.pipeStarted = false; planView.pipePreview = false; planView.pipeTruss = "" }
            else plan.clearSelection()
        }
    }
    Shortcut { sequences: [StandardKey.Delete, "Backspace"]; enabled: !win.typing; onActivated: plan.deleteSelection() }
    Shortcut { sequence: "Ctrl+D"; enabled: !win.typing; onActivated: plan.duplicateSelection() }
    Shortcut { sequences: [StandardKey.Copy]; enabled: !win.typing; onActivated: plan.copySelection() }
    Shortcut { sequences: [StandardKey.Cut]; enabled: !win.typing; onActivated: plan.cutSelection() }
    // Under the pointer when it is over the plan, else beside the originals.
    Shortcut {
        sequences: [StandardKey.Paste]; enabled: !win.typing
        onActivated: plan.paste((win.mode === 0 || win.mode === 4) && planArea.pointerInside ? planView.toPlan(planArea.pointerX, planArea.pointerY) : undefined)
    }
    Shortcut { sequence: "Ctrl+A"; enabled: !win.typing; onActivated: plan.selectAll() }
    Shortcut { sequence: "Ctrl+G"; enabled: !win.typing; onActivated: plan.groupSelection() }
    Shortcut { sequence: "Ctrl+Shift+G"; enabled: !win.typing; onActivated: plan.ungroupSelection() }
    Shortcut { sequence: "T"; enabled: !win.typing; onActivated: plan.selectSameType() }
    // R alone turns a quarter; held down, the wheel or trackpad turns freely (see planArea).
    Connections {
        target: backend
        function onTurnReleased() {
            // While assembling, R turns the section about to be laid.
            if (win.assembling && !planArea.turned) {
                win.drawAngle = (win.drawAngle + 90) % 360
                planArea.showSection(planArea.pointerX, planArea.pointerY, false)
                return
            }
            if (win.turnPane) {
                if (win.turnPane.turned) plan.endTurn()
                else if (!win.typing) plan.rotateSelection(90, win.turnView)
                win.turnPane.resetTurn()
                return
            }
            if (planArea.turned) plan.endTurn()
            else if (!win.typing) plan.rotateSelection(90)
            planArea.turned = false
            planArea.turnTotal = 0
            planArea.turnApplied = 0
        }
        function onAltReleased() {
            for (const pane of [frontPane, sidePane, soloPane])
                if (pane.turned && !backend.turning) { plan.endTurn(); pane.resetTurn() }
            if (!planArea.turned || backend.turning) return
            plan.endTurn()
            planArea.turned = false
            planArea.turnTotal = 0
            planArea.turnApplied = 0
        }
    }
    Shortcut { sequence: "Shift+R"; enabled: !win.typing; onActivated: plan.rotateSelection(-90, win.turnView) }
    Shortcut { sequence: "D"; enabled: !win.typing; onActivated: plan.distributeSelection() }
    // Shift+D spreads the selected fixtures from one click to another; X, Y and Z line the selection up.
    Shortcut { sequence: "Shift+D"; enabled: !win.typing; onActivated: win.startSpread() }
    Shortcut { sequence: "X"; enabled: !win.typing; onActivated: plan.alignSelection("x") }
    Shortcut { sequence: "Y"; enabled: !win.typing; onActivated: plan.alignSelection("y") }
    Shortcut { sequence: "Z"; enabled: !win.typing; onActivated: plan.alignSelection("z") }
    Shortcut { sequence: "N"; enabled: !win.typing; onActivated: numberDialog.open() }
    Shortcut { sequence: "A"; enabled: !win.typing; onActivated: patchDialog.open() }
    Shortcut { sequence: "U"; enabled: !win.typing; onActivated: plan.unpatchSelection() }
    Shortcut {
        sequence: "F"; enabled: !win.typing
        onActivated: win.fitViews()
    }
    // The plan's 0 moved to a point of the plan (snapped to what is near it):
    // everything moves by as much, and the view with it, so nothing seems to move.
    function originAt(p) {
        const s = plan.objectSnap(p.x, p.y, 12 * 1000 / planView.pxPerMeter)
        const x = s.x !== undefined ? s.x : Math.round(p.x)
        const y = s.y !== undefined ? s.y : Math.round(p.y)
        if (Math.abs(x) + Math.abs(y) < 0.5) return
        plan.setOrigin(x, y)
        planView.centerX -= x
        planView.centerY -= y
        backend.say(qsTr("The 0 is there now: X and Y are measured from it"))
    }
    Shortcut { sequence: "3"; enabled: !win.typing; onActivated: win.mode = win.mode === 2 ? 0 : 2 }
    Shortcut { sequence: "Shift+P"; enabled: !win.typing; onActivated: backend.paperView = !backend.paperView }
    Shortcut { sequence: "Shift+H"; enabled: !win.typing; onActivated: backend.showHanging = !backend.showHanging }
    Shortcut { sequence: "Shift+F"; enabled: !win.typing; onActivated: { win.topFlat = !win.topFlat; planView.fit() } }
    Shortcut { sequence: "4"; enabled: !win.typing; onActivated: win.mode = win.mode === 4 ? 0 : 4 }
    // C goes round the 3D camera's viewpoints: from above, the front, the side, three quarters.
    Shortcut {
        sequence: "C"; enabled: !win.typing && (win.mode === 2 || win.mode === 4)
        onActivated: {
            const stage = win.mode === 2 ? stageLoader.item : quadStage.item
            if (!stage) return
            const order = ["top", "front", "side", "home"]
            stage.look(order[(order.indexOf(stage.viewpoint) + 1) % order.length])
        }
    }
    Shortcut { sequence: "K"; enabled: !win.typing; onActivated: win.sketch3d = !win.sketch3d }
    // The simulator: the rig lit as its programmer sets it, in 3D.
    Shortcut {
        sequence: "O"; enabled: !win.typing
        onActivated: {
            backend.simulator.active = !backend.simulator.active
            if (backend.simulator.active && win.mode !== 2) win.mode = 2
        }
    }
    Shortcut {
        sequence: "W"; enabled: !win.typing && win.mode === 2 && backend.simulator.active
        onActivated: simPanel.aiming = !simPanel.aiming
    }
    Shortcut { sequences: ["+", "="]; enabled: !win.typing; onActivated: planView.zoomAt(1.25, planView.width / 2, planView.height / 2) }
    Shortcut { sequence: "-"; enabled: !win.typing; onActivated: planView.zoomAt(0.8, planView.width / 2, planView.height / 2) }
    Shortcut { sequence: "L"; enabled: !win.typing; onActivated: planView.showPatch = !planView.showPatch }
    Shortcut { sequence: "Tab"; enabled: !win.typing; onActivated: win.mode = [2, 0, 4, 1, 3][win.mode] }
    // Through the plot's views, top, front, back, sides, then all four together;
    // from another tab, back to the plot as it was seen last.
    function nextPlotView() {
        const views = ["top", "front", "back", "sideLeft", "side"]
        if (win.mode === 4) { win.plotView = "top"; win.mode = 0; return }
        if (win.mode !== 0) { win.mode = win.plotAll ? 4 : 0; return }
        const i = views.indexOf(win.plotView)
        if (i === views.length - 1) win.mode = 4
        else win.plotView = views[i + 1]
    }
    // Once only: Qt finds it for Backtab too, and takes the two together for ambiguous.
    Shortcut { sequence: "Shift+Tab"; enabled: !win.typing; onActivated: win.nextPlotView() }
    Shortcut { sequences: ["/", StandardKey.Find]; onActivated: libraryPane.focusSearch() }
    Shortcut { sequence: "G"; enabled: !win.typing; onActivated: shareDialog.open() }
    Shortcut { sequence: "I"; enabled: !win.typing; onActivated: backend.chooseGdtf() }
    // Arrows move what is selected: 10 cm, 1 m with Shift, 1 cm with Alt. On
    // the plan across and up/downstage; in the front and side views across (or
    // up/downstage) and up and down.
    function nudge(h, v, step) {
        const view = win.turnView
        if (view !== "top") plan.nudgeSelectionInView(view, h * step, v * step)
        else plan.nudgeSelection(h * step, v * step)
    }
    Repeater {
        model: [{ key: "Left", h: -1, v: 0 }, { key: "Right", h: 1, v: 0 }, { key: "Up", h: 0, v: 1 }, { key: "Down", h: 0, v: -1 }]
        Item {
            required property var modelData
            Shortcut { sequence: modelData.key; enabled: !win.typing; onActivated: win.nudge(modelData.h, modelData.v, 100) }
            Shortcut { sequence: "Shift+" + modelData.key; enabled: !win.typing; onActivated: win.nudge(modelData.h, modelData.v, 1000) }
            Shortcut { sequence: "Alt+" + modelData.key; enabled: !win.typing; onActivated: win.nudge(modelData.h, modelData.v, 10) }
        }
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // The toolbar.
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 48
                color: win.panel

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: 4

                    Label {
                        text: plan.displayName
                        font.pixelSize: 16
                        font.bold: true
                        elide: Text.ElideRight
                        Layout.maximumWidth: 260
                    }
                    Label {
                        visible: plan.dirty
                        text: qsTr("unsaved")
                        color: win.muted
                        font.pixelSize: 12
                    }
                    Item { Layout.fillWidth: true }

                    // The plot, seen one way whole, or the four views together.
                    ToolTab {
                        id: plotTab
                        objectName: "plotTab"
                        text: qsTr("Plot") + " · " + (win.mode === 4 ? qsTr("All") : win.viewNames[win.plotView])
                        checked: win.mode === 0 || win.mode === 4
                        // A click goes back to the plot as it was seen last; on the plot
                        // already, to its next view. A right click lists them.
                        onClicked: win.nextPlotView()
                        TapHandler {
                            acceptedButtons: Qt.RightButton
                            onTapped: plotMenu.open()
                        }
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Click again (or Shift+Tab) for the next view: top, front, back, sides, all · right click lists them")
                        AppMenu {
                            id: plotMenu
                            y: plotTab.height
                            Repeater {
                                model: ["top", "front", "back", "sideLeft", "side"]
                                MenuItem {
                                    required property string modelData
                                    text: win.viewNames[modelData]
                                    checkable: true
                                    checked: win.mode === 0 && win.plotView === modelData
                                    onTriggered: { win.plotView = modelData; win.mode = 0 }
                                }
                            }
                            MenuSeparator {}
                            MenuItem {
                                text: qsTr("All: top, front, side and 3D")
                                checkable: true
                                checked: win.mode === 4
                                onTriggered: win.mode = 4
                            }
                            MenuSeparator {}
                            // Each truss's lowest and highest point by its name, in the front, back and side views.
                            MenuItem {
                                objectName: "hoistLabelsItem"
                                readonly property var views: ["top", "front", "side"]
                                text: qsTr("Hoist names and loads")
                                checkable: true
                                checked: plan.revision >= 0 && !plan.sheetLabelShown("top", "hoistsHidden")
                                onTriggered: { for (const v of views) plan.setSheetLabelShown(v, "hoistsHidden", !checked) }
                            }
                            MenuItem {
                                objectName: "heightsItem"
                                readonly property var views: ["front", "back", "side", "sideLeft"]
                                text: qsTr("Truss heights in the elevations")
                                checkable: true
                                checked: plan.revision >= 0 && plan.sheetLabelShown("front", "heights")
                                onTriggered: { for (const v of views) plan.setSheetLabelShown(v, "heights", checked) }
                            }
                            MenuItem {
                                objectName: "paperViewItem"
                                text: qsTr("Paper view: black on white")
                                checkable: true
                                checked: win.paperView
                                onTriggered: backend.paperView = !backend.paperView
                            }
                            MenuItem {
                                objectName: "hangingItem"
                                text: qsTr("Trusses as they hang on their chains")
                                checkable: true
                                checked: backend.showHanging
                                onTriggered: backend.showHanging = !backend.showHanging
                            }
                        }
                    }
                    ToolTab { text: qsTr("3D"); checked: win.mode === 2; onClicked: win.mode = 2 }
                    ToolTab { text: qsTr("Preview"); objectName: "previewTab"; checked: win.mode === 3; onClicked: win.mode = 3 }
                    ToolTab { text: qsTr("Patch"); checked: win.mode === 1; onClicked: win.mode = 1 }
                    Item { Layout.preferredWidth: 12 }
                    ToolTab {
                        text: qsTr("Select")
                        checked: win.tool === "select"
                        onClicked: win.tool = "select"
                    }
                    ToolTab {
                        text: qsTr("Draw pipe")
                        checked: win.tool === "pipe"
                        // On the plan, or across and up in an elevation.
                        onClicked: { if (win.mode !== 4) win.mode = 0; win.tool = "pipe"; planArea.pipeStarted = false }
                    }
                    ToolTab {
                        text: qsTr("Draw")
                        objectName: "drawTab"
                        checked: win.tool === "shape"
                        // In any view of the plot.
                        onClicked: { if (win.mode !== 4) win.mode = 0; win.tool = "shape"; planArea.pipeStarted = false }
                    }
                    ToolTab {
                        text: qsTr("Measure")
                        checked: win.tool === "tape"
                        onClicked: { win.mode = 0; win.plotView = "top"; win.tool = "tape"; planArea.pipeStarted = false }
                    }
                    ToolTab {
                        text: qsTr("Hoist")
                        objectName: "hoistTab"
                        checked: win.tool === "hoist"
                        onClicked: { if (win.mode !== 4) win.mode = 0; win.plotView = "top"; win.tool = "hoist"; planArea.pipeStarted = false }
                    }
                    // The magnet: what is drawn or moved holds on what is near.
                    ToolTab {
                        id: magnetButton
                        objectName: "magnetButton"
                        checked: backend.magnet
                        onClicked: backend.magnet = !backend.magnet
                        contentItem: Item {
                            implicitWidth: 18
                            implicitHeight: 18
                            MagnetIcon {
                                anchors.centerIn: parent
                                width: 18
                                height: 18
                                color: magnetButton.checked ? theme.accentForeground : theme.foreground
                                poles: magnetButton.checked ? theme.accent : theme.background
                                opacity: magnetButton.checked ? 1 : 0.55
                            }
                        }
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: backend.magnet ? qsTr("Magnet on: what you draw or move holds on fixtures, pipes and corners (Shift+M; Shift frees it)")
                                                     : qsTr("Magnet off (Shift+M)")
                    }
                    Item { Layout.preferredWidth: 12 }
                    ToolTab { text: qsTr("Open"); onClicked: win.guarded("open") }
                    ToolTab {
                        id: recentButton
                        objectName: "recentButton"
                        text: qsTr("Recent")
                        visible: backend.recentFiles.length > 0
                        onClicked: recentMenu.open()
                        AppMenu {
                            id: recentMenu
                            y: recentButton.height
                            Material.roundedScale: theme.radius
                            Instantiator {
                                model: backend.recentFiles
                                delegate: MenuItem {
                                    required property string modelData
                                    // The file, then where it is, home as ~.
                                    text: modelData.split("/").pop() + "  —  "
                                          + modelData.split("/").slice(0, -1).join("/").replace(/^\/(home|Users)\/[^\/]+/, "~")
                                    onTriggered: win.guarded("open:" + modelData)
                                }
                                onObjectAdded: (index, object) => recentMenu.insertItem(index, object)
                                onObjectRemoved: (index, object) => recentMenu.removeItem(object)
                            }
                            MenuSeparator {}
                            MenuItem { text: qsTr("Clear the list"); onTriggered: backend.forgetRecentFiles() }
                        }
                    }
                    ToolTab { text: qsTr("Save"); onClicked: backend.save() }
                    ToolTab { objectName: "saveAsButton"; text: qsTr("Save as…"); onClicked: backend.saveAs() }
                    ToolTab {
                        id: exportButton
                        text: qsTr("Export")
                        onClicked: exportMenu.open()
                        AppMenu {
                            id: exportMenu
                            y: exportButton.height
                            Material.roundedScale: theme.radius
                            MenuItem { text: qsTr("MVR scene for the console…"); onTriggered: backend.chooseExport("mvr") }
                            MenuItem { text: qsTr("PDF plan…"); onTriggered: backend.chooseExport("pdf") }
                            MenuItem { text: qsTr("PDF, lighting only…"); onTriggered: backend.chooseExport("pdf-lighting") }
                            MenuItem { text: qsTr("PDF, structure, loads and weights…"); onTriggered: backend.chooseExport("pdf-structure") }
                            MenuItem { text: qsTr("Patch list as CSV…"); onTriggered: backend.chooseExport("csv") }
                        }
                    }
                    // The guide, its language, the shortcuts and the version.
                    ToolTab {
                        id: gearButton
                        objectName: "gearButton"
                        text: "⚙"
                        font.pixelSize: 16
                        onClicked: gearMenu.open()
                        AppMenu {
                            id: gearMenu
                            objectName: "gearMenu"
                            y: gearButton.height
                            Material.roundedScale: theme.radius
                            MenuItem { objectName: "gearGuide"; text: qsTr("User guide (F1)"); onTriggered: guide.open() }
                            MenuItem { text: qsTr("Shortcuts (?)"); onTriggered: help.open() }
                            MenuSeparator {}
                            // The accent, from the layers' palette; none follows the Omarchy theme.
                            AppMenu {
                                id: accentMenu
                                objectName: "gearAccent"
                                title: qsTr("Accent color")
                                Item {
                                    implicitWidth: accentSwatches.implicitWidth + 24
                                    implicitHeight: accentSwatches.implicitHeight + accentNote.implicitHeight + 24
                                    Column {
                                        x: 12; y: 8
                                        spacing: 8
                                        ColorSwatches {
                                            id: accentSwatches
                                            objectName: "accentSwatches"
                                            width: 13 * 20 + 12 * 3
                                            current: theme.accentChoice
                                            noneText: qsTr("The theme's accent")
                                            onPicked: (color) => theme.accentChoice = color
                                        }
                                        Label {
                                            id: accentNote
                                            text: theme.accentChoice === "" ? qsTr("Following the Omarchy theme") : qsTr("Crossed out: back to the theme's")
                                            color: win.muted
                                            font.pixelSize: 11
                                        }
                                    }
                                }
                            }
                            MenuSeparator {}
                            MenuItem {
                                objectName: "gearGuideAuto"
                                text: qsTr("Guide in the app's language")
                                checkable: true
                                checked: backend.guideLanguage === ""
                                onTriggered: backend.guideLanguage = ""
                            }
                            MenuItem {
                                objectName: "gearGuideEn"
                                text: "Guide in English"
                                checkable: true
                                checked: backend.guideLanguage === "en"
                                onTriggered: backend.guideLanguage = "en"
                            }
                            MenuItem {
                                objectName: "gearGuideFr"
                                text: "Guide en français"
                                checkable: true
                                checked: backend.guideLanguage === "fr"
                                onTriggered: backend.guideLanguage = "fr"
                            }
                            MenuSeparator {}
                            MenuItem {
                                objectName: "gearVersion"
                                text: qsTr("LXPlot version %1").arg(backend.version)
                                enabled: false
                            }
                        }
                    }
                }
            }
            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: win.line }

            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                LibraryPane {
                    id: libraryPane
                    Layout.preferredWidth: 290
                    Layout.fillHeight: true
                    onPlaceRequested: { win.mode = 0; win.tool = "place" }
                    onShareRequested: shareDialog.open()
                }
                Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: win.line }

                StackLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    currentIndex: win.mode === 4 ? 0 : win.mode

                    Item {
                        id: planPage
                        readonly property bool quad: win.mode === 4
                        // One elevation, all of the page.
                        readonly property bool solo: win.soloElevation
                        // The plan: all of the page, or its top left quarter among the four views.
                        Item {
                            id: topPane
                            visible: !planPage.solo
                            width: planPage.quad ? Math.floor((planPage.width - 1) / 2) : planPage.width
                            height: planPage.quad ? Math.floor((planPage.height - 1) / 2) : planPage.height
                            clip: true
                            // Fitted again when it grows to the whole page or shrinks to a quarter.
                        Connections {
                            target: planPage
                            function onQuadChanged() { fitLater.restart() }
                        }
                            PlanView {
                                id: planView
                                objectName: "planView"
                                anchors.fill: parent
                                plan: backend.plan
                                // Standing a section up: first that drawing alone, then the others without it.
                                underlayFocus: win.tool === "standDrawing" ? (win.standStep === 0 ? "+" : "-") + win.drawingUuid : ""
                                background: win.viewBackground
                                foreground: win.viewInk
                                muted: win.viewMuted
                                accent: theme.accent
                                conflict: win.danger
                                showHanging: backend.showHanging
                                laidFlat: planArea.flat
                                ghostType: win.tool === "place" && planArea.pointerInside ? win.placeType : ""
                                pipeShape: win.tool === "shape" ? win.drawShape : win.tool === "spread" ? "line" : ""
                                ghostAt: planArea.pointerInside ? planView.toPlan(planArea.pointerX, planArea.pointerY) : Qt.point(0, 0)
                                Component.onCompleted: fitLater.start()
                            }
                            // Fits the plan once the window has its real size.
                            Timer { id: fitLater; interval: 50; onTriggered: planView.fit() }
                            Connections {
                                target: plan
                                function onFilePathChanged() { fitLater.restart() }
                                function onDrawingLaid(uuid) { fitLater.restart() }
                            }

                            // A 3D model file dropped on the plan: a model, standing where it is dropped.
                            DropArea {
                                anchors.fill: parent
                                keys: ["text/uri-list"]
                                onEntered: (drag) => drag.accepted = drag.hasUrls && /\.(glb|gltf|obj|stl|dae|3ds|skp)$/i.test(drag.urls[0].toString())
                                onDropped: (drop) => {
                                    const id = backend.importModel(drop.urls[0].toString())
                                    if (id === "") return
                                    const at = planView.toPlan(drop.x, drop.y)
                                    plan.addProp(id, at.x, at.y, 0)
                                    drop.accept()
                                }
                            }
                            MouseArea {
                                id: planArea
                                onContainsMouseChanged: if (containsMouse) win.activeView = "top"
                                objectName: "planArea"
                                anchors.fill: parent
                                hoverEnabled: true
                                acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
                                preventStealing: true
                                cursorShape: win.tool === "select" ? (dragging ? Qt.ClosedHandCursor : Qt.ArrowCursor) : Qt.CrossCursor

                                property bool pointerInside: containsMouse
                                property real pointerX: mouseX
                                property real pointerY: mouseY
                                property bool pipeStarted: false
                                property point pipeFrom
                                property bool dragging: false
                                // A label being dragged off its place: a pipe's name, a fixture's ID or patch.
                                property bool labelDragging: false
                                property bool banding: false
                                property bool panning: false
                                property point pressAt
                                property point pressOrigin
                                property point pressPlan
                                property bool moved: false
                                // Laid flat: where it is pointed at, in the plan as it hangs. Not
                                // while drawing, which goes where things really are.
                                readonly property bool flat: win.topFlat && plan.revision >= 0 && plan.hasTilted() && !win.assembling
                                                             && ["pipe", "tape", "shape", "spread"].indexOf(win.tool) < 0
                                function real(p) { return flat ? plan.unflatten(p.x, p.y) : p }
                                function hitAt(p, tolerance) { return flat ? plan.flatItemAt(p.x, p.y, tolerance) : plan.itemAt(p.x, p.y, tolerance) }

                                // Pipes snap to a 25 cm grid and to straight lines, unless Shift is held.
                                function pipePoint(x, y, free) {
                                    let p = planView.toPlan(x, y)
                                    if (free) return p
                                    // With the magnet, the ends hold on what is near: a fixture, a pipe's end or middle, a corner.
                                    const held = magnetPoint(x, y, free)
                                    if (held !== null) return held
                                    // Shapes on a 5 cm grid; lines and drapes straight unless Shift is held.
                                    const area = win.tool === "shape" && ["rect", "ellipse", "box", "note"].indexOf(win.drawShape) >= 0
                                    p = planView.snapped(p.x, p.y, win.tool === "shape" || win.tool === "spread" ? 50 : 250)
                                    if (pipeStarted && !area) {
                                        if (Math.abs(p.x - pipeFrom.x) > Math.abs(p.y - pipeFrom.y)) p.y = pipeFrom.y
                                        else p.x = pipeFrom.x
                                    }
                                    return p
                                }

                                // The point of something what is drawn holds on, under the pointer, or null.
                                function magnetPoint(x, y, free) {
                                    if (free || !backend.magnet) return null
                                    if (win.tool === "standDrawing") {
                                        const q = planView.toPlan(x, y)
                                        const h = plan.underlayPoint((win.standStep === 0 ? "" : "-") + win.drawingUuid, q.x, q.y,
                                                                     12 * 1000 / planView.pxPerMeter)
                                        return h.x === undefined ? null : Qt.point(h.x, h.y)
                                    }
                                    if (win.tool === "measureDrawing") {
                                        const q = planView.toPlan(x, y)
                                        const h = plan.underlayPoint(win.drawingUuid, q.x, q.y, 12 * 1000 / planView.pxPerMeter)
                                        return h.x === undefined ? null : Qt.point(h.x, h.y)
                                    }
                                    if (["pipe", "tape", "shape", "spread", "drawingZero"].indexOf(win.tool) < 0) return null
                                    const p = planView.toPlan(x, y)
                                    const s = plan.objectSnap(p.x, p.y, 12 * 1000 / planView.pxPerMeter, win.tool === "spread")
                                    return s.x === undefined ? null : Qt.point(s.x, s.y)
                                }
                                function showSnap(x, y, free) {
                                    const s = pointerInside ? magnetPoint(x, y, free) : null
                                    planView.snapShown = s !== null
                                    if (s !== null) planView.snapMark = s
                                }
                                // The truss section under the pointer: on the end of one of the same series
                                // when it is near, else free on a 5 cm grid (Shift: no magnet, no grid).
                                function sectionAt(x, y, free) {
                                    let p = planView.toPlan(x, y)
                                    if (!free) p = planView.snapped(p.x, p.y, 50)
                                    const tolerance = free ? 0 : 30 * 1000 / planView.pxPerMeter
                                    if (win.drawWays > 0)
                                        return plan.cornerSnap(p.x, p.y, win.drawTruss, win.drawCorner, win.drawWays, win.drawAngle, tolerance)
                                    return plan.trussSnap(p.x, p.y, win.drawTruss, win.drawLength, win.drawAngle, tolerance)
                                }
                                function showSection(x, y, free) {
                                    if (!win.assembling || !pointerInside) { planView.pipePreview = false; return }
                                    const s = sectionAt(x, y, free)
                                    planView.pipeTruss = win.drawTruss
                                    planView.pipeFrom = Qt.point(s.x1, s.y1)
                                    planView.pipeTo = Qt.point(s.x2, s.y2)
                                    planView.pipeSnapped = s.snapped === true
                                    planView.pipeCorner = win.drawWays > 0 ? s.corner : 0
                                    planView.pipeWays = win.drawWays
                                    planView.pipePreview = s.x1 !== undefined
                                }
                                onExited: { if (win.assembling) planView.pipePreview = false; planView.snapShown = false }

                                onPressed: (mouse) => {
                                    win.leaveFields() // the arrows and keys go to the plan again, not a field
                                    pressAt = Qt.point(mouse.x, mouse.y)
                                    pressOrigin = pressAt
                                    pressPlan = planView.toPlan(mouse.x, mouse.y)
                                    moved = false
                                    if (mouse.button !== Qt.LeftButton) { panning = true; return }
                                    if (win.tool === "place") {
                                        if (flat) plan.addFixtureFlat(win.placeType, win.placeMode, pressPlan.x, pressPlan.y,
                                                                      win.chordKey(mouse.modifiers))
                                        // Alt: on whichever chord is nearest, the top one too.
                                        else plan.addFixture(win.placeType, win.placeMode, pressPlan.x, pressPlan.y,
                                                             win.chordKey(mouse.modifiers))
                                        return
                                    }
                                    if (win.tool === "hoist") {
                                        const at = real(pressPlan)
                                        if (plan.addHoist(at.x, at.y, 12 * 1000 / planView.pxPerMeter + 300) === "")
                                            backend.say(qsTr("Click on a truss or a pipe to hang a hoist on it"))
                                        return
                                    }
                                    // Truss goes down a section a click, bolted onto what is there.
                                    if (win.assembling) {
                                        const s = sectionAt(mouse.x, mouse.y, mouse.modifiers & Qt.ShiftModifier)
                                        if (s.x1 === undefined) return
                                        if (win.drawWays > 0) {
                                            plan.addTrussCorner(s.x1, s.y1, s.x2, s.y2, win.drawTruss, s.corner, s.ways, s.height)
                                            // Then on with straight sections, off its legs.
                                            win.drawWays = 0
                                        } else {
                                            plan.addTrussSection(s.x1, s.y1, s.x2, s.y2, win.drawTruss, s.pipe, s.end, s.height)
                                            win.drawAngle = s.angle
                                        }
                                        showSection(mouse.x, mouse.y, mouse.modifiers & Qt.ShiftModifier)
                                        return
                                    }
                                    // The plan's 0 on a point of the drawing: the drawing moves under it.
                                    if (win.tool === "drawingZero") {
                                        const held = magnetPoint(mouse.x, mouse.y, mouse.modifiers & Qt.ShiftModifier)
                                        const at = held !== null ? held : pressPlan
                                        plan.setUnderlayZero(win.drawingUuid, at.x, at.y)
                                        win.tool = "select"
                                        planView.snapShown = false
                                        // The view stays on the same part of the drawing.
                                        planView.centerX = planView.centerX - at.x
                                        planView.centerY = planView.centerY - at.y
                                        return
                                    }
                                    // A section stood up in three clicks: its floor point, where it goes, which way it runs.
                                    if (win.tool === "standDrawing") {
                                        const held = magnetPoint(mouse.x, mouse.y, mouse.modifiers & Qt.ShiftModifier)
                                        const at = held !== null ? held : pressPlan
                                        if (win.standStep === 0) {
                                            win.standFrom = at
                                            win.standStep = 1
                                        } else if (win.standStep === 1) {
                                            win.standAt = at
                                            win.standStep = 2
                                            planView.pipeFrom = at
                                            planView.pipeTo = at
                                            planView.pipePreview = true
                                        } else if (Math.hypot(at.x - win.standAt.x, at.y - win.standAt.y) > 50) {
                                            plan.standUnderlay(win.drawingUuid, win.standFrom.x, win.standFrom.y, win.standAt.x, win.standAt.y, at.x, at.y)
                                            planView.pipePreview = false
                                            win.tool = "select"
                                            // Seen from the front and the side, and in 3D.
                                            win.mode = 4
                                        }
                                        planView.snapShown = false
                                        return
                                    }
                                    // A length of the drawing measured in two clicks, then given (measurePanel).
                                    if (win.tool === "measureDrawing") {
                                        if (win.measureStep === 2) return
                                        const held = magnetPoint(mouse.x, mouse.y, mouse.modifiers & Qt.ShiftModifier)
                                        const at = held !== null ? held : pressPlan
                                        if (win.measureStep === 0) {
                                            win.measureFrom = at
                                            win.measureStep = 1
                                            planView.pipeFrom = at
                                            planView.pipeTo = at
                                            planView.pipePreview = true
                                        } else if (Math.hypot(at.x - win.measureFrom.x, at.y - win.measureFrom.y) > 1) {
                                            win.measureTo = at
                                            planView.pipeTo = at
                                            win.measureStep = 2
                                            measureLength.text = ""
                                            measureLength.forceActiveFocus()
                                        }
                                        planView.snapShown = false
                                        return
                                    }
                                    // A line or an outline of the drawing picked: the panel says what it can become.
                                    // Shift adds to what is picked (or takes it out again).
                                    // Pressed where there is nothing: a drag picks all inside its band.
                                    if (win.tool === "drawingPick") {
                                        const tolerance = 8 * 1000 / planView.pxPerMeter
                                        let e = plan.shapeElementAt(pressPlan.x, pressPlan.y, tolerance)
                                        if (e.points === undefined) e = plan.underlayElementAt(pressPlan.x, pressPlan.y, tolerance)
                                        if (e.points === undefined) { banding = true; return }
                                        win.pick(e, mouse.modifiers & Qt.ShiftModifier)
                                        return
                                    }
                                    // A model too, standing there facing the audience (turned in the inspector).
                                    if (win.tool === "shape" && win.drawShape === "prop") {
                                        const at = pipePoint(mouse.x, mouse.y, mouse.modifiers & Qt.ShiftModifier)
                                        plan.addProp(win.propModel, at.x, at.y, 0)
                                        return
                                    }
                                    // A stand goes down with one click, where its tube stands.
                                    if (win.tool === "shape" && win.drawShape === "stand") {
                                        const at = pipePoint(mouse.x, mouse.y, mouse.modifiers & Qt.ShiftModifier)
                                        plan.addStand(at.x, at.y, 2000)
                                        return
                                    }
                                    // Pipes and tapes are drawn the same way: a click at each end.
                                    if (win.tool === "pipe" || win.tool === "tape" || win.tool === "shape" || win.tool === "spread") {
                                        const p = pipePoint(mouse.x, mouse.y, mouse.modifiers & Qt.ShiftModifier)
                                        if (!pipeStarted) {
                                            pipeFrom = p
                                            pipeStarted = true
                                            planView.pipeFrom = p
                                            planView.pipeTo = p
                                            planView.pipePreview = true
                                        } else if (win.tool === "shape" && win.drawShape === "note") {
                                            // A second click on the first writes it there, with no arrow.
                                            const near = Math.hypot(p.x - pipeFrom.x, p.y - pipeFrom.y) <= 100
                                            plan.addShape("note", pipeFrom.x, pipeFrom.y, near ? pipeFrom.x : p.x, near ? pipeFrom.y : p.y)
                                            pipeStarted = false
                                            planView.pipePreview = false
                                            // Then its words, in the inspector.
                                            win.tool = "select"
                                            inspector.editText()
                                        } else {
                                            if (Math.hypot(p.x - pipeFrom.x, p.y - pipeFrom.y) > 100) {
                                                if (win.tool === "spread") plan.spreadSelection(pipeFrom.x, pipeFrom.y, p.x, p.y, "top")
                                                else if (win.tool === "tape") plan.addTape(pipeFrom.x, pipeFrom.y, p.x, p.y)
                                                else if (win.tool === "shape") plan.addShape(win.drawShape, pipeFrom.x, pipeFrom.y, p.x, p.y)
                                                else plan.addPipe(pipeFrom.x, pipeFrom.y, p.x, p.y, -1, "")
                                            }
                                            pipeStarted = false
                                            planView.pipePreview = false
                                            // Shapes come one after another until Esc.
                                            if (win.tool !== "shape") win.tool = "select"
                                        }
                                        return
                                    }
                                    const tolerance = 8 * 1000 / planView.pxPerMeter
                                    const additive = mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)
                                    // Alt picks one thing out of its group.
                                    const alone = (mouse.modifiers & Qt.AltModifier) !== 0
                                    // Labels are picked up first: they are drawn over the rest.
                                    const label = planView.labelAt(mouse.x, mouse.y)
                                    // Shift or Ctrl on a label: its fixture or pipe joins the selection, or leaves it.
                                    if (label.uuid !== undefined && additive) {
                                        plan.select(label.uuid, true, alone)
                                        return
                                    }
                                    if (label.uuid !== undefined) {
                                        if (plan.selection.indexOf(label.uuid) < 0) plan.select(label.uuid, false, true)
                                        plan.beginLabelMove(label.uuid, label.part)
                                        labelDragging = true
                                        return
                                    }
                                    const hit = hitAt(pressPlan, tolerance)
                                    if (hit !== "") {
                                        if (additive) plan.select(hit, true, alone)
                                        else if (alone || plan.selection.indexOf(hit) < 0) plan.select(hit, false, alone)
                                        dragging = plan.selection.indexOf(hit) >= 0
                                    } else {
                                        banding = true
                                        if (!additive) plan.clearSelection()
                                    }
                                }
                                onPositionChanged: (mouse) => {
                                    if (panning) {
                                        planView.panBy(mouse.x - pressAt.x, mouse.y - pressAt.y)
                                        pressAt = Qt.point(mouse.x, mouse.y)
                                        return
                                    }
                                    if (win.assembling) {
                                        showSection(mouse.x, mouse.y, mouse.modifiers & Qt.ShiftModifier)
                                        return
                                    }
                                    showSnap(mouse.x, mouse.y, mouse.modifiers & Qt.ShiftModifier)
                                    if (win.tool === "standDrawing" && win.standStep === 2) {
                                        const held = magnetPoint(mouse.x, mouse.y, mouse.modifiers & Qt.ShiftModifier)
                                        planView.pipeTo = held !== null ? held : planView.toPlan(mouse.x, mouse.y)
                                        return
                                    }
                                    if (win.tool === "measureDrawing" && win.measureStep === 1) {
                                        const held = magnetPoint(mouse.x, mouse.y, mouse.modifiers & Qt.ShiftModifier)
                                        planView.pipeTo = held !== null ? held : planView.toPlan(mouse.x, mouse.y)
                                        return
                                    }
                                    // What a click would pick, lit until one is picked; or the band being drawn.
                                    if (win.tool === "drawingPick" && banding) {
                                        if (!(mouse.buttons & Qt.LeftButton)) return
                                        if (!moved && Math.hypot(mouse.x - pressAt.x, mouse.y - pressAt.y) < 4) return
                                        moved = true
                                        planView.band = Qt.rect(pressAt.x, pressAt.y, mouse.x - pressAt.x, mouse.y - pressAt.y)
                                        return
                                    }
                                    if (win.tool === "drawingPick") {
                                        if (win.picked.points !== undefined) return
                                        const at = planView.toPlan(mouse.x, mouse.y)
                                        let e = plan.shapeElementAt(at.x, at.y, 8 * 1000 / planView.pxPerMeter)
                                        if (e.points === undefined) e = plan.underlayElementAt(at.x, at.y, 8 * 1000 / planView.pxPerMeter)
                                        planView.outline = e.points || []
                                        planView.outlineOpen = e.closed !== true
                                        return
                                    }
                                    if ((win.tool === "pipe" || win.tool === "tape" || win.tool === "shape" || win.tool === "spread") && pipeStarted) {
                                        planView.pipeTo = pipePoint(mouse.x, mouse.y, mouse.modifiers & Qt.ShiftModifier)
                                        return
                                    }
                                    if (!(mouse.buttons & Qt.LeftButton)) return
                                    if (!moved && Math.hypot(mouse.x - pressAt.x, mouse.y - pressAt.y) < 4) return
                                    if (labelDragging) {
                                        moved = true
                                        const lp = planView.toPlan(mouse.x, mouse.y)
                                        const ld = planView.snapped(lp.x - pressPlan.x, lp.y - pressPlan.y, (mouse.modifiers & Qt.ShiftModifier) ? 0 : 50)
                                        plan.moveLabelBy(ld.x, ld.y)
                                        return
                                    }
                                    if (dragging) {
                                        if (!moved) plan.beginMove()
                                        moved = true
                                        const p = planView.toPlan(mouse.x, mouse.y)
                                        // Moves go in 5 cm steps; Shift moves freely. With the magnet,
                                        // what moves holds on what is near it.
                                        const free = (mouse.modifiers & Qt.ShiftModifier) !== 0
                                        let d = planView.snapped(p.x - pressPlan.x, p.y - pressPlan.y, free ? 0 : 50)
                                        planView.snapShown = false
                                        // Laid flat: on the chords as they are laid there.
                                        if (flat) {
                                            plan.moveSelectionFlatBy(pressPlan.x, pressPlan.y, pressPlan.x + d.x, pressPlan.y + d.y,
                                                                     win.chordKey(mouse.modifiers))
                                            return
                                        }
                                        if (backend.magnet && !free) {
                                            const s = plan.moveSnap(d.x, d.y, 12 * 1000 / planView.pxPerMeter)
                                            d = Qt.point(s.dx, s.dy)
                                            if (s.x !== undefined) { planView.snapMark = Qt.point(s.x, s.y); planView.snapShown = true }
                                        }
                                        plan.moveSelectionBy(d.x, d.y)
                                    } else if (banding) {
                                        moved = true
                                        planView.band = Qt.rect(pressAt.x, pressAt.y, mouse.x - pressAt.x, mouse.y - pressAt.y)
                                    }
                                }
                                onReleased: (mouse) => {
                                    // A right click that didn't pan opens the menu, on what is under it.
                                    if (mouse.button === Qt.RightButton && win.tool === "select"
                                            && Math.hypot(mouse.x - pressOrigin.x, mouse.y - pressOrigin.y) < 4) {
                                        const hit = hitAt(pressPlan, 8 * 1000 / planView.pxPerMeter)
                                        if (hit !== "" && plan.selection.indexOf(hit) < 0) plan.select(hit, false)
                                        planMenu.hit = hit
                                        planMenu.at = pressPlan
                                        planMenu.popup()
                                    }
                                    // Let go with Alt held: on whichever chord is nearest.
                                    if (dragging && moved) plan.endMove(win.chordKey(mouse.modifiers))
                                    if (dragging) planView.snapShown = false
                                    if (labelDragging) plan.endLabelMove()
                                    labelDragging = false
                                    if (banding && win.tool === "drawingPick") {
                                        const adding = (mouse.modifiers & Qt.ShiftModifier) !== 0
                                        if (moved) {
                                            const p = planView.toPlan(mouse.x, mouse.y)
                                            const found = plan.shapeElementsIn(pressPlan.x, pressPlan.y, p.x, p.y)
                                                .concat(plan.underlayElementsIn(pressPlan.x, pressPlan.y, p.x, p.y))
                                            win.pickAll(found, adding)
                                            if (found.length === 0) backend.say(qsTr("Nothing of the drawing wholly inside"))
                                        } else {
                                            if (!adding) win.clearPick()
                                            backend.say(qsTr("Nothing of the drawing there"))
                                        }
                                    } else if (banding && moved) {
                                        const p = planView.toPlan(mouse.x, mouse.y)
                                        if (flat) plan.selectInFlat(pressPlan.x, pressPlan.y, p.x, p.y, mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier))
                                        else plan.selectIn(pressPlan.x, pressPlan.y, p.x, p.y, mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier))
                                    }
                                    planView.band = Qt.rect(0, 0, 0, 0)
                                    dragging = false
                                    banding = false
                                    panning = false
                                }
                                // Turning with R held, or Alt (a trackpad stops while a letter is held):
                                // a wheel notch is 15°, a trackpad moves a degree a step; Shift keeps to 15° steps.
                                property bool turned: false
                                property real turnTotal: 0
                                property real turnApplied: 0
                                // Double-click a note to change its words.
                                onDoubleClicked: (mouse) => {
                                    if (win.tool === "select" && plan.selectionInfo.shape === "note") inspector.editText()
                                }
                                onWheel: (wheel) => {
                                    if ((backend.turning || (wheel.modifiers & Qt.AltModifier)) && plan.selection.length > 0) {
                                        if (!turned) { plan.beginTurn(); turned = true; turnTotal = 0 }
                                        const px = Math.abs(wheel.pixelDelta.y) >= Math.abs(wheel.pixelDelta.x) ? wheel.pixelDelta.y : wheel.pixelDelta.x
                                        const ad = Math.abs(wheel.angleDelta.y) >= Math.abs(wheel.angleDelta.x) ? wheel.angleDelta.y : wheel.angleDelta.x
                                        turnTotal += px !== 0 ? px * 0.5 : ad / 8
                                        const step = (wheel.modifiers & Qt.ShiftModifier) ? 15 : 1
                                        turnApplied = Math.round(turnTotal / step) * step
                                        plan.turnBy(turnApplied)
                                        return
                                    }
                                    const dy = wheel.angleDelta.y !== 0 ? wheel.angleDelta.y : wheel.pixelDelta.y * 4
                                    planView.zoomAt(Math.pow(1.0015, dy), wheel.x, wheel.y)
                                }
                            }

                            // The angle while turning, by the pointer.
                            Rectangle {
                                visible: planArea.turned
                                x: planArea.pointerX + 16
                                y: planArea.pointerY + 16
                                width: turnLabel.implicitWidth + 16
                                height: turnLabel.implicitHeight + 8
                                radius: Math.min(4, theme.radius)
                                color: theme.accent
                                Label {
                                    id: turnLabel
                                    anchors.centerIn: parent
                                    color: theme.accentForeground
                                    font.bold: true
                                    text: planArea.turnApplied + "°"
                                }
                            }

                            AppMenu {
                                id: planMenu
                                objectName: "planMenu"
                                property point at
                                property string hit // what was under the click
                                readonly property bool any: plan.selection.length > 0
                                MenuItem { text: qsTr("Copy"); enabled: planMenu.any; onTriggered: plan.copySelection() }
                                MenuItem { text: qsTr("Cut"); enabled: planMenu.any; onTriggered: plan.cutSelection() }
                                MenuItem { text: qsTr("Paste here"); onTriggered: plan.paste(planMenu.at) }
                                MenuItem { text: qsTr("Duplicate"); enabled: planMenu.any; onTriggered: plan.duplicateSelection() }
                                MenuSeparator {}
                                // The fixture clicked, its sub-group or group, or the selection, unpatched.
                                UnpatchMenu {
                                    objectName: "planUnpatchMenu"
                                    uuid: planMenu.hit
                                }
                                // What is under the click (or the lines selected) made into a wall, a door, a pipe…
                                MenuItem {
                                    objectName: "pickItem"
                                    text: qsTr("Pick on the drawing…")
                                    onTriggered: win.pickFromMenu(planMenu.at)
                                }
                                MenuItem { text: qsTr("Spread between two points…"); enabled: (plan.selectionInfo.fixtures || 0) >= 2; onTriggered: win.startSpread() }
                                // The plan's 0 here (on the point of something near it), everything moved with it.
                                MenuItem {
                                    objectName: "originItem"
                                    text: qsTr("Put the 0 here")
                                    onTriggered: win.originAt(planMenu.at)
                                }
                            AppMenu {
                                title: qsTr("Align")
                                enabled: plan.selection.length >= 2
                                MenuItem { text: qsTr("Across (X)"); onTriggered: plan.alignSelection("x") }
                                MenuItem { text: qsTr("Up and down stage (Y)"); onTriggered: plan.alignSelection("y") }
                                MenuItem { text: qsTr("In height (Z)"); onTriggered: plan.alignSelection("z") }
                            }
                            MenuSeparator {}
                            MenuItem { objectName: "groupItem"; text: qsTr("Group"); enabled: plan.selectionInfo.canGroup === true; onTriggered: plan.groupSelection() }
                                MenuItem { text: qsTr("Ungroup"); enabled: plan.selectionInfo.inGroup === true; onTriggered: plan.ungroupSelection() }
                                MenuItem { text: qsTr("Put the labels back"); enabled: plan.selectionInfo.labelsMoved === true; onTriggered: plan.resetLabels() }
                                // Upstage, downstage, stage left and right round the plan, here and in the PDF.
                                MenuItem {
                                    objectName: "directionsItem"
                                    text: qsTr("Stage directions")
                                    checkable: true
                                    checked: plan.revision >= 0 && plan.sheetLabelShown("top", "directions")
                                    onTriggered: plan.setSheetLabelShown("top", "directions", checked)
                                }
                                // A note's or a dimension's text, bigger or smaller.
                                MenuItem {
                                    readonly property bool annotation: plan.selectionInfo.shape === "note" || plan.selectionInfo.shape === "dimension"
                                    visible: annotation
                                    height: visible ? implicitHeight : 0
                                    text: qsTr("Bigger text")
                                    onTriggered: plan.scaleLabel(plan.selection[0], plan.selectionInfo.shape, 1.25)
                                }
                                MenuItem {
                                    visible: plan.selectionInfo.shape === "note" || plan.selectionInfo.shape === "dimension"
                                    height: visible ? implicitHeight : 0
                                    text: qsTr("Smaller text")
                                    onTriggered: plan.scaleLabel(plan.selection[0], plan.selectionInfo.shape, 0.8)
                                }
                                MenuSeparator {}
                                MenuItem { text: qsTr("Delete"); enabled: planMenu.any; onTriggered: plan.deleteSelection() }
                            }

                            // The empty state.
                            Column {
                                anchors.centerIn: parent
                                spacing: 8
                                visible: plan.fixtureCount === 0 && plan.pipeCount === 0 && plan.tapeCount === 0 && plan.drawings.length === 0
                                         && win.tool === "select"
                                Label {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    text: qsTr("An empty stage")
                                    font.pixelSize: 20
                                }
                                Label {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    horizontalAlignment: Text.AlignHCenter
                                    color: win.muted
                                    text: qsTr("Press P to draw a pipe, pick a fixture type on the left and click to hang it,\nor open an MVR scene with Ctrl+O.")
                                }
                            }

                            // What the current tool does, in a corner.
                            Rectangle {
                                visible: win.tool !== "select"
                                anchors.top: parent.top
                                anchors.horizontalCenter: parent.horizontalCenter
                                anchors.topMargin: 12
                                width: toolHint.implicitWidth + 24
                                height: toolHint.implicitHeight + 12
                                radius: Math.min(4, theme.radius)
                                color: theme.accent
                                Label {
                                    id: toolHint
                                    anchors.centerIn: parent
                                    color: theme.accentForeground
                                    text: win.assembling && win.drawWays > 0
                                          ? qsTr("Click to put the corner down · it snaps onto an end and turns toward the pointer · R turns it · Esc to stop")
                                          : win.assembling
                                          ? qsTr("Click to lay a section · it snaps onto the ends of the same truss · R turns it · Shift without the magnet · Esc to stop")
                                          : win.tool === "pipe"
                                          ? (planArea.pipeStarted ? qsTr("Click where the pipe ends · Shift for any angle · Esc to stop")
                                                                  : qsTr("Click where the pipe starts · Esc to stop"))
                                          : win.tool === "shape"
                                          ? (planArea.pipeStarted ? (win.drawShape === "note"
                                                                     ? qsTr("Click where the text goes · Esc to cancel")
                                                                     : win.drawShape === "dimension"
                                                                     ? qsTr("Click where the distance ends · its ends hold on fixtures, pipes and corners · Shift off them · then drag its number aside · Esc to cancel")
                                                                     : ["rect", "ellipse", "box"].indexOf(win.drawShape) >= 0
                                                                     ? qsTr("Click the opposite corner · Shift off the grid · Esc to cancel")
                                                                     : qsTr("Click where it ends · Shift for any angle · Esc to cancel"))
                                                                  : win.drawShape === "stand"
                                                                  ? qsTr("Click where the stand goes · fixtures put on its base stand on its top · Esc to stop")
                                                                  : win.drawShape === "prop"
                                                                  ? qsTr("Click where it stands, facing the audience · on a stage, it stands on its top · turn it in the inspector · Esc to stop")
                                                                  : win.drawShape === "note"
                                                                  ? qsTr("Click what the note points at · click there again for no arrow · Esc to stop")
                                                                  : win.drawShape === "dimension"
                                                                  ? qsTr("Click where the distance starts · it holds on fixtures, pipes and corners · Shift off them · Esc to stop")
                                                                  : win.drawShape === "drape"
                                                                  ? qsTr("Click where the drape starts · drawn along a pipe, it hangs from it · Esc to stop")
                                                                  : qsTr("Click where the shape starts · Esc to stop"))
                                          : win.tool === "hoist"
                                          ? qsTr("Click on a truss where a hoist picks it up · Esc to stop")
                                          : win.tool === "drawingZero"
                                          ? qsTr("Click the point of the drawing that is the plan's 0 · it holds on the drawing's corners · Shift off them · Esc to cancel")
                                          : win.tool === "drawingPick"
                                          ? (win.picked.points === undefined ? qsTr("Click a line or an outline, of the drawing or drawn on the plan · drag round several · Shift adds · Esc to stop")
                                                                             : qsTr("Choose what it becomes in the panel · Shift+click or Shift+drag to add more · Esc to let go"))
                                          : win.tool === "measureDrawing"
                                          ? (win.measureStep === 0 ? qsTr("Click where a length you know starts on the drawing · it holds on its points · Shift off them · Esc to cancel")
                                             : win.measureStep === 1 ? qsTr("Click where that length ends · Esc to cancel")
                                             : qsTr("Type how long it really is · Esc to cancel"))
                                          : win.tool === "standDrawing"
                                          ? (win.standStep === 0 ? qsTr("Click a point of the section on its floor, at something the plan shows too (a wall, the stage's edge) · Esc to cancel")
                                             : win.standStep === 1 ? qsTr("Click where that point is on the plan · Esc to cancel")
                                             : qsTr("Click which way the section's right-hand side runs · Esc to cancel"))
                                          : win.tool === "spread"
                                          ? (planArea.pipeStarted ? qsTr("Click where the last fixture goes · Shift for any angle · Esc to stop")
                                                                  : qsTr("Click where the first fixture goes, on the plan or in the front or side view · Esc to stop"))
                                          : win.tool === "tape"
                                          ? (planArea.pipeStarted ? qsTr("Click where the tape ends · Shift for any angle · Esc to stop")
                                                                  : qsTr("Click where the tape starts, from 0 · Shift to place it freely · Esc to stop"))
                                          : qsTr("Click to hang a %1 · Esc to stop").arg(libraryPane.currentLabel)
                                }
                            }

                            Label {
                                visible: planPage.quad
                                anchors.left: parent.left
                                anchors.top: parent.top
                                anchors.margins: 8
                                text: qsTr("Top")
                                font.pixelSize: 12
                                font.bold: true
                                color: win.activeView === "top" ? theme.accentText : win.viewMuted
                            }
                            // A tilted structure: seen as it hangs, or laid flat as on the ground.
                            Row {
                                objectName: "flatSwitch"
                                visible: plan.revision >= 0 && plan.hasTilted()
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 6
                                spacing: 2
                                Repeater {
                                    model: [{ flat: false, text: qsTr("As it hangs") }, { flat: true, text: qsTr("Laid flat") }]
                                    delegate: Rectangle {
                                        required property var modelData
                                        readonly property bool on: win.topFlat === modelData.flat
                                        width: flatText.implicitWidth + 16
                                        height: 22
                                        radius: 4
                                        color: on ? theme.accent : Qt.rgba(0.5, 0.5, 0.5, 0.18)
                                        Label {
                                            id: flatText
                                            anchors.centerIn: parent
                                            text: modelData.text
                                            font.pixelSize: 11
                                            color: on ? theme.background : win.viewInk
                                        }
                                        MouseArea {
                                            anchors.fill: parent
                                            onClicked: { win.topFlat = modelData.flat; fitLater.restart() }
                                        }
                                    }
                                }
                            }
                        }
                        ElevationPane {
                            id: soloPane
                            objectName: "soloPane"
                            visible: planPage.solo
                            anchors.fill: parent
                            view: win.plotView === "top" ? "front" : win.plotView
                        }
                        // Which shape the Draw tool puts down, over whichever view it is drawn in.
                        Rectangle {
                            id: shapePanel
                            objectName: "shapePanel"
                            visible: win.tool === "shape"
                            z: 10 // over the views laid after it
                            anchors.left: parent.left
                            anchors.bottom: parent.bottom
                            anchors.margins: 12
                            width: shapeColumn.implicitWidth + 20
                            height: shapeColumn.implicitHeight + 20
                            radius: Math.min(6, theme.radius)
                            color: win.panel
                            border.color: win.line
                            MouseArea { anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }
                            ColumnLayout {
                                id: shapeColumn
                                x: 10
                                y: 10
                                spacing: 6
                                Label { text: qsTr("Shape"); font.pixelSize: 11; color: win.muted }
                                Flow {
                                    Layout.preferredWidth: 338
                                    spacing: 4
                                    Repeater {
                                        model: [
                                            { kind: "rect", label: qsTr("Rectangle") },
                                            { kind: "ellipse", label: qsTr("Ellipse") },
                                            { kind: "line", label: qsTr("Line") },
                                            { kind: "arrow", label: qsTr("Arrow") },
                                            { kind: "box", label: qsTr("Box") },
                                            { kind: "drape", label: qsTr("Drape") },
                                            { kind: "stand", label: qsTr("Stand") },
                                            { kind: "prop", label: qsTr("Model") },
                                            { kind: "note", label: qsTr("Note") },
                                            { kind: "dimension", label: qsTr("Dimension") }
                                        ]
                                        Button {
                                            required property var modelData
                                            readonly property bool on: win.drawShape === modelData.kind
                                            objectName: "shape_" + modelData.kind
                                            text: modelData.label
                                            highlighted: on
                                            // Drawn by hand: lit, Material writes it white whatever the accent.
                                            contentItem: Label {
                                                text: parent.text
                                                font: parent.font
                                                horizontalAlignment: Text.AlignHCenter
                                                verticalAlignment: Text.AlignVCenter
                                                color: !parent.enabled ? parent.Material.hintTextColor : parent.highlighted ? theme.accentForeground : parent.Material.foreground
                                            }
                                            flat: !on
                                            focusPolicy: Qt.NoFocus
                                            font.pixelSize: 12
                                            implicitHeight: 32
                                            implicitWidth: 110
                                            topInset: 0
                                            bottomInset: 0
                                            Material.roundedScale: theme.radius
                                            Material.foreground: on ? theme.accentForeground : theme.foreground
                                            onClicked: { win.drawShape = modelData.kind; planArea.pipeStarted = false; planView.pipePreview = false }
                                        }
                                    }
                                }
                                // Which model a click puts down: someone, a musician, furniture.
                                ComboBox {
                                    id: propPicker
                                    objectName: "propPicker"
                                    visible: win.drawShape === "prop"
                                    Layout.preferredWidth: 338
                                    property int known: 0
                                    readonly property var models: { known; return plan.propModels() }
                                    Connections { target: plan; function onPropModelsChanged() { propPicker.known++ } }
                                    model: models.map(m => m.categoryName + " · " + m.name)
                                    currentIndex: Math.max(0, models.findIndex(m => m.id === win.propModel))
                                    Material.roundedScale: theme.radius
                                    font.pixelSize: 12
                                    onActivated: (i) => win.propModel = models[i].id
                                }
                                // A model from a file: SketchUp's, Blender's, a maker's (glTF, OBJ, STL, Collada, 3DS).
                                Button {
                                    objectName: "importModel"
                                    visible: win.drawShape === "prop"
                                    text: qsTr("Import a 3D Model…")
                                    flat: true
                                    implicitHeight: 32
                                    topInset: 0
                                    bottomInset: 0
                                    font.pixelSize: 12
                                    Material.roundedScale: theme.radius
                                    onClicked: backend.chooseModel()
                                }
                                Connections {
                                    target: backend
                                    // The model just imported is the one a click puts down.
                                    function onModelImported(id) { win.propModel = id; win.drawShape = "prop" }
                                }
                            }
                        }

                        // Scaling the drawing: how long the length just measured really is.
                        Rectangle {
                            id: measurePanel
                            objectName: "measurePanel"
                            visible: win.tool === "measureDrawing" && win.measureStep === 2
                            z: 10
                            anchors.left: parent.left
                            anchors.bottom: parent.bottom
                            anchors.margins: 12
                            width: measureColumn.implicitWidth + 20
                            height: measureColumn.implicitHeight + 20
                            radius: Math.min(6, theme.radius)
                            color: win.panel
                            border.color: win.line
                            MouseArea { anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }
                            function apply() {
                                let n = Number.fromLocaleString(Qt.locale(), measureLength.text.trim())
                                if (isNaN(n)) n = parseFloat(measureLength.text.replace(",", "."))
                                if (!(n > 0)) { backend.say(qsTr("Not a length")); return }
                                plan.scaleUnderlay(win.drawingUuid, win.measureFrom.x, win.measureFrom.y, win.measureTo.x, win.measureTo.y, n * 1000)
                                planView.pipePreview = false
                                win.tool = "select"
                            }
                            ColumnLayout {
                                id: measureColumn
                                x: 10
                                y: 10
                                spacing: 6
                                Label {
                                    text: qsTr("Measured on the drawing: %1 m").arg((Math.hypot(win.measureTo.x - win.measureFrom.x, win.measureTo.y - win.measureFrom.y) / 1000)
                                                                                 .toLocaleString(Qt.locale(), 'f', 2))
                                    font.pixelSize: 11
                                    color: win.muted
                                }
                                RowLayout {
                                    spacing: 8
                                    Label { text: qsTr("Really") }
                                    TextField {
                                        id: measureLength
                                        objectName: "measureLength"
                                        Layout.preferredWidth: 90
                                        inputMethodHints: Qt.ImhFormattedNumbersOnly
                                        onAccepted: measurePanel.apply()
                                        Keys.onEscapePressed: { planView.pipePreview = false; win.tool = "select" }
                                    }
                                    Label { text: "m"; color: win.muted }
                                    Button { text: qsTr("Scale"); Material.roundedScale: theme.radius; onClicked: measurePanel.apply() }
                                }
                            }
                        }
                        // What a line or an outline of the drawing becomes: one row a kind, its settings and its button.
                        Rectangle {
                            id: extrudePanel
                            objectName: "pickPanel"
                            visible: win.tool === "drawingPick" || win.tool === "heights"
                            z: 10
                            // With the four views, over the 3D one: the side view stays free to click in.
                            anchors.left: planPage.quad ? undefined : parent.left
                            anchors.right: planPage.quad ? parent.right : undefined
                            anchors.bottom: parent.bottom
                            anchors.margins: 12
                            width: extrudeColumn.implicitWidth + 20
                            height: extrudeColumn.implicitHeight + 20
                            radius: Math.min(6, theme.radius)
                            color: win.panel
                            border.color: win.line
                            MouseArea { anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }
                            readonly property var e: win.picked
                            readonly property var all: win.picks
                            readonly property bool any: all.length > 0
                            readonly property bool closed: all.some(p => p.closed === true)
                            readonly property bool straight: all.some(p => p.straight === true)
                            readonly property bool doors: all.some(p => p.door !== undefined)
                            readonly property bool drapes: all.some(p => p.drape !== undefined || p.straight === true)
                            // Walls run along each: its straight line, or its outline or line as drawn.
                            function wallElements() {
                                let out = []
                                for (const p of all) {
                                    // A door's swing is no wall: one picked with the wall lines would turn the wall's end toward it.
                                    if (p.straight !== true && p.parts === undefined && p.door !== undefined) continue
                                    out = out.concat(p.straight === true ? [{ points: [Qt.point(p.x1, p.y1), Qt.point(p.x2, p.y2)], closed: false }]
                                                     : p.wallParts !== undefined ? p.wallParts
                                                     : p.parts !== undefined ? p.parts : [{ points: p.points, closed: p.closed === true }])
                                }
                                return out
                            }
                            // The shapes drawn on the plan a pick is made of.
                            function sourcesOf(p) { return p.sources !== undefined ? p.sources : p.source !== undefined ? [p.source] : [] }
                            // Each pick that `can` makes something with `make`; those drawn on the plan go, in one undo.
                            function each(can, make, what, alsoUsed) {
                                plan.beginBatch()
                                const used = alsoUsed || []
                                const made = []
                                for (const p of all) {
                                    if (!can(p)) continue
                                    const r = make(p)
                                    if (r !== "" && r !== undefined) { made.push(r); used.push(...sourcesOf(p)) }
                                }
                                if (used.length > 0) plan.removeShapes(used)
                                plan.endBatch()
                                done(made.length > 0 ? "made" : "", what)
                                return made
                            }
                            // Subs over the picks: a block for each group of them that touch, as many side by side as fill it.
                            function subs(what) {
                                plan.beginBatch()
                                const picks = all.map(p => p.points !== undefined ? p.points
                                                    : p.straight === true ? [Qt.point(p.x1, p.y1), Qt.point(p.x2, p.y2)] : [])
                                                 .filter(p => p.length >= 2)
                                const made = plan.addSubsOver(picks, win.subModel, win.subStack)
                                let used = []
                                for (const p of all) used = used.concat(sourcesOf(p))
                                if (made.length > 0 && used.length > 0) plan.removeShapes(used)
                                plan.endBatch()
                                done(made.length > 0 ? "made" : "", what)
                                return made
                            }
                            function walls(role, thick, tall, what) {
                                plan.beginBatch()
                                const made = plan.addWalls(wallElements(), thick, tall, role, win.wallSide)
                                let used = []
                                for (const p of all) used = used.concat(sourcesOf(p))
                                if (made.length > 0 && used.length > 0) plan.removeShapes(used)
                                plan.endBatch()
                                done(made.length > 0 ? "made" : "", what)
                                return made
                            }
                            // What the picks can become, and making it: the buttons here and the inspector's choice.
                            readonly property var kinds: ({
                                volume: qsTr("Volume"), wall: qsTr("Wall"), barrier: qsTr("Crash barrier"), sub: qsTr("Sub"),
                                array: qsTr("Line array"), door: qsTr("Door"), drape: qsTr("Drape"), pipe: qsTr("Pipe") })
                            function canMake(kind) {
                                switch (kind) {
                                case "volume": return closed
                                case "array": case "sub": return any
                                case "wall": case "barrier": return any
                                case "door": return doors
                                case "drape": return drapes
                                case "pipe": return straight
                                }
                                return false
                            }
                            function make(kind) {
                                const what = kinds[kind]
                                switch (kind) {
                                case "volume": return each(p => p.closed === true, p => plan.extrudeOutline(p.points, win.extrudeTall, win.extrudeStage, win.extrudeBase), what)
                                case "wall": return walls("wall", win.wallThick, win.wallTall, what)
                                case "barrier": return walls("barrier", win.barrierDeep, win.barrierTall, what)
                                case "sub": return subs(what)
                                // One line array over all that is picked (a symbol drawn in many lines), not one each.
                                case "array": {
                                    let points = []
                                    for (const p of all) points = points.concat(p.points || [])
                                    let made = 0
                                    const used = []
                                    return each(p => made === 0 && points.length >= 2, p => {
                                        const r = plan.addLineArrayOver(points, win.arrayModel, win.arrayCount, win.arrayTop)
                                        if (r !== "") { ++made; for (const q of all) used.push(...sourcesOf(q)) }
                                        return r
                                    }, what, used)
                                }
                                case "door": return each(p => p.door !== undefined, p => plan.addDoor(p.door.x1, p.door.y1, p.door.x2, p.door.y2, win.doorTall, p.door.flip), what)
                                case "drape": return each(p => p.drape !== undefined || p.straight === true, p => {
                                    const d = p.drape !== undefined ? p.drape : p
                                    return plan.addShape("drape", d.x1, d.y1, d.x2, d.y2)
                                }, what)
                                case "pipe": return each(p => p.straight === true, p => plan.addPipe(p.x1, p.y1, p.x2, p.y2), what)
                                }
                                return []
                            }
                            function showFootprints(role, thick, on) {
                                planView.footprints = on && any ? plan.wallFootprints(wallElements(), thick, role, win.wallSide) : []
                            }
                            property string hoveredWalls: ""
                            onHoveredWallsChanged: showFootprints(hoveredWalls, hoveredWalls === "barrier" ? win.barrierDeep : win.wallThick, hoveredWalls !== "")
                            Connections {
                                target: win
                                function onWallSideChanged() { extrudePanel.showFootprints(extrudePanel.hoveredWalls, extrudePanel.hoveredWalls === "barrier" ? win.barrierDeep : win.wallThick, extrudePanel.hoveredWalls !== "") }
                            }
                            function done(uuid, what) {
                                if (uuid === "" || uuid === undefined) { backend.say(qsTr("Could not make a %1 of it").arg(what)); return }
                                win.clearPick()
                            }
                            // A setting in metres, kept in the window's property `prop`.
                            component Metres: InspectorField {
                                property string prop
                                property bool positive: true
                                Layout.preferredWidth: 96
                                suffix: "m"
                                numeric: true
                                value: (win[prop] / 1000).toLocaleString(Qt.locale(), 'f', 2)
                                onCommitted: (t) => {
                                    let n = Number.fromLocaleString(Qt.locale(), t.trim())
                                    if (isNaN(n)) n = parseFloat(t.replace(",", "."))
                                    if (!isNaN(n) && (n > 0 || (!positive && n >= 0))) win[prop] = Math.round(n * 1000)
                                }
                            }
                            component Make: Button {
                                Layout.preferredWidth: 128
                                Material.roundedScale: theme.radius
                                font.pixelSize: 12
                            }
                            ColumnLayout {
                                id: extrudeColumn
                                x: 10
                                y: 10
                                spacing: 6
                                Label {
                                    font.pixelSize: 11
                                    color: win.muted
                                    readonly property var r: extrudePanel.e.points ? extrudePanel.e.points : []
                                    text: !extrudePanel.any ? qsTr("Click a line or an outline, or drag round several · Shift adds")
                                          : extrudePanel.all.length > 1 ? qsTr("%1 picked · Shift+click for more").arg(extrudePanel.all.length)
                                          : extrudePanel.e.parts !== undefined ? qsTr("Lines made one element")
                                          : extrudePanel.e.straight === true ? qsTr("A straight line, %1 m").arg((Math.hypot(extrudePanel.e.x2 - extrudePanel.e.x1, extrudePanel.e.y2 - extrudePanel.e.y1) / 1000).toLocaleString(Qt.locale(), 'f', 2))
                                          : extrudePanel.e.closed === true ? qsTr("An outline") : qsTr("A line")
                                }
                                // Several picked: one element of them? A door's swing and its leaf, a wave in pieces.
                                RowLayout {
                                    visible: extrudePanel.all.length > 1
                                    spacing: 8
                                    Make {
                                        objectName: "pickJoin"
                                        text: qsTr("Make them one")
                                        onClicked: win.joinPicks()
                                        ToolTip.visible: hovered
                                        ToolTip.delay: 600
                                        ToolTip.text: qsTr("The lines picked as one element: a door's swing and its leaf become one door, cut out of the wall; a wave drawn in pieces one drape")
                                    }
                                    Label {
                                        Layout.preferredWidth: 220
                                        wrapMode: Text.WordWrap
                                        font.pixelSize: 11
                                        color: win.muted
                                        text: qsTr("One element of them, or each its own?")
                                    }
                                }
                                // A volume of its outline: a stage, a riser, a set piece.
                                RowLayout {
                                    visible: !extrudePanel.any || extrudePanel.closed
                                    spacing: 8
                                    Make {
                                        objectName: "pickVolume"
                                        text: qsTr("Volume")
                                        enabled: extrudePanel.closed
                                        onClicked: extrudePanel.make("volume")
                                    }
                                    Metres { objectName: "extrudeBase"; label: qsTr("Underside"); prop: "extrudeBase"; positive: false }
                                    Metres { objectName: "extrudeTall"; label: qsTr("Height"); prop: "extrudeTall" }
                                    CheckBox {
                                        objectName: "extrudeStage"
                                        text: qsTr("Stage")
                                        checked: win.extrudeStage
                                        onToggled: win.extrudeStage = checked
                                        ToolTip.visible: hovered
                                        ToolTip.delay: 600
                                        ToolTip.text: qsTr("A stage: what is put on it stands on its top")
                                    }
                                }
                                // Its underside and its top clicked on a section standing, in the front or side view.
                                Button {
                                    objectName: "extrudeFromSection"
                                    visible: plan.hasStandingDrawing(plan.revision) && win.tool !== "heights" && (!extrudePanel.any || extrudePanel.closed)
                                    flat: true
                                    text: qsTr("Pick the volume's underside and top on the section…")
                                    onClicked: { win.mode = 4; win.tool = "heights" }
                                }
                                Label {
                                    visible: win.tool === "heights"
                                    Layout.preferredWidth: 300
                                    wrapMode: Text.WordWrap
                                    font.pixelSize: 11
                                    color: theme.accentText
                                    text: qsTr("Click its underside, then its top, in the front or side view")
                                }
                                // Which side of the line walls and barriers go, shown dashed while their button is pointed at.
                                RowLayout {
                                    visible: extrudePanel.any
                                    spacing: 8
                                    Label { text: qsTr("Walls go"); font.pixelSize: 11; color: win.muted; Layout.preferredWidth: 128 }
                                    ComboBox {
                                        objectName: "wallSide"
                                        Layout.preferredWidth: 200
                                        model: [qsTr("Outside the line"), qsTr("On the line, centred"), qsTr("Inside the line")]
                                        currentIndex: 1 - win.wallSide
                                        Material.roundedScale: theme.radius
                                        onActivated: (i) => win.wallSide = 1 - i
                                        ToolTip.visible: hovered
                                        ToolTip.delay: 600
                                        ToolTip.text: qsTr("For an outline, or lines that close round a room: outside or inside it. For an open line, one side or the other: point at Wall to see where it goes")
                                    }
                                }
                                RowLayout {
                                    visible: extrudePanel.any
                                    spacing: 8
                                    Make {
                                        objectName: "pickWall"
                                        text: qsTr("Wall")
                                        onHoveredChanged: extrudePanel.hoveredWalls = hovered ? "wall" : ""
                                        onClicked: { extrudePanel.hoveredWalls = ""; extrudePanel.make("wall") }
                                    }
                                    Metres { label: qsTr("Thickness"); prop: "wallThick" }
                                    Metres { label: qsTr("Height"); prop: "wallTall" }
                                }
                                RowLayout {
                                    visible: extrudePanel.any
                                    spacing: 8
                                    Make {
                                        objectName: "pickBarrier"
                                        text: qsTr("Crash barrier")
                                        onHoveredChanged: extrudePanel.hoveredWalls = hovered ? "barrier" : ""
                                        onClicked: { extrudePanel.hoveredWalls = ""; extrudePanel.make("barrier") }
                                    }
                                    Metres { label: qsTr("Depth"); prop: "barrierDeep" }
                                    Metres { label: qsTr("Height"); prop: "barrierTall" }
                                }
                                RowLayout {
                                    visible: extrudePanel.any
                                    spacing: 8
                                    Make {
                                        objectName: "pickSub"
                                        text: qsTr("Subs")
                                        onClicked: extrudePanel.make("sub")
                                        ToolTip.visible: hovered
                                        ToolTip.delay: 600
                                        ToolTip.text: qsTr("A block for each group of picks that touch: as many side by side as fill it, facing the audience; cardioid and the rest in the inspector")
                                    }
                                    ComboBox {
                                        objectName: "pickSubModel"
                                        Layout.preferredWidth: 150
                                        readonly property var models: plan.subModels()
                                        model: models.map(m => m.name)
                                        currentIndex: Math.max(0, models.findIndex(m => m.id === win.subModel))
                                        Material.roundedScale: theme.radius
                                        font.pixelSize: 12
                                        onActivated: (i) => win.subModel = models[i].id
                                    }
                                    Label { text: qsTr("high"); color: win.muted }
                                    SpinBox {
                                        objectName: "pickSubStack"
                                        from: 1
                                        to: 4
                                        value: win.subStack
                                        editable: true
                                        onValueModified: win.subStack = value
                                    }
                                }
                                RowLayout {
                                    visible: extrudePanel.any
                                    spacing: 8
                                    Make {
                                        objectName: "pickArray"
                                        text: qsTr("Line array")
                                        onClicked: extrudePanel.make("array")
                                        ToolTip.visible: hovered
                                        ToolTip.delay: 600
                                        ToolTip.text: qsTr("One for all that is picked (a speaker drawn in many lines): over it, across its longer side, facing the audience; its angles and the rest in the inspector")
                                    }
                                    ComboBox {
                                        objectName: "pickArrayModel"
                                        Layout.preferredWidth: 150
                                        readonly property var models: plan.arrayModels()
                                        model: models.map(m => m.name)
                                        currentIndex: Math.max(0, models.findIndex(m => m.id === win.arrayModel))
                                        Material.roundedScale: theme.radius
                                        font.pixelSize: 12
                                        onActivated: (i) => win.arrayModel = models[i].id
                                    }
                                    SpinBox {
                                        objectName: "pickArrayCount"
                                        from: 1
                                        to: 24
                                        value: win.arrayCount
                                        editable: true
                                        onValueModified: win.arrayCount = value
                                    }
                                    Metres { label: qsTr("Frame's top"); prop: "arrayTop" }
                                }
                                RowLayout {
                                    visible: extrudePanel.doors
                                    spacing: 8
                                    Make {
                                        objectName: "pickDoor"
                                        text: qsTr("Door")
                                        onClicked: extrudePanel.make("door")
                                        ToolTip.visible: hovered
                                        ToolTip.delay: 600
                                        ToolTip.text: qsTr("An opening in the wall it lies in, a lintel left over it; the door's swing on the plan")
                                    }
                                    Metres { label: qsTr("Height"); prop: "doorTall" }
                                }
                                RowLayout {
                                    visible: extrudePanel.drapes
                                    spacing: 8
                                    Make {
                                        objectName: "pickDrape"
                                        text: qsTr("Drape")
                                        onClicked: extrudePanel.make("drape")
                                    }
                                    Label { text: qsTr("hangs from the pipe over it, else 6 m"); font.pixelSize: 11; color: win.muted }
                                }
                                RowLayout {
                                    visible: extrudePanel.straight
                                    spacing: 8
                                    Make {
                                        objectName: "pickPipe"
                                        text: qsTr("Pipe")
                                        onClicked: extrudePanel.make("pipe")
                                    }
                                    Label { text: qsTr("6 m up, as a pipe drawn"); font.pixelSize: 11; color: win.muted }
                                }
                            }
                        }

                        // Drawing: a plain pipe, or truss laid a section at a time.
                        Rectangle {
                            id: drawPanel
                            objectName: "drawPanel"
                            visible: win.tool === "pipe"
                            z: 10 // over the views laid after it
                            anchors.left: parent.left
                            anchors.bottom: parent.bottom
                            anchors.margins: 12
                            width: 340
                            height: drawColumn.implicitHeight + 20
                            radius: Math.min(6, theme.radius)
                            color: win.panel
                            border.color: win.line
                            // Clicks here stay here.
                            MouseArea { anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }
                            ColumnLayout {
                                id: drawColumn
                                x: 10
                                y: 10
                                width: parent.width - 20
                                spacing: 6
                                Label { text: qsTr("Structure"); font.pixelSize: 11; color: win.muted }
                                // The series, narrowed by maker and by shape, one readable row each.
                                Item {
                                    id: trussPicker
                                    objectName: "trussPicker"
                                    Layout.fillWidth: true
                                    implicitHeight: pickerColumn.implicitHeight
                                    property string maker: ""
                                    property string shape: ""
                                    property bool open: false
                                    readonly property var all: plan.trussModels()
                                    readonly property var makers: [...new Set(all.map(m => m.maker))].sort()
                                    readonly property var shapes: ["tube", "ladder", "triangle", "square", "rectangle"]
                                        .filter(k => all.some(m => m.shape === k && (!maker || m.maker === maker)))
                                    readonly property var shown: [{ id: "", label: qsTr("Pipe ø 48"), series: qsTr("Pipe ø 48"), maker: "", detail: "" }]
                                        .concat(all.filter(m => (!maker || m.maker === maker) && (!shape || m.shape === shape)))
                                    function shapeName(k) {
                                        return { tube: qsTr("Tube"), ladder: qsTr("Ladder"), triangle: qsTr("Triangular"),
                                                 square: qsTr("Square"), rectangle: qsTr("Rectangular") }[k]
                                    }
                                    function choose(id) {
                                        win.drawTruss = id
                                        win.drawWays = 0
                                        const lengths = plan.trussLengths(win.drawTruss).map(l => l.length)
                                        // The same length when the series has it, else 3 m, else its longest.
                                        if (lengths.indexOf(win.drawLength) < 0)
                                            win.drawLength = lengths.indexOf(3000) >= 0 ? 3000 : (lengths.length ? lengths[lengths.length - 1] : 0)
                                        planArea.pipeStarted = false
                                        if (!win.assembling) { planView.pipePreview = false; planView.pipeTruss = "" }
                                        open = false
                                    }
                                    readonly property var current: all.find(m => m.id === win.drawTruss) || null
                                    // A shape the new maker does not make lets go.
                                    onShapesChanged: if (shape && shapes.indexOf(shape) < 0) shape = ""
                                    ColumnLayout {
                                        id: pickerColumn
                                        width: parent.width
                                        spacing: 4
                                        // What is drawn now; a click opens the filters and the list.
                                        Rectangle {
                                            objectName: "trussCurrent"
                                            Layout.fillWidth: true
                                            implicitHeight: 46
                                            radius: Math.min(4, theme.radius)
                                            color: currentMouse.containsMouse ? win.line : "transparent"
                                            border.color: win.line
                                            Column {
                                                anchors.verticalCenter: parent.verticalCenter
                                                x: 10
                                                width: parent.width - 40
                                                spacing: 1
                                                Label {
                                                    width: parent.width
                                                    elide: Text.ElideRight
                                                    text: trussPicker.current ? trussPicker.current.label : qsTr("Pipe ø 48")
                                                    font.pixelSize: 13
                                                    font.bold: true
                                                }
                                                Label {
                                                    visible: text !== ""
                                                    width: parent.width
                                                    elide: Text.ElideRight
                                                    text: trussPicker.current ? trussPicker.current.detail : ""
                                                    font.pixelSize: 11
                                                    color: win.muted
                                                }
                                            }
                                            Label {
                                                anchors.right: parent.right
                                                anchors.rightMargin: 12
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: trussPicker.open ? "▴" : "▾"
                                                color: win.muted
                                            }
                                            MouseArea {
                                                id: currentMouse
                                                anchors.fill: parent
                                                hoverEnabled: true
                                                onClicked: trussPicker.open = !trussPicker.open
                                            }
                                        }
                                        Flow {
                                            visible: trussPicker.open
                                            Layout.fillWidth: true
                                            spacing: 4
                                            Repeater {
                                                model: [""].concat(trussPicker.makers)
                                                Button {
                                                    required property var modelData
                                                    readonly property bool on: trussPicker.maker === modelData
                                                    objectName: "maker" + (modelData || "All")
                                                    text: modelData || qsTr("All makers")
                                                    highlighted: on
                                                    // Drawn by hand: lit, Material writes it white whatever the accent.
                                                    contentItem: Label {
                                                        text: parent.text
                                                        font: parent.font
                                                        horizontalAlignment: Text.AlignHCenter
                                                        verticalAlignment: Text.AlignVCenter
                                                        color: !parent.enabled ? parent.Material.hintTextColor : parent.highlighted ? theme.accentForeground : parent.Material.foreground
                                                    }
                                                    flat: !on
                                                    focusPolicy: Qt.NoFocus
                                                    font.pixelSize: 12
                                                    implicitHeight: 30
                                                    leftPadding: 10
                                                    rightPadding: 10
                                                    implicitWidth: Math.max(44, implicitContentWidth + leftPadding + rightPadding)
                                                    topInset: 0
                                                    bottomInset: 0
                                                    Material.roundedScale: theme.radius
                                                    Material.foreground: on ? theme.accentForeground : theme.foreground
                                                    background: Rectangle {
                                                        radius: Math.min(4, theme.radius)
                                                        color: parent.on ? theme.accent : (parent.hovered ? win.line : "transparent")
                                                    }
                                                    onClicked: trussPicker.maker = modelData
                                                }
                                            }
                                        }
                                        Flow {
                                            visible: trussPicker.open
                                            Layout.fillWidth: true
                                            spacing: 4
                                            Repeater {
                                                model: [""].concat(trussPicker.shapes)
                                                Button {
                                                    required property var modelData
                                                    readonly property bool on: trussPicker.shape === modelData
                                                    objectName: "shape" + (modelData || "All")
                                                    text: modelData ? trussPicker.shapeName(modelData) : qsTr("All shapes")
                                                    highlighted: on
                                                    // Drawn by hand: lit, Material writes it white whatever the accent.
                                                    contentItem: Label {
                                                        text: parent.text
                                                        font: parent.font
                                                        horizontalAlignment: Text.AlignHCenter
                                                        verticalAlignment: Text.AlignVCenter
                                                        color: !parent.enabled ? parent.Material.hintTextColor : parent.highlighted ? theme.accentForeground : parent.Material.foreground
                                                    }
                                                    flat: !on
                                                    focusPolicy: Qt.NoFocus
                                                    font.pixelSize: 12
                                                    implicitHeight: 30
                                                    leftPadding: 10
                                                    rightPadding: 10
                                                    implicitWidth: Math.max(44, implicitContentWidth + leftPadding + rightPadding)
                                                    topInset: 0
                                                    bottomInset: 0
                                                    Material.roundedScale: theme.radius
                                                    Material.foreground: on ? theme.accentForeground : theme.foreground
                                                    background: Rectangle {
                                                        radius: Math.min(4, theme.radius)
                                                        color: parent.on ? theme.accent : (parent.hovered ? win.line : "transparent")
                                                    }
                                                    onClicked: trussPicker.shape = modelData
                                                }
                                            }
                                        }
                                        ListView {
                                            id: trussList
                                            objectName: "trussList"
                                            visible: trussPicker.open
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: Math.min(contentHeight, 46 * 4)
                                            clip: true
                                            boundsBehavior: Flickable.StopAtBounds
                                            model: trussPicker.shown
                                            ScrollBar.vertical: ScrollBar { policy: trussList.contentHeight > trussList.height + 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }
                                            delegate: Rectangle {
                                                required property var modelData
                                                readonly property bool on: modelData.id === win.drawTruss
                                                objectName: "truss_" + (modelData.id || "pipe")
                                                width: trussList.width - 10
                                                height: 46
                                                radius: Math.min(4, theme.radius)
                                                color: on ? theme.accent : (rowMouse.containsMouse ? win.line : "transparent")
                                                Column {
                                                    anchors.verticalCenter: parent.verticalCenter
                                                    x: 8
                                                    width: parent.width - 16
                                                    spacing: 1
                                                    Label {
                                                        width: parent.width
                                                        elide: Text.ElideRight
                                                        // The maker only while every maker is listed.
                                                        text: trussPicker.maker || !modelData.maker ? modelData.series : modelData.maker + "  " + modelData.series
                                                        font.pixelSize: 13
                                                        font.bold: true
                                                        color: on ? theme.accentForeground : theme.foreground
                                                    }
                                                    Label {
                                                        visible: text !== ""
                                                        width: parent.width
                                                        elide: Text.ElideRight
                                                        text: modelData.detail
                                                        font.pixelSize: 11
                                                        color: on ? theme.accentForeground : win.muted
                                                    }
                                                }
                                                MouseArea {
                                                    id: rowMouse
                                                    anchors.fill: parent
                                                    hoverEnabled: true
                                                    onClicked: trussPicker.choose(modelData.id)
                                                }
                                            }
                                        }
                                    }
                                }
                                Label {
                                    visible: win.drawTruss !== ""
                                    text: qsTr("Section")
                                    font.pixelSize: 11
                                    color: win.muted
                                }
                                Flow {
                                    visible: win.drawTruss !== ""
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Repeater {
                                        model: plan.trussLengths(win.drawTruss)
                                        Button {
                                            required property var modelData
                                            readonly property bool on: Math.abs(modelData.length - win.drawLength) < 1
                                            objectName: "section" + Math.round(modelData.length)
                                            // "0,742 m", "2,5 m", "3 m"
                                            text: Number(modelData.length / 1000).toLocaleString(Qt.locale(), "f", 3).replace(/0+$/, "").replace(/[.,]$/, "") + " m"
                                            highlighted: on
                                            flat: !on
                                            focusPolicy: Qt.NoFocus
                                            font.pixelSize: 12
                                            implicitHeight: 32
                                            // Whole: as wide as its text, the same padding lit or not.
                                            leftPadding: 10
                                            rightPadding: 10
                                            // Drawn by hand: lit, Material writes it white whatever the accent.
                                            contentItem: Label {
                                                text: parent.text
                                                font: parent.font
                                                horizontalAlignment: Text.AlignHCenter
                                                verticalAlignment: Text.AlignVCenter
                                                color: parent.on ? theme.accentForeground : theme.foreground
                                            }
                                            topInset: 0
                                            bottomInset: 0
                                            Material.roundedScale: theme.radius
                                            Material.foreground: on ? theme.accentForeground : theme.foreground
                                            onClicked: { win.drawLength = modelData.length; win.drawWays = 0 }
                                        }
                                    }
                                }
                                Label {
                                    visible: win.drawTruss !== "" && cornerRepeater.count > 0
                                    text: qsTr("Corner")
                                    font.pixelSize: 11
                                    color: win.muted
                                }
                                Flow {
                                    visible: win.drawTruss !== "" && cornerRepeater.count > 0
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Repeater {
                                        id: cornerRepeater
                                        model: plan.trussCorners(win.drawTruss)
                                        Button {
                                            required property var modelData
                                            readonly property bool on: win.drawWays === modelData.ways && Math.abs(win.drawCorner - modelData.angle) < 0.5
                                            objectName: "corner" + modelData.angle + "x" + modelData.ways
                                            text: modelData.label
                                            highlighted: on
                                            flat: !on
                                            focusPolicy: Qt.NoFocus
                                            font.pixelSize: 12
                                            implicitHeight: 32
                                            // Whole: as wide as its text, the same padding lit or not.
                                            leftPadding: 10
                                            rightPadding: 10
                                            // Drawn by hand: lit, Material writes it white whatever the accent.
                                            contentItem: Label {
                                                text: parent.text
                                                font: parent.font
                                                horizontalAlignment: Text.AlignHCenter
                                                verticalAlignment: Text.AlignVCenter
                                                color: parent.on ? theme.accentForeground : theme.foreground
                                            }
                                            topInset: 0
                                            bottomInset: 0
                                            Material.roundedScale: theme.radius
                                            Material.foreground: on ? theme.accentForeground : theme.foreground
                                            onClicked: { win.drawCorner = modelData.angle; win.drawWays = modelData.ways }
                                        }
                                    }
                                }
                            }
                        }
                        ElevationPane {
                            id: frontPane
                            objectName: "frontPane"
                            visible: planPage.quad
                            view: "front"
                            x: topPane.width + 1
                            width: planPage.width - x
                            height: topPane.height
                        }
                        ElevationPane {
                            id: sidePane
                            objectName: "sidePane"
                            visible: planPage.quad
                            view: "side"
                            y: topPane.height + 1
                            width: topPane.width
                            height: planPage.height - y
                        }
                        // The 3D view of its own, loaded the first time the four views are shown.
                        Item {
                            visible: planPage.quad
                            x: topPane.width + 1
                            y: topPane.height + 1
                            width: planPage.width - x
                            height: planPage.height - y
                            clip: true
                            Loader {
                                id: quadStage
                                objectName: "quadStage"
                                anchors.fill: parent
                                active: planPage.quad || item !== null
                                source: "qrc:/Stage3D.qml"
                                // No beams among the views; its buttons below its name.
                                onLoaded: {
                                    item.showBeams = false
                                    item.topReserve = 22
                                    // Among the paper views, the 3D one on paper too.
                                    item.sketch = Qt.binding(() => win.sketch3d || win.paperView)
                                    item.sketchStrength = Qt.binding(() => win.sketchStrength)
                                    item.sketchMono = Qt.binding(() => win.sketchMono)
                                    item.sketchHand = Qt.binding(() => win.sketchHand)
                                    item.sketchHatch = Qt.binding(() => win.sketchHatch)
                                }
                            }
                            HoverHandler { onHoveredChanged: if (hovered) win.activeView = "3d" }
                            SketchDetail {
                                id: quadSketchDetail
                                objectName: "quadSketchStrength"
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                anchors.margins: 4
                                visible: quadStage.item !== null && quadStage.item.sketch
                                textColor: win.paperView ? win.viewMuted : win.overMuted
                                // Narrower in a small pane, the labels kept whole.
                                sliderWidth: Math.max(40, Math.min(140, parent.width - 8 - labelsWidth))
                            }
                            Label {
                                anchors.left: parent.left
                                anchors.top: parent.top
                                anchors.margins: 8
                                text: qsTr("3D")
                                font.pixelSize: 12
                                font.bold: true
                                color: win.activeView === "3d" ? theme.accent : win.paperView ? win.viewMuted : win.overMuted
                            }
                        }
                        Rectangle { visible: planPage.quad; x: topPane.width; width: 1; height: planPage.height; color: win.line }
                        Rectangle { visible: planPage.quad; y: topPane.height; height: 1; width: planPage.width; color: win.line }
                    }

                    // The patch list, and the plan beside it to see what is patched where.
                    SplitView {
                        id: patchPage
                        objectName: "patchPage"
                        orientation: Qt.Horizontal
                        PatchTable {
                            id: patchTable
                            SplitView.fillWidth: true
                            SplitView.minimumWidth: 420
                        }
                        Item {
                            id: patchPlanPane
                            objectName: "patchPlan"
                            visible: patchTable.planShown
                            SplitView.preferredWidth: Math.round(patchPage.width * 0.38)
                            SplitView.minimumWidth: 240
                            clip: true
                            PlanView {
                                id: patchPlanView
                                objectName: "patchPlanView"
                                anchors.fill: parent
                                plan: backend.plan
                                background: theme.background
                                foreground: theme.foreground
                                muted: win.muted
                                accent: theme.accent
                                conflict: win.danger
                            }
                            // Fitted when it is first seen, and each time the patch tab opens.
                            Timer { id: patchPlanFit; interval: 50; onTriggered: patchPlanView.fit() }
                            Connections {
                                target: win
                                function onModeChanged() { if (win.mode === 1) patchPlanFit.restart() }
                            }
                            onVisibleChanged: if (visible) patchPlanFit.restart()
                            WheelHandler {
                                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                                onWheel: (event) => patchPlanView.zoomAt(Math.pow(1.0015, event.angleDelta.y), point.position.x, point.position.y)
                            }
                            // A click picks the fixture there (its row comes into sight), Ctrl or Shift
                            // adds it; a drag round fixtures picks them all (Ctrl adds them); a right or
                            // middle drag moves around; a double click fits it.
                            MouseArea {
                                objectName: "patchPlanMouse"
                                anchors.fill: parent
                                acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
                                property point last
                                property point pressedAt
                                property bool lasso: false
                                cursorShape: pressed && !lasso ? Qt.ClosedHandCursor : Qt.CrossCursor
                                onPressed: (mouse) => {
                                    last = Qt.point(mouse.x, mouse.y)
                                    pressedAt = last
                                    lasso = mouse.button === Qt.LeftButton
                                }
                                onPositionChanged: (mouse) => {
                                    if (lasso) {
                                        if (Math.hypot(mouse.x - pressedAt.x, mouse.y - pressedAt.y) >= 4)
                                            patchPlanView.band = Qt.rect(pressedAt.x, pressedAt.y, mouse.x - pressedAt.x, mouse.y - pressedAt.y)
                                        return
                                    }
                                    patchPlanView.panBy(mouse.x - last.x, mouse.y - last.y)
                                    last = Qt.point(mouse.x, mouse.y)
                                }
                                onReleased: (mouse) => {
                                    const additive = (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0
                                    const moved = Math.hypot(mouse.x - pressedAt.x, mouse.y - pressedAt.y) >= 4
                                    patchPlanView.band = Qt.rect(0, 0, 0, 0)
                                    if (!lasso)
                                        return
                                    lasso = false
                                    if (moved) {
                                        const a = patchPlanView.toPlan(pressedAt.x, pressedAt.y), b = patchPlanView.toPlan(mouse.x, mouse.y)
                                        plan.selectFixturesIn(a.x, a.y, b.x, b.y, additive)
                                        return
                                    }
                                    const p = patchPlanView.toPlan(mouse.x, mouse.y), q = patchPlanView.toPlan(mouse.x + 8, mouse.y)
                                    const hit = plan.itemAt(p.x, p.y, Math.hypot(q.x - p.x, q.y - p.y))
                                    if (hit !== "") plan.select(hit, additive, true)
                                    else if (!additive) plan.clearSelection()
                                }
                                onCanceled: { lasso = false; patchPlanView.band = Qt.rect(0, 0, 0, 0) }
                                onDoubleClicked: patchPlanView.fit()
                            }
                            Label {
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                anchors.margins: 8
                                elide: Text.ElideRight
                                color: win.muted
                                font.pixelSize: 12
                                text: qsTr("Drag round fixtures to pick them, Ctrl to add · right drag to move · wheel to zoom")
                            }
                            Button {
                                objectName: "patchPlanHide"
                                anchors.top: parent.top
                                anchors.right: parent.right
                                anchors.margins: 6
                                text: qsTr("Hide the plan")
                                flat: true
                                focusPolicy: Qt.NoFocus
                                font.pixelSize: 12
                                implicitHeight: 30
                                topInset: 0
                                bottomInset: 0
                                onClicked: patchTable.planShown = false
                            }
                        }
                    }

                    // Qt Quick 3D starts the GPU pipeline, so the 3D view loads
                    // the first time it is shown and stays loaded after.
                    Item {
                        Loader {
                            id: stageLoader
                            objectName: "stageLoader"
                            anchors.fill: parent
                            active: win.mode === 2 || item !== null
                            source: "qrc:/Stage3D.qml"
                            onLoaded: {
                                item.showBeams = Qt.binding(() => win.showBeams)
                                item.sketch = Qt.binding(() => win.sketch3d)
                                item.sketchStrength = Qt.binding(() => win.sketchStrength)
                                    item.sketchMono = Qt.binding(() => win.sketchMono)
                                    item.sketchHand = Qt.binding(() => win.sketchHand)
                                    item.sketchHatch = Qt.binding(() => win.sketchHatch)
                                item.rightReserve = Qt.binding(() => beamsRow.width + 10)
                                item.aiming = Qt.binding(() => simPanel.aiming && backend.simulator.active)
                            }
                        }
                        Label {
                            anchors.left: parent.left
                            anchors.bottom: parent.bottom
                            anchors.margins: 12
                            color: win.overMuted
                            font.pixelSize: 12
                            text: qsTr("Drag a fixture to move it, Shift to raise it · drag elsewhere to turn · right drag to pan · wheel to zoom · F back to the front")
                        }

                        // The sketch look and the simulator, on or off; under them, the
                        // sketch's strength while it is on.
                        Column {
                            id: beamsRow
                            anchors.top: parent.top
                            anchors.right: parent.right
                            anchors.margins: 10
                            spacing: 2
                            Row {
                                anchors.right: parent.right
                                spacing: 6
                                Repeater {
                                    model: [
                                        { text: qsTr("Sketch"), key: "K", on: win.sketch3d, toggle: () => win.sketch3d = !win.sketch3d },
                                        { text: qsTr("Simulate"), key: "O", on: backend.simulator.active,
                                          toggle: () => backend.simulator.active = !backend.simulator.active }
                                    ]
                                    Button {
                                        required property var modelData
                                        text: modelData.text
                                        checkable: true
                                        checked: modelData.on
                                        highlighted: modelData.on
                                        // Drawn by hand: lit, Material writes it white whatever the accent.
                                        contentItem: Label {
                                            text: parent.text
                                            font: parent.font
                                            horizontalAlignment: Text.AlignHCenter
                                            verticalAlignment: Text.AlignVCenter
                                            color: !parent.enabled ? parent.Material.hintTextColor : parent.highlighted ? theme.accentForeground : parent.Material.foreground
                                        }
                                        flat: !modelData.on
                                        focusPolicy: Qt.NoFocus
                                        font.pixelSize: 12
                                        implicitHeight: 36
                                        topInset: 0
                                        bottomInset: 0
                                        Material.roundedScale: theme.radius
                                        Material.foreground: modelData.on ? theme.accentForeground : win.overInk
                                        ToolTip.visible: hovered
                                        ToolTip.text: modelData.key
                                        ToolTip.delay: 600
                                        onClicked: modelData.toggle()
                                    }
                                }
                            }
                            // The sketch's detail, seen as it will go in the PDF: from
                            // outlines only to every crease.
                            SketchDetail {
                                objectName: "sketchStrength"
                                anchors.right: parent.right
                                visible: win.sketch3d
                                textColor: win.overMuted
                            }
                        }

                        // The programmer, under the buttons, while simulating.
                        Flickable {
                            anchors.top: beamsRow.bottom
                            anchors.right: parent.right
                            anchors.margins: 10
                            width: 300
                            height: Math.min(contentHeight, parent.height - y - 40)
                            visible: backend.simulator.active
                            contentHeight: simPanel.implicitHeight
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds
                            ScrollBar.vertical: ScrollBar {}
                            SimulatorPanel {
                                id: simPanel
                                objectName: "simPanel"
                                width: 300
                                height: implicitHeight
                                Connections {
                                    target: backend.simulator
                                    // Off, no aiming.
                                    function onActiveChanged() {
                                        if (!backend.simulator.active) simPanel.aiming = false
                                    }
                                }
                            }
                        }
                    }

                    // The sheet as it prints, on A3 or A4.
                    Rectangle {
                        color: theme.light ? Qt.darker(theme.background, 1.08) : Qt.darker(theme.background, 1.3)
                        SheetView {
                            id: sheetView
                            objectName: "sheetView"
                            anchors.fill: parent
                            anchors.topMargin: sheetOptions.y + sheetOptions.height + 6
                            visible: !win.sheetOverview
                            clip: true
                            plan: backend.plan
                            onPageChanged: win.sheetMoving = false
                            onVisibleChanged: if (!visible) win.sheetMoving = false
                            // Wheel to zoom, drag to move around, double click to see it whole.
                            WheelHandler {
                                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                                onWheel: (event) => {
                                    // On the 3D page the wheel brings its camera nearer or farther.
                                    if (sheetView.kind === "3d") {
                                        if (!sketchWheel.running) plan.beginSketchMove()
                                        sketchWheel.restart()
                                        sheetView.zoomSketch(Math.pow(0.999, event.angleDelta.y))
                                        return
                                    }
                                    sheetView.zoomAt(Math.pow(1.0015, event.angleDelta.y), point.position.x, point.position.y)
                                }
                            }
                            // A burst of wheel steps is one undo.
                            Timer { id: sketchWheel; interval: 400; onTriggered: plan.endSketchMove() }
                            // A label on the plan's page is picked up and moved where it reads
                            // best on paper (the sheet keeps its own places for them); anywhere
                            // else, dragging moves around the sheet.
                            MouseArea {
                                id: sheetMouse
                                objectName: "sheetMouse"
                                anchors.fill: parent
                                hoverEnabled: true
                                property bool labelDragging: false
                                property bool blockDragging: false
                                property bool blockResizing: false
                                property string blockHandle: "" // the title block's handle being dragged
                                property bool drawingMoving: false
                                // A report column taken by its heading, and where it would go.
                                property string columnKey: ""
                                property int columnSlot: -1
                                property bool picked: false
                                property point pressedAt
                                // Zoom to an area: the band dragged out, in this view's pixels.
                                property bool framing: false
                                property rect frameBand: Qt.rect(0, 0, 0, 0)
                                property bool turning: false
                                property point last
                                property point pressPlan
                                property bool onPlan: false // the label dragged is a note's or a dimension's
                                // This page's own notes: one being put down (from where its text goes
                                // to what it points at), or one dragged by its text or its arrow's tip.
                                property bool noting: false
                                property point noteEnd
                                property string noteId: ""
                                property string notePart: ""
                                // A picture of the page dragged by its middle, or by its corner to resize it.
                                property string imageId: ""
                                property bool imageResizing: false
                                property point imageGrab // where it was taken, mm from its top left
                                readonly property var hoverImage: containsMouse && plan.revision >= 0 && !win.sheetOverview
                                                                  ? sheetView.imageAt(mouseX, mouseY) : ({})
                                acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
                                cursorShape: imageResizing || hoverImage.part === "corner" ? Qt.SizeFDiagCursor
                                           : imageId !== "" ? Qt.ClosedHandCursor
                                           : hoverImage.part === "body" ? Qt.OpenHandCursor
                                           : turning ? Qt.ClosedHandCursor : sheetView.kind === "3d" ? Qt.OpenHandCursor
                                           : (blockResizing ? blockHandle : sheetView.drawing && containsMouse && plan.revision >= 0
                                                               ? sheetView.blockHandleAt(mouseX, mouseY) : "") === "side" ? Qt.SizeHorCursor
                                           : (blockResizing ? blockHandle : sheetView.drawing && containsMouse && plan.revision >= 0
                                                               ? sheetView.blockHandleAt(mouseX, mouseY) : "") === "end" ? Qt.SizeVerCursor
                                           : (blockResizing ? blockHandle : sheetView.drawing && containsMouse && plan.revision >= 0
                                                               ? sheetView.blockHandleAt(mouseX, mouseY) : "") === "corner" ? Qt.SizeFDiagCursor
                                           : labelDragging || blockDragging || columnKey !== "" ? Qt.ClosedHandCursor
                                           : drawingMoving || (win.sheetMoving && sheetView.drawing && containsMouse && plan.revision >= 0
                                                               && sheetView.drawingAt(mouseX, mouseY)) ? Qt.SizeAllCursor
                                           : (sheetView.kind === "report" && containsMouse && plan.revision >= 0
                                              && sheetView.reportColumnAt(mouseX, mouseY) !== "") ? Qt.OpenHandCursor
                                           : (sheetView.drawing && containsMouse && plan.revision >= 0 && sheetView.blockAt(mouseX, mouseY))
                                             ? Qt.OpenHandCursor
                                           : noteTool.checked && sheetView.drawing ? Qt.CrossCursor
                                           : noteId !== "" ? Qt.ClosedHandCursor
                                           : (sheetView.drawing && containsMouse && plan.revision >= 0 && sheetView.noteAt(mouseX, mouseY).id !== undefined)
                                             ? Qt.OpenHandCursor
                                           : (sheetView.drawing && containsMouse && sheetView.labelAt(mouseX, mouseY).uuid !== undefined)
                                             ? Qt.OpenHandCursor : Qt.ArrowCursor
                                onPressed: (mouse) => {
                                    win.leaveFields() // the arrows and keys go to the plan again, not a field
                                    last = Qt.point(mouse.x, mouse.y)
                                    // A picture put on the page lies over all of it: it comes first.
                                    const image = sheetView.imageAt(mouse.x, mouse.y)
                                    if (image.id !== undefined) {
                                        if (mouse.button === Qt.RightButton) {
                                            pageImageMenu.id = image.id
                                            pageImageMenu.popup()
                                            return
                                        }
                                        if (mouse.button === Qt.LeftButton) {
                                            const r = plan.pageImage(image.id).rect
                                            const p = sheetView.toPage(mouse.x, mouse.y)
                                            imageId = image.id
                                            imageResizing = image.part === "corner"
                                            imageGrab = Qt.point(p.x - r.x, p.y - r.y)
                                            plan.beginBlockMove()
                                            return
                                        }
                                    }
                                    // A right click on a label: its size on the sheet.
                                    if (sheetView.drawing && mouse.button === Qt.RightButton) {
                                        const note = sheetView.noteAt(mouse.x, mouse.y)
                                        if (note.id !== undefined) {
                                            sheetNoteMenu.id = note.id
                                            sheetNoteMenu.popup()
                                            return
                                        }
                                        const hit = sheetView.labelAt(mouse.x, mouse.y)
                                        if (hit.uuid !== undefined) {
                                            if (plan.selection.indexOf(hit.uuid) < 0) plan.select(hit.uuid, false, true)
                                            labelMenu.uuid = hit.uuid
                                            labelMenu.part = hit.part
                                            labelMenu.popup()
                                        } else {
                                            // A legend entry: up or down the list.
                                            const key = sheetView.legendAt(mouse.x, mouse.y)
                                            if (key !== "") {
                                                legendMenu.key = key
                                                legendMenu.popup()
                                            } else {
                                                // What is drawn there: left off this page.
                                                const item = sheetView.itemAt(mouse.x, mouse.y)
                                                if (item !== "") {
                                                    if (plan.selection.indexOf(item) < 0) plan.select(item, false, false)
                                                    pageItemMenu.uuid = item
                                                    pageItemMenu.popup()
                                                }
                                            }
                                        }
                                        return
                                    }
                                    // The 3D page: drag to turn round the rig, right drag (or Shift) to move it across.
                                    if (sheetView.kind === "3d") {
                                        plan.beginSketchMove()
                                        turning = true
                                        return
                                    }
                                    pressedAt = Qt.point(mouse.x, mouse.y)
                                    // A report column's heading: dragged across to put it elsewhere.
                                    if (sheetView.kind === "report" && mouse.button === Qt.LeftButton) {
                                        columnKey = sheetView.reportColumnAt(mouse.x, mouse.y)
                                        if (columnKey !== "") {
                                            columnSlot = -1
                                            return
                                        }
                                    }
                                    if (sheetView.drawing && noteTool.checked && mouse.button === Qt.LeftButton) {
                                        noting = true
                                        noteEnd = pressedAt
                                        return
                                    }
                                    // A note of this page: moved by its text, or its arrow by its tip.
                                    if (sheetView.drawing && mouse.button === Qt.LeftButton) {
                                        const note = sheetView.noteAt(mouse.x, mouse.y)
                                        if (note.id !== undefined) {
                                            noteId = note.id
                                            notePart = note.part
                                            const n = plan.sheetNote(note.id)
                                            const p = sheetView.toPlan(mouse.x, mouse.y)
                                            const at = note.part === "tip" ? n.tip : n.at
                                            pressPlan = Qt.point(p.x - at.x, p.y - at.y) // where it was taken, from its point
                                            plan.beginBlockMove()
                                            return
                                        }
                                    }
                                    if (sheetView.drawing && zoomArea.checked && mouse.button === Qt.LeftButton) {
                                        framing = true
                                        frameBand = Qt.rect(mouse.x, mouse.y, 0, 0)
                                        return
                                    }
                                    // The title block's edges: its side for its width, its end for its
                                    // height, the corner between them for all of it, text too.
                                    if (sheetView.drawing && mouse.button === Qt.LeftButton && sheetView.blockHandleAt(mouse.x, mouse.y) !== "") {
                                        blockHandle = sheetView.blockHandleAt(mouse.x, mouse.y)
                                        plan.beginBlockMove()
                                        blockResizing = true
                                        return
                                    }
                                    // The title block on the plan: dragged where it is out of the way.
                                    if (sheetView.drawing && mouse.button === Qt.LeftButton && sheetView.blockAt(mouse.x, mouse.y)) {
                                        plan.beginBlockMove()
                                        blockDragging = true
                                        return
                                    }
                                    // Moving the drawing: dragged inside its frame.
                                    if (win.sheetMoving && sheetView.drawing && mouse.button === Qt.LeftButton
                                            && sheetView.drawingAt(mouse.x, mouse.y)) {
                                        plan.beginSheetMove()
                                        drawingMoving = true
                                        return
                                    }
                                    const label = sheetView.labelAt(mouse.x, mouse.y)
                                    const additive = (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0
                                    if (label.uuid !== undefined && additive) {
                                        plan.select(label.uuid, true, (mouse.modifiers & Qt.AltModifier) !== 0)
                                        picked = true
                                        return
                                    }
                                    if (label.uuid !== undefined) {
                                        if (plan.selection.indexOf(label.uuid) < 0) plan.select(label.uuid, false, true)
                                        // A note or a dimension is where it is on the plan, so it moves in the plan's mm.
                                        onPlan = label.part === "note" || label.part === "dimension"
                                        pressPlan = onPlan ? sheetView.toPlan(mouse.x, mouse.y) : sheetView.toPaper(mouse.x, mouse.y)
                                        if (onPlan) plan.beginLabelMove(label.uuid, label.part)
                                        else plan.beginLabelMove(label.uuid, label.part, true, sheetView.kind)
                                        labelDragging = true
                                    }
                                }
                                onPositionChanged: (mouse) => {
                                    if (!pressed) return
                                    if (turning) {
                                        if ((mouse.buttons & (Qt.RightButton | Qt.MiddleButton)) || (mouse.modifiers & Qt.ShiftModifier))
                                            sheetView.panSketch(mouse.x - last.x, mouse.y - last.y)
                                        else
                                            sheetView.orbitSketch(mouse.x - last.x, mouse.y - last.y)
                                        last = Qt.point(mouse.x, mouse.y)
                                        return
                                    }
                                    if (imageId !== "") {
                                        const p = sheetView.toPage(mouse.x, mouse.y)
                                        const r = plan.pageImage(imageId).rect
                                        if (imageResizing) {
                                            // The corner follows the pointer, the proportions kept:
                                            // whichever of its width or height asks for more.
                                            const w = Math.max(p.x - r.x, (p.y - r.y) * r.width / r.height)
                                            plan.resizePageImage(imageId, Math.round(w * 2) / 2)
                                        } else {
                                            plan.movePageImage(imageId, Math.round((p.x - imageGrab.x) * 2) / 2,
                                                               Math.round((p.y - imageGrab.y) * 2) / 2)
                                        }
                                        return
                                    }
                                    if (noting) {
                                        noteEnd = Qt.point(mouse.x, mouse.y)
                                        return
                                    }
                                    if (noteId !== "") {
                                        const p = sheetView.toPlan(mouse.x, mouse.y)
                                        plan.moveSheetNote(noteId, notePart, p.x - pressPlan.x, p.y - pressPlan.y)
                                        return
                                    }
                                    if (framing) {
                                        frameBand = Qt.rect(Math.min(pressedAt.x, mouse.x), Math.min(pressedAt.y, mouse.y),
                                                            Math.abs(mouse.x - pressedAt.x), Math.abs(mouse.y - pressedAt.y))
                                        return
                                    }
                                    if (columnKey !== "") {
                                        if (Math.abs(mouse.x - pressedAt.x) > 4 || columnSlot >= 0)
                                            columnSlot = sheetView.reportSlotAt(mouse.x)
                                        return
                                    }
                                    if (blockResizing) {
                                        sheetView.resizeBlockBy(blockHandle, mouse.x, mouse.y)
                                        return
                                    }
                                    if (drawingMoving) {
                                        sheetView.moveDrawingBy(mouse.x - last.x, mouse.y - last.y)
                                        last = Qt.point(mouse.x, mouse.y)
                                        return
                                    }
                                    if (blockDragging) {
                                        sheetView.moveBlockBy(mouse.x - last.x, mouse.y - last.y)
                                        last = Qt.point(mouse.x, mouse.y)
                                        return
                                    }
                                    if (labelDragging) {
                                        const p = onPlan ? sheetView.toPlan(mouse.x, mouse.y) : sheetView.toPaper(mouse.x, mouse.y)
                                        plan.moveLabelBy(p.x - pressPlan.x, p.y - pressPlan.y)
                                        return
                                    }
                                    sheetView.panBy(mouse.x - last.x, mouse.y - last.y)
                                    last = Qt.point(mouse.x, mouse.y)
                                }
                                onReleased: (mouse) => {
                                    if (imageId !== "") {
                                        plan.endBlockMove()
                                        imageId = ""
                                        imageResizing = false
                                        return
                                    }
                                    if (noting) {
                                        noting = false
                                        // Its text where the press was; dragged: an arrow to where it ended.
                                        const at = sheetView.toPlan(pressedAt.x, pressedAt.y)
                                        const dragged = Math.hypot(mouse.x - pressedAt.x, mouse.y - pressedAt.y) > 8
                                        const tip = dragged ? sheetView.toPlan(mouse.x, mouse.y) : at
                                        sheetNoteDialog.create(sheetView.kind, at, tip)
                                        return
                                    }
                                    if (noteId !== "") {
                                        plan.endBlockMove()
                                        noteId = ""
                                        return
                                    }
                                    if (columnKey !== "") {
                                        if (columnSlot >= 0) plan.moveReportColumn(columnKey, columnSlot)
                                        columnKey = ""
                                        columnSlot = -1
                                        return
                                    }
                                    if (framing) {
                                        framing = false
                                        if (frameBand.width > 8 && frameBand.height > 8) {
                                            const a = sheetView.toPlan(frameBand.x, frameBand.y)
                                            const b = sheetView.toPlan(frameBand.x + frameBand.width, frameBand.y + frameBand.height)
                                            plan.setSheetArea(a.x, a.y, b.x, b.y, sheetView.kind)
                                            zoomArea.checked = false
                                        }
                                        frameBand = Qt.rect(0, 0, 0, 0)
                                        return
                                    }
                                    if (labelDragging) plan.endLabelMove()
                                    if (turning) plan.endSketchMove()
                                    if (blockDragging || blockResizing) {
                                        plan.endBlockMove()
                                        blockDragging = false
                                        blockResizing = false
                                        return
                                    }
                                    if (drawingMoving) {
                                        plan.endSheetMove()
                                        drawingMoving = false
                                        return
                                    }
                                    // A click (not a drag) on the plan's page: the fixture or pipe under it, or nothing.
                                    if (!labelDragging && !turning && !picked && sheetView.view === "top" && mouse.button === Qt.LeftButton
                                            && Math.hypot(mouse.x - pressedAt.x, mouse.y - pressedAt.y) < 4) {
                                        const p = sheetView.toPlan(mouse.x, mouse.y), q = sheetView.toPlan(mouse.x + 8, mouse.y)
                                        const hit = plan.itemAt(p.x, p.y, Math.hypot(q.x - p.x, q.y - p.y))
                                        const additive = (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0
                                        if (hit !== "") plan.select(hit, additive, (mouse.modifiers & Qt.AltModifier) !== 0)
                                        else if (!additive) plan.clearSelection()
                                    }
                                    labelDragging = false
                                    turning = false
                                    picked = false
                                }
                                onDoubleClicked: (mouse) => {
                                    // On a note of the page: its text.
                                    const note = sheetView.drawing ? sheetView.noteAt(mouse.x, mouse.y) : ({})
                                    if (note.id !== undefined) {
                                        sheetNoteDialog.edit(note.id)
                                        return
                                    }
                                    // On the title block's edge: back to its usual size.
                                    if (sheetView.drawing && sheetView.blockEdgeAt(mouse.x, mouse.y)) plan.resetBlockSize(sheetView.kind)
                                    // In the drawing's frame: moving the drawing in it, on or off.
                                    else if (sheetView.drawing && sheetView.drawingAt(mouse.x, mouse.y) && !sheetView.blockAt(mouse.x, mouse.y))
                                        win.sheetMoving = !win.sheetMoving
                                    else if (sheetView.kind !== "3d") sheetView.reset()
                                }
                            }
                            // The report column being moved, and where it would go.
                            Rectangle {
                                readonly property rect r: sheetMouse.columnSlot >= 0 ? sheetView.reportColumnRect(sheetMouse.columnKey)
                                                                                     : Qt.rect(0, 0, 0, 0)
                                visible: sheetMouse.columnSlot >= 0
                                x: r.x; y: r.y; width: r.width; height: r.height
                                color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.18)
                            }
                            Rectangle {
                                readonly property rect r: sheetMouse.columnSlot >= 0 ? sheetView.reportSlotRect(sheetMouse.columnSlot)
                                                                                     : Qt.rect(0, 0, 0, 0)
                                visible: sheetMouse.columnSlot >= 0
                                x: r.x; y: r.y - 4; width: r.width; height: r.height + 8
                                color: theme.accent
                            }
                            // A note being put down: from its text to what it points at.
                            Rectangle {
                                readonly property real dx: sheetMouse.noteEnd.x - sheetMouse.pressedAt.x
                                readonly property real dy: sheetMouse.noteEnd.y - sheetMouse.pressedAt.y
                                visible: sheetMouse.noting
                                x: sheetMouse.pressedAt.x
                                y: sheetMouse.pressedAt.y - height / 2
                                width: Math.hypot(dx, dy)
                                height: 1.5
                                color: theme.accent
                                transformOrigin: Item.Left
                                rotation: Math.atan2(dy, dx) * 180 / Math.PI
                            }
                            // The area being dragged out to zoom to.
                            Rectangle {
                                visible: sheetMouse.framing
                                x: sheetMouse.frameBand.x
                                y: sheetMouse.frameBand.y
                                width: sheetMouse.frameBand.width
                                height: sheetMouse.frameBand.height
                                color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.12)
                                border.color: theme.accent
                                border.width: 1
                            }
                            // The picture under the pointer (or being moved): its frame and its corner's grip.
                            Item {
                                readonly property string id: sheetMouse.imageId !== "" ? sheetMouse.imageId : (sheetMouse.hoverImage.id || "")
                                readonly property rect r: id !== "" && plan.revision >= 0 ? sheetView.imageRect(id) : Qt.rect(0, 0, 0, 0)
                                visible: id !== "" && r.width > 0
                                x: r.x; y: r.y; width: r.width; height: r.height
                                Rectangle {
                                    anchors.fill: parent
                                    color: "transparent"
                                    border.color: theme.accent
                                    border.width: 1
                                }
                                Rectangle {
                                    width: 9; height: 9
                                    x: parent.width - 5; y: parent.height - 5
                                    color: theme.accent
                                }
                            }
                            // A picture of the page: over or under the others, or out.
                            AppMenu {
                                id: pageImageMenu
                                objectName: "pageImageMenu"
                                property string id
                                Material.roundedScale: theme.radius
                                MenuItem { text: qsTr("Bring to the front"); onTriggered: plan.stackPageImage(pageImageMenu.id, true) }
                                MenuItem { text: qsTr("Send to the back"); onTriggered: plan.stackPageImage(pageImageMenu.id, false) }
                                MenuSeparator {}
                                MenuItem { objectName: "pageImageDelete"; text: qsTr("Delete the picture"); onTriggered: plan.removePageImage(pageImageMenu.id) }
                            }
                            // A picture dropped on the page goes where it was dropped.
                            DropArea {
                                anchors.fill: parent
                                keys: ["text/uri-list"]
                                onDropped: (drop) => {
                                    if (!drop.hasUrls) return
                                    const data = backend.imageFromFile(drop.urls[0].toString())
                                    if (data === "") return
                                    const p = sheetView.toPage(drop.x, drop.y)
                                    plan.addPageImage(sheetView.kind, sheetView.reportIndex, data, p.x, p.y)
                                    drop.accept()
                                }
                            }
                            // A note of the page: its text, its size, or out.
                            AppMenu {
                                id: sheetNoteMenu
                                objectName: "sheetNoteMenu"
                                property string id
                                Material.roundedScale: theme.radius
                                MenuItem { text: qsTr("Edit its text…"); onTriggered: sheetNoteDialog.edit(sheetNoteMenu.id) }
                                MenuItem { text: qsTr("Bigger text"); onTriggered: plan.scaleSheetNote(sheetNoteMenu.id, 1.25) }
                                MenuItem { text: qsTr("Smaller text"); onTriggered: plan.scaleSheetNote(sheetNoteMenu.id, 0.8) }
                                MenuItem { text: qsTr("Usual size"); onTriggered: plan.scaleSheetNote(sheetNoteMenu.id, 0) }
                                MenuSeparator {}
                                MenuItem { objectName: "sheetNoteDelete"; text: qsTr("Delete the note"); onTriggered: plan.removeSheetNote(sheetNoteMenu.id) }
                            }
                            AppMenu {
                                id: legendMenu
                                objectName: "legendMenu"
                                property string key
                                MenuItem { text: qsTr("Move up"); onTriggered: plan.moveLegendEntry(legendMenu.key, -1) }
                                MenuItem { text: qsTr("Move down"); onTriggered: plan.moveLegendEntry(legendMenu.key, 1) }
                                MenuSeparator {}
                                MenuItem { objectName: "legendEdit"; text: qsTr("Edit its text…"); onTriggered: legendDialog.edit(legendMenu.key) }
                                MenuSeparator {}
                                MenuItem { objectName: "legendTurnLeft"; text: qsTr("Turn the symbol a quarter left"); onTriggered: plan.turnLegendSymbol(legendMenu.key, 90) }
                                MenuItem { objectName: "legendTurnRight"; text: qsTr("Turn the symbol a quarter right"); onTriggered: plan.turnLegendSymbol(legendMenu.key, -90) }
                                MenuItem { objectName: "legendTurn45"; text: qsTr("Turn the symbol 45°"); onTriggered: plan.turnLegendSymbol(legendMenu.key, -45) }
                                MenuItem {
                                    objectName: "legendUpright"
                                    text: qsTr("Symbol upright again")
                                    enabled: plan.revision >= 0 && plan.legendRotation(legendMenu.key) !== 0
                                    onTriggered: plan.resetLegendRotation(legendMenu.key)
                                }
                            }
                            // Something drawn on a drawing page: left off that page only.
                            AppMenu {
                                id: pageItemMenu
                                objectName: "pageItemMenu"
                                property string uuid
                                Material.roundedScale: theme.radius
                                MenuItem {
                                    objectName: "pageHideItem"
                                    text: plan.selection.length > 1 ? qsTr("Hide the selection on this page") : qsTr("Hide on this page")
                                    onTriggered: plan.hideOnPage(sheetView.kind, plan.selection.length > 0 ? plan.selection : [pageItemMenu.uuid])
                                }
                                MenuItem {
                                    text: qsTr("Show everything on this page again")
                                    enabled: plan.revision >= 0 && plan.pageHiddenCount(sheetView.kind) > 0
                                    onTriggered: plan.showAllOnPage(sheetView.kind)
                                }
                            }
                            // A label's size on the sheet (with the same label of the rest of the selection).
                            AppMenu {
                                id: labelMenu
                                objectName: "labelMenu"
                                property string uuid
                                property string part
                                MenuItem { text: qsTr("Bigger text"); onTriggered: plan.scaleLabel(labelMenu.uuid, labelMenu.part, 1.25) }
                                MenuItem { text: qsTr("Smaller text"); onTriggered: plan.scaleLabel(labelMenu.uuid, labelMenu.part, 0.8) }
                                MenuItem { text: qsTr("Usual size"); onTriggered: plan.scaleLabel(labelMenu.uuid, labelMenu.part, 0) }
                            }
                        }
                        // Every page small, in the PDF's order: dragged elsewhere, taken
                        // out with its ×, opened with a click. A report's pages go together.
                        GridView {
                            id: pageGrid
                            objectName: "pageGrid"
                            visible: win.sheetOverview
                            anchors.fill: sheetView
                            anchors.margins: 12
                            clip: true
                            cellWidth: 236
                            // A3 and A4 alike, landscape: √2 across one down, and its name under it.
                            cellHeight: Math.round((cellWidth - 20) / Math.SQRT2) + 42
                            model: sheetView.pages
                            ScrollBar.vertical: ScrollBar {}
                            // The page dragged, the one it would take the place of, and where the pointer is (in the content).
                            property int dropAt: -1
                            property int dragging: -1
                            property point dragPoint
                            function name(kind, nth, of) {
                                const names = { top: qsTr("Plan"), flat: qsTr("Plan, laid flat"), front: qsTr("Front"), side: qsTr("Side"), "3d": qsTr("3D view"), shot: qsTr("3D view"),
                                                report: qsTr("Fixture report"), positions: qsTr("Weight by position"),
                                                loads: qsTr("Load calculation") }
                                if (plan.revision >= 0 && plan.pageName(kind) !== "") return plan.pageName(kind)
                                // A copy of a drawing: its view and its number.
                                if (kind.indexOf("#") > 0) return names[kind.split("#")[0]] + " " + kind.split("#")[1]
                                return names[kind] + (of > 1 ? " " + (nth + 1) + "/" + of : "")
                            }
                            delegate: Item {
                                id: tile
                                required property int index
                                required property string modelData
                                objectName: "pageTile_" + index
                                width: pageGrid.cellWidth
                                height: pageGrid.cellHeight
                                opacity: pageGrid.dragging === index ? 0.4 : 1
                                Rectangle {
                                    id: card
                                    anchors.fill: parent
                                    anchors.margins: 6
                                    radius: Math.min(6, theme.radius)
                                    color: tileMouse.containsMouse ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.06) : "transparent"
                                    border.width: 2
                                    border.color: sheetView.page === tile.index ? theme.accent : "transparent"
                                    SheetView {
                                        anchors.fill: parent
                                        anchors.margins: 4
                                        anchors.bottomMargin: 26
                                        thumbnail: true
                                        plan: backend.plan
                                        page: tile.index
                                    }
                                    Label {
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.bottom: parent.bottom
                                        anchors.margins: 6
                                        elide: Text.ElideRight
                                        font.pixelSize: 12
                                        color: theme.foreground
                                        text: (tile.index + 1) + "  ·  " + pageGrid.name(tile.modelData,
                                              sheetView.pages.slice(0, tile.index).filter(k => k === tile.modelData).length,
                                              sheetView.pages.filter(k => k === tile.modelData).length)
                                    }
                                }
                                MouseArea {
                                    id: tileMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    // The grid would take the drag to scroll, and the drop would never come.
                                    preventStealing: true
                                    property point pressedAt
                                    cursorShape: pageGrid.dragging >= 0 ? Qt.ClosedHandCursor : Qt.PointingHandCursor
                                    onPressed: (mouse) => pressedAt = Qt.point(mouse.x, mouse.y)
                                    onPositionChanged: (mouse) => {
                                        if (!pressed) return
                                        if (pageGrid.dragging < 0 && Math.hypot(mouse.x - pressedAt.x, mouse.y - pressedAt.y) < 8) return
                                        pageGrid.dragging = tile.index
                                        // The page under the pointer, or the last past them all.
                                        const p = mapToItem(pageGrid.contentItem, mouse.x, mouse.y)
                                        pageGrid.dragPoint = p
                                        const at = pageGrid.indexAt(p.x, p.y)
                                        pageGrid.dropAt = at >= 0 ? at : pageGrid.count - 1
                                    }
                                    onReleased: {
                                        if (pageGrid.dragging >= 0) {
                                            // Moved last: the tiles are made again, this one with them.
                                            const from = pageGrid.dragging, to = pageGrid.dropAt
                                            pageGrid.dragging = -1
                                            pageGrid.dropAt = -1
                                            if (to >= 0 && to !== from) plan.moveSheetPage(from, to)
                                            return
                                        }
                                        // A click: that page, large.
                                        sheetView.page = tile.index
                                        sheetView.reset()
                                        win.sheetOverview = false
                                    }
                                    onCanceled: { pageGrid.dragging = -1; pageGrid.dropAt = -1 }
                                }
                                Button {
                                    objectName: "pageRemove_" + tile.index
                                    anchors.top: parent.top
                                    anchors.right: parent.right
                                    anchors.margins: 10
                                    visible: (tileMouse.containsMouse || hovered) && sheetView.pageCount > 1 && pageGrid.dragging < 0
                                    text: "×"
                                    font.pixelSize: 16
                                    implicitWidth: 30
                                    implicitHeight: 30
                                    topInset: 0
                                    bottomInset: 0
                                    focusPolicy: Qt.NoFocus
                                    Material.roundedScale: theme.radius
                                    ToolTip.visible: hovered
                                    ToolTip.text: tile.modelData === "report" || tile.modelData === "positions" || tile.modelData === "loads"
                                                  ? qsTr("Take the whole report out of the PDF") : qsTr("Take this page out of the PDF")
                                    ToolTip.delay: 400
                                    onClicked: plan.removeSheetPage(tile.index)
                                }
                            }
                            // The page it would take the place of, a bar on the side it goes.
                            Rectangle {
                                readonly property Item target: pageGrid.dragging >= 0 && pageGrid.dropAt >= 0 && pageGrid.dropAt !== pageGrid.dragging
                                                               ? pageGrid.itemAtIndex(pageGrid.dropAt) : null
                                visible: target !== null
                                parent: pageGrid.contentItem
                                z: 2
                                x: target ? target.x + 6 : 0
                                y: target ? target.y + 6 : 0
                                width: pageGrid.cellWidth - 12
                                height: pageGrid.cellHeight - 12
                                radius: Math.min(6, theme.radius)
                                color: "transparent"
                                border.color: theme.accent
                                border.width: 1
                                Rectangle {
                                    width: 4
                                    radius: 2
                                    height: parent.height
                                    color: theme.accent
                                    x: pageGrid.dropAt > pageGrid.dragging ? parent.width + 2 : -6
                                }
                            }
                            // The page dragged, under the pointer.
                            Rectangle {
                                visible: pageGrid.dragging >= 0
                                parent: pageGrid.contentItem
                                z: 3
                                width: 150
                                height: Math.round(150 / Math.SQRT2)
                                x: pageGrid.dragPoint.x - width / 2
                                y: pageGrid.dragPoint.y - height / 2
                                color: "white"
                                opacity: 0.85
                                border.color: theme.accent
                                border.width: 2
                                SheetView {
                                    anchors.fill: parent
                                    anchors.margins: 2
                                    thumbnail: true
                                    plan: backend.plan
                                    page: Math.max(0, pageGrid.dragging)
                                }
                            }
                        }
                        // The pages there are, one tab a kind, on as many lines as it takes
                        // beside the export button.
                        Flow {
                            id: sheetTabs
                            objectName: "sheetPages"
                            anchors.top: parent.top
                            anchors.left: parent.left
                            anchors.right: sheetButtons.left
                            anchors.margins: 10
                            spacing: 6
                            Button {
                                objectName: "sheetOverview"
                                text: qsTr("Pages")
                                highlighted: win.sheetOverview
                                // Drawn by hand: lit, Material writes it white whatever the accent.
                                contentItem: Label {
                                    text: parent.text
                                    font: parent.font
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    color: !parent.enabled ? parent.Material.hintTextColor : parent.highlighted ? theme.accentForeground : parent.Material.foreground
                                }
                                flat: !win.sheetOverview
                                focusPolicy: Qt.NoFocus
                                font.pixelSize: 12
                                implicitHeight: 36
                                topInset: 0
                                bottomInset: 0
                                Material.roundedScale: theme.radius
                                Material.foreground: win.sheetOverview ? theme.accentForeground : theme.foreground
                                onClicked: { zoomArea.checked = false; noteTool.checked = false; win.sheetOverview = true }
                            }
                            Rectangle { width: 1; height: 24; y: 6; color: win.line }
                            Repeater {
                                // Each drawing followed by its copies, as the pages have them.
                                model: {
                                    const fixed = [
                                        { text: qsTr("Plan"), kind: "top" },
                                        { text: qsTr("Laid flat"), kind: "flat" },
                                        { text: qsTr("Front"), kind: "front" },
                                        { text: qsTr("Side"), kind: "side" },
                                        { text: qsTr("Fixture report"), kind: "report" },
                                        { text: qsTr("Weight by position"), kind: "positions" },
                                        { text: qsTr("Load calculation"), kind: "loads" }
                                    ]
                                    const out = []
                                    for (const f of fixed) {
                                        out.push({ text: plan.revision >= 0 && plan.pageName(f.kind) !== "" ? plan.pageName(f.kind) : f.text, kind: f.kind })
                                        for (const k of plan.sheetPages)
                                            if (k.split("#")[0] === f.kind && k.indexOf("#") > 0)
                                                out.push({ text: plan.pageName(k) !== "" ? plan.pageName(k) : f.text + " " + k.split("#")[1], kind: k })
                                    }
                                    return out
                                }
                                Button {
                                    required property var modelData
                                    readonly property bool on: !win.sheetOverview && sheetView.kind === modelData.kind
                                    objectName: "sheetPage_" + modelData.kind
                                    text: modelData.text
                                    visible: plan.sheetPages.indexOf(modelData.kind) >= 0
                                             && sheetView.pageCount > 0 && plan.revision >= 0 && sheetView.countOf(modelData.kind) > 0
                                    highlighted: on
                                    // Drawn by hand: lit, Material writes it white whatever the accent.
                                    contentItem: Label {
                                        text: parent.text
                                        font: parent.font
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                        color: !parent.enabled ? parent.Material.hintTextColor : parent.highlighted ? theme.accentForeground : parent.Material.foreground
                                    }
                                    flat: !on
                                    focusPolicy: Qt.NoFocus
                                    font.pixelSize: 12
                                    implicitHeight: 36
                                    topInset: 0
                                    bottomInset: 0
                                    Material.roundedScale: theme.radius
                                    Material.foreground: on ? theme.accentForeground : theme.foreground
                                    onClicked: { zoomArea.checked = false; noteTool.checked = false; win.sheetOverview = false; sheetView.show(modelData.kind); sheetView.reset() }
                                }
                            }
                            // Through the report's pages when it takes more than one.
                            Button {
                                visible: sheetView.reportCount > 1 && !win.sheetOverview
                                text: "‹"
                                flat: true
                                enabled: sheetView.reportIndex > 0
                                focusPolicy: Qt.NoFocus
                                implicitHeight: 36
                                topInset: 0
                                bottomInset: 0
                                onClicked: sheetView.show(sheetView.kind, sheetView.reportIndex - 1)
                            }
                            Label {
                                visible: sheetView.reportCount > 1 && !win.sheetOverview
                                height: 36
                                verticalAlignment: Text.AlignVCenter
                                text: qsTr("%1 of %2").arg(sheetView.reportIndex + 1).arg(sheetView.reportCount)
                                color: theme.foreground
                                font.pixelSize: 12
                            }
                            Button {
                                visible: sheetView.reportCount > 1 && !win.sheetOverview
                                text: "›"
                                flat: true
                                enabled: sheetView.reportIndex < sheetView.reportCount - 1
                                focusPolicy: Qt.NoFocus
                                implicitHeight: 36
                                topInset: 0
                                bottomInset: 0
                                onClicked: sheetView.show(sheetView.kind, sheetView.reportIndex + 1)
                            }
                        }
                        // Under the pages: the paper, and what the page shown can do, on as
                        // many lines as the pane's width takes.
                        Flow {
                            id: sheetOptions
                            objectName: "sheetOptions"
                            anchors.top: sheetTabs.bottom
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10
                            anchors.topMargin: 4
                            spacing: 6
                            // What goes in the PDF, and in the tabs above.
                            Label {
                                height: 36
                                verticalAlignment: Text.AlignVCenter
                                text: qsTr("In the PDF:")
                                color: win.muted
                                font.pixelSize: 12
                            }
                            Repeater {
                                model: [
                                    { text: qsTr("Plan"), kind: "top" },
                                    { text: qsTr("Laid flat"), kind: "flat" },
                                    { text: qsTr("Front"), kind: "front" },
                                    { text: qsTr("Side"), kind: "side" },
                                    { text: qsTr("Report"), kind: "report" },
                                    { text: qsTr("Weights"), kind: "positions" },
                                    { text: qsTr("Loads"), kind: "loads" }
                                ]
                                CheckBox {
                                    required property var modelData
                                    objectName: "pdfPage_" + modelData.kind
                                    text: modelData.text
                                    height: 36
                                    font.pixelSize: 12
                                    focusPolicy: Qt.NoFocus
                                    checked: plan.sheetPages.indexOf(modelData.kind) >= 0
                                    // The last one stays: a PDF has a page.
                                    enabled: !checked || plan.sheetPages.length > 1
                                    onToggled: {
                                        plan.setSheetPage(modelData.kind, checked)
                                        checked = Qt.binding(() => plan.sheetPages.indexOf(modelData.kind) >= 0)
                                        if (checked) { sheetView.show(modelData.kind); sheetView.reset() }
                                    }
                                }
                            }
                            // The load calculation's pages, each again in French.
                            CheckBox {
                                objectName: "pdfLoadsInFrench"
                                visible: plan.sheetPages.indexOf("loads") >= 0
                                text: qsTr("Loads also in French")
                                height: 36
                                font.pixelSize: 12
                                focusPolicy: Qt.NoFocus
                                checked: plan.loadsInFrench
                                onToggled: {
                                    plan.loadsInFrench = checked
                                    checked = Qt.binding(() => plan.loadsInFrench)
                                }
                            }
                            Item { width: 12; height: 36 }
                            // On a drawing: its labels shown or not.
                            Repeater {
                                model: [
                                    { text: qsTr("Fixture IDs"), what: "id" },
                                    { text: qsTr("Patch"), what: "patch" },
                                    { text: qsTr("Stage directions"), what: "directions" },
                                    { text: qsTr("Truss heights"), what: "heights" },
                                    { text: qsTr("Hoist names and loads"), what: "hoists" }
                                ]
                                CheckBox {
                                    required property var modelData
                                    // Hoists' kept as hidden, so plans from before show them.
                                    readonly property bool shown: plan.revision >= 0 && (modelData.what === "hoists"
                                        ? !plan.sheetLabelShown(sheetView.kind, "hoistsHidden")
                                        : plan.sheetLabelShown(sheetView.kind, modelData.what))
                                    objectName: "sheetLabel_" + modelData.what
                                    visible: sheetView.drawing && (modelData.what !== "heights" || sheetView.view !== "top")
                                    text: modelData.text
                                    height: 36
                                    font.pixelSize: 12
                                    focusPolicy: Qt.NoFocus
                                    checked: shown
                                    onToggled: {
                                        if (modelData.what === "hoists") plan.setSheetLabelShown(sheetView.kind, "hoistsHidden", !checked)
                                        else plan.setSheetLabelShown(sheetView.kind, modelData.what, checked)
                                        checked = Qt.binding(() => shown)
                                    }
                                }
                            }
                            // On the report: its columns.
                            Label {
                                visible: sheetView.kind === "report"
                                height: 36
                                verticalAlignment: Text.AlignVCenter
                                text: qsTr("Columns:")
                                color: win.muted
                                font.pixelSize: 12
                            }
                            Repeater {
                                model: [
                                    { text: qsTr("ID"), key: "id" }, { text: qsTr("Type"), key: "type" },
                                    { text: qsTr("Mode"), key: "mode" }, { text: qsTr("Ch."), key: "channels" },
                                    { text: qsTr("Patch"), key: "patch" }, { text: qsTr("X"), key: "x" },
                                    { text: qsTr("Y"), key: "y" }, { text: qsTr("Z"), key: "z" },
                                    { text: qsTr("Layer"), key: "layer" }, { text: qsTr("Pipe"), key: "pipe" },
                                    { text: qsTr("Group name"), key: "group" }, { text: qsTr("Gel"), key: "gel" }, { text: qsTr("Purpose"), key: "purpose" },
                                    { text: qsTr("Power"), key: "power" }, { text: qsTr("Weight"), key: "weight" }
                                ]
                                CheckBox {
                                    required property var modelData
                                    readonly property bool shown: plan.revision >= 0 && plan.reportColumnShown(modelData.key)
                                    objectName: "reportColumn_" + modelData.key
                                    visible: sheetView.kind === "report"
                                    text: modelData.text
                                    height: 36
                                    font.pixelSize: 12
                                    focusPolicy: Qt.NoFocus
                                    checked: shown
                                    onToggled: {
                                        plan.setReportColumn(modelData.key, checked)
                                        checked = Qt.binding(() => shown)
                                    }
                                }
                            }
                            Item { width: 12; height: 36 }
                            Repeater {
                                model: ["A3", "A4"]
                                Button {
                                    id: paperButton
                                    required property string modelData
                                    readonly property bool on: plan.paper === modelData
                                    objectName: "paper" + modelData
                                    text: modelData
                                    highlighted: on
                                    // Drawn by hand: lit, Material writes it white whatever the accent.
                                    contentItem: Label {
                                        text: parent.text
                                        font: parent.font
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                        color: !parent.enabled ? parent.Material.hintTextColor : parent.highlighted ? theme.accentForeground : parent.Material.foreground
                                    }
                                    flat: !on
                                    focusPolicy: Qt.NoFocus
                                    font.pixelSize: 12
                                    implicitHeight: 36
                                    topInset: 0
                                    bottomInset: 0
                                    Material.roundedScale: theme.radius
                                    Material.foreground: on ? theme.accentForeground : theme.foreground
                                    onClicked: plan.paper = modelData
                                }
                            }
                            // A drawing's page lying across or standing up, each its own.
                            Repeater {
                                model: [{ portrait: false, text: qsTr("Landscape") }, { portrait: true, text: qsTr("Portrait") }]
                                Button {
                                    required property var modelData
                                    readonly property bool can: sheetView.drawing || ["flat", "3d"].indexOf(sheetView.kind) >= 0
                                    readonly property bool on: plan.revision >= 0 && can
                                                               && plan.pagePortrait(sheetView.kind, sheetView.reportIndex) === modelData.portrait
                                    objectName: modelData.portrait ? "pagePortrait" : "pageLandscape"
                                    visible: can
                                    text: modelData.text
                                    highlighted: on
                                    // Drawn by hand: lit, Material writes it white whatever the accent.
                                    contentItem: Label {
                                        text: parent.text
                                        font: parent.font
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                        color: !parent.enabled ? parent.Material.hintTextColor : parent.highlighted ? theme.accentForeground : parent.Material.foreground
                                    }
                                    flat: !on
                                    focusPolicy: Qt.NoFocus
                                    font.pixelSize: 12
                                    implicitHeight: 36
                                    topInset: 0
                                    bottomInset: 0
                                    Material.roundedScale: theme.radius
                                    Material.foreground: on ? theme.accentForeground : theme.foreground
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("This page lying across or standing up; each drawing has its own")
                                    ToolTip.delay: 600
                                    onClicked: plan.setPagePortrait(sheetView.kind, sheetView.reportIndex, modelData.portrait)
                                }
                            }
                            Button {
                                objectName: "blockOnPlan"
                                visible: sheetView.drawing
                                text: sheetView.view === "top" ? qsTr("Title block on the plan") : qsTr("Title block on the drawing")
                                readonly property bool on: plan.revision >= 0 && plan.blockOnPlan(sheetView.kind)
                                highlighted: on
                                // Drawn by hand: lit, Material writes it white whatever the accent.
                                contentItem: Label {
                                    text: parent.text
                                    font: parent.font
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    color: !parent.enabled ? parent.Material.hintTextColor : parent.highlighted ? theme.accentForeground : parent.Material.foreground
                                }
                                flat: !on
                                focusPolicy: Qt.NoFocus
                                font.pixelSize: 12
                                implicitHeight: 36
                                topInset: 0
                                bottomInset: 0
                                Material.roundedScale: theme.radius
                                Material.foreground: on ? theme.accentForeground : theme.foreground
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("The drawing takes the whole sheet, a smaller title block over it: drag it where it is out of the way. Each view has its own")
                                              + "\n" + qsTr("Drag the title block's inner edge to make it smaller or bigger; double-click it for its usual size")
                                ToolTip.delay: 600
                                onClicked: plan.setBlockOnPlan(!on, sheetView.kind)
                            }
                            Button {
                                id: zoomArea
                                visible: sheetView.drawing
                                objectName: "zoomArea"
                                text: qsTr("Zoom to an area")
                                checkable: true
                                highlighted: checked
                                // Drawn by hand: lit, Material writes it white whatever the accent.
                                contentItem: Label {
                                    text: parent.text
                                    font: parent.font
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    color: !parent.enabled ? parent.Material.hintTextColor : parent.highlighted ? theme.accentForeground : parent.Material.foreground
                                }
                                flat: !checked
                                focusPolicy: Qt.NoFocus
                                font.pixelSize: 12
                                implicitHeight: 36
                                topInset: 0
                                bottomInset: 0
                                Material.roundedScale: theme.radius
                                Material.foreground: checked ? theme.accentForeground : theme.foreground
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Drag a box round the part of this view to print, at the largest scale it fits")
                                ToolTip.delay: 600
                                onCheckedChanged: if (checked) noteTool.checked = false
                            }
                            Button {
                                id: noteTool
                                visible: sheetView.drawing
                                objectName: "sheetNoteTool"
                                text: qsTr("Add a note")
                                checkable: true
                                highlighted: checked
                                // Drawn by hand: lit, Material writes it white whatever the accent.
                                contentItem: Label {
                                    text: parent.text
                                    font: parent.font
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    color: !parent.enabled ? parent.Material.hintTextColor : parent.highlighted ? theme.accentForeground : parent.Material.foreground
                                }
                                flat: !checked
                                focusPolicy: Qt.NoFocus
                                font.pixelSize: 12
                                implicitHeight: 36
                                topInset: 0
                                bottomInset: 0
                                Material.roundedScale: theme.radius
                                Material.foreground: checked ? theme.accentForeground : theme.foreground
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("A note on this page only: click where it goes, or drag from there to what it points at. Drag it to move it, double click to edit, right click for more")
                                ToolTip.delay: 600
                                onCheckedChanged: if (checked) zoomArea.checked = false
                            }
                            // A picture (a logo, a photo, an SVG drawing) on this page, any page:
                            // put in its middle, then dragged where it goes, resized by its corner.
                            Button {
                                objectName: "pageImageAdd"
                                text: qsTr("Add a picture…")
                                flat: true
                                focusPolicy: Qt.NoFocus
                                font.pixelSize: 12
                                implicitHeight: 36
                                topInset: 0
                                bottomInset: 0
                                Material.roundedScale: theme.radius
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("A PNG, JPEG or SVG on this page: drag it where it goes, by its corner to resize it, right click for more. A file dropped on the page goes where it is dropped")
                                ToolTip.delay: 600
                                onClicked: backend.chooseImage("page")
                            }
                            Connections {
                                target: backend
                                function onImageChosen(target, data) {
                                    if (target !== "page") return
                                    const p = sheetView.toPage(sheetView.width / 2, sheetView.height / 2)
                                    plan.addPageImage(sheetView.kind, sheetView.reportIndex, data, p.x, p.y)
                                }
                            }
                            CheckBox {
                                readonly property bool on: plan.revision >= 0 && plan.freeScale(sheetView.kind)
                                objectName: "freeScale"
                                visible: sheetView.drawing
                                text: qsTr("Free scale")
                                height: 36
                                font.pixelSize: 12
                                focusPolicy: Qt.NoFocus
                                checked: on
                                onToggled: {
                                    plan.setFreeScale(checked, sheetView.kind)
                                    checked = Qt.binding(() => on)
                                }
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Fill the drawing with this view, or the area zoomed to, at whatever scale fits it rather than a standard one")
                                ToolTip.delay: 600
                            }
                            Button {
                                objectName: "wholePlan"
                                visible: sheetView.drawing && plan.revision >= 0 && (plan.hasSheetArea(sheetView.kind) || plan.hasSheetOffset(sheetView.kind))
                                text: sheetView.view === "top" ? qsTr("Whole plan") : qsTr("Whole view")
                                flat: true
                                focusPolicy: Qt.NoFocus
                                font.pixelSize: 12
                                implicitHeight: 36
                                topInset: 0
                                bottomInset: 0
                                onClicked: plan.setSheetArea(0, 0, 0, 0, sheetView.kind)
                            }
                            // Another page of this drawing, to zoom on a part of it, leave
                            // things out, weigh its lines: each its own.
                            Button {
                                objectName: "copyPage"
                                visible: sheetView.drawing && !win.sheetOverview
                                text: qsTr("Copy this page")
                                flat: true
                                focusPolicy: Qt.NoFocus
                                font.pixelSize: 12
                                implicitHeight: 36
                                topInset: 0
                                bottomInset: 0
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Another page of this view after it, set as this one is: zoom on a part of it, hide things, weigh its lines, each page its own")
                                ToolTip.delay: 600
                                onClicked: {
                                    const copy = plan.copySheetPage(sheetView.kind)
                                    if (copy !== "") { sheetView.show(copy); sheetView.reset() }
                                }
                            }
                            TextField {
                                id: pageNameField
                                objectName: "pageName"
                                visible: sheetView.drawing && !win.sheetOverview
                                width: 150
                                height: 36
                                font.pixelSize: 12
                                placeholderText: qsTr("Page name")
                                text: plan.revision >= 0 ? plan.pageName(sheetView.kind) : ""
                                selectByMouse: true
                                onEditingFinished: {
                                    plan.setPageName(sheetView.kind, text)
                                    text = Qt.binding(() => plan.revision >= 0 ? plan.pageName(sheetView.kind) : "")
                                }
                                ToolTip.visible: hovered && !activeFocus
                                ToolTip.text: qsTr("Written on its tab and in its title block")
                                ToolTip.delay: 600
                            }
                            Button {
                                id: pageLinesButton
                                objectName: "pageLines"
                                visible: sheetView.drawing && !win.sheetOverview
                                readonly property bool set: plan.revision >= 0 && (plan.pageLine(sheetView.kind, "fixtures") !== 1
                                                                                   || plan.pageLine(sheetView.kind, "structure") !== 1)
                                text: qsTr("Line weights…")
                                highlighted: set
                                // Drawn by hand: lit, Material writes it white whatever the accent.
                                contentItem: Label {
                                    text: parent.text
                                    font: parent.font
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    color: !parent.enabled ? parent.Material.hintTextColor : parent.highlighted ? theme.accentForeground : parent.Material.foreground
                                }
                                flat: !set
                                focusPolicy: Qt.NoFocus
                                font.pixelSize: 12
                                implicitHeight: 36
                                topInset: 0
                                bottomInset: 0
                                Material.roundedScale: theme.radius
                                Material.foreground: set ? theme.accentForeground : theme.foreground
                                onClicked: pageLinesPopup.open()
                                Popup {
                                    id: pageLinesPopup
                                    objectName: "pageLinesPopup"
                                    y: pageLinesButton.height
                                    padding: 14
                                    Material.roundedScale: theme.radius
                                    background: Rectangle {
                                        color: theme.background
                                        border.color: win.line
                                        radius: theme.radius
                                    }
                                    Column {
                                        spacing: 4
                                        Label {
                                            text: qsTr("Outlines on this page")
                                            font.pixelSize: 12
                                            font.bold: true
                                            color: theme.foreground
                                        }
                                        Repeater {
                                            model: [{ what: "fixtures", text: qsTr("Fixtures") }, { what: "structure", text: qsTr("Truss, pipes and stands") }]
                                            Row {
                                                required property var modelData
                                                spacing: 8
                                                Label {
                                                    width: 150
                                                    height: 36
                                                    verticalAlignment: Text.AlignVCenter
                                                    text: modelData.text
                                                    font.pixelSize: 12
                                                    color: theme.foreground
                                                }
                                                Slider {
                                                    id: lineSlider
                                                    objectName: "pageLine_" + modelData.what
                                                    width: 200
                                                    height: 36
                                                    // Thinner to the left, heavier to the right, 1 its usual weight in the middle.
                                                    from: Math.log(0.25)
                                                    to: Math.log(4)
                                                    readonly property real factor: plan.revision >= 0 ? plan.pageLine(sheetView.kind, modelData.what) : 1
                                                    value: Math.log(factor)
                                                    focusPolicy: Qt.NoFocus
                                                    // Drawn again once let go: one step to undo, not a redraw at every pixel.
                                                    onPressedChanged: {
                                                        if (pressed) return
                                                        plan.setPageLine(sheetView.kind, modelData.what, Math.exp(value))
                                                        value = Qt.binding(() => Math.log(factor))
                                                    }
                                                }
                                                Label {
                                                    width: 44
                                                    height: 36
                                                    verticalAlignment: Text.AlignVCenter
                                                    text: "× " + (lineSlider.pressed ? Math.exp(lineSlider.value) : lineSlider.factor).toLocaleString(Qt.locale(), "f", 2)
                                                    font.pixelSize: 12
                                                    color: win.muted
                                                }
                                            }
                                        }
                                        Button {
                                            text: qsTr("Usual weights")
                                            flat: true
                                            enabled: pageLinesButton.set
                                            focusPolicy: Qt.NoFocus
                                            font.pixelSize: 12
                                            onClicked: {
                                                plan.setPageLine(sheetView.kind, "fixtures", 1)
                                                plan.setPageLine(sheetView.kind, "structure", 1)
                                            }
                                        }
                                    }
                                }
                            }
                            Button {
                                id: pageShownButton
                                objectName: "pageShown"
                                visible: sheetView.drawing && !win.sheetOverview
                                readonly property int hidden: plan.revision >= 0 ? plan.pageHiddenCount(sheetView.kind) : 0
                                readonly property bool layersOff: plan.revision >= 0 && plan.layers.some(l => !plan.pageLayerShown(sheetView.kind, l.uuid))
                                text: hidden > 0 ? qsTr("Shown on this page… (%1 hidden)").arg(hidden) : qsTr("Shown on this page…")
                                highlighted: hidden > 0 || layersOff
                                // Drawn by hand: lit, Material writes it white whatever the accent.
                                contentItem: Label {
                                    text: parent.text
                                    font: parent.font
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    color: !parent.enabled ? parent.Material.hintTextColor : parent.highlighted ? theme.accentForeground : parent.Material.foreground
                                }
                                flat: !highlighted
                                focusPolicy: Qt.NoFocus
                                font.pixelSize: 12
                                implicitHeight: 36
                                topInset: 0
                                bottomInset: 0
                                Material.roundedScale: theme.radius
                                Material.foreground: highlighted ? theme.accentForeground : theme.foreground
                                onClicked: pageShownPopup.open()
                                Popup {
                                    id: pageShownPopup
                                    objectName: "pageShownPopup"
                                    y: pageShownButton.height
                                    padding: 14
                                    Material.roundedScale: theme.radius
                                    background: Rectangle {
                                        color: theme.background
                                        border.color: win.line
                                        radius: theme.radius
                                    }
                                    Column {
                                        spacing: 2
                                        Label {
                                            text: qsTr("Layers on this page")
                                            font.pixelSize: 12
                                            font.bold: true
                                            color: theme.foreground
                                        }
                                        Repeater {
                                            model: plan.layers
                                            CheckBox {
                                                required property var modelData
                                                readonly property bool shown: plan.revision >= 0 && plan.pageLayerShown(sheetView.kind, modelData.uuid)
                                                objectName: "pageLayer_" + modelData.name
                                                text: modelData.name + (modelData.visible ? "" : "  " + qsTr("(hidden everywhere)"))
                                                enabled: modelData.visible
                                                height: 32
                                                font.pixelSize: 12
                                                focusPolicy: Qt.NoFocus
                                                checked: shown
                                                onToggled: {
                                                    plan.setPageLayerShown(sheetView.kind, modelData.uuid, checked)
                                                    checked = Qt.binding(() => shown)
                                                }
                                            }
                                        }
                                        Rectangle { width: parent.width; height: 1; color: win.line }
                                        Button {
                                            objectName: "pageHideSelection"
                                            text: qsTr("Hide the selection on this page")
                                            flat: true
                                            enabled: plan.selection.length > 0
                                            focusPolicy: Qt.NoFocus
                                            font.pixelSize: 12
                                            onClicked: plan.hideOnPage(sheetView.kind, plan.selection)
                                        }
                                        Button {
                                            objectName: "pageShowAll"
                                            text: pageShownButton.hidden > 0 ? qsTr("Show the %1 hidden things again").arg(pageShownButton.hidden)
                                                                             : qsTr("Nothing hidden one by one")
                                            flat: true
                                            enabled: pageShownButton.hidden > 0
                                            focusPolicy: Qt.NoFocus
                                            font.pixelSize: 12
                                            onClicked: plan.showAllOnPage(sheetView.kind)
                                        }
                                        Label {
                                            width: 300
                                            wrapMode: Text.WordWrap
                                            text: qsTr("Right click something on the drawing to hide it here only")
                                            font.pixelSize: 11
                                            color: win.muted
                                        }
                                    }
                                }
                            }
                            // How much of the fixtures' models the sketch draws: less is quicker.
                            Label {
                                visible: sheetView.kind === "3d"
                                height: 36
                                verticalAlignment: Text.AlignVCenter
                                text: qsTr("Detail:")
                                color: win.muted
                                font.pixelSize: 12
                            }
                            Repeater {
                                model: sheetView.kind === "3d" ? [
                                    { text: qsTr("Full"), detail: 0, tip: qsTr("Everything: every triangle of the models, every tube of the truss") },
                                    { text: qsTr("Simplified"), detail: 1, tip: qsTr("Models on a 6 mm grid, drapes with fewer folds; truss kept whole") },
                                    { text: qsTr("Very simplified"), detail: 2, tip: qsTr("Models on a 10 mm grid, drapes in broad folds; truss kept whole") },
                                    { text: qsTr("Rough"), detail: 3, tip: qsTr("Models on a 15 mm grid, flat drapes; truss kept whole: quickest") }
                                ] : []
                                Button {
                                    required property var modelData
                                    readonly property bool on: plan.sketchDetail === modelData.detail
                                    objectName: "sketchDetail" + modelData.detail
                                    text: modelData.text
                                    checkable: true
                                    checked: on
                                    highlighted: on
                                    // Drawn by hand: lit, Material writes it white whatever the accent.
                                    contentItem: Label {
                                        text: parent.text
                                        font: parent.font
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                        color: !parent.enabled ? parent.Material.hintTextColor : parent.highlighted ? theme.accentForeground : parent.Material.foreground
                                    }
                                    flat: !on
                                    focusPolicy: Qt.NoFocus
                                    font.pixelSize: 12
                                    implicitHeight: 36
                                    topInset: 0
                                    bottomInset: 0
                                    Material.foreground: on ? theme.accentForeground : theme.foreground
                                    ToolTip.visible: hovered
                                    ToolTip.text: modelData.tip
                                    ToolTip.delay: 600
                                    onClicked: { plan.sketchDetail = modelData.detail; checked = Qt.binding(() => on) }
                                }
                            }
                            // The 3D pages in greys, for a print without colour.
                            CheckBox {
                                objectName: "sketchPageMono"
                                visible: sheetView.kind === "3d"
                                text: qsTr("Black and white")
                                checked: plan.revision >= 0 && plan.sketchMono
                                focusPolicy: Qt.NoFocus
                                font.pixelSize: 12
                                implicitHeight: 36
                                topPadding: 0
                                bottomPadding: 0
                                onToggled: { plan.sketchMono = checked; checked = Qt.binding(() => plan.revision >= 0 && plan.sketchMono) }
                            }
                            Button {
                                objectName: "sketchHouse"
                                visible: sheetView.kind === "3d" && plan.revision >= 0 && plan.hasSketchCamera(sheetView.reportIndex)
                                text: qsTr("From the house")
                                flat: true
                                focusPolicy: Qt.NoFocus
                                font.pixelSize: 12
                                implicitHeight: 36
                                topInset: 0
                                bottomInset: 0
                                onClicked: plan.setSketchCamera(Qt.vector3d(0, 0, 0), Qt.vector3d(0, 0, 0), sheetView.reportIndex)
                            }
                            Button {
                                objectName: "sketchRemove"
                                visible: sheetView.kind === "3d" && sheetView.reportCount > 1
                                text: qsTr("Remove this view")
                                flat: true
                                focusPolicy: Qt.NoFocus
                                font.pixelSize: 12
                                implicitHeight: 36
                                topInset: 0
                                bottomInset: 0
                                onClicked: {
                                    const was = sheetView.reportIndex
                                    plan.removeSketchView(was)
                                    sheetView.show("3d", Math.max(0, was - 1))
                                }
                            }
                        }
                        Row {
                            id: sheetButtons
                            anchors.top: parent.top
                            anchors.right: parent.right
                            anchors.margins: 10
                            spacing: 6
                            Button {
                                id: pdfButton
                                objectName: "exportPdfButton"
                                text: qsTr("Export PDF…")
                                flat: true
                                focusPolicy: Qt.NoFocus
                                font.pixelSize: 12
                                implicitHeight: 36
                                topInset: 0
                                bottomInset: 0
                                Material.roundedScale: theme.radius
                                onClicked: pdfMenu.open()
                                AppMenu {
                                    id: pdfMenu
                                    y: pdfButton.height
                                    Material.roundedScale: theme.radius
                                    MenuItem { text: qsTr("Every page chosen…"); onTriggered: backend.chooseExport("pdf") }
                                    MenuItem { text: qsTr("Lighting only…"); onTriggered: backend.chooseExport("pdf-lighting") }
                                    MenuItem { text: qsTr("Structure, loads and weights…"); onTriggered: backend.chooseExport("pdf-structure") }
                                }
                            }
                        }
                        Label {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            anchors.margins: 10
                            elide: Text.ElideRight
                            color: win.muted
                            font.pixelSize: 12
                            text: win.sheetOverview ? qsTr("Drag a page to put it elsewhere · × takes it out of the PDF · click to open it")
                                  : sheetView.kind === "3d"
                                  ? qsTr("Drag to turn round the rig · right drag or Shift to move it across · wheel to come nearer")
                                  : zoomArea.checked ? qsTr("Drag a box round the part of this view to print · Esc to stop")
                                  : noteTool.checked ? qsTr("Click where the note goes, or drag from there to what it points at · Esc to stop")
                                  : win.sheetMoving && sheetView.drawing ? qsTr("Drag to move the drawing in its frame · double click or Esc to stop")
                                  : sheetView.drawing ? qsTr("Drag a label to move it on the sheet only, right click for its size (or a legend entry to move it or edit its text) · double click the drawing to move it in its frame · wheel to zoom, double click beside the sheet to see it whole · Esc back to Pages")
                                  : qsTr("Drag a label to move it on the sheet only, right click for its size (or a legend entry to move it or edit its text) · hidden layers are left off · wheel to zoom, double click to see it whole · Esc back to Pages")
                        }
                    }
                }

                Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: win.line }
                Inspector {
                    id: inspector
                    Layout.preferredWidth: 300
                    Layout.fillHeight: true
                    onNumberRequested: numberDialog.open()
                    onPatchRequested: patchDialog.open()
                }
            }

            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: win.line }
            // The status bar: news on the left, counts on the right.
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 30
                color: backend.messageIsError && backend.message !== "" ? win.danger : win.panel
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: 16
                    Label {
                        objectName: "message"
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        text: backend.message !== "" ? backend.message
                              : backend.library.loading ? qsTr("Reading fixture types…") : ""
                        color: backend.messageIsError ? "white" : theme.foreground
                        font.pixelSize: 12
                        MouseArea { anchors.fill: parent; onClicked: backend.dismissMessage() }
                    }
                    Label {
                        font.pixelSize: 12
                        color: plan.conflictCount > 0 ? (backend.messageIsError && backend.message !== "" ? "white" : win.danger) : win.muted
                        visible: plan.conflictCount > 0
                        text: qsTr("%Ln patch conflicts", "", plan.conflictCount)
                    }
                    Label {
                        font.pixelSize: 12
                        color: backend.messageIsError && backend.message !== "" ? "white" : win.muted
                        text: qsTr("%Ln fixtures", "", plan.fixtureCount) + " · " + qsTr("%Ln pipes", "", plan.pipeCount)
                    }
                }
            }
        }
    }

    ShareDialog { id: shareDialog }
    DrawingPanel {
        id: drawingDialog
        onPickZero: (uuid) => { win.drawingUuid = uuid; win.mode = win.mode === 4 ? 4 : 0; win.plotView = "top"; win.tool = "drawingZero" }
        onPick: (uuid) => { win.drawingUuid = uuid; win.mode = win.mode === 4 ? 4 : 0; win.plotView = "top"; win.tool = "drawingPick" }
        onPickLayer: (uuid, layer) => {
            win.drawingUuid = uuid; win.mode = win.mode === 4 ? 4 : 0; win.plotView = "top"; win.tool = "drawingPick"
            const found = plan.underlayLayerElements(uuid, layer)
            win.pickAll(found, false)
            if (found.length === 0) backend.say(qsTr("Nothing to pick on %1").arg(layer))
        }
        onStand: (uuid) => { win.drawingUuid = uuid; win.mode = win.mode === 4 ? 4 : 0; win.plotView = "top"; win.tool = "standDrawing" }
        onMeasure: (uuid) => { win.drawingUuid = uuid; win.mode = win.mode === 4 ? 4 : 0; win.plotView = "top"; win.tool = "measureDrawing" }
    }

    // "Number from…": Fixture IDs for the selection, or for everything.
    Dialog {
        id: numberDialog
        objectName: "numberDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: plan.selectionInfo.fixtures > 0 ? qsTr("Number %Ln fixtures", "", plan.selectionInfo.fixtures)
                                               : qsTr("Number all fixtures")
        Material.roundedScale: theme.radius
        background: Rectangle { color: theme.background; border.color: win.line; radius: theme.radius }
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: { firstId.text = "101"; firstId.selectAll(); firstId.forceActiveFocus() }
        onAccepted: plan.autoNumber(parseInt(firstId.text) || 1)
        ColumnLayout {
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            spacing: 8
            TextField {
                id: firstId
                implicitWidth: 320
                placeholderText: qsTr("First Fixture ID")
                inputMethodHints: Qt.ImhDigitsOnly
                validator: IntValidator { bottom: 1; top: 99999 }
                onAccepted: numberDialog.accept()
            }
            Label {
                Layout.preferredWidth: 320
                wrapMode: Text.Wrap
                color: win.muted
                font.pixelSize: 12
                text: qsTr("In the order you clicked them; picked with a band (or none picked), downstage pipes first, then from left to right as the plan reads. Unit numbers restart on each pipe.")
            }
        }
    }

    // "Patch from…": universe and address.
    Dialog {
        id: patchDialog
        objectName: "patchDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: plan.selectionInfo.fixtures > 0 ? qsTr("Patch %Ln fixtures", "", plan.selectionInfo.fixtures)
                                               : qsTr("Patch all fixtures")
        Material.roundedScale: theme.radius
        background: Rectangle { color: theme.background; border.color: win.line; radius: theme.radius }
        standardButtons: Dialog.Ok | Dialog.Cancel
        // The first free address of universe `u` for what is patched, as "u.aaa"; "" when it is full.
        function firstFree(u) {
            const a = plan.nextFreeAddress(u)
            return a > 0 ? u + "." + String(a).padStart(3, "0") : ""
        }
        onOpened: {
            patchFrom.text = firstFree(1) || "1.001"
            patchFrom.was = patchFrom.text.length
            patchFrom.selectAll()
            patchFrom.forceActiveFocus()
        }
        onAccepted: {
            const parts = patchFrom.text.split(/[.:\/ ]/)
            const universe = parts.length > 1 ? parseInt(parts[0]) : 1
            const address = parseInt(parts.length > 1 ? parts[1] : parts[0])
            plan.autoPatch(universe || 1, address || 1)
        }
        ColumnLayout {
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            spacing: 8
            TextField {
                id: patchFrom
                objectName: "patchDialogFrom"
                implicitWidth: 320
                placeholderText: qsTr("From universe.address")
                onAccepted: patchDialog.accept()
                property int was: 0
                // A universe typed and its dot: its first free address put after it,
                // selected, so typing an address of one's own replaces it.
                onTextEdited: {
                    const grew = text.length > was
                    was = text.length
                    const m = /^(\d+)[.:\/ ]$/.exec(text)
                    if (!grew || !m) return
                    const free = patchDialog.firstFree(parseInt(m[1]))
                    if (free === "") return
                    const start = text.length
                    text = free
                    was = text.length
                    select(start, text.length)
                }
            }
            // The first free address of the universe typed, said under it.
            Label {
                objectName: "patchDialogFree"
                readonly property int universe: {
                    const m = /^(\d+)[.:\/ ]/.exec(patchFrom.text)
                    return m ? parseInt(m[1]) : 0
                }
                readonly property string free: universe > 0 && plan.revision >= 0 ? patchDialog.firstFree(universe) : ""
                visible: universe > 0
                Layout.preferredWidth: 320
                font.pixelSize: 12
                color: free === "" ? win.danger : theme.accent
                text: free === "" ? qsTr("Universe %1 is full").arg(universe) : qsTr("First free in universe %1: %2").arg(universe).arg(free)
            }
            Label {
                Layout.preferredWidth: 320
                wrapMode: Text.Wrap
                color: win.muted
                font.pixelSize: 12
                text: qsTr("In the order you clicked them, else in Fixture ID order. Addresses other fixtures use are skipped, and no fixture is split across two universes.")
            }
        }
    }

    // At the start, with no plan given and nothing to recover: the last plan, offered again.
    Timer {
        id: offerLast
        objectName: "offerLast"
        running: true
        interval: 700
        onTriggered: {
            const file = backend.lastFile()
            if (file !== "" && plan.filePath === "" && !plan.dirty && win.recoverable === null
                    && plan.fixtureCount === 0 && plan.pipeCount === 0 && plan.tapeCount === 0) {
                lastDialog.file = file
                lastDialog.open()
            }
        }
    }
    Dialog {
        id: lastDialog
        objectName: "lastDialog"
        property string file
        readonly property string name: file.replace(/^.*\//, "").replace(/\.(lxplot|lxcad|rigplan)$/, "")
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Open %1?").arg(name)
        Material.roundedScale: theme.radius
        background: Rectangle { color: theme.background; border.color: win.line; radius: theme.radius }
        footer: DialogButtonBox {
            LayoutMirroring.enabled: win.rightToLeft
            Button { text: qsTr("&Open"); DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole; Material.roundedScale: theme.radius }
            Button { text: qsTr("&New Plan"); DialogButtonBox.buttonRole: DialogButtonBox.RejectRole; Material.roundedScale: theme.radius }
        }
        onAccepted: backend.openPath(file)
        Label {
            width: 380
            wrapMode: Text.Wrap
            color: win.muted
            text: qsTr("The plan you last worked on: %1").arg(lastDialog.file.replace(/^\/(home|Users)\/[^\/]+/, "~"))
        }
    }

    // Work left unsaved when LXPlot last stopped (a crash, a power cut):
    // brought back, thrown away, or kept for the next start. One at a time.
    readonly property var recoverable: backend.recovery.left.length > 0 ? backend.recovery.left[0] : null
    Timer {
        // Once the window is up, so the dialog has somewhere to sit.
        running: win.recoverable !== null && !recoveryDialog.opened && !recoveryDialog.dismissed
        interval: 400
        onTriggered: recoveryDialog.open()
    }
    Dialog {
        id: recoveryDialog
        objectName: "recoveryDialog"
        property bool dismissed: false
        anchors.centerIn: Overlay.overlay
        modal: true
        title: win.recoverable ? qsTr("Recover %1?").arg(win.recoverable.name) : ""
        Material.roundedScale: theme.radius
        background: Rectangle { color: theme.background; border.color: win.line; radius: theme.radius }
        footer: DialogButtonBox {
            LayoutMirroring.enabled: win.rightToLeft
            Button { text: qsTr("&Recover"); DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole; Material.roundedScale: theme.radius }
            Button { text: qsTr("&Throw Away"); DialogButtonBox.buttonRole: DialogButtonBox.DestructiveRole; Material.roundedScale: theme.radius }
            Button { text: qsTr("&Later"); DialogButtonBox.buttonRole: DialogButtonBox.RejectRole; Material.roundedScale: theme.radius }
            onAccepted: recoveryDialog.accept()
            onRejected: recoveryDialog.reject()
            onClicked: (button) => {
                if (button.DialogButtonBox.buttonRole === DialogButtonBox.DestructiveRole) {
                    recoveryDialog.close()
                    backend.recovery.discard(win.recoverable.file)
                }
            }
        }
        onAccepted: win.guarded("recover:" + win.recoverable.file)
        // Kept on disk for the next start; not asked again in this one.
        onRejected: dismissed = true
        ColumnLayout {
            LayoutMirroring.enabled: win.rightToLeft
            Label {
                Layout.preferredWidth: 380
                wrapMode: Text.Wrap
                color: win.muted
                text: win.recoverable
                      ? qsTr("LXPlot stopped before these changes were saved. The copy is from %1 and has %Ln fixtures.", "", win.recoverable.fixtures)
                            .arg(win.recoverable.savedAt.toLocaleString(Qt.locale(), Locale.ShortFormat))
                      : ""
            }
            Label {
                Layout.preferredWidth: 380
                wrapMode: Text.Wrap
                visible: win.recoverable !== null && win.recoverable.of !== ""
                color: win.muted
                font.pixelSize: 12
                text: win.recoverable ? qsTr("Saving it again writes over %1.").arg(win.recoverable.of.replace(/^\/(home|Users)\/[^\/]+/, "~")) : ""
            }
        }
    }

    // Unsaved work: save, drop it, or stay. Escape stays.
    Dialog {
        id: quitDialog
        objectName: "quitDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Save the changes to %1?").arg(plan.displayName)
        Material.roundedScale: theme.radius
        background: Rectangle { color: theme.background; border.color: win.line; radius: theme.radius }
        footer: DialogButtonBox {
            LayoutMirroring.enabled: win.rightToLeft
            Button { text: qsTr("&Save"); DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole; Material.roundedScale: theme.radius }
            Button { text: qsTr("&Don't Save"); DialogButtonBox.buttonRole: DialogButtonBox.DestructiveRole; Material.roundedScale: theme.radius }
            Button { text: qsTr("&Cancel"); DialogButtonBox.buttonRole: DialogButtonBox.RejectRole; Material.roundedScale: theme.radius }
            onAccepted: quitDialog.accept()
            onRejected: quitDialog.reject()
            onClicked: (button) => {
                if (button.DialogButtonBox.buttonRole === DialogButtonBox.DestructiveRole) {
                    quitDialog.close()
                    const action = win.afterSave
                    win.afterSave = ""
                    // Dropping the changes: mark them as seen so the close isn't asked again.
                    if (action === "quit") Qt.exit(0)
                    else win.carryOn(action)
                }
            }
        }
        onAccepted: backend.save(win.afterSave)
        onRejected: win.afterSave = ""
        ColumnLayout {
            LayoutMirroring.enabled: win.rightToLeft
            Label {
                Layout.preferredWidth: 360
                wrapMode: Text.Wrap
                color: win.muted
                text: qsTr("Your changes are lost if you don't save them.")
            }
        }
    }

    GuideDialog { id: guide }

    // A legend entry's text, written by hand: for a type standing in for one
    // GDTF Share does not have, the legend (and the report) says the one meant.
    Dialog {
        id: legendDialog
        objectName: "legendDialog"
        property string key
        property var own: ({})
        anchors.centerIn: Overlay.overlay
        width: 420
        modal: true
        title: qsTr("Its text in the legend")
        standardButtons: Dialog.Ok | Dialog.Cancel
        Material.roundedScale: theme.radius
        function edit(key) {
            legendDialog.key = key
            own = plan.legendText(key)
            legendName.text = own.name || ""
            legendMode.text = own.mode || ""
            legendChannels.text = own.channels || ""
            legendBeam.text = own.beam || ""
            legendNote.text = own.note || ""
            open()
            legendName.forceActiveFocus()
        }
        onAccepted: plan.setLegendText(key, { name: legendName.text, mode: legendMode.text, channels: legendChannels.text,
                                              beam: legendBeam.text, note: legendNote.text })
        ColumnLayout {
            anchors.fill: parent
            spacing: 8
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: win.muted
                font.pixelSize: 12
                text: qsTr("For every fixture of this type. Left empty, a line keeps the type's own, shown greyed.")
            }
            TextField { id: legendName; objectName: "legendName"; Layout.fillWidth: true; placeholderText: qsTr("Name: %1").arg(legendDialog.own.ownName || "") }
            TextField { id: legendMode; objectName: "legendMode"; Layout.fillWidth: true; placeholderText: qsTr("Mode: %1").arg(legendDialog.own.ownMode || "") }
            RowLayout {
                Layout.fillWidth: true
                TextField { id: legendChannels; objectName: "legendChannels"; Layout.fillWidth: true; placeholderText: qsTr("Channels: %1").arg(legendDialog.own.ownChannels || "") }
                TextField { id: legendBeam; objectName: "legendBeam"; Layout.fillWidth: true; placeholderText: qsTr("Beam °: %1").arg(legendDialog.own.ownBeam || "—") }
            }
            TextField { id: legendNote; objectName: "legendNote"; Layout.fillWidth: true; placeholderText: qsTr("A line of your own (optional)") }
            Button {
                text: qsTr("Back to the type's own")
                flat: true
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: { plan.resetLegendText(legendDialog.key); legendDialog.close() }
            }
        }
    }

    // A note of a drawing page: written when put down, edited after.
    Dialog {
        id: sheetNoteDialog
        objectName: "sheetNoteDialog"
        property string id: ""
        property string page: ""
        property point at
        property point tip
        anchors.centerIn: Overlay.overlay
        width: 420
        modal: true
        title: id === "" ? qsTr("A note on this page") : qsTr("The note's text")
        standardButtons: Dialog.Ok | Dialog.Cancel
        Material.roundedScale: theme.radius
        function create(page, at, tip) {
            id = ""
            sheetNoteDialog.page = page
            sheetNoteDialog.at = at
            sheetNoteDialog.tip = tip
            sheetNoteText.text = ""
            open()
            sheetNoteText.forceActiveFocus()
        }
        function edit(noteId) {
            id = noteId
            sheetNoteText.text = plan.sheetNote(noteId).text || ""
            open()
            sheetNoteText.forceActiveFocus()
            sheetNoteText.selectAll()
        }
        onAccepted: {
            if (id !== "") plan.setSheetNoteText(id, sheetNoteText.text)
            else if (sheetNoteText.text.trim() !== "") plan.addSheetNote(page, at.x, at.y, tip.x, tip.y, sheetNoteText.text)
        }
        ColumnLayout {
            anchors.fill: parent
            spacing: 8
            TextArea {
                id: sheetNoteText
                objectName: "sheetNoteText"
                Layout.fillWidth: true
                Layout.preferredHeight: 110
                wrapMode: TextEdit.Wrap
                placeholderText: qsTr("Its text; Enter for a new line")
            }
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: win.line
            radius: theme.radius
        }

        GridLayout {
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            columns: 4
            columnSpacing: 20
            rowSpacing: 6

            Repeater {
                model: [
                    { keys: qsTr("Click"), action: qsTr("Select; drag to move") },
                    { keys: qsTr("Wheel"), action: qsTr("Zoom; right or middle drag pans") },
                    { keys: qsTr("Right click"), action: qsTr("Copy, cut, paste here, duplicate, delete") },
                    { keys: "Space", action: qsTr("Hang the chosen fixture type under the pointer") },
                    { keys: "P", action: qsTr("Draw a pipe") },
                    { keys: "P", action: qsTr("With a truss picked below the plan: lay it a section a click, snapping onto its ends; R turns the section, Esc stops") },
                    { keys: "M", action: qsTr("Lay a measuring tape") },
                    { keys: "Shift+M", action: qsTr("Magnet on or off") },
                    { keys: "S", action: qsTr("Draw shapes: rectangles, ellipses, lines, arrows, boxes and drapes") },
                    { keys: "Shift+D", action: qsTr("Spread the selected fixtures evenly between two clicks, on the plan or in the front or side view") },
                    { keys: "X · Y · Z", action: qsTr("Line the selection up across, up and down stage, or in height") },
                    { keys: "Ctrl+G", action: qsTr("Group the selection (groups too, into a group of groups); Ctrl+Shift+G takes off a level") },
                    { keys: "Alt+G", action: qsTr("Through a group of groups: into it, then on; Alt+Shift+G back up (AltGr too)") },
                    { keys: "C", action: qsTr("In 3D: from above in perspective, from the front, from the side, three quarters, in turn") },
                    { keys: "4", action: qsTr("All four views: the top, front, side and 3D; in an elevation, drag to move across and up") },
                    { keys: "R", action: qsTr("Turns in the view under the pointer: about the vertical on the plan, about the other axes in the front and side views. A group or a truss with its fixtures turns as one about its middle") },
                    { keys: "Alt+click", action: qsTr("Pick one thing out of its group") },
                    { keys: "Ctrl+click", action: qsTr("In a group looked through (Alt+click, Alt+G): adds what is in it, one by one") },
                    { keys: "Alt / AltGr", action: qsTr("Hanging or dropping a fixture: on the chord under the pointer, a square truss's top one") },
                    { keys: qsTr("Drag a label"), action: qsTr("Move a pipe's name, a fixture's ID or its patch off its place") },
                    { keys: "Esc", action: qsTr("Back to selecting") },
                    { keys: "Del", action: qsTr("Delete") },
                    { keys: "Ctrl+D", action: qsTr("Duplicate") },
                    { keys: "Ctrl+C  Ctrl+X", action: qsTr("Copy, cut") },
                    { keys: "Ctrl+V", action: qsTr("Paste under the pointer, in the current layer") },
                    { keys: "R  Shift+R", action: qsTr("Rotate 90°") },
                    { keys: qsTr("Alt + scroll"), action: qsTr("Turn freely, with the trackpad too; Shift for 15° steps") },
                    { keys: qsTr("R + wheel"), action: qsTr("Hold R and turn the mouse wheel: the same") },
                    { keys: qsTr("Arrows"), action: qsTr("Nudge 10 cm; with Shift, 1 m") },
                    { keys: "D", action: qsTr("Spread along the pipe") },
                    { keys: "T", action: qsTr("Select all of the same type") },
                    { keys: "Ctrl+A", action: qsTr("Select everything") },
                    { keys: "N", action: qsTr("Number fixtures") },
                    { keys: "A", action: qsTr("Patch fixtures") },
                    { keys: "U", action: qsTr("Unpatch") },
                    { keys: "L", action: qsTr("Show or hide addresses") },
                    { keys: "Tab", action: qsTr("Plot, 3D, preview or patch list") },
                    { keys: "Shift+Tab", action: qsTr("The plot's views in turn: top, front, back, sides, all four") },
                    { keys: "3", action: qsTr("The rig in 3D") },
                    { keys: "K", action: qsTr("Sketch look in 3D: lines, fixtures as boxes") },
                    { keys: "O", action: qsTr("Simulate: light the rig from the programmer") },
                    { keys: "W", action: qsTr("Aim the selected fixtures with a click in 3D") },
                    { keys: "F", action: qsTr("Fit every view of the plot in its window") },
                    { keys: "H", action: qsTr("Hang hoists: a click on a truss") },
                    { keys: "Shift+P", action: qsTr("Paper view: the plot black on white") },
                    { keys: "Shift+H", action: qsTr("Trusses as they hang on their chains") },
                    { keys: "Shift+F", action: qsTr("Top view: tilted structures laid flat, or as they hang") },
                    { keys: "/", action: qsTr("Search the library") },
                    { keys: "I", action: qsTr("Add .gdtf files") },
                    { keys: "G", action: qsTr("GDTF Share") },
                    { keys: "Ctrl+Z", action: qsTr("Undo; Ctrl+Shift+Z redoes") },
                    { keys: "Ctrl+O  Ctrl+S", action: qsTr("Open, save") },
                    { keys: "Ctrl+Shift+S", action: qsTr("Save under another name") },
                    { keys: "Ctrl+E", action: qsTr("Export MVR for the console") },
                    { keys: "Ctrl+P", action: qsTr("Export a PDF") },
                    { keys: "Ctrl+Shift+E", action: qsTr("Export the patch list") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "F1", action: qsTr("The user guide, in English or French (also under ⚙)") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 12
                    Layout.columnSpan: 2
                    Label {
                        Layout.preferredWidth: 110
                        text: modelData.keys
                        color: theme.accentText
                        font.bold: true
                        Layout.alignment: Qt.AlignTop
                    }
                    // Whole, on as many lines as it takes.
                    Label { Layout.preferredWidth: 330; text: modelData.action; wrapMode: Text.Wrap }
                }
            }
        }
    }
}
