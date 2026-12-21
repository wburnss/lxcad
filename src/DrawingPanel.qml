import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A CAD drawing laid under the plan: its units, where it lies, its layers,
// and the tools that work from it (its 0, volumes from its outlines).
Dialog {
    id: dialog
    objectName: "drawingDialog"
    property string uuid: ""
    readonly property var info: uuid !== "" ? plan.underlayInfo(uuid, plan.revision) : ({})
    readonly property var layers: uuid !== "" ? plan.underlayLayers(uuid, plan.revision) : []
    // Asks the window to pick a point of the plan, or to make volumes.
    signal pickZero(string uuid)
    signal pick(string uuid)
    // All of one of its layers picked, to choose what it becomes.
    signal pickLayer(string uuid, string layer)
    signal stand(string uuid)
    signal measure(string uuid)
    readonly property bool paper: (info.paperMm || 0) > 0
    readonly property bool standing: info.standing === true

    anchors.centerIn: Overlay.overlay
    width: Math.min(460, Overlay.overlay ? Overlay.overlay.width - 40 : 460)
    height: Math.min(implicitHeight, Overlay.overlay ? Overlay.overlay.height - 40 : 700)
    modal: true
    title: info.name || qsTr("Drawing")
    Material.roundedScale: theme.radius
    background: Rectangle { color: theme.background; border.color: win.line; radius: theme.radius }
    standardButtons: Dialog.Close

    function openFor(uuid) { dialog.uuid = uuid; dialog.open() }
    function meters(mm) { return mm === undefined ? "" : (mm / 1000).toLocaleString(Qt.locale(), 'f', 2) }
    function number(text) {
        let n = Number.fromLocaleString(Qt.locale(), text.trim())
        if (isNaN(n)) n = parseFloat(text.replace(",", "."))
        return n
    }
    // The units a drawing can be in: mm a unit.
    readonly property var units: [
        { mm: 1, label: qsTr("Millimetres") }, { mm: 10, label: qsTr("Centimetres") }, { mm: 1000, label: qsTr("Metres") },
        { mm: 25.4, label: qsTr("Inches") }, { mm: 304.8, label: qsTr("Feet") }
    ]
    function unitIndex(mm) {
        for (let i = 0; i < units.length; ++i) if (Math.abs(units[i].mm - mm) < 1e-6) return i
        return -1
    }

    ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true
        ColumnLayout {
            width: parent.width
            spacing: 10

            InspectorField {
                Layout.fillWidth: true
                label: qsTr("Name")
                value: dialog.info.name || ""
                onCommitted: (t) => plan.setUnderlay(dialog.uuid, "name", t)
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: win.muted
                font.pixelSize: 12
                text: qsTr("%1 × %2 m · %Ln lines", "", dialog.info.paths || 0)
                      .arg(dialog.meters(dialog.info.width)).arg(dialog.meters(dialog.info.height))
                      + ((dialog.info.texts || 0) > 0 ? " · " + qsTr("%Ln texts", "", dialog.info.texts) : "")
            }

            // A PDF's scale: its 1:n, as printed on it, or measured.
            InspectorField {
                objectName: "drawingScale"
                visible: dialog.paper
                Layout.fillWidth: true
                label: qsTr("Scale 1:")
                numeric: true
                value: dialog.info.scale !== undefined ? Number(dialog.info.scale).toLocaleString(Qt.locale(), 'f', dialog.info.scale % 1 === 0 ? 0 : 1) : ""
                onCommitted: (t) => { const n = dialog.number(t); if (n > 0) plan.setUnderlay(dialog.uuid, "scale", n) }
            }
            Label {
                visible: dialog.paper
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.pixelSize: 11
                color: win.muted
                text: qsTr("A PDF does not say how big the room is: give the scale it was printed at, or measure a length you know on it.")
            }
            Button {
                objectName: "drawingMeasure"
                visible: !dialog.standing
                Layout.fillWidth: true
                text: qsTr("Scale it from a length you know…")
                Material.roundedScale: theme.radius
                onClicked: { dialog.close(); dialog.measure(dialog.uuid) }
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: qsTr("Click two points of the drawing (the ends of a ruler, a dimension, a wall), then give how far apart they really are")
            }

            // The drawing's units: as the file says, or as it seems to be drawn.
            ColumnLayout {
                visible: !dialog.paper
                Layout.fillWidth: true
                spacing: 2
                Label { text: qsTr("Drawn in"); font.pixelSize: 11; color: win.muted }
                ComboBox {
                    id: unitBox
                    objectName: "drawingUnits"
                    Layout.fillWidth: true
                    model: dialog.units.map(u => u.label)
                    currentIndex: dialog.unitIndex(dialog.info.unitMm || 1)
                    Material.roundedScale: theme.radius
                    onActivated: (i) => plan.setUnderlay(dialog.uuid, "unitMm", dialog.units[i].mm)
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    font.pixelSize: 11
                    color: win.muted
                    readonly property int said: dialog.unitIndex(dialog.info.fileUnitMm || 0)
                    text: said >= 0 ? qsTr("The file says %1.").arg(dialog.units[said].label.toLowerCase())
                                    : qsTr("The file does not say: guessed from its size. Check a distance you know with a tape (M).")
                }
            }

            // Where it lies: its 0 on the plan, and turned.
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                InspectorField {
                    Layout.fillWidth: true
                    label: dialog.standing ? qsTr("Stands at X") : qsTr("Its 0 at X")
                    suffix: "m"
                    numeric: true
                    value: dialog.meters(dialog.info.x)
                    onCommitted: (t) => { const n = dialog.number(t); if (!isNaN(n)) plan.setUnderlay(dialog.uuid, "x", n * 1000) }
                }
                InspectorField {
                    Layout.fillWidth: true
                    label: qsTr("Y")
                    suffix: "m"
                    numeric: true
                    value: dialog.meters(dialog.info.y)
                    onCommitted: (t) => { const n = dialog.number(t); if (!isNaN(n)) plan.setUnderlay(dialog.uuid, "y", n * 1000) }
                }
                InspectorField {
                    Layout.fillWidth: true
                    label: dialog.standing ? qsTr("Runs toward") : qsTr("Turned")
                    suffix: "°"
                    numeric: true
                    value: dialog.info.rotation !== undefined ? Number(dialog.info.rotation).toLocaleString(Qt.locale(), 'f', 1) : ""
                    onCommitted: (t) => { const n = dialog.number(t); if (!isNaN(n)) plan.setUnderlay(dialog.uuid, "rotation", n) }
                }
            }
            // A section: stood up in the room, or laid flat again.
            Label {
                visible: dialog.standing
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.pixelSize: 11
                color: win.muted
                text: qsTr("It stands in the room as a section: in the front and side views and in 3D. X and Y are where its floor point stands; it runs the way it is turned.")
            }
            Button {
                objectName: "drawingStand"
                Layout.fillWidth: true
                text: dialog.standing ? qsTr("Lay it flat again") : qsTr("Stand it up as a section…")
                Material.roundedScale: theme.radius
                onClicked: {
                    if (dialog.standing) {
                        plan.layUnderlayFlat(dialog.uuid)
                        return
                    }
                    dialog.close()
                    dialog.stand(dialog.uuid)
                }
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: qsTr("A section or an elevation of the venue: click a point of it on the floor, where that point is on the plan, then which way it runs")
            }
            Button {
                objectName: "drawingZero"
                visible: !dialog.standing
                Layout.fillWidth: true
                text: qsTr("Pick the plan's 0 on the drawing…")
                Material.roundedScale: theme.radius
                onClicked: { dialog.close(); dialog.pickZero(dialog.uuid) }
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: qsTr("Click a point of the drawing, the middle of the stage's edge say: the drawing moves so it is the plan's 0")
            }
            Button {
                objectName: "drawingPick"
                visible: !dialog.standing
                Layout.fillWidth: true
                text: qsTr("Pick on the drawing…")
                Material.roundedScale: theme.radius
                onClicked: { dialog.close(); dialog.pick(dialog.uuid) }
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: qsTr("Click a line or an outline of the drawing, then choose what it becomes: a volume, a wall, a crash barrier, a sub, a line array, a door, a drape or a pipe")
            }
            CheckBox {
                objectName: "drawingColors"
                text: qsTr("In its layers' colors")
                checked: dialog.info.ownColors === true
                onToggled: plan.setUnderlay(dialog.uuid, "ownColors", checked)
            }

            // Its layers, each shown or not.
            RowLayout {
                Layout.fillWidth: true
                Label { Layout.fillWidth: true; text: qsTr("Its layers"); font.bold: true }
                Button { text: qsTr("All"); flat: true; onClicked: plan.setUnderlayLayers(dialog.uuid, true) }
                Button { text: qsTr("None"); flat: true; onClicked: plan.setUnderlayLayers(dialog.uuid, false) }
            }
            Repeater {
                model: dialog.layers
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 8
                    CheckBox {
                        checked: modelData.visible
                        onToggled: plan.setUnderlayLayer(dialog.uuid, modelData.name, checked)
                        topPadding: 0
                        bottomPadding: 0
                    }
                    Rectangle { width: 12; height: 12; radius: 6; color: modelData.color }
                    Label { Layout.fillWidth: true; text: modelData.name; elide: Text.ElideRight; opacity: modelData.visible ? 1 : 0.5 }
                    Label { text: modelData.count; color: win.muted; font.pixelSize: 11 }
                    ToolButton {
                        objectName: "layerPick"
                        visible: !dialog.standing
                        text: qsTr("Make…")
                        font.pixelSize: 11
                        topPadding: 0
                        bottomPadding: 0
                        onClicked: { const u = dialog.uuid; dialog.close(); dialog.pickLayer(u, modelData.name) }
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Pick every line of this layer, then choose what they become: walls, crash barriers, drapes, volumes, doors, subs, a line array or pipes")
                    }
                    ToolButton {
                        objectName: "layerPipes"
                        visible: !dialog.standing
                        text: qsTr("Pipes")
                        font.pixelSize: 11
                        topPadding: 0
                        bottomPadding: 0
                        onClicked: {
                            const n = plan.pipesFromUnderlay(dialog.uuid, modelData.name, 1000)
                            backend.say(n > 0 ? qsTr("%Ln pipes made from the lines of %1", "", n).arg(modelData.name)
                                              : qsTr("No straight line 1 m long or more on %1 that is not a pipe already").arg(modelData.name))
                            if (n > 0) dialog.close()
                        }
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("A pipe along every straight line of this layer 1 m long or more, pieces in line joined, numbered from the bottom of the drawing up")
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                visible: (dialog.info.skipped || "") !== ""
                wrapMode: Text.WordWrap
                font.pixelSize: 11
                color: win.muted
                text: qsTr("Left out: %1").arg(dialog.info.skipped || "")
            }
            Button {
                objectName: "drawingRemove"
                Layout.fillWidth: true
                text: qsTr("Take the drawing away")
                flat: true
                Material.foreground: win.danger
                onClicked: { const u = dialog.uuid; dialog.close(); plan.removeUnderlay(u) }
            }
        }
    }
}
