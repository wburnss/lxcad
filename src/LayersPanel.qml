import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The plan's layers: new fixtures go in the current one, a hidden one is
// left off the plan, the 3D view and the PDF.
ColumnLayout {
    id: panel
    spacing: 4

    // The layer whose name is being edited, if any.
    property string editing: ""
    // The list's height set by dragging the handle above; -1 fits up to five rows.
    property real listHeight: -1
    readonly property real autoListHeight: Math.min(layerList.count, 5) * 34
    readonly property real currentListHeight: layerList.height

    // The CAD drawings under the plan: each shown or not, set up in its own window.
    RowLayout {
        Layout.fillWidth: true
        Label {
            Layout.fillWidth: true
            text: qsTr("Drawings")
            font.bold: true
            font.pixelSize: 14
        }
        ToolButton {
            objectName: "addDrawing"
            text: "+"
            font.pixelSize: 18
            implicitWidth: 32
            implicitHeight: 32
            focusPolicy: Qt.NoFocus
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Lay a DWG or DXF drawing under the plan")
            ToolTip.delay: 600
            onClicked: backend.chooseDrawing()
        }
    }
    Repeater {
        model: plan.drawings
        delegate: Rectangle {
            id: drawingRow
            required property var modelData
            required property int index
            Layout.fillWidth: true
            Layout.preferredHeight: 34
            radius: Math.min(4, theme.radius)
            color: drawingHover.hovered ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05) : "transparent"
            HoverHandler { id: drawingHover }
            TapHandler { onTapped: win.openDrawing(drawingRow.modelData.uuid) }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 6
                anchors.rightMargin: 2
                spacing: 8
                Rectangle {
                    objectName: "drawingEye_" + drawingRow.index
                    Layout.preferredWidth: 18
                    Layout.preferredHeight: 18
                    radius: 4
                    color: drawingRow.modelData.visible ? theme.accent : "transparent"
                    border.width: drawingRow.modelData.visible ? 0 : 1.5
                    border.color: win.muted
                    Rectangle {
                        visible: drawingRow.modelData.visible
                        anchors.centerIn: parent
                        width: 6
                        height: 6
                        radius: 3
                        color: theme.accentForeground
                    }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    TapHandler { onTapped: plan.setUnderlay(drawingRow.modelData.uuid, "visible", !drawingRow.modelData.visible) }
                }
                Label {
                    Layout.fillWidth: true
                    text: drawingRow.modelData.name
                    elide: Text.ElideMiddle
                    font.pixelSize: 13
                    opacity: drawingRow.modelData.visible ? 1 : 0.5
                }
                ToolButton {
                    text: "⋯"
                    implicitWidth: 28
                    implicitHeight: 28
                    focusPolicy: Qt.NoFocus
                    onClicked: win.openDrawing(drawingRow.modelData.uuid)
                }
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        Label {
            Layout.fillWidth: true
            text: qsTr("Layers")
            font.bold: true
            font.pixelSize: 14
        }
        ToolButton {
            id: addButton
            objectName: "addLayer"
            text: "+"
            font.pixelSize: 18
            implicitWidth: 32
            implicitHeight: 32
            focusPolicy: Qt.NoFocus
            ToolTip.visible: hovered
            ToolTip.text: qsTr("New layer")
            ToolTip.delay: 600
            onClicked: panel.editing = plan.addLayer()
        }
    }

    ListView {
        id: layerList
        objectName: "layerList"
        Layout.fillWidth: true
        Layout.preferredHeight: panel.listHeight >= 0 ? panel.listHeight : panel.autoListHeight
        clip: true
        interactive: contentHeight > height
        model: plan.layers
        ScrollBar.vertical: ScrollBar {}

        delegate: Rectangle {
            id: row
            required property var modelData
            required property int index
            readonly property bool editingThis: panel.editing === modelData.uuid
            width: ListView.view.width
            height: 34
            radius: Math.min(4, theme.radius)
            color: modelData.current ? theme.colors.selection || Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.25)
                 : rowHover.hovered ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05) : "transparent"

            HoverHandler { id: rowHover }
            TapHandler {
                acceptedButtons: Qt.LeftButton
                onTapped: plan.currentLayer = row.modelData.uuid
                onDoubleTapped: panel.editing = row.modelData.uuid
            }
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: layerMenu.popup()
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 6
                anchors.rightMargin: 2
                spacing: 8

                // Shown or hidden; Alt shows this one alone.
                Rectangle {
                    id: eye
                    objectName: "layerEye_" + row.index
                    Layout.preferredWidth: 18
                    Layout.preferredHeight: 18
                    radius: 4
                    color: row.modelData.visible ? theme.accent : "transparent"
                    border.width: row.modelData.visible ? 0 : 1.5
                    border.color: win.muted
                    Rectangle {
                        visible: row.modelData.visible
                        anchors.centerIn: parent
                        width: 6
                        height: 6
                        radius: 3
                        color: theme.accentForeground
                    }
                    HoverHandler { id: eyeHover; cursorShape: Qt.PointingHandCursor }
                    TapHandler {
                        id: eyeTap
                        // The handler's own point carries the modifiers; the tapped one does not.
                        onTapped: {
                            if (eyeTap.point.modifiers & (Qt.AltModifier | Qt.GroupSwitchModifier)) plan.soloLayer(row.modelData.uuid)
                            else plan.setLayerVisible(row.modelData.uuid, !row.modelData.visible)
                        }
                    }
                    ToolTip.visible: eyeHover.hovered
                    ToolTip.text: qsTr("Show or hide. Alt-click shows only this one.")
                    ToolTip.delay: 600
                }

                // The layer's color, for its fixtures that have none of their own.
                Rectangle {
                    id: layerColor
                    Layout.preferredWidth: 14
                    Layout.preferredHeight: 14
                    radius: 7
                    color: row.modelData.color !== "" ? row.modelData.color : "transparent"
                    border.width: row.modelData.color !== "" ? 0 : 1
                    border.color: win.muted
                    HoverHandler { id: colorHover; cursorShape: Qt.PointingHandCursor }
                    TapHandler { onTapped: colorPopup.open() }
                    ToolTip.visible: colorHover.hovered && !colorPopup.opened
                    ToolTip.text: qsTr("Layer color")
                    ToolTip.delay: 600
                    Popup {
                        id: colorPopup
                        y: parent.height + 6
                        x: -10
                        padding: 10
                        ColorSwatches {
                            width: 11 * 24
                            current: row.modelData.color
                            onPicked: (c) => { plan.setLayerColor(row.modelData.uuid, c); colorPopup.close() }
                        }
                    }
                }

                Label {
                    Layout.fillWidth: true
                    visible: !row.editingThis
                    text: row.modelData.name
                    elide: Text.ElideRight
                    font.pixelSize: 13
                    font.bold: row.modelData.current
                    opacity: row.modelData.visible ? 1 : 0.5
                }
                TextField {
                    id: nameField
                    Layout.fillWidth: true
                    visible: row.editingThis
                    text: row.modelData.name
                    font.pixelSize: 13
                    topPadding: 2
                    bottomPadding: 2
                    implicitHeight: 28
                    onVisibleChanged: if (visible) { forceActiveFocus(); selectAll() }
                    onAccepted: { plan.renameLayer(row.modelData.uuid, text); panel.editing = "" }
                    Keys.onEscapePressed: panel.editing = ""
                    onActiveFocusChanged: if (!activeFocus && row.editingThis) { plan.renameLayer(row.modelData.uuid, text); panel.editing = "" }
                }
                Label {
                    visible: !row.editingThis
                    text: row.modelData.count + row.modelData.pipes + row.modelData.tapes
                    font.pixelSize: 11
                    color: win.muted
                }
                ToolButton {
                    text: "⋯"
                    implicitWidth: 28
                    implicitHeight: 28
                    focusPolicy: Qt.NoFocus
                    visible: !row.editingThis
                    onClicked: layerMenu.popup()
                }
            }

            AppMenu {
                id: layerMenu
                MenuItem { text: qsTr("Rename"); onTriggered: panel.editing = row.modelData.uuid }
                MenuItem {
                    text: qsTr("Select what it holds")
                    enabled: row.modelData.count + row.modelData.pipes + row.modelData.tapes > 0 && row.modelData.visible
                    onTriggered: plan.selectLayer(row.modelData.uuid)
                }
                MenuItem {
                    text: qsTr("Move the selection here")
                    enabled: (plan.selectionInfo.fixtures || 0) + (plan.selectionInfo.pipes || 0) + (plan.selectionInfo.tapes || 0) > 0
                    onTriggered: plan.setSelected("layer", row.modelData.uuid)
                }
                MenuItem { text: qsTr("Show only this one"); onTriggered: plan.soloLayer(row.modelData.uuid) }
                MenuSeparator {}
                MenuItem { text: qsTr("Move up"); enabled: row.index > 0; onTriggered: plan.moveLayer(row.modelData.uuid, -1) }
                MenuItem { text: qsTr("Move down"); enabled: row.index < layerList.count - 1; onTriggered: plan.moveLayer(row.modelData.uuid, 1) }
                MenuSeparator {}
                MenuItem {
                    text: qsTr("Delete, keeping what it holds")
                    enabled: layerList.count > 1
                    onTriggered: plan.deleteLayer(row.modelData.uuid)
                }
            }
        }
    }
}
