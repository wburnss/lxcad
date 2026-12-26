import QtQuick
import QtQuick.Controls
import Lxplot

// The rig seen square on: from the front (the audience's side), the back,
// or either side. Click to pick, drag to move across and up, a band to pick
// several, R or Alt with the wheel to turn in this view's plane, right drag
// to pan. With the Draw tool, shapes are drawn in it: boxes and drapes go
// into the room, the other shapes, notes and dimensions belong to the view.
Item {
    id: pane
    property string view: "front"
    property string title: ({ front: qsTr("Front, from the audience"), back: qsTr("Back, from upstage"),
                              side: qsTr("Side right, from the audience's right"),
                              sideLeft: qsTr("Side left, from the audience's left") })[view] || ""
    // Turning by hand, as the plan does with R held.
    property bool turned: false
    property real turnTotal: 0
    property real turnApplied: 0
    readonly property alias elevation: elevationView
    // Drawing a shape or a pipe: its first click is down.
    readonly property bool drawing: win.tool === "shape" || win.tool === "pipe"
    readonly property bool piping: win.tool === "pipe"
    // Taking a volume's underside and top off a section standing: two clicks.
    readonly property bool heights: win.tool === "heights"
    property bool started: false
    property point from
    readonly property bool cornerShape: !piping && ["rect", "ellipse", "box", "drape", "note"].indexOf(win.drawShape) >= 0
    clip: true

    function resetTurn() {
        turned = false
        turnTotal = 0
        turnApplied = 0
    }
    function cancelDraw() {
        started = false
        elevationView.pipePreview = false
        elevationView.snapShown = false
    }
    function cancelSpread() { cancelDraw() }
    // Fitted to what is in it again, even after a zoom by hand.
    function fit() {
        area.touched = false
        elevationView.fit()
    }
    onDrawingChanged: cancelDraw()
    onHeightsChanged: cancelDraw()
    onViewChanged: { cancelDraw(); area.touched = false; fitLater.restart() }
    Connections {
        target: win
        function onDrawShapeChanged() { pane.cancelDraw() }
        function onDrawTrussChanged() { pane.cancelDraw() }
    }
    Connections {
        target: backend
        function onMagnetChanged() { elevationView.snapShown = false }
    }

    // Where a click puts a shape's point: on what is near with the magnet, else
    // on a 5 cm grid, a line kept level or upright from its first point; Shift frees it.
    function held(x, y, free) {
        if (free || !backend.magnet) return null
        const p = elevationView.toPlan(x, y)
        const s = plan.objectSnapInView(pane.view, p.x, p.y, 12 * 1000 / elevationView.pxPerMeter)
        return s.x === undefined ? null : Qt.point(s.x, s.y)
    }
    function drawPoint(x, y, free) {
        const h = held(x, y, free)
        if (h !== null) return h
        let p = elevationView.toPlan(x, y)
        if (free) return p
        p = elevationView.snapped(p.x, p.y, 50)
        if (started && !cornerShape) {
            if (Math.abs(p.x - from.x) > Math.abs(p.y - from.y)) p.y = from.y
            else p.x = from.x
        }
        return p
    }
    function showSnap(x, y, free) {
        const s = (pane.drawing || pane.heights) && area.containsMouse ? held(x, y, free) : null
        elevationView.snapShown = s !== null
        if (s !== null) elevationView.snapMark = s
    }
    // The first click its underside, the second its top: the volume tool takes them.
    function pickHeight(x, y, free) {
        const h = held(x, y, free)
        const p = h !== null ? h : elevationView.snapped(elevationView.toPlan(x, y).x, elevationView.toPlan(x, y).y, free ? 0 : 10)
        if (!started) {
            from = p
            started = true
            elevationView.pipeFrom = p
            elevationView.pipeTo = p
            elevationView.pipePreview = true
            return
        }
        const low = Math.min(from.y, p.y), high = Math.max(from.y, p.y)
        cancelDraw()
        if (high - low < 10) return
        win.extrudeBase = Math.round(low)
        win.extrudeTall = Math.round(high - low)
        win.tool = "drawingPick"
    }
    function click(x, y, free) {
        const p = drawPoint(x, y, free)
        if (!piping && win.drawShape === "stand") {
            plan.addShapeInView(pane.view, "stand", p.x, p.y, p.x, p.y)
            return
        }
        if (!started) {
            from = p
            started = true
            elevationView.pipeFrom = p
            elevationView.pipeTo = p
            elevationView.pipePreview = true
            return
        }
        if (piping) {
            // A pipe, then back to picking, as on the plan.
            if (Math.hypot(p.x - from.x, p.y - from.y) > 100)
                plan.addPipeInView(pane.view, from.x, from.y, p.x, p.y, win.drawTruss)
            cancelDraw()
            win.tool = "select"
            return
        }
        if (win.drawShape === "note") {
            // A second click on the first writes it there, with no arrow.
            const near = Math.hypot(p.x - from.x, p.y - from.y) <= 100
            plan.addShapeInView(pane.view, "note", from.x, from.y, near ? from.x : p.x, near ? from.y : p.y)
            cancelDraw()
            win.tool = "select"
            inspector.editText()
            return
        }
        if (Math.hypot(p.x - from.x, p.y - from.y) > 100)
            plan.addShapeInView(pane.view, win.drawShape, from.x, from.y, p.x, p.y)
        // Shapes come one after another until Esc.
        started = false
        elevationView.pipePreview = false
    }

    PlanView {
        id: elevationView
        objectName: (pane.objectName === "soloPane" ? "solo" : pane.view) + "View"
        anchors.fill: parent
        view: pane.view
        plan: backend.plan
        background: win.viewBackground
        foreground: win.viewInk
        muted: win.viewMuted
        accent: theme.accent
        conflict: win.danger
        showHanging: backend.showHanging
        // A box or a drape is drawn across and up, as a rectangle.
        pipeShape: pane.piping ? "line" : win.drawShape === "box" || win.drawShape === "drape" ? "rect" : win.drawShape
        onWidthChanged: fitLater.restart()
        onHeightChanged: fitLater.restart()
    }
    // Fits once it has its size, and again when another plan is opened.
    Timer { id: fitLater; interval: 60; onTriggered: if (!area.touched) elevationView.fit() }
    Connections {
        target: backend.plan
        function onFilePathChanged() { area.touched = false; fitLater.restart() }
    }

    MouseArea {
        id: area
        objectName: (pane.objectName === "soloPane" ? "solo" : pane.view) + "Area"
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
        preventStealing: true
        cursorShape: pane.drawing || pane.heights ? Qt.CrossCursor : Qt.ArrowCursor
        property bool dragging: false
        property bool banding: false
        property bool panning: false
        property bool labelDragging: false
        property bool moved: false
        // Zoomed or panned by hand: it is no longer fitted on its own.
        property bool touched: false
        property point pressAt
        property point pressPlan
        onContainsMouseChanged: {
            if (containsMouse) win.activeView = pane.view
            else elevationView.snapShown = false
        }

        onPressed: (mouse) => {
            win.leaveFields() // the arrows and keys go to the plan again, not a field
            win.activeView = pane.view
            pressAt = Qt.point(mouse.x, mouse.y)
            pressPlan = elevationView.toPlan(mouse.x, mouse.y)
            moved = false
            if (mouse.button !== Qt.LeftButton) {
                panning = true
                return
            }
            if (pane.drawing) {
                pane.click(mouse.x, mouse.y, (mouse.modifiers & Qt.ShiftModifier) !== 0)
                return
            }
            if (pane.heights) {
                pane.pickHeight(mouse.x, mouse.y, (mouse.modifiers & Qt.ShiftModifier) !== 0)
                return
            }
            const additive = (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0
            const alone = (mouse.modifiers & Qt.AltModifier) !== 0
            // A note's text or a dimension's distance is dragged on its own.
            const label = elevationView.labelAt(mouse.x, mouse.y)
            if (!additive && (label.part === "note" || label.part === "dimension")) {
                if (plan.selection.indexOf(label.uuid) < 0) plan.select(label.uuid, false, true)
                plan.beginLabelMove(label.uuid, label.part)
                labelDragging = true
                return
            }
            const hit = plan.itemInView(pane.view, pressPlan.x, pressPlan.y, 8 * 1000 / elevationView.pxPerMeter)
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
                elevationView.panBy(mouse.x - pressAt.x, mouse.y - pressAt.y)
                pressAt = Qt.point(mouse.x, mouse.y)
                touched = true
                return
            }
            const free = (mouse.modifiers & Qt.ShiftModifier) !== 0
            if (pane.drawing) {
                pane.showSnap(mouse.x, mouse.y, free)
                if (pane.started) elevationView.pipeTo = pane.drawPoint(mouse.x, mouse.y, free)
                return
            }
            if (pane.heights) {
                pane.showSnap(mouse.x, mouse.y, free)
                if (pane.started) {
                    const h = pane.held(mouse.x, mouse.y, free)
                    const q = elevationView.toPlan(mouse.x, mouse.y)
                    // Straight up from the first click: only heights count.
                    elevationView.pipeTo = Qt.point(pane.from.x, h !== null ? h.y : q.y)
                }
                return
            }
            if (!(mouse.buttons & Qt.LeftButton)) return
            if (!moved && Math.hypot(mouse.x - pressAt.x, mouse.y - pressAt.y) < 4) return
            const p = elevationView.toPlan(mouse.x, mouse.y)
            // 5 cm steps; Shift moves freely.
            const d = elevationView.snapped(p.x - pressPlan.x, p.y - pressPlan.y, free ? 0 : 50)
            if (labelDragging) {
                moved = true
                plan.moveLabelBy(d.x, d.y)
            } else if (dragging) {
                if (!moved) plan.beginMove()
                moved = true
                plan.moveSelectionInView(pane.view, d.x, d.y)
            } else if (banding) {
                moved = true
                elevationView.band = Qt.rect(pressAt.x, pressAt.y, mouse.x - pressAt.x, mouse.y - pressAt.y)
            }
        }
        onReleased: (mouse) => {
            if (dragging && moved) plan.endMove()
            if (labelDragging) plan.endLabelMove()
            if (banding && moved) {
                const p = elevationView.toPlan(mouse.x, mouse.y)
                plan.selectInView(pane.view, pressPlan.x, pressPlan.y, p.x, p.y, (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0)
            }
            elevationView.band = Qt.rect(0, 0, 0, 0)
            dragging = false
            banding = false
            panning = false
            labelDragging = false
        }
        onWheel: (wheel) => {
            if ((backend.turning || (wheel.modifiers & Qt.AltModifier)) && plan.selection.length > 0) {
                if (!pane.turned) { plan.beginTurn(pane.view); pane.turned = true; pane.turnTotal = 0 }
                const px = Math.abs(wheel.pixelDelta.y) >= Math.abs(wheel.pixelDelta.x) ? wheel.pixelDelta.y : wheel.pixelDelta.x
                const ad = Math.abs(wheel.angleDelta.y) >= Math.abs(wheel.angleDelta.x) ? wheel.angleDelta.y : wheel.angleDelta.x
                pane.turnTotal += px !== 0 ? px * 0.5 : ad / 8
                const step = (wheel.modifiers & Qt.ShiftModifier) ? 15 : 1
                pane.turnApplied = Math.round(pane.turnTotal / step) * step
                plan.turnBy(pane.turnApplied)
                return
            }
            const dy = wheel.angleDelta.y !== 0 ? wheel.angleDelta.y : wheel.pixelDelta.y * 4
            elevationView.zoomAt(Math.pow(1.0015, dy), wheel.x, wheel.y)
            touched = true
        }
        onDoubleClicked: (mouse) => {
            if (pane.drawing || pane.heights) return
            // A note: its words, in the inspector.
            if (plan.selectionInfo.shape === "note") {
                inspector.editText()
                return
            }
            if (plan.itemInView(pane.view, pressPlan.x, pressPlan.y, 8 * 1000 / elevationView.pxPerMeter) === "") {
                touched = false
                elevationView.fit()
            }
        }
    }

    // The view's name, and the angle while turning.
    Label {
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.margins: 8
        text: pane.title
        font.pixelSize: 12
        font.bold: true
        color: win.activeView === pane.view ? theme.accentText : win.viewMuted
    }
    Label {
        visible: pane.turned
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 8
        text: (pane.turnApplied > 0 ? "+" : "") + pane.turnApplied + "°"
        font.pixelSize: 13
        color: theme.accentText
    }
    // What a click does while drawing.
    Rectangle {
        visible: (pane.drawing || pane.heights) && area.containsMouse
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: 8
        width: hint.implicitWidth + 24
        height: hint.implicitHeight + 12
        radius: Math.min(6, theme.radius)
        color: theme.accent
        Label {
            id: hint
            anchors.centerIn: parent
            color: theme.accentForeground
            font.pixelSize: 12
            text: pane.heights ? (pane.started ? qsTr("Click its top · it holds on the section's lines · Shift off them · Esc to cancel")
                                               : qsTr("Click the volume's underside on the section · Esc to cancel"))
                  : pane.piping ? (pane.started ? qsTr("Click where the pipe ends · level or upright, Shift for any slope · Esc to stop")
                                              : qsTr("Click where the pipe starts, at its height · Esc to stop"))
                  : win.drawShape === "stand" ? qsTr("Click where the stand goes, at the height of its top · Esc to stop")
                  : !pane.started ? (win.drawShape === "note" ? qsTr("Click what the note points at · click there again for no arrow · Esc to stop")
                                     : qsTr("Click where the shape starts · Esc to stop"))
                  : win.drawShape === "box" ? qsTr("Click the opposite corner: its width and height; it is a metre deep · Esc to cancel")
                  : win.drawShape === "drape" ? qsTr("Click the opposite corner: its width, from its top to its hem · Esc to cancel")
                  : win.drawShape === "note" ? qsTr("Click where the text goes · Esc to cancel")
                  : pane.cornerShape ? qsTr("Click the opposite corner · Shift off the grid · Esc to cancel")
                  : qsTr("Click where it ends · Shift for any angle · Esc to cancel")
        }
    }
}
