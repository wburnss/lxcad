import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// A flat toolbar button; `checked` marks the current mode or tool.
Button {
    id: control
    flat: true
    focusPolicy: Qt.NoFocus
    implicitHeight: 36
    leftPadding: 12
    rightPadding: 12
    topInset: 0
    bottomInset: 0
    Material.roundedScale: theme.radius
    font.pixelSize: 13
    font.capitalization: Font.MixedCase
    contentItem: Label {
        text: control.text
        font: control.font
        color: control.checked ? theme.accentForeground : theme.foreground
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    background: Rectangle {
        radius: Math.min(4, theme.radius)
        color: control.checked ? theme.accent
             : control.hovered ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08) : "transparent"
    }
}
