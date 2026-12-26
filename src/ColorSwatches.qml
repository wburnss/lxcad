import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// Colors to pick from: a row of neutrals and browns, then twelve hues in a
// light, a plain and a dark tone; the first, crossed out, takes the color
// away, the last ("+") takes any color typed as #rrggbb. The plain tones are
// the colors LXPlot always had, so plans keep theirs.
Grid {
    id: swatches
    property string current: ""
    property string noneText: qsTr("No color")
    signal picked(string color)
    columns: 13
    spacing: 3
    // As wide as it is given, up to 20 px a swatch.
    readonly property real cell: width > 0 ? Math.max(12, Math.min(20, Math.floor((width - (columns - 1) * spacing) / columns))) : 20

    readonly property var hues: ["#e5484d", "#f76b15", "#ffc53d", "#ffe629", "#99d52a", "#46a758",
                                 "#12a594", "#00a2c7", "#0090ff", "#3e63dd", "#8e4ec6", "#d6409f"]
    function tone(color, light) {
        return Qt.tint(color, light ? Qt.rgba(1, 1, 1, 0.5) : Qt.rgba(0, 0, 0, 0.42)).toString()
    }
    // "" none, "+" a color of one's own, "-" an empty cell.
    readonly property var cells: {
        const out = ["", "#ffffff", "#e0e0e0", "#bdbdbd", "#9e9e9e", "#757575", "#4a4a4a", "#212121", "#000000",
                     "#d7b8a4", "#a18072", "#6d4c3d", "+"]
        for (const light of [true, false, null]) {
            for (const h of hues)
                out.push(light === null ? tone(h, false) : light ? tone(h, true) : h)
            out.push("-")
        }
        return out
    }
    readonly property bool ownColor: current !== "" && current !== "-" && cells.indexOf(current.toLowerCase()) < 0

    Repeater {
        model: swatches.cells
        Rectangle {
            id: swatch
            required property string modelData
            readonly property bool plus: modelData === "+"
            // An empty cell keeps its place in the grid (an invisible one would not).
            opacity: modelData === "-" ? 0 : 1
            enabled: modelData !== "-"
            readonly property bool current: plus ? swatches.ownColor : swatches.current.toLowerCase() === modelData
            width: swatches.cell
            height: swatches.cell
            radius: width / 2
            color: modelData === "" ? "transparent" : plus ? (swatches.ownColor ? swatches.current : "transparent") : modelData
            border.width: current ? 3 : 1
            border.color: current ? theme.foreground : win.line
            // None: crossed out.
            Rectangle {
                visible: swatch.modelData === ""
                anchors.centerIn: parent
                width: parent.width - 6
                height: 1.5
                rotation: -45
                color: win.muted
            }
            Label {
                visible: swatch.plus && !swatches.ownColor
                anchors.centerIn: parent
                text: "+"
                font.pixelSize: swatch.height * 0.75
                color: win.muted
            }
            HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
            TapHandler {
                onTapped: {
                    if (!swatch.plus) { swatches.picked(swatch.modelData); return }
                    own.text = swatches.ownColor ? swatches.current : "#"
                    ownPopup.open()
                }
            }
            ToolTip.visible: hover.hovered
            ToolTip.text: swatch.modelData === "" ? swatches.noneText : swatch.plus ? qsTr("Another color…") : swatch.modelData
            ToolTip.delay: 600

            // A color of one's own, typed.
            Popup {
                id: ownPopup
                y: swatch.height + 6
                x: swatch.width - width
                padding: 10
                Row {
                    spacing: 8
                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 26
                        height: 26
                        radius: 13
                        border.width: 1
                        border.color: win.line
                        color: own.complete ? (own.text.startsWith("#") ? own.text : "#" + own.text) : "transparent"
                    }
                    TextField {
                        id: own
                        objectName: "ownColor"
                        width: 120
                        placeholderText: "#rrggbb"
                        font.pixelSize: 13
                        validator: RegularExpressionValidator { regularExpression: /#?[0-9a-fA-F]{0,6}/ }
                        // Six hex digits, with or without the #.
                        readonly property bool complete: /^#?[0-9a-fA-F]{6}$/.test(text)
                        Material.roundedScale: theme.radius
                        onAccepted: if (complete) apply()
                        function apply() {
                            swatches.picked((text.startsWith("#") ? text : "#" + text).toLowerCase())
                            ownPopup.close()
                        }
                    }
                    Button {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Apply")
                        enabled: own.complete
                        flat: true
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: theme.radius
                        onClicked: own.apply()
                    }
                }
                onOpened: { own.forceActiveFocus(); own.selectAll() }
            }
        }
    }
}
