import QtQuick
import QtQuick.Controls

// A row of colors to pick from; the first, crossed out, takes the color away.
Flow {
    id: swatches
    property string current: ""
    property string noneText: qsTr("No color")
    signal picked(string color)
    spacing: 4

    Repeater {
        model: ["", "#e5484d", "#f76b15", "#ffc53d", "#46a758", "#12a594",
                "#0090ff", "#3e63dd", "#8e4ec6", "#d6409f", "#a18072"]
        Rectangle {
            id: swatch
            required property string modelData
            readonly property bool current: swatches.current === modelData
            width: 20
            height: 20
            radius: 10
            color: modelData === "" ? "transparent" : modelData
            border.width: current ? 3 : 1
            border.color: current ? theme.foreground : win.line
            Rectangle {
                visible: swatch.modelData === ""
                anchors.centerIn: parent
                width: parent.width - 6
                height: 1.5
                rotation: -45
                color: win.muted
            }
            HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
            TapHandler { onTapped: swatches.picked(swatch.modelData) }
            ToolTip.visible: hover.hovered
            ToolTip.text: swatch.modelData === "" ? swatches.noneText : swatch.modelData
            ToolTip.delay: 600
        }
    }
}
