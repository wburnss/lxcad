import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A labelled field that commits when Enter is pressed or the focus leaves.
// Several selected items with different values show an empty field.
ColumnLayout {
    id: field
    property string label
    property string value
    property string suffix
    property bool numeric: false
    signal committed(string text)
    spacing: 2

    Label {
        text: field.label
        font.pixelSize: 11
        color: win.muted
    }
    TextField {
        id: input
        Layout.fillWidth: true
        text: field.value
        placeholderText: field.value === "" ? "—" : ""
        font.pixelSize: 13
        implicitHeight: 38
        topPadding: 8
        bottomPadding: 8
        Material.roundedScale: theme.radius
        Material.containerStyle: Material.Outlined
        inputMethodHints: field.numeric ? Qt.ImhFormattedNumbersOnly : Qt.ImhNone
        rightPadding: suffixLabel.visible ? suffixLabel.width + 16 : 12
        onEditingFinished: if (text !== field.value) field.committed(text)
        // Enter commits and leaves the field: the arrows move the selection again.
        onAccepted: win.leaveFields()
        Keys.onEscapePressed: { text = field.value; input.focus = false }
        Label {
            id: suffixLabel
            visible: field.suffix !== ""
            anchors.right: parent.right
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            text: field.suffix
            color: win.muted
            font.pixelSize: 12
        }
    }
    onValueChanged: if (!input.activeFocus) input.text = value
}
