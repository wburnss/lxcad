import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Every fixture with its numbers and patch, in Fixture ID order; clashes in red.
Item {
    id: table
    // Fixed columns keep their width; the text columns share what is left.
    readonly property real spare: Math.max(0, width - 24 - 46 - 42 - 104 - 36)
    readonly property var columns: [
        { title: qsTr("ID"), width: 46, key: "fixtureId" },
        { title: qsTr("Unit"), width: 42, key: "unit" },
        { title: qsTr("Patch"), width: 104, key: "patch" },
        { title: qsTr("Name"), width: Math.max(60, spare * 0.15), key: "name" },
        { title: qsTr("Type"), width: Math.max(90, spare * 0.25), key: "type" },
        { title: qsTr("Mode"), width: Math.max(70, spare * 0.18), key: "mode" },
        { title: qsTr("Ch"), width: 36, key: "footprint" },
        { title: qsTr("Position"), width: Math.max(60, spare * 0.14), key: "pipe" },
        { title: qsTr("Layer"), width: Math.max(70, spare * 0.17), key: "layer" },
        { title: qsTr("Gel"), width: Math.max(44, spare * 0.11), key: "gel" }
    ]
    function cell(row, key) {
        if (key === "patch")
            return row.address > 0 ? row.universe + "." + String(row.address).padStart(3, "0") + "–" + String(row.end).padStart(3, "0") : "—"
        if (key === "fixtureId" || key === "unit")
            return row[key] > 0 ? String(row[key]) : ""
        return String(row[key])
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 34
            color: win.panel
            Row {
                anchors.fill: parent
                anchors.leftMargin: 12
                Repeater {
                    model: table.columns
                    Label {
                        required property var modelData
                        width: modelData.width
                        height: 34
                        verticalAlignment: Text.AlignVCenter
                        text: modelData.title
                        font.bold: true
                        font.pixelSize: 12
                        color: win.muted
                        elide: Text.ElideRight
                    }
                }
            }
        }

        ListView {
            id: rows
            objectName: "patchRows"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: plan.rows
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                id: rowItem
                required property var modelData
                required property int index
                width: ListView.view.width
                height: 30
                color: modelData.selected ? (theme.colors.selection || Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.25))
                     : index % 2 ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.03) : "transparent"
                Row {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    Repeater {
                        model: table.columns
                        Label {
                            required property var modelData
                            width: modelData.width
                            height: 30
                            rightPadding: 8
                            verticalAlignment: Text.AlignVCenter
                            text: table.cell(rowItem.modelData, modelData.key)
                            elide: Text.ElideRight
                            // The layer's color as a dot before its name.
                            leftPadding: modelData.key === "layer" && rowItem.modelData.layerColor !== "" ? 14 : 0
                            Rectangle {
                                visible: parent.leftPadding > 0
                                anchors.verticalCenter: parent.verticalCenter
                                width: 9
                                height: 9
                                radius: 4.5
                                color: rowItem.modelData.layerColor || "transparent"
                            }
                            font.pixelSize: 13
                            font.bold: modelData.key === "fixtureId"
                            color: rowItem.modelData.conflict && (modelData.key === "patch" || modelData.key === "fixtureId")
                                   ? win.danger : theme.foreground
                        }
                    }
                }
                TapHandler {
                    onTapped: (point) => plan.select(rowItem.modelData.uuid, point.modifiers & (Qt.ShiftModifier | Qt.ControlModifier))
                    onDoubleTapped: win.mode = 0
                }
            }
            Label {
                anchors.centerIn: parent
                visible: rows.count === 0
                color: win.muted
                text: qsTr("No fixtures on the plan yet")
            }
        }
    }
}
