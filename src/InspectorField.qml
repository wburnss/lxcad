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
        readonly property bool numberField: field.numeric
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
        Keys.onEscapePressed: { commitLater.stop(); text = field.value; input.focus = false }
        // A number is turned up and down while in the field: the arrows, the
        // wheel or two fingers on the trackpad, a step at a time (Shift: ten).
        Keys.onUpPressed: (event) => field.nudge(event.modifiers & Qt.ShiftModifier ? 10 : 1)
        Keys.onDownPressed: (event) => field.nudge(event.modifiers & Qt.ShiftModifier ? -10 : -1)
        WheelHandler {
            enabled: field.numeric && input.activeFocus
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            property real rest: 0
            onWheel: (event) => {
                // A trackpad's pixels, a fair stroke a step; a wheel's notches, one each.
                rest += event.pixelDelta.y !== 0 ? event.pixelDelta.y / 14 : event.angleDelta.y / 120
                const steps = rest > 0 ? Math.floor(rest) : Math.ceil(rest)
                if (steps === 0)
                    return
                rest -= steps
                field.nudge(steps * (event.modifiers & Qt.ShiftModifier ? 10 : 1))
            }
        }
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

    // Up or down by `steps`: a centimetre for metres, one for anything else.
    function nudge(steps) {
        if (!numeric)
            return
        const locale = Qt.locale()
        const text = input.text.trim() !== "" ? input.text.trim() : field.value
        let n = Number.fromLocaleString(locale, text)
        if (isNaN(n))
            n = parseFloat(text.replace(",", "."))
        if (isNaN(n))
            return
        const step = suffix === "m" ? 0.01 : 1
        const shown = text.match(/[.,](\d+)$/)
        const decimals = Math.max(shown ? shown[1].length : 0, step < 1 ? 2 : 0)
        n = Math.round((n + steps * step) / step) * step
        input.text = decimals > 0 ? n.toLocaleString(locale, 'f', decimals) : String(n)
        commitLater.restart()
    }
    // Turned in a burst, it is set once the turning stops: one undo step.
    Timer {
        id: commitLater
        interval: 250
        onTriggered: if (input.text !== field.value) field.committed(input.text)
    }
}
