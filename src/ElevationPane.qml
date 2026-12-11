import QtQuick
import QtQuick.Controls
import Rigplan

// The rig seen from the front (the audience's side) or from the side (stage
// left, the audience's right): click to pick, drag to move across and up, a band to pick several,
// R or Alt with the wheel to turn in this view's plane, right drag to pan.
Item {
    id: pane
    property string view: "front"
    property string title
    // Turning by hand, as the plan does with R held.
    property bool turned: false
    property real turnTotal: 0
    property real turnApplied: 0
    readonly property alias elevation: elevationView
    clip: true

    function resetTurn() {
        turned = false
        turnTotal = 0
        turnApplied = 0
    }

    PlanView {
        id: elevationView
        objectName: pane.view + "View"
        anchors.fill: parent
        view: pane.view
        plan: backend.plan
        background: theme.background
        foreground: theme.foreground
        muted: win.muted
        accent: theme.accent
        conflict: win.danger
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
        objectName: pane.view + "Area"
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
        preventStealing: true
        property bool dragging: false
        property bool banding: false
        property bool panning: false
        property bool moved: false
        // Zoomed or panned by hand: it is no longer fitted on its own.
        property bool touched: false
        property point pressAt
        property point pressPlan
        onContainsMouseChanged: if (containsMouse) win.activeView = pane.view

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
            const additive = (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0
            const alone = (mouse.modifiers & Qt.AltModifier) !== 0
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
            if (!(mouse.buttons & Qt.LeftButton)) return
            if (!moved && Math.hypot(mouse.x - pressAt.x, mouse.y - pressAt.y) < 4) return
            if (dragging) {
                if (!moved) plan.beginMove()
                moved = true
                const p = elevationView.toPlan(mouse.x, mouse.y)
                // 5 cm steps; Shift moves freely.
                const d = elevationView.snapped(p.x - pressPlan.x, p.y - pressPlan.y, (mouse.modifiers & Qt.ShiftModifier) ? 0 : 50)
                if (pane.view === "front") plan.moveSelection3d(d.x, 0, d.y)
                else plan.moveSelection3d(0, d.x, d.y)
            } else if (banding) {
                moved = true
                elevationView.band = Qt.rect(pressAt.x, pressAt.y, mouse.x - pressAt.x, mouse.y - pressAt.y)
            }
        }
        onReleased: (mouse) => {
            if (dragging && moved) plan.endMove()
            if (banding && moved) {
                const p = elevationView.toPlan(mouse.x, mouse.y)
                plan.selectInView(pane.view, pressPlan.x, pressPlan.y, p.x, p.y, (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0)
            }
            elevationView.band = Qt.rect(0, 0, 0, 0)
            dragging = false
            banding = false
            panning = false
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
        color: win.activeView === pane.view ? theme.accent : win.muted
    }
    Label {
        visible: pane.turned
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 8
        text: (pane.turnApplied > 0 ? "+" : "") + pane.turnApplied + "°"
        font.pixelSize: 13
        color: theme.accent
    }
}
