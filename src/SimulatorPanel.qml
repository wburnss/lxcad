import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The simulator's programmer: what the selected fixtures do (intensity,
// position, color, zoom, strobe), aiming them with a click in the 3D view,
// and snapshots of it all kept in the plan.
Rectangle {
    id: panel
    objectName: "simulatorPanel"
    readonly property var sim: backend.simulator
    readonly property var controls: sim.controls
    readonly property var values: sim.values
    readonly property bool any: (controls.fixtures || 0) > 0
    // Clicks in the 3D view aim the selection.
    property bool aiming: false
    color: win.panel
    border.color: win.line
    radius: theme.radius
    implicitHeight: column.implicitHeight + 24

    function percent(v) { return Math.round(v * 100) + " %" }
    function degrees(v) { return Math.round(v) + "°" }

    // One setting: its name, a slider, and its value.
    component Setting: RowLayout {
        id: setting
        property string label
        property string attribute
        property real from: 0
        property real to: 1
        property real value: 0
        property var format: (v) => v.toFixed(1)
        Layout.fillWidth: true
        spacing: 8
        Label {
            text: setting.label
            Layout.preferredWidth: 64
            color: win.muted
            font.pixelSize: 12
        }
        Slider {
            id: slider
            objectName: "sim_" + setting.attribute
            Layout.fillWidth: true
            from: setting.from
            to: setting.to
            focusPolicy: Qt.NoFocus
            onMoved: panel.sim.set(setting.attribute, value)
            // Follows the selection, except while it is being dragged.
            Binding on value { value: setting.value; when: !slider.pressed }
        }
        Label {
            text: setting.format(slider.value)
            Layout.preferredWidth: 44
            horizontalAlignment: Text.AlignRight
            font.pixelSize: 12
        }
    }

    ColumnLayout {
        id: column
        x: 12
        y: 12
        width: parent.width - 24
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            Label { text: qsTr("Programmer"); font.bold: true }
            Item { Layout.fillWidth: true }
            Button {
                objectName: "simRelease"
                text: qsTr("Release")
                enabled: Object.keys(panel.values).length > 0
                flat: true
                focusPolicy: Qt.NoFocus
                font.pixelSize: 12
                implicitHeight: 30
                topInset: 0
                bottomInset: 0
                Material.roundedScale: theme.radius
                ToolTip.visible: hovered
                ToolTip.text: qsTr("The selected fixtures go back to rest")
                ToolTip.delay: 600
                onClicked: panel.sim.release()
            }
            Button {
                objectName: "simReleaseAll"
                text: qsTr("Release all")
                enabled: panel.sim.programmed > 0
                flat: true
                focusPolicy: Qt.NoFocus
                font.pixelSize: 12
                implicitHeight: 30
                topInset: 0
                bottomInset: 0
                Material.roundedScale: theme.radius
                onClicked: panel.sim.releaseAll()
            }
        }

        Label {
            Layout.fillWidth: true
            visible: !panel.any
            wrapMode: Text.Wrap
            color: win.muted
            font.pixelSize: 12
            text: qsTr("Select fixtures, in the 3D view or on the plan, to set what they do.")
        }

        ColumnLayout {
            Layout.fillWidth: true
            visible: panel.any
            spacing: 2

            Label {
                color: win.muted
                font.pixelSize: 11
                text: qsTr("%Ln fixtures selected", "", panel.controls.fixtures || 0)
            }

            RowLayout {
                Layout.fillWidth: true
                visible: panel.controls.dimmer === true
                Setting {
                    label: qsTr("Intensity")
                    attribute: "dimmer"
                    value: panel.values.dimmer !== undefined ? panel.values.dimmer : 0
                    format: panel.percent
                }
                Button {
                    objectName: "simFull"
                    text: qsTr("Full")
                    flat: true
                    focusPolicy: Qt.NoFocus
                    font.pixelSize: 12
                    implicitHeight: 30
                    implicitWidth: 44
                    topInset: 0
                    bottomInset: 0
                    Material.roundedScale: theme.radius
                    onClicked: panel.sim.set("dimmer", 1)
                }
            }

            Setting {
                visible: panel.controls.pan !== undefined
                label: qsTr("Pan")
                attribute: "pan"
                from: panel.controls.pan ? panel.controls.pan.min : -270
                to: panel.controls.pan ? panel.controls.pan.max : 270
                value: panel.values.pan !== undefined ? panel.values.pan : 0
                format: panel.degrees
            }
            Setting {
                visible: panel.controls.tilt !== undefined
                label: qsTr("Tilt")
                attribute: "tilt"
                from: panel.controls.tilt ? panel.controls.tilt.min : -135
                to: panel.controls.tilt ? panel.controls.tilt.max : 135
                value: panel.values.tilt !== undefined ? panel.values.tilt : 0
                format: panel.degrees
            }
            Button {
                objectName: "simAim"
                visible: panel.controls.pan !== undefined || panel.controls.tilt !== undefined
                Layout.fillWidth: true
                text: panel.aiming ? qsTr("Click or drag where they point · Esc to stop") : qsTr("Aim with a click")
                checkable: true
                checked: panel.aiming
                highlighted: panel.aiming
                // Drawn by hand: lit, Material writes it white whatever the accent.
                contentItem: Label {
                    text: parent.text
                    font: parent.font
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    color: !parent.enabled ? parent.Material.hintTextColor : parent.highlighted ? theme.accentForeground : parent.Material.foreground
                }
                focusPolicy: Qt.NoFocus
                font.pixelSize: 12
                implicitHeight: 32
                topInset: 0
                bottomInset: 0
                Material.roundedScale: theme.radius
                Material.foreground: panel.aiming ? theme.accentForeground : theme.foreground
                ToolTip.visible: hovered && !panel.aiming
                ToolTip.text: qsTr("Then click in the 3D view: the selected fixtures turn to point there (W)")
                ToolTip.delay: 600
                onClicked: panel.aiming = !panel.aiming
            }

            // Colors: the light's own mix, or its wheel's filters.
            Flow {
                Layout.fillWidth: true
                Layout.topMargin: 4
                visible: panel.controls.color !== undefined
                spacing: 4
                Repeater {
                    model: panel.controls.color === "wheel" ? (panel.controls.wheel || [])
                           : ["#ffffff", "#ffd9a8", "#ff0000", "#ff7a00", "#ffd000", "#3cff00", "#00ffd0",
                              "#00b0ff", "#0030ff", "#5a00ff", "#c000ff", "#ff00a0", "#ff6080"]
                    Rectangle {
                        id: swatch
                        required property string modelData
                        required property int index
                        objectName: "simColor_" + index
                        readonly property bool current: (panel.values.color || "") === modelData
                        width: 20
                        height: 20
                        radius: 10
                        color: modelData
                        border.width: current ? 3 : 1
                        border.color: current ? theme.foreground : win.line
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                        // Its own, as a button's: a passive tap goes on to the 3D view
                        // under the panel, which takes it for a click on nothing and
                        // clears the selection.
                        TapHandler {
                            gesturePolicy: TapHandler.ReleaseWithinBounds
                            onTapped: panel.sim.set("color", swatch.modelData)
                        }
                    }
                }
            }

            // Gobos: the first wheel's, as the first selected light has them.
            Label {
                visible: panel.controls.gobos !== undefined
                Layout.topMargin: 6
                text: qsTr("Gobo")
                color: win.muted
            }
            Flow {
                Layout.fillWidth: true
                visible: panel.controls.gobos !== undefined
                spacing: 4
                Repeater {
                    model: panel.controls.gobos || []
                    Rectangle {
                        id: gobo
                        required property var modelData
                        readonly property bool current: (panel.values.gobo || 1) === modelData.slot
                        width: 34
                        height: 34
                        radius: 17
                        color: "black"
                        border.width: current ? 3 : 1
                        border.color: current ? theme.accent : win.line
                        Image {
                            anchors.fill: parent
                            anchors.margins: 3
                            source: gobo.modelData.image || "qrc:/spot.png"
                            sourceSize: Qt.size(64, 64)
                            fillMode: Image.PreserveAspectFit
                            smooth: true
                        }
                        HoverHandler { id: goboHover; cursorShape: Qt.PointingHandCursor }
                        ToolTip.visible: goboHover.hovered
                        ToolTip.text: gobo.modelData.name || qsTr("No gobo")
                        ToolTip.delay: 400
                        TapHandler {
                            gesturePolicy: TapHandler.ReleaseWithinBounds
                            onTapped: panel.sim.set("gobo", gobo.modelData.slot)
                        }
                    }
                }
            }

            Setting {
                visible: panel.controls.zoom !== undefined
                label: qsTr("Zoom")
                attribute: "zoom"
                from: panel.controls.zoom ? panel.controls.zoom.min : 5
                to: panel.controls.zoom ? panel.controls.zoom.max : 50
                value: panel.values.zoom !== undefined ? panel.values.zoom
                       : panel.controls.zoom ? (panel.controls.zoom.min + panel.controls.zoom.max) / 2 : 20
                format: panel.degrees
            }
            Setting {
                visible: panel.controls.strobe !== undefined
                label: qsTr("Strobe")
                attribute: "strobe"
                to: panel.controls.strobe ? panel.controls.strobe.max : 20
                value: panel.values.strobe !== undefined ? panel.values.strobe : 0
                format: (v) => v < 0.05 ? qsTr("Off") : qsTr("%1 Hz").arg(v.toFixed(1))
            }
        }

        Rectangle { Layout.fillWidth: true; Layout.topMargin: 4; Layout.preferredHeight: 1; color: win.line }

        // Snapshots: the whole programmer, kept in the plan.
        Label { text: qsTr("Snapshots"); font.bold: true }
        Repeater {
            model: plan.snapshots
            delegate: RowLayout {
                id: snapshot
                required property var modelData
                required property int index
                property bool renaming: false
                Layout.fillWidth: true
                spacing: 4
                Button {
                    objectName: "snapshot_" + snapshot.index
                    visible: !snapshot.renaming
                    Layout.fillWidth: true
                    text: snapshot.modelData.name
                    flat: true
                    focusPolicy: Qt.NoFocus
                    font.pixelSize: 12
                    implicitHeight: 30
                    topInset: 0
                    bottomInset: 0
                    Material.roundedScale: theme.radius
                    contentItem: Label {
                        text: parent.text
                        font: parent.font
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignLeft
                        verticalAlignment: Text.AlignVCenter
                    }
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Click to bring it back, double click to rename it")
                    ToolTip.delay: 600
                    onClicked: panel.sim.recallSnapshot(snapshot.index)
                    onDoubleClicked: { snapshot.renaming = true; renameField.forceActiveFocus(); renameField.selectAll() }
                }
                TextField {
                    id: renameField
                    visible: snapshot.renaming
                    Layout.fillWidth: true
                    text: snapshot.modelData.name
                    font.pixelSize: 12
                    Material.roundedScale: theme.radius
                    onAccepted: { panel.sim.renameSnapshot(snapshot.index, text); snapshot.renaming = false }
                    onActiveFocusChanged: if (!activeFocus) snapshot.renaming = false
                    Keys.onEscapePressed: snapshot.renaming = false
                }
                Button {
                    text: "×"
                    flat: true
                    focusPolicy: Qt.NoFocus
                    implicitWidth: 30
                    implicitHeight: 30
                    topInset: 0
                    bottomInset: 0
                    Material.roundedScale: theme.radius
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Delete this snapshot")
                    ToolTip.delay: 600
                    onClicked: panel.sim.deleteSnapshot(snapshot.index)
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            TextField {
                id: snapshotName
                objectName: "snapshotName"
                Layout.fillWidth: true
                placeholderText: qsTr("Name")
                font.pixelSize: 12
                Material.roundedScale: theme.radius
                onAccepted: store.clicked()
            }
            Button {
                id: store
                objectName: "snapshotStore"
                text: qsTr("Store")
                enabled: snapshotName.text.trim() !== "" && panel.sim.programmed > 0
                highlighted: true
                // Drawn by hand: Material writes it white whatever the accent.
                contentItem: Label {
                    text: parent.text
                    font: parent.font
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    color: parent.enabled ? theme.accentForeground : parent.Material.hintTextColor
                }
                focusPolicy: Qt.NoFocus
                font.pixelSize: 12
                implicitHeight: 36
                topInset: 0
                bottomInset: 0
                Material.roundedScale: theme.radius
                Material.foreground: theme.accentForeground
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Keeps what every fixture does now; the same name replaces it")
                ToolTip.delay: 600
                onClicked: {
                    if (!enabled) return
                    panel.sim.storeSnapshot(snapshotName.text)
                    snapshotName.text = ""
                }
            }
        }
    }
}
