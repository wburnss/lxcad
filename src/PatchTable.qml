import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Every fixture with its numbers and patch, in Fixture ID order; clashes in red.
Item {
    id: table
    // Fixed columns keep their width; the text columns share what is left.
    readonly property real spare: Math.max(0, width - 24 - 56 - 48 - 116 - 44 - 90 - 70)
    readonly property var columns: [
        { title: qsTr("ID"), width: 56, key: "fixtureId" },
        { title: qsTr("Unit"), width: 48, key: "unit" },
        { title: qsTr("Patch"), width: 116, key: "patch" },
        { title: qsTr("Name"), width: Math.max(90, spare * 0.28), key: "name" },
        { title: qsTr("Type"), width: Math.max(110, spare * 0.38), key: "type" },
        { title: qsTr("Mode"), width: Math.max(90, spare * 0.34), key: "mode" },
        { title: qsTr("Ch"), width: 44, key: "footprint" },
        { title: qsTr("Position"), width: 90, key: "pipe" },
        { title: qsTr("Gel"), width: 70, key: "gel" }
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
