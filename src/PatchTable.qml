import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Every fixture with its numbers and patch, in Fixture ID order; clashes in red.
// Its ID, unit, patch, name and gel are typed in place: a click on the patch
// (or on another of them in a row already picked, or a double click) opens it;
// Enter goes on to the next row's, Esc leaves it as it was.
Item {
    id: table
    // A row's right click: the fixture, its sub-group or group, or the selection, unpatched.
    UnpatchMenu { id: unpatchMenu; objectName: "patchUnpatchMenu" }
    // The plan beside it, or the list alone.
    property bool planShown: true
    // The cell being typed in: "uuid:key", or nothing.
    property string editing: ""
    readonly property var editable: ["fixtureId", "unit", "patch", "name", "gel"]
    // Where a run of rows picked with Shift starts.
    property int anchorIndex: -1
    // A row clicked: Ctrl adds it or takes it out, Shift picks the run from the last one clicked.
    function pick(index, modifiers) {
        const all = plan.rows
        if (index < 0 || index >= all.length)
            return
        const ctrl = (modifiers & Qt.ControlModifier) !== 0
        if ((modifiers & Qt.ShiftModifier) && anchorIndex >= 0 && anchorIndex < all.length) {
            const run = []
            for (let i = Math.min(anchorIndex, index); i <= Math.max(anchorIndex, index); ++i)
                run.push(all[i].uuid)
            plan.selectFixtures(run, ctrl)
            return
        }
        plan.select(all[index].uuid, ctrl, true)
        anchorIndex = index
    }
    function edit(uuid, key) {
        editing = uuid + ":" + key
    }
    // The text a cell starts from when typed in.
    function raw(row, key) {
        // Not patched: the next free address of the universe chosen, proposed.
        if (key === "patch") {
            if (row.address > 0)
                return row.universe + "." + String(row.address).padStart(3, "0")
            const a = plan.nextFreeAddress(universeBox.value)
            return a > 0 ? universeBox.value + "." + String(a).padStart(3, "0") : ""
        }
        if (key === "fixtureId" || key === "unit")
            return row[key] > 0 ? String(row[key]) : ""
        return String(row[key] || "")
    }
    // Typed: kept, then on to the same cell of the row after (in the order before), or done.
    // (Called later than the key or the click: keeping it remakes the rows.)
    function commit(index, uuid, key, text, onward) {
        const mine = uuid + ":" + key
        const next = onward && index + 1 < plan.rows.length ? plan.rows[index + 1].uuid : ""
        if (!plan.setFixtureValue(uuid, key, text)) {
            backend.say(key === "patch" ? qsTr("Not a patch: type 2.101, 101 or 1025") : qsTr("Not a number"))
            return
        }
        if (editing !== mine)
            return
        editing = next !== "" ? next + ":" + key : ""
        if (next !== "")
            plan.select(next, false, true)
    }
    // The row picked on the plan comes into sight.
    Connections {
        target: plan
        function onSelectionChanged() {
            const rowsNow = plan.rows
            for (let i = 0; i < rowsNow.length; ++i)
                if (plan.selection.indexOf(rowsNow[i].uuid) >= 0) {
                    rows.positionViewAtIndex(i, ListView.Contain)
                    return
                }
        }
    }
    // Fixed columns keep their width; the text columns share what is left.
    readonly property real spare: Math.max(0, width - 24 - 46 - 42 - 104 - 36 - (table.planShown ? 0 : 110))
    readonly property var columns: [
        { title: qsTr("ID"), width: 46, key: "fixtureId" },
        { title: qsTr("Unit"), width: 42, key: "unit" },
        { title: qsTr("Patch"), width: 104, key: "patch" },
        { title: qsTr("Name"), width: Math.max(60, spare * 0.13), key: "name" },
        { title: qsTr("Type"), width: Math.max(90, spare * 0.22), key: "type" },
        { title: qsTr("Mode"), width: Math.max(70, spare * 0.16), key: "mode" },
        { title: qsTr("Ch"), width: 36, key: "footprint" },
        { title: qsTr("Position"), width: Math.max(60, spare * 0.12), key: "pipe" },
        { title: qsTr("Group name"), width: Math.max(60, spare * 0.12), key: "group" },
        { title: qsTr("Layer"), width: Math.max(70, spare * 0.14), key: "layer" },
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

        // Several fixtures picked (a lasso on the plan, Ctrl or Shift clicks):
        // numbered on, patched on, their mode, all at once.
        Rectangle {
            id: several
            objectName: "patchSeveral"
            readonly property int count: plan.selectionInfo.fixtures || 0
            readonly property var modes: (plan.selectionInfo.typeInfo || {}).modes || []
            visible: count > 0
            // Gone, its fields let go of the keys (the shortcuts work again).
            onVisibleChanged: if (!visible && (firstId.activeFocus || patchFrom.activeFocus)) win.leaveFields()
            Layout.fillWidth: true
            Layout.preferredHeight: visible ? bar.implicitHeight + 16 : 0
            color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.10)
            Flow {
                id: bar
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 10
                Label {
                    height: 34
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("%Ln fixtures", "", several.count)
                    font.bold: true
                    font.pixelSize: 13
                }
                TextField {
                    id: firstId
                    objectName: "severalIds"
                    width: 130
                    height: 34
                    font.pixelSize: 13
                    placeholderText: qsTr("IDs from…")
                    validator: IntValidator { bottom: 1; top: 99999 }
                    ToolTip.visible: hovered || activeFocus
                    ToolTip.text: qsTr("Enter: numbered on from it, in the order clicked, else downstage first and left to right")
                    ToolTip.delay: 500
                    onAccepted: {
                        plan.autoNumber(parseInt(text) || 1)
                        text = ""
                    }
                }
                TextField {
                    id: patchFrom
                    objectName: "severalPatch"
                    width: 130
                    height: 34
                    font.pixelSize: 13
                    placeholderText: qsTr("Patch from…")
                    ToolTip.visible: hovered || activeFocus
                    ToolTip.text: qsTr("Enter: patched on from it (2.101, or 1025), in the order clicked, else by ID, never across universes")
                    ToolTip.delay: 500
                    onAccepted: {
                        const p = plan.patchFrom(text)
                        if (p.address === undefined) {
                            backend.say(qsTr("Not a patch: type 2.101, 101 or 1025"))
                            return
                        }
                        plan.autoPatch(p.universe, p.address)
                        text = ""
                    }
                }
                // A universe chosen: its next free address proposed, patched there with a click.
                Label {
                    height: 34
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("Universe")
                    color: win.muted
                    font.pixelSize: 12
                }
                SpinBox {
                    id: universeBox
                    objectName: "patchUniverse"
                    from: 1
                    to: 63999
                    editable: true
                    width: 120
                    height: 34
                    font.pixelSize: 13
                    focusPolicy: Qt.ClickFocus
                    Material.roundedScale: theme.radius
                    // The selection's own universe when it has one.
                    Connections {
                        target: plan
                        function onSelectionChanged() {
                            const all = plan.rows
                            for (let i = 0; i < all.length; ++i)
                                if (all[i].address > 0 && plan.selection.indexOf(all[i].uuid) >= 0) {
                                    universeBox.value = all[i].universe
                                    return
                                }
                        }
                    }
                }
                Button {
                    id: nextFree
                    objectName: "patchNextFree"
                    readonly property int address: plan.revision >= 0 && several.count > 0 ? plan.nextFreeAddress(universeBox.value) : 0
                    enabled: address > 0
                    text: address > 0 ? qsTr("Next free: %1").arg(universeBox.value + "." + String(address).padStart(3, "0"))
                                      : qsTr("Universe %1 is full").arg(universeBox.value)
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
                    implicitHeight: 34
                    topInset: 0
                    bottomInset: 0
                    Material.roundedScale: theme.radius
                    Material.foreground: theme.accentForeground
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Patch the selection from the first free address of this universe where it fits")
                    ToolTip.delay: 500
                    onClicked: plan.autoPatch(universeBox.value, address)
                }
                ComboBox {
                    objectName: "severalMode"
                    visible: several.modes.length > 0
                    width: 220
                    height: 34
                    font.pixelSize: 12
                    Material.roundedScale: theme.radius
                    model: several.modes.map(m => qsTr("%1 (%Ln ch)", "", m.footprint).arg(m.name))
                    currentIndex: several.modes.findIndex(m => m.name === plan.selectionInfo.mode)
                    displayText: currentIndex < 0 ? qsTr("Mode…") : currentText
                    onActivated: (i) => plan.setSelected("mode", several.modes[i].name)
                }
                Label {
                    visible: several.modes.length === 0
                    height: 34
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("Several types: a mode for one type at a time")
                    color: win.muted
                    font.pixelSize: 12
                }
                Button {
                    text: qsTr("Unpatch")
                    flat: true
                    focusPolicy: Qt.NoFocus
                    font.pixelSize: 12
                    implicitHeight: 34
                    topInset: 0
                    bottomInset: 0
                    onClicked: plan.unpatchSelection()
                }
            }
        }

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
            // The plan hidden: a button to have it back (it has its own to go).
            Button {
                objectName: "patchPlanToggle"
                visible: !table.planShown
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.rightMargin: 6
                text: qsTr("Show the plan")
                flat: true
                focusPolicy: Qt.NoFocus
                font.pixelSize: 12
                implicitHeight: 30
                topInset: 0
                bottomInset: 0
                onClicked: table.planShown = true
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
                // From the selection as it is (the rows are made again only when the plan changes).
                readonly property bool picked: plan.selection.indexOf(modelData.uuid) >= 0
                color: picked ? (theme.colors.selection || Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.25))
                     : index % 2 ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.03) : "transparent"
                // A click on the row (under the cells typed in): picked, Ctrl or Shift for several.
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onClicked: (mouse) => {
                        // Right: what to unpatch, the row picked first when it was not.
                        if (mouse.button === Qt.RightButton) {
                            if (!rowItem.picked) table.pick(rowItem.index, 0)
                            unpatchMenu.uuid = rowItem.modelData.uuid
                            unpatchMenu.popup()
                            return
                        }
                        table.pick(rowItem.index, mouse.modifiers)
                    }
                    onDoubleClicked: (mouse) => { if (mouse.button === Qt.LeftButton) win.mode = 0 }
                }
                Row {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    Repeater {
                        model: table.columns
                        Label {
                            id: cellLabel
                            required property var modelData
                            readonly property bool canEdit: table.editable.indexOf(modelData.key) >= 0
                            readonly property bool open: table.editing === rowItem.modelData.uuid + ":" + modelData.key
                            objectName: "cell_" + rowItem.index + "_" + modelData.key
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
                            color: open ? "transparent"
                                 : rowItem.modelData.conflict && (modelData.key === "patch" || modelData.key === "fixtureId")
                                   ? win.danger : theme.foreground
                            // Typed in place.
                            Loader {
                                active: cellLabel.open
                                anchors.fill: parent
                                anchors.rightMargin: 4
                                sourceComponent: TextField {
                                    id: field
                                    objectName: "cellEditor"
                                    property bool done: false
                                    readonly property string was: table.raw(rowItem.modelData, cellLabel.modelData.key)
                                    text: table.raw(rowItem.modelData, cellLabel.modelData.key)
                                    font.pixelSize: 13
                                    leftPadding: 4
                                    rightPadding: 4
                                    topPadding: 0
                                    bottomPadding: 0
                                    verticalAlignment: Text.AlignVCenter
                                    selectByMouse: true
                                    background: Rectangle {
                                        color: theme.background
                                        border.color: theme.accent
                                        border.width: 1
                                        radius: Math.min(3, theme.radius)
                                    }
                                    Component.onCompleted: { forceActiveFocus(); selectAll() }
                                    function keep(onward) {
                                        Qt.callLater(table.commit, rowItem.index, rowItem.modelData.uuid, cellLabel.modelData.key, text, onward)
                                    }
                                    Keys.onReturnPressed: keep(true)
                                    Keys.onEnterPressed: keep(true)
                                    Keys.onTabPressed: keep(true)
                                    Keys.onEscapePressed: { done = true; table.editing = "" }
                                    // Clicked away: what was typed is kept; nothing typed, it just closes.
                                    onActiveFocusChanged: if (!activeFocus && !done) {
                                        done = true
                                        const mine = rowItem.modelData.uuid + ":" + cellLabel.modelData.key
                                        if (text !== was)
                                            keep(false)
                                        else if (table.editing === mine)
                                            table.editing = ""
                                    }
                                }
                            }
                            // (A mouse area: in the list, it has the click before the list does.)
                            MouseArea {
                                anchors.fill: parent
                                enabled: cellLabel.canEdit && !cellLabel.open
                                cursorShape: Qt.IBeamCursor
                                onClicked: (mouse) => {
                                    const picked = rowItem.picked && (plan.selectionInfo.fixtures || 0) === 1
                                    if (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) {
                                        table.pick(rowItem.index, mouse.modifiers)
                                        return
                                    }
                                    const uuid = rowItem.modelData.uuid, key = cellLabel.modelData.key
                                    table.pick(rowItem.index, 0)
                                    if (key === "patch" || picked)
                                        table.edit(uuid, key)
                                }
                                onDoubleClicked: table.edit(rowItem.modelData.uuid, cellLabel.modelData.key)
                            }
                        }
                    }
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
