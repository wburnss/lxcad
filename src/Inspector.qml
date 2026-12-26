import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// What is selected, and its settings: a fixture's mode, numbers and patch,
// a pipe's length and trim, or the plan's own title when nothing is.
Rectangle {
    id: inspector
    color: win.panel
    signal numberRequested()
    signal patchRequested()

    readonly property var info: plan.selectionInfo
    readonly property var typeInfo: info.typeInfo || ({})

    // Metres for the eye, millimetres for the plan.
    // How low and how high the selection reaches: from the stage when there
    // is one, and from the floor.
    function lowHigh() {
        const m = (mm) => (mm / 1000).toLocaleString(Qt.locale(), "f", 3)
        const lo = info.low, hi = info.high, stage = info.stageTop || 0
        const floor = qsTr("From the floor: bottom %1 m · top %2 m").arg(m(lo)).arg(m(hi))
        return stage > 0 ? qsTr("From the stage (%1 m): bottom %2 m · top %3 m").arg(m(stage)).arg(m(lo - stage)).arg(m(hi - stage)) + "\n" + floor
                         : floor
    }
    function meters(mm) {
        return mm === undefined || mm === null || mm === "" ? "" : (mm / 1000).toLocaleString(Qt.locale(), 'f', 2)
    }
    function parseNumber(text) {
        let n = Number.fromLocaleString(Qt.locale(), text.trim())
        if (isNaN(n)) n = parseFloat(text.replace(",", "."))
        return n
    }
    function setMeters(key, text) {
        const n = parseNumber(text)
        if (!isNaN(n)) plan.setSelected(key, Math.round(n * 1000))
    }
    function asText(v) { return v === undefined || v === null ? "" : String(v) }
    // Into the selected note's text, all of it picked to be typed over.
    function editText() {
        Qt.callLater(() => {
            if (!noteText.visible) return
            noteText.forceActiveFocus()
            noteText.selectAll()
        })
    }

    // Where something is: X across, Y upstage, Z up (its own meaning of up: a
    // fixture's height, a pipe's trim, a box's base, a drape's hem).
    component Position: RowLayout {
        property string zKey: ""
        property string zLabel: qsTr("Z height")
        property string xLabel: qsTr("X across")
        property string yLabel: qsTr("Y upstage")
        Layout.fillWidth: true
        spacing: 8
        InspectorField {
            Layout.fillWidth: true
            label: parent.xLabel
            suffix: "m"
            numeric: true
            value: inspector.meters(inspector.info.x)
            onCommitted: (t) => inspector.setMeters("x", t)
        }
        InspectorField {
            Layout.fillWidth: true
            label: parent.yLabel
            suffix: "m"
            numeric: true
            value: inspector.meters(inspector.info.y)
            onCommitted: (t) => inspector.setMeters("y", t)
        }
        InspectorField {
            Layout.fillWidth: true
            visible: parent.zKey !== ""
            label: parent.zLabel
            suffix: "m"
            numeric: true
            value: inspector.meters(inspector.info[parent.zKey])
            onCommitted: (t) => inspector.setMeters(parent.zKey, t)
        }
    }

    // A structure on its hoists, as worked out: what each holds, how hard its
    // trusses work, how far they sag.
    component LoadSummary: ColumnLayout {
        id: summary
        property var load: ({})
        readonly property bool known: load.ok !== undefined
        visible: known
        Layout.fillWidth: true
        spacing: 3
        function kg(v) { return Math.round(v).toLocaleString(Qt.locale(), "f", 0) }
        function percent(r) { return Math.round(r * 100) + " %" }
        Label {
            text: qsTr("On its hoists: %1").arg(summary.load.name || "")
            font.bold: true
            font.pixelSize: 13
            Layout.topMargin: 6
        }
        Label {
            visible: summary.load.ok === false
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: win.danger
            font.pixelSize: 12
            text: summary.load.error || ""
        }
        Label {
            visible: summary.load.ok === true
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            font.pixelSize: 12
            text: qsTr("All of it: %1 kg").arg(summary.kg(summary.load.kg || 0))
                  + (summary.load.estimated ? " · " + qsTr("some weights not published, left out or estimated") : "")
        }
        Repeater {
            model: summary.load.ok === true ? summary.load.hoists : []
            Label {
                required property var modelData
                Layout.fillWidth: true
                font.pixelSize: 12
                color: modelData.kg > modelData.capacity ? win.danger : modelData.slack ? win.muted : theme.foreground
                text: modelData.slack ? qsTr("%1: slack, it holds nothing").arg(modelData.name)
                                      : qsTr("%1: %2 kg of %3").arg(modelData.name).arg(summary.kg(modelData.kg)).arg(summary.kg(modelData.capacity))
            }
        }
        Label {
            visible: summary.load.ok === true
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            font.pixelSize: 12
            color: (summary.load.momentRatio || 0) > 1 ? win.danger : theme.foreground
            text: (summary.load.momentRatio || -1) >= 0
                  ? qsTr("Bending: %1 kN·m, %2 of what %3 allows").arg((summary.load.moment || 0).toLocaleString(Qt.locale(), "f", 2)).arg(summary.percent(summary.load.momentRatio)).arg(summary.load.truss)
                  : qsTr("Bending: %1 kN·m (its maker publishes no limit)").arg((summary.load.moment || 0).toLocaleString(Qt.locale(), "f", 2))
        }
        Label {
            visible: summary.load.ok === true
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            font.pixelSize: 12
            color: (summary.load.shearRatio || 0) > 1 ? win.danger : theme.foreground
            text: (summary.load.shearRatio || -1) >= 0
                  ? qsTr("Shear: %1 kN, %2 of what it allows").arg((summary.load.shear || 0).toLocaleString(Qt.locale(), "f", 2)).arg(summary.percent(summary.load.shearRatio))
                  : qsTr("Shear: %1 kN").arg((summary.load.shear || 0).toLocaleString(Qt.locale(), "f", 2))
        }
        Label {
            visible: summary.load.ok === true
            font.pixelSize: 12
            text: qsTr("Sags at most %1 mm").arg(Math.round(summary.load.sag || 0))
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            font.pixelSize: 11
            color: win.muted
            text: qsTr("Worked out from a model of the structure: a guide, to be checked by a rigger before it flies.")
        }
    }

    // The layer of what is selected; "—" when it spans several.
    component LayerPicker: ComboBox {
        implicitHeight: 40
        topInset: 0
        bottomInset: 0
        Material.roundedScale: theme.radius
        font.pixelSize: 12
        readonly property var layers: plan.layers
        model: layers.map(l => l.name)
        currentIndex: layers.findIndex(l => l.uuid === inspector.info.layer)
        displayText: currentIndex < 0 ? "—" : currentText
        onActivated: (i) => plan.setSelected("layer", layers[i].uuid)
    }

    Flickable {
        id: flick
        anchors.fill: parent
        // A field given the focus (Tab, a click) is scrolled into view.
        Connections {
            target: win
            function onActiveFocusItemChanged() {
                const item = win.activeFocusItem
                let up = item
                while (up && up !== flick.contentItem)
                    up = up.parent
                if (!up)
                    return
                const top = item.mapToItem(flick.contentItem, 0, 0).y
                if (top < flick.contentY)
                    flick.contentY = Math.max(0, top - 8)
                else if (top + item.height > flick.contentY + flick.height)
                    flick.contentY = Math.min(flick.contentHeight - flick.height, top + item.height - flick.height + 8)
            }
        }
        // Still while a number field has the focus: the wheel turns its number.
        interactive: !(win.activeFocusItem && win.activeFocusItem.numberField === true)
        contentHeight: column.implicitHeight + 24
        clip: true
        ScrollBar.vertical: ScrollBar {}

        ColumnLayout {
            id: column
            x: 14
            y: 12
            width: parent.width - 28
            spacing: 10

            // Grouping, for any selection of more than one thing or of a group.
            RowLayout {
                objectName: "groupRow"
                visible: inspector.info.canGroup === true || inspector.info.inGroup === true
                Layout.fillWidth: true
                spacing: 6
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                    color: win.muted
                    text: inspector.info.grouped === true
                          ? (inspector.info.groupName ? qsTr("“%1”, a group: picked and moved together. Alt+click picks one of it.").arg(inspector.info.groupName)
                                                      : qsTr("A group: picked and moved together. Alt+click picks one of it."))
                          : inspector.info.inGroup === true ? qsTr("Part of it is grouped.")
                          : qsTr("Group them to pick and move them together.")
                }
                Button {
                    visible: inspector.info.canGroup === true
                    text: qsTr("Group")
                    flat: true
                    focusPolicy: Qt.NoFocus
                    font.pixelSize: 12
                    Material.roundedScale: theme.radius
                    onClicked: plan.groupSelection()
                }
                Button {
                    visible: inspector.info.inGroup === true
                    text: qsTr("Ungroup")
                    flat: true
                    focusPolicy: Qt.NoFocus
                    font.pixelSize: 12
                    Material.roundedScale: theme.radius
                    onClicked: plan.ungroupSelection()
                }
            }
            // A group's name, for the one group the selection is or is in.
            InspectorField {
                objectName: "groupNameField"
                Layout.fillWidth: true
                visible: inspector.info.oneGroup === true
                label: qsTr("Group name")
                value: inspector.info.groupName || ""
                onCommitted: (t) => plan.setGroupName(t)
            }
            // Through groups of groups: where the selection is, outer first, each
            // level to pick; then what is in it, each to pick (Alt+G steps too).
            ColumnLayout {
                objectName: "groupNavigator"
                Layout.fillWidth: true
                visible: (inspector.info.groupCrumbs || []).length > 0
                spacing: 4
                Flow {
                    Layout.fillWidth: true
                    spacing: 2
                    Repeater {
                        model: inspector.info.groupCrumbs || []
                        Row {
                            required property var modelData
                            required property int index
                            spacing: 2
                            Label {
                                visible: index > 0
                                text: "›"
                                color: win.muted
                                font.pixelSize: 12
                                height: 28
                                verticalAlignment: Text.AlignVCenter
                            }
                            Button {
                                objectName: "groupCrumb" + index
                                readonly property bool here: modelData.id === inspector.info.groupNode
                                text: modelData.label
                                flat: !here
                                highlighted: here
                                focusPolicy: Qt.NoFocus
                                font.pixelSize: 12
                                implicitHeight: 28
                                topInset: 0
                                bottomInset: 0
                                leftPadding: 8
                                rightPadding: 8
                                // Its text drawn by hand, as the members' are: else none shows.
                                contentItem: Label {
                                    text: parent.text
                                    font: parent.font
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    color: parent.here ? theme.accentForeground : theme.foreground
                                }
                                Material.roundedScale: theme.radius
                                onClicked: plan.selectGroupNode(modelData.id)
                            }
                        }
                    }
                }
                Label {
                    visible: (inspector.info.groupMembers || []).length > 0
                    text: qsTr("In it")
                    color: win.muted
                    font.pixelSize: 12
                }
                Repeater {
                    model: inspector.info.groupMembers || []
                    Button {
                        required property var modelData
                        required property int index
                        objectName: "groupMember" + index
                        readonly property bool here: modelData.id === inspector.info.groupNode || modelData.picked === true
                        Layout.fillWidth: true
                        text: modelData.group ? qsTr("%1 · group of %Ln", "", modelData.count).arg(modelData.label) : modelData.label
                        flat: !here
                        highlighted: here
                        focusPolicy: Qt.NoFocus
                        font.pixelSize: 12
                        font.bold: modelData.group
                        implicitHeight: 30
                        topInset: 0
                        bottomInset: 0
                        leftPadding: 10
                        contentItem: Label {
                            text: parent.text
                            font: parent.font
                            elide: Text.ElideRight
                            horizontalAlignment: Text.AlignLeft
                            verticalAlignment: Text.AlignVCenter
                            color: parent.here ? theme.accentForeground : theme.foreground
                        }
                        Material.roundedScale: theme.radius
                        // Ctrl or Shift: added to the selection, or taken out of it.
                        onClicked: plan.selectGroupNode(modelData.id, backend.adding())
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Ctrl+click to pick several")
                        ToolTip.delay: 800
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Button {
                        objectName: "groupUp"
                        text: qsTr("Up a level")
                        enabled: (inspector.info.groupCrumbs || []).length > 1
                        flat: true
                        focusPolicy: Qt.NoFocus
                        font.pixelSize: 12
                        implicitHeight: 30
                        topInset: 0
                        bottomInset: 0
                        Material.roundedScale: theme.radius
                        onClicked: plan.stepGroup(true)
                    }
                    Button {
                        objectName: "groupNext"
                        text: qsTr("Next (Alt+G)")
                        flat: true
                        focusPolicy: Qt.NoFocus
                        font.pixelSize: 12
                        implicitHeight: 30
                        topInset: 0
                        bottomInset: 0
                        Material.roundedScale: theme.radius
                        onClicked: plan.stepGroup(false)
                    }
                }
            }
            // Its turn, read on the axis of one of its straight pipes (a truss):
            // typing an angle turns all of it as one.
            ColumnLayout {
                objectName: "axisRow"
                Layout.fillWidth: true
                // In the view the selection turns in: from above, from the front, from the side.
                readonly property string view: win.turnView
                readonly property var angle: (inspector.info.axisAngles || {})[view]
                visible: inspector.info.axisChoices !== undefined
                spacing: 6
                InspectorField {
                    objectName: "axisAngle"
                    Layout.fillWidth: true
                    label: parent.view === "side" || parent.view === "sideLeft" ? qsTr("Slope from Y, seen from the side")
                         : parent.view === "top" ? qsTr("Angle from X, seen from above")
                         : qsTr("Slope from X, seen from the front")
                    suffix: "°"
                    numeric: true
                    enabled: parent.angle !== undefined && parent.angle !== null
                    value: enabled ? parent.angle.toLocaleString(Qt.locale(), 'f', 1) : ""
                    onCommitted: (t) => {
                        const n = inspector.parseNumber(t)
                        if (!isNaN(n)) plan.setAxisAngle(n, parent.view)
                    }
                }
                ComboBox {
                    objectName: "axisPipe"
                    Layout.fillWidth: true
                    readonly property var choices: inspector.info.axisChoices || []
                    visible: choices.length > 1
                    model: choices.map(c => qsTr("along %1").arg(c.label))
                    currentIndex: choices.findIndex(c => c.uuid === (inspector.info.axisPipes || {})[parent.view])
                    onActivated: (i) => plan.setAxisPipe(choices[i].uuid)
                }
            }
            // How low and how high its pipes and trusses reach, their outside.
            Label {
                objectName: "lowHigh"
                Layout.fillWidth: true
                visible: inspector.info.low !== undefined
                wrapMode: Text.Wrap
                font.pixelSize: 13
                text: visible ? inspector.lowHigh() : ""
            }
            // Kept where it hangs still on its chains, after every change: its
            // anchors staying, it and what hangs on it moved there.
            CheckBox {
                objectName: "hangs"
                Layout.fillWidth: true
                visible: inspector.info.canHang === true
                text: inspector.info.hangs !== true && (inspector.info.hangSettle || 0) >= 5
                      ? qsTr("Let it hang (now %1 mm off)").arg(inspector.info.hangSettle)
                      : qsTr("Let it hang")
                checked: inspector.info.hangs === true
                font.pixelSize: 12
                focusPolicy: Qt.NoFocus
                ToolTip.visible: hovered
                ToolTip.delay: 500
                ToolTip.text: qsTr("Keeps the structure where it hangs still on its chains, their anchors staying where they are.")
                onToggled: { plan.setHangs(checked); checked = Qt.binding(() => inspector.info.hangs === true) }
            }

            // Nothing selected: the plan itself.
            ColumnLayout {
                visible: inspector.info.kind === "none"
                Layout.fillWidth: true
                spacing: 10
                Label { text: qsTr("Plan"); font.bold: true; font.pixelSize: 14 }
                InspectorField {
                    Layout.fillWidth: true
                    label: qsTr("Title")
                    value: plan.title
                    onCommitted: (t) => plan.title = t
                }
                InspectorField {
                    Layout.fillWidth: true
                    label: qsTr("Venue")
                    value: plan.venue
                    onCommitted: (t) => plan.venue = t
                }
                CheckBox {
                    objectName: "dateShown"
                    text: qsTr("Date in the title block")
                    checked: plan.dateShown
                    onToggled: { plan.dateShown = checked; checked = Qt.binding(() => plan.dateShown) }
                }
                // Whom to call: in the title block of the plan and the elevations, when ticked.
                CheckBox {
                    objectName: "contactShown"
                    text: qsTr("Contacts in the title block")
                    checked: plan.contactsShown
                    onToggled: { plan.contactsShown = checked; checked = Qt.binding(() => plan.contactsShown) }
                }
                Repeater {
                    model: plan.contactsShown ? plan.contacts : []
                    delegate: ColumnLayout {
                        id: contactCard
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true
                        spacing: 6
                        RowLayout {
                            Layout.fillWidth: true
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Contact %1").arg(contactCard.index + 1)
                                color: win.muted
                                font.pixelSize: 12
                            }
                            ToolButton {
                                objectName: "contactRemove" + contactCard.index
                                text: "✕"
                                focusPolicy: Qt.NoFocus
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Remove this contact")
                                onClicked: plan.removeContact(contactCard.index)
                            }
                        }
                        // Its logo, beside its name in the title block.
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Rectangle {
                                visible: !!contactCard.modelData.logo
                                Layout.preferredWidth: 72
                                Layout.preferredHeight: 36
                                color: "white"
                                radius: 3
                                Image {
                                    anchors.fill: parent
                                    anchors.margins: 3
                                    source: contactCard.modelData.logo || ""
                                    fillMode: Image.PreserveAspectFit
                                    sourceSize: Qt.size(144, 72)
                                    asynchronous: true
                                }
                            }
                            Button {
                                objectName: "contactLogo" + contactCard.index
                                text: contactCard.modelData.logo ? qsTr("Change the logo…") : qsTr("Add a logo…")
                                flat: true
                                focusPolicy: Qt.NoFocus
                                Material.roundedScale: theme.radius
                                onClicked: backend.chooseImage("logo:" + contactCard.index)
                            }
                            ToolButton {
                                visible: !!contactCard.modelData.logo
                                text: "✕"
                                focusPolicy: Qt.NoFocus
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Remove the logo")
                                onClicked: plan.setContact(contactCard.index, "logo", "")
                            }
                        }
                        GridLayout {
                            Layout.fillWidth: true
                            columns: 2
                            columnSpacing: 8
                            rowSpacing: 8
                            Repeater {
                                model: [["role", qsTr("Role")], ["company", qsTr("Company")],
                                        ["firstName", qsTr("First name")], ["lastName", qsTr("Last name")],
                                        ["phone", qsTr("Phone")], ["email", qsTr("Email")]]
                                delegate: InspectorField {
                                    required property var modelData
                                    objectName: "contact" + contactCard.index + "_" + modelData[0]
                                    Layout.fillWidth: true
                                    label: modelData[1]
                                    value: contactCard.modelData[modelData[0]] || ""
                                    onCommitted: (t) => plan.setContact(contactCard.index, modelData[0], t)
                                }
                            }
                        }
                    }
                }
                Connections {
                    target: backend
                    function onImageChosen(target, data) {
                        if (target.startsWith("logo:")) plan.setContact(Number(target.slice(5)), "logo", data)
                    }
                }
                Button {
                    objectName: "contactAdd"
                    visible: plan.contactsShown
                    text: qsTr("Add a contact")
                    flat: true
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: plan.addContact()
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: win.muted
                    font.pixelSize: 12
                    text: qsTr("Click a fixture or a pipe to change it. Drag around several to select them all.")
                }
                RowLayout {
                    Layout.fillWidth: true
                    Button {
                        Layout.fillWidth: true
                        text: qsTr("Number all…")
                        flat: true
                        enabled: plan.fixtureCount > 0
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        onClicked: inspector.numberRequested()
                    }
                    Button {
                        Layout.fillWidth: true
                        text: qsTr("Patch all…")
                        flat: true
                        enabled: plan.fixtureCount > 0
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        onClicked: inspector.patchRequested()
                    }
                }
            }

            // One or more fixtures.
            ColumnLayout {
                visible: inspector.info.kind === "fixture" || inspector.info.kind === "mixed"
                Layout.fillWidth: true
                spacing: 10

                // Picked with the pipes of one position (a group): its name.
                InspectorField {
                    objectName: "mixedPositionField"
                    Layout.fillWidth: true
                    visible: inspector.info.kind === "mixed" && inspector.info.position !== undefined
                    label: qsTr("Position")
                    value: inspector.asText(inspector.info.position)
                    onCommitted: (t) => plan.setSelected("position", t)
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    Rectangle {
                        visible: inspector.typeInfo.hasThumbnail === true
                        Layout.preferredWidth: 56
                        Layout.preferredHeight: 56
                        radius: Math.min(4, theme.radius)
                        color: "white"
                        Image {
                            anchors.fill: parent
                            anchors.margins: 3
                            source: inspector.typeInfo.hasThumbnail ? "image://gdtf/" + encodeURIComponent(inspector.typeInfo.fileName) : ""
                            sourceSize: Qt.size(112, 112)
                            fillMode: Image.PreserveAspectFit
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label {
                            Layout.fillWidth: true
                            text: inspector.info.fixtures > 1 ? qsTr("%Ln fixtures", "", inspector.info.fixtures)
                                  : (inspector.typeInfo.name || qsTr("Fixture"))
                            font.bold: true
                            font.pixelSize: 14
                            wrapMode: Text.Wrap
                        }
                        Label {
                            Layout.fillWidth: true
                            text: inspector.info.missing ? qsTr("Fixture type missing from the library")
                                  : inspector.typeInfo.manufacturer || qsTr("Several types")
                            color: inspector.info.missing ? win.danger : win.muted
                            font.pixelSize: 12
                            wrapMode: Text.Wrap
                        }
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    visible: (inspector.typeInfo.modes || []).length > 0
                    Label { text: qsTr("Mode"); font.pixelSize: 11; color: win.muted }
                    ComboBox {
                        id: modeCombo
                        Layout.fillWidth: true
                        Material.roundedScale: theme.radius
                        font.pixelSize: 12
                        readonly property var modes: inspector.typeInfo.modes || []
                        model: modes.map(m => qsTr("%1 (%Ln ch)", "", m.footprint).arg(m.name))
                        currentIndex: modes.findIndex(m => m.name === inspector.info.mode)
                        displayText: currentIndex < 0 ? "—" : currentText
                        onActivated: (i) => plan.setSelected("mode", modes[i].name)
                    }
                }

                InspectorField {
                    Layout.fillWidth: true
                    label: qsTr("Name")
                    value: inspector.asText(inspector.info.name)
                    onCommitted: (t) => plan.setSelected("name", t)
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    InspectorField {
                        Layout.fillWidth: true
                        label: qsTr("Fixture ID")
                        numeric: true
                        value: inspector.info.fixtureId > 0 ? String(inspector.info.fixtureId) : ""
                        onCommitted: (t) => plan.setSelected("fixtureId", parseInt(t) || 0)
                    }
                    InspectorField {
                        Layout.fillWidth: true
                        label: qsTr("Unit")
                        numeric: true
                        value: inspector.info.unit > 0 ? String(inspector.info.unit) : ""
                        onCommitted: (t) => plan.setSelected("unit", parseInt(t) || 0)
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    InspectorField {
                        Layout.fillWidth: true
                        label: qsTr("Universe")
                        numeric: true
                        value: inspector.info.address > 0 ? inspector.asText(inspector.info.universe) : ""
                        onCommitted: (t) => plan.setSelected("universe", parseInt(t) || 1)
                    }
                    InspectorField {
                        Layout.fillWidth: true
                        label: qsTr("Address")
                        numeric: true
                        value: inspector.info.address > 0 ? String(inspector.info.address) : ""
                        onCommitted: (t) => plan.setSelected("address", parseInt(t) || 0)
                    }
                }
                Label {
                    Layout.fillWidth: true
                    font.pixelSize: 12
                    color: win.muted
                    visible: inspector.info.footprint > 0
                    text: inspector.info.address > 0
                          ? qsTr("%Ln channels, up to %1", "", inspector.info.footprint).arg(inspector.info.address + inspector.info.footprint - 1)
                          : qsTr("%Ln channels, not patched", "", inspector.info.footprint || 0)
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Button {
                        Layout.fillWidth: true
                        text: qsTr("Number…")
                        flat: true
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        onClicked: inspector.numberRequested()
                    }
                    Button {
                        Layout.fillWidth: true
                        text: qsTr("Patch…")
                        flat: true
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        onClicked: inspector.patchRequested()
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    InspectorField {
                        Layout.fillWidth: true
                        label: qsTr("Rotation")
                        suffix: "°"
                        numeric: true
                        value: inspector.asText(inspector.info.rotation)
                        onCommitted: (t) => { const n = inspector.parseNumber(t); if (!isNaN(n)) plan.setSelected("rotation", n) }
                    }
                }
                // Tipped about its own axes: left-right (tilt) and front-back (roll).
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    InspectorField {
                        objectName: "fixtureTilt"
                        Layout.fillWidth: true
                        label: qsTr("Tilt")
                        suffix: "°"
                        numeric: true
                        value: inspector.asText(inspector.info.tilt)
                        onCommitted: (t) => { const n = inspector.parseNumber(t); if (!isNaN(n)) plan.setSelected("tilt", n) }
                    }
                    InspectorField {
                        Layout.fillWidth: true
                        label: qsTr("Roll")
                        suffix: "°"
                        numeric: true
                        value: inspector.asText(inspector.info.roll)
                        onCommitted: (t) => { const n = inspector.parseNumber(t); if (!isNaN(n)) plan.setSelected("roll", n) }
                    }
                }
                CheckBox {
                    objectName: "fixtureStanding"
                    text: qsTr("On the floor, the beam up")
                    checked: inspector.info.standing === true
                    onToggled: plan.setSelected("standing", checked)
                }
                CheckBox {
                    objectName: "fixtureFixedAim"
                    visible: inspector.info.onPipe === true
                    text: qsTr("Keeps its aim when its truss turns")
                    checked: inspector.info.fixedAim === true
                    onToggled: plan.setSelected("fixedAim", checked)
                }
                Position {
                    objectName: "fixturePosition"
                    visible: inspector.info.fixtures === 1
                    zKey: "z"
                }
                Label {
                    Layout.fillWidth: true
                    visible: inspector.info.fixtures === 1
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                    color: win.muted
                    text: inspector.info.onStand === true ? qsTr("On %1 · Z sets its top, 1.25 to 2.5 m above what it stands on").arg(inspector.info.pipeName)
                          : inspector.info.pipeName ? qsTr("Hangs on %1").arg(inspector.info.pipeName) : qsTr("Not on a pipe")
                }
                Label { text: qsTr("Layer"); font.pixelSize: 11; color: win.muted }
                LayerPicker { objectName: "layerCombo"; Layout.fillWidth: true }
                Label { text: qsTr("Color"); font.pixelSize: 11; color: win.muted }
                ColorSwatches {
                    Layout.fillWidth: true
                    current: typeof inspector.info.color === "string" ? inspector.info.color : "-"
                    noneText: qsTr("The layer's color")
                    onPicked: (c) => plan.setSelected("color", c)
                }
                InspectorField {
                    Layout.fillWidth: true
                    label: qsTr("Gel or color")
                    value: inspector.asText(inspector.info.gel)
                    onCommitted: (t) => plan.setSelected("gel", t)
                }
                InspectorField {
                    Layout.fillWidth: true
                    label: qsTr("Purpose")
                    value: inspector.asText(inspector.info.purpose)
                    onCommitted: (t) => plan.setSelected("purpose", t)
                }
                Button {
                    Layout.fillWidth: true
                    visible: inspector.info.fixtures > 1 && inspector.info.samePipe === true
                    text: qsTr("Spread along the pipe")
                    flat: true
                    Material.roundedScale: theme.radius
                    focusPolicy: Qt.NoFocus
                    onClicked: plan.distributeSelection()
                }
                // Spread between two clicks; lined up on one axis.
                Button {
                    objectName: "spreadButton"
                    Layout.fillWidth: true
                    visible: inspector.info.fixtures > 1
                    text: qsTr("Spread between two points…")
                    flat: true
                    Material.roundedScale: theme.radius
                    focusPolicy: Qt.NoFocus
                    onClicked: win.startSpread()
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: inspector.info.fixtures > 1
                    spacing: 4
                    Label { text: qsTr("Align"); font.pixelSize: 12; color: win.muted }
                    Repeater {
                        model: [{ axis: "x", text: "X" }, { axis: "y", text: "Y" }, { axis: "z", text: "Z" }]
                        delegate: Button {
                            required property var modelData
                            Layout.fillWidth: true
                            text: modelData.text
                            flat: true
                            Material.roundedScale: theme.radius
                            focusPolicy: Qt.NoFocus
                            onClicked: plan.alignSelection(modelData.axis)
                        }
                    }
                }
                Label {
                    Layout.fillWidth: true
                    visible: inspector.typeInfo.weight > 0 || inspector.typeInfo.power > 0
                    font.pixelSize: 12
                    color: win.muted
                    wrapMode: Text.Wrap
                    text: [inspector.typeInfo.weight > 0 ? qsTr("%1 kg").arg(Number(inspector.typeInfo.weight).toLocaleString(Qt.locale(), 'f', 1)) : "",
                           inspector.typeInfo.power > 0 ? qsTr("%1 W").arg(Math.round(inspector.typeInfo.power)) : "",
                           (inspector.typeInfo.beamText || "") === "" ? ""
                           : inspector.typeInfo.beamText.indexOf("\u2013") >= 0 ? qsTr("zoom %1°").arg(inspector.typeInfo.beamText)
                           : qsTr("beam %1°").arg(inspector.typeInfo.beamText)]
                          .filter(s => s !== "").join(" · ")
                }
                // What plugs in, as its file names it; the wedge on the plan symbol is its front.
                Label {
                    objectName: "fixtureConnectors"
                    Layout.fillWidth: true
                    visible: (inspector.typeInfo.connectors || []).length > 0
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                    color: win.muted
                    text: qsTr("Connectors: %1").arg((inspector.typeInfo.connectors || []).join(" · "))
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                    color: win.muted
                    text: qsTr("The wedge on its symbol is its front, the side GDTF draws facing you; turn it with R.")
                }
                // Its ID and patch dragged off their place on the plan.
                Button {
                    objectName: "fixtureLabelsBack"
                    visible: inspector.info.labelsMoved === true
                    text: qsTr("Put the labels back")
                    flat: true
                    focusPolicy: Qt.NoFocus
                    font.pixelSize: 12
                    Material.roundedScale: theme.radius
                    onClicked: plan.resetLabels()
                }
            }

            // A hoist.
            ColumnLayout {
                objectName: "hoistBlock"
                visible: inspector.info.kind === "hoist"
                Layout.fillWidth: true
                spacing: 10
                Label {
                    text: qsTr("Hoist")
                    font.bold: true
                    font.pixelSize: 14
                }
                InspectorField {
                    Layout.fillWidth: true
                    label: qsTr("Name")
                    value: inspector.asText(inspector.info.name)
                    onCommitted: (t) => plan.setSelected("name", t)
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    InspectorField {
                        objectName: "hoistCapacity"
                        Layout.fillWidth: true
                        label: qsTr("Working load limit")
                        suffix: "kg"
                        numeric: true
                        value: inspector.asText(inspector.info.capacity)
                        onCommitted: (t) => { const n = inspector.parseNumber(t); if (!isNaN(n) && n > 0) plan.setSelected("capacity", n) }
                    }
                    InspectorField {
                        objectName: "hoistWeight"
                        Layout.fillWidth: true
                        label: qsTr("Own weight")
                        suffix: "kg"
                        numeric: true
                        value: inspector.info.weight === undefined ? "" : Number(inspector.info.weight).toLocaleString(Qt.locale(), 'f', 0)
                        onCommitted: (t) => { const n = inspector.parseNumber(t); if (!isNaN(n) && n >= 0) plan.setSelected("weight", n) }
                    }
                    InspectorField {
                        objectName: "hoistAt"
                        Layout.fillWidth: true
                        visible: inspector.info.hoistCorner !== true
                        label: qsTr("Along %1").arg(inspector.info.hoistPipe || "")
                        suffix: "m"
                        numeric: true
                        value: inspector.meters(inspector.info.at)
                        onCommitted: (t) => inspector.setMeters("at", t)
                    }
                }
                // Where its chain is hung from: it stays there when the truss moves.
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    InspectorField {
                        objectName: "hoistAnchorX"
                        Layout.fillWidth: true
                        label: qsTr("Hung from X")
                        suffix: "m"
                        numeric: true
                        value: inspector.meters(inspector.info.anchorX)
                        onCommitted: (t) => inspector.setMeters("anchorX", t)
                    }
                    InspectorField {
                        objectName: "hoistAnchorY"
                        Layout.fillWidth: true
                        label: qsTr("Y")
                        suffix: "m"
                        numeric: true
                        value: inspector.meters(inspector.info.anchorY)
                        onCommitted: (t) => inspector.setMeters("anchorY", t)
                    }
                    InspectorField {
                        objectName: "hoistAnchorHeight"
                        Layout.fillWidth: true
                        label: qsTr("Height")
                        suffix: "m"
                        numeric: true
                        value: inspector.meters(inspector.info.anchorHeight)
                        onCommitted: (t) => inspector.setMeters("anchorHeight", t)
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Label {
                        objectName: "hoistChainAngle"
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 13
                        color: (inspector.info.chainAngle || 0) > 5 ? win.danger : theme.foreground
                        text: (inspector.info.chainAngle || 0) < 0.5 ? qsTr("Its chain hangs plumb")
                            : qsTr("Its chain leans %1° off plumb, pulling %2 kg sideways")
                                  .arg(Number(inspector.info.chainAngle).toLocaleString(Qt.locale(), 'f', 1))
                                  .arg(Math.round(inspector.info.sideKg || 0))
                    }
                    Button {
                        objectName: "hoistPlumb"
                        visible: (inspector.info.chainAngle || 0) >= 0.5
                        text: qsTr("Hang plumb")
                        focusPolicy: Qt.NoFocus
                        onClicked: plan.setSelected("plumb", true)
                    }
                }
                // Its chain's weight, a metre or in all, from its anchor down to the truss.
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    InspectorField {
                        objectName: "hoistChainPerMeter"
                        Layout.fillWidth: true
                        label: qsTr("Chain, a metre")
                        suffix: "kg/m"
                        numeric: true
                        value: inspector.info.chainKgPerMeter === undefined ? "" : Number(inspector.info.chainKgPerMeter).toLocaleString(Qt.locale(), 'f', 2)
                        onCommitted: (t) => { const n = inspector.parseNumber(t); if (!isNaN(n) && n >= 0) plan.setSelected("chainKgPerMeter", n) }
                    }
                    InspectorField {
                        objectName: "hoistChainTotal"
                        Layout.fillWidth: true
                        label: qsTr("Chain, %1 m in all").arg(Number((inspector.info.chainLength || 0) / 1000).toLocaleString(Qt.locale(), 'f', 1))
                        suffix: "kg"
                        numeric: true
                        value: inspector.info.chainKg === undefined ? "" : Number(inspector.info.chainKg).toLocaleString(Qt.locale(), 'f', 1)
                        onCommitted: (t) => { const n = inspector.parseNumber(t); if (!isNaN(n) && n >= 0) plan.setSelected("chainKg", n) }
                    }
                }
                CheckBox {
                    objectName: "hoistClimbing"
                    text: qsTr("Climbing: its body on the truss")
                    checked: inspector.info.climbing === true
                    onToggled: plan.setSelected("climbing", checked)
                }
                Label {
                    objectName: "hoistLoad"
                    visible: inspector.info.load !== undefined
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    font.pixelSize: 14
                    font.bold: true
                    color: inspector.info.load > inspector.info.capacity ? win.danger : theme.foreground
                    text: inspector.info.slack === true ? qsTr("Slack: it holds nothing")
                        : inspector.info.load > inspector.info.capacity
                        ? qsTr("Holds %1 kg: over its limit").arg(Math.round(inspector.info.load || 0))
                        : qsTr("Holds %1 kg").arg(Math.round(inspector.info.load || 0))
                }
                Label {
                    objectName: "hoistAnchorLoad"
                    visible: inspector.info.anchorKg !== undefined
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    font.pixelSize: 13
                    text: (inspector.info.climbing === true
                        ? qsTr("Its anchor takes %1 kg: what it holds and its chain; its body is on the truss").arg(Math.round(inspector.info.anchorKg || 0))
                        : qsTr("Its anchor takes %1 kg: what it holds, its chain and itself").arg(Math.round(inspector.info.anchorKg || 0)))
                        + ((inspector.info.anchorSideKg || 0) >= 0.5
                           ? "\n" + qsTr("%1 kg down, %2 kg sideways toward the truss").arg(Math.round(inspector.info.anchorDownKg || 0))
                                                                                     .arg(Math.round(inspector.info.anchorSideKg || 0))
                           : "")
                }
                LoadSummary { load: inspector.info.structureLoad || ({}) }
            }

            // A measuring tape.
            ColumnLayout {
                visible: inspector.info.kind === "tape"
                Layout.fillWidth: true
                spacing: 10
                Label {
                    text: inspector.info.tapes > 1 ? qsTr("%Ln measuring tapes", "", inspector.info.tapes) : qsTr("Measuring tape")
                    font.bold: true
                    font.pixelSize: 14
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: inspector.info.tapes === 1
                    spacing: 8
                    InspectorField {
                        Layout.fillWidth: true
                        label: qsTr("Length")
                        suffix: "m"
                        numeric: true
                        value: inspector.meters(inspector.info.length)
                        onCommitted: (t) => inspector.setMeters("length", t)
                    }
                    // Turned about its 0; R and Shift+R turn it by a quarter.
                    InspectorField {
                        objectName: "tapeAngle"
                        Layout.fillWidth: true
                        label: qsTr("Angle")
                        suffix: "°"
                        numeric: true
                        value: inspector.info.angle === undefined ? "" : inspector.info.angle.toLocaleString(Qt.locale(), 'f', 0)
                        onCommitted: (t) => {
                            const n = inspector.parseNumber(t)
                            if (!isNaN(n)) plan.setSelected("angle", n)
                        }
                    }
                }
                Position {
                    objectName: "tapePosition"
                    visible: inspector.info.tapes === 1
                }
                // Where 0 is: where it was started, or its middle.
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label { text: qsTr("Zero"); font.pixelSize: 11; color: win.muted }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Repeater {
                            model: [{ text: qsTr("At the start"), centered: false }, { text: qsTr("In the middle"), centered: true }]
                            Button {
                                required property var modelData
                                readonly property bool on: inspector.info.centered === modelData.centered
                                objectName: modelData.centered ? "tapeCentered" : "tapeFromStart"
                                Layout.fillWidth: true
                                text: modelData.text
                                highlighted: on
                                // Drawn by hand: lit, Material writes it white whatever the accent.
                                contentItem: Label {
                                    text: parent.text
                                    font: parent.font
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    color: !parent.enabled ? parent.Material.hintTextColor : parent.highlighted ? theme.accentForeground : parent.Material.foreground
                                }
                                flat: !on
                                focusPolicy: Qt.NoFocus
                                font.pixelSize: 12
                                implicitHeight: 36
                                topInset: 0
                                bottomInset: 0
                                Material.roundedScale: theme.radius
                                Material.foreground: on ? theme.accentForeground : theme.foreground
                                onClicked: plan.setSelected("centered", modelData.centered)
                            }
                        }
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label { text: qsTr("Layer"); font.pixelSize: 11; color: win.muted }
                    LayerPicker { Layout.fillWidth: true }
                    Label { text: qsTr("Color"); font.pixelSize: 11; color: win.muted; Layout.topMargin: 8 }
                    ColorSwatches {
                        objectName: "tapeColor"
                        Layout.fillWidth: true
                        current: typeof inspector.info.color === "string" ? inspector.info.color : "-"
                        noneText: qsTr("The layer's color")
                        onPicked: (c) => plan.setSelected("color", c)
                    }
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                    color: win.muted
                    text: qsTr("Drag it to move it; R and Shift+R turn it about its 0. It prints with its layer.")
                }
            }

            // A shape drawn on the plan.
            ColumnLayout {
                objectName: "shapeSection"
                visible: inspector.info.kind === "shape"
                Layout.fillWidth: true
                spacing: 10
                readonly property string shape: inspector.info.shape || ""
                readonly property bool area: ["rect", "ellipse", "box"].indexOf(shape) >= 0
                readonly property bool volume: shape === "box" || shape === "drape"
                readonly property bool note: shape === "note"
                readonly property bool dimension: shape === "dimension"
                // A line array of a maker's cabinets: its size and height follow from them.
                readonly property bool lineArray: inspector.info.lineArray === true
                // A block of a maker's subs: its size and height follow from them.
                readonly property bool subBlock: inspector.info.subBlock === true
                Label {
                    text: inspector.info.tapes > 1 ? qsTr("%Ln shapes", "", inspector.info.tapes)
                          : parent.shape === "box" && inspector.info.role
                          ? ({ wall: qsTr("Wall"), barrier: qsTr("Crash barrier"), sub: qsTr("Sub"), array: qsTr("Line array") })[inspector.info.role]
                          : ({ rect: qsTr("Rectangle"), ellipse: qsTr("Ellipse"), line: qsTr("Line"), arrow: qsTr("Arrow"),
                               box: qsTr("Box"), drape: qsTr("Drape"), note: qsTr("Note"),
                               dimension: qsTr("Dimension"), door: qsTr("Door") })[parent.shape] || qsTr("Shape")
                    font.bold: true
                    font.pixelSize: 14
                }
                // A note's words, over several lines; they are kept when the field is left.
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: inspector.info.tapes === 1 && parent.note
                    spacing: 2
                    Label { text: qsTr("Text"); font.pixelSize: 11; color: win.muted }
                    TextArea {
                        id: noteText
                        objectName: "noteText"
                        Layout.fillWidth: true
                        text: inspector.asText(inspector.info.text)
                        wrapMode: TextEdit.Wrap
                        font.pixelSize: 13
                        Material.roundedScale: theme.radius
                        Material.containerStyle: Material.Outlined
                        onEditingFinished: if (text !== inspector.asText(inspector.info.text)) plan.setSelected("text", text)
                        Keys.onEscapePressed: { text = inspector.asText(inspector.info.text); win.leaveFields() }
                        // Ctrl+Enter keeps it and goes back to the plan; Enter starts a new line.
                        Keys.onReturnPressed: (event) => {
                            if (event.modifiers & Qt.ControlModifier) { editingFinished(); win.leaveFields() }
                            else event.accepted = false
                        }
                    }
                }
                InspectorField {
                    objectName: "dimensionText"
                    Layout.fillWidth: true
                    visible: inspector.info.tapes === 1 && parent.dimension
                    label: qsTr("Words before the distance")
                    value: inspector.asText(inspector.info.text)
                    onCommitted: (t) => plan.setSelected("text", t)
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: inspector.info.tapes === 1 && (parent.note || parent.dimension)
                    spacing: 8
                    InspectorField {
                        objectName: "noteSize"
                        Layout.fillWidth: true
                        label: qsTr("Text size")
                        suffix: "%"
                        numeric: true
                        value: inspector.info.textSize === undefined ? "" : Math.round(inspector.info.textSize * 100).toString()
                        onCommitted: (t) => {
                            const n = inspector.parseNumber(t)
                            if (!isNaN(n) && n > 0) plan.setSelected("textSize", n / 100)
                        }
                    }
                    CheckBox {
                        visible: parent.parent.note
                        text: qsTr("Arrow")
                        checked: inspector.info.arrow === true
                        onToggled: plan.setSelected("arrow", checked)
                    }
                    InspectorField {
                        objectName: "dimensionOffset"
                        Layout.fillWidth: true
                        visible: parent.parent.dimension
                        label: qsTr("Offset")
                        suffix: "m"
                        numeric: true
                        value: inspector.meters(inspector.info.offset)
                        onCommitted: (t) => inspector.setMeters("offset", t)
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: inspector.info.tapes === 1 && parent.area
                    spacing: 8
                    InspectorField {
                        objectName: "shapeWidth"
                        visible: !parent.parent.lineArray && !parent.parent.subBlock
                        Layout.fillWidth: true
                        label: qsTr("Width")
                        suffix: "m"
                        numeric: true
                        value: inspector.meters(inspector.info.width)
                        onCommitted: (t) => inspector.setMeters("width", t)
                    }
                    InspectorField {
                        objectName: "shapeDepth"
                        visible: !parent.parent.lineArray && !parent.parent.subBlock
                        Layout.fillWidth: true
                        label: qsTr("Depth")
                        suffix: "m"
                        numeric: true
                        value: inspector.meters(inspector.info.height)
                        onCommitted: (t) => inspector.setMeters("height", t)
                    }
                    InspectorField {
                        Layout.fillWidth: true
                        label: qsTr("Rotation")
                        suffix: "°"
                        numeric: true
                        value: inspector.info.rotation === undefined ? "" : inspector.info.rotation.toLocaleString(Qt.locale(), 'f', 0)
                        onCommitted: (t) => {
                            const n = inspector.parseNumber(t)
                            if (!isNaN(n)) plan.setSelected("rotation", n)
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: inspector.info.tapes === 1 && !parent.area && !parent.note
                    spacing: 8
                    InspectorField {
                        Layout.fillWidth: true
                        label: parent.parent.dimension ? qsTr("Distance") : qsTr("Length")
                        suffix: "m"
                        numeric: true
                        value: inspector.meters(inspector.info.length)
                        onCommitted: (t) => inspector.setMeters("length", t)
                    }
                    InspectorField {
                        Layout.fillWidth: true
                        label: qsTr("Angle")
                        suffix: "°"
                        numeric: true
                        value: inspector.info.angle === undefined ? "" : inspector.info.angle.toLocaleString(Qt.locale(), 'f', 0)
                        onCommitted: (t) => {
                            const n = inspector.parseNumber(t)
                            if (!isNaN(n)) plan.setSelected("angle", n)
                        }
                    }
                }
                Position {
                    objectName: "shapePosition"
                    visible: inspector.info.tapes === 1
                    zKey: parent.volume && !parent.lineArray ? "base" : ""
                    zLabel: parent.shape === "drape" ? qsTr("Z hem") : qsTr("Z base")
                    // Drawn in an elevation: across it and up.
                    xLabel: inspector.info.view ? qsTr("Across") : qsTr("X across")
                    yLabel: inspector.info.view ? qsTr("Height") : qsTr("Y upstage")
                }
                // A box stands on its base; a drape hangs from its top to its hem.
                RowLayout {
                    Layout.fillWidth: true
                    visible: inspector.info.tapes === 1 && (parent.volume || parent.shape === "door") && !parent.lineArray
                    spacing: 8
                    InspectorField {
                        objectName: "shapeTall"
                        visible: !parent.parent.subBlock
                        Layout.fillWidth: true
                        label: parent.parent.shape === "drape" ? qsTr("Drop") : qsTr("Height")
                        suffix: "m"
                        numeric: true
                        value: inspector.meters(inspector.info.tall)
                        onCommitted: (t) => inspector.setMeters("tall", t)
                    }
                }
                // The stage's middle as the plan's 0, everything moved with it.
                Button {
                    objectName: "boxOrigin"
                    visible: inspector.info.tapes === 1 && parent.shape === "box"
                    Layout.fillWidth: true
                    text: qsTr("Make its middle the 0")
                    flat: true
                    focusPolicy: Qt.NoFocus
                    font.pixelSize: 12
                    Material.roundedScale: theme.radius
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Moves the whole plan so the middle of this box is X 0, Y 0")
                    ToolTip.delay: 600
                    onClicked: plan.setOrigin(inspector.info.x, inspector.info.y)
                }
                // What a box is: a plain one, a wall, a crash barrier, a sub, a line array.
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: inspector.info.tapes === 1 && parent.shape === "box"
                    spacing: 2
                    Label { text: qsTr("It is"); font.pixelSize: 11; color: win.muted }
                    ComboBox {
                        objectName: "boxRole"
                        Layout.fillWidth: true
                        readonly property var roles: ["", "wall", "barrier", "sub", "array", "prop"]
                        model: [qsTr("A box"), qsTr("Wall"), qsTr("Crash barrier"), qsTr("Sub"), qsTr("Line array"), qsTr("A model")]
                        currentIndex: Math.max(0, roles.indexOf(inspector.info.role || ""))
                        Material.roundedScale: theme.radius
                        onActivated: (i) => plan.setSelected("role", roles[i])
                    }
                }
                // A crash barrier: which side its crowd stands, on its foot plate.
                CheckBox {
                    objectName: "barrierFlip"
                    visible: inspector.info.tapes === 1 && parent.shape === "box" && inspector.info.role === "barrier"
                    text: qsTr("Audience on the other side")
                    checked: inspector.info.flip === true
                    onToggled: plan.setSelected("flip", checked)
                }
                // A model: someone, a musician, a piece of furniture, stretched to the box.
                ColumnLayout {
                    id: propBlock
                    objectName: "propSection"
                    Layout.fillWidth: true
                    visible: inspector.info.tapes === 1 && parent.shape === "box" && inspector.info.role === "prop"
                    spacing: 2
                    readonly property var models: plan.propModels()
                    Label { text: qsTr("Model"); font.pixelSize: 11; color: win.muted }
                    ComboBox {
                        objectName: "propModel"
                        Layout.fillWidth: true
                        model: [qsTr("A plain volume")].concat(propBlock.models.map(m => m.categoryName + " · " + m.name))
                        currentIndex: propBlock.models.findIndex(m => m.id === (inspector.info.propModel || "")) + 1
                        Material.roundedScale: theme.radius
                        onActivated: (i) => plan.setPropModel(plan.selection[0], i === 0 ? "" : propBlock.models[i - 1].id)
                    }
                }
                // Subs: the maker's cabinets, how many side by side and high, some turned back.
                ColumnLayout {
                    id: subBlock
                    objectName: "subSection"
                    Layout.fillWidth: true
                    visible: inspector.info.tapes === 1 && parent.shape === "box" && inspector.info.role === "sub"
                    spacing: 6
                    readonly property string uuid: plan.selection.length === 1 ? plan.selection[0] : ""
                    readonly property var info: visible ? plan.subInfo(uuid, plan.revision) : ({})
                    readonly property var models: plan.subModels()
                    readonly property bool real: (info.model || "") !== ""
                    Label { text: qsTr("Cabinets"); font.pixelSize: 11; color: win.muted }
                    ComboBox {
                        objectName: "subModel"
                        Layout.fillWidth: true
                        model: [qsTr("A plain volume")].concat(subBlock.models.map(m => m.maker + " " + m.name))
                        currentIndex: subBlock.real ? subBlock.models.findIndex(m => m.id === subBlock.info.model) + 1 : 0
                        Material.roundedScale: theme.radius
                        onActivated: (i) => plan.setSubs(subBlock.uuid, "model", i === 0 ? "" : subBlock.models[i - 1].id)
                    }
                    RowLayout {
                        visible: subBlock.real
                        Layout.fillWidth: true
                        spacing: 8
                        Label { text: qsTr("Side by side") }
                        SpinBox {
                            objectName: "subCount"
                            from: 1
                            to: 64
                            value: subBlock.info.count || 1
                            editable: true
                            onValueModified: plan.setSubs(subBlock.uuid, "count", value)
                        }
                    }
                    RowLayout {
                        visible: subBlock.real
                        Layout.fillWidth: true
                        spacing: 8
                        Label { text: qsTr("High") }
                        SpinBox {
                            objectName: "subStack"
                            from: 1
                            to: 4
                            value: subBlock.info.stack || 1
                            editable: true
                            onValueModified: plan.setSubs(subBlock.uuid, "stack", value)
                        }
                    }
                    CheckBox {
                        objectName: "subFlown"
                        visible: subBlock.real && subBlock.info.flyable === true
                        text: qsTr("Flown")
                        checked: false
                        onToggled: {
                            checked = false // for the next block shown here
                            const left = plan.flySubs(subBlock.uuid, true)
                            if (left > 0) backend.say(qsTr("%Ln subs left out: more than one frame takes", "", left))
                        }
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Hung in one column under their frame, as a line array; not ticked, they stand on the floor")
                    }
                    CheckBox {
                        objectName: "subCardioid"
                        visible: subBlock.real && subBlock.info.cardioidBuiltIn !== true
                        text: qsTr("Cardioid: some turned back")
                        checked: subBlock.info.cardioid === true
                        onToggled: plan.setSubs(subBlock.uuid, "cardioid", checked)
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Stacked, the second from the floor of each stack faces back; one high, every third along the row")
                    }
                    Label {
                        visible: subBlock.real && subBlock.info.cardioidBuiltIn === true
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        font.pixelSize: 11
                        color: win.muted
                        text: qsTr("Cardioid of itself: a driver fires back")
                    }
                    Label {
                        visible: subBlock.real
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        font.pixelSize: 12
                        text: qsTr("%1 × %2 m, %3 m high").arg(inspector.meters(subBlock.info.width)).arg(inspector.meters(subBlock.info.depth)).arg(inspector.meters(subBlock.info.height))
                    }
                    Label {
                        visible: subBlock.real
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        font.pixelSize: 12
                        font.bold: true
                        text: qsTr("%1 in all: %2 × %3").arg(qsTr("%1 kg").arg(Math.round(subBlock.info.kg || 0).toLocaleString(Qt.locale(), 'f', 0)))
                              .arg(subBlock.info.cabinets || 0).arg(qsTr("%1 kg").arg(Math.round(subBlock.info.cabinetKg || 0).toLocaleString(Qt.locale(), 'f', 0)))
                    }
                }
                // A line array: the maker's cabinets, how many, their angles, where its frame is hung.
                ColumnLayout {
                    id: lineArray
                    objectName: "lineArraySection"
                    Layout.fillWidth: true
                    visible: inspector.info.tapes === 1 && parent.shape === "box" && inspector.info.role === "array"
                    spacing: 6
                    readonly property string uuid: plan.selection.length === 1 ? plan.selection[0] : ""
                    readonly property var info: visible ? plan.lineArrayInfo(uuid, plan.revision) : ({})
                    readonly property var models: plan.arrayModels()
                    readonly property bool real: (info.model || "") !== ""
                    function kg(n) { return qsTr("%1 kg").arg(Math.round(n).toLocaleString(Qt.locale(), 'f', 0)) }
                    function degrees(a) { return Number(a).toLocaleString(Qt.locale(), 'f', a % 1 === 0 ? 0 : (a * 10) % 1 === 0 ? 1 : 2) + "°" }
                    Label { text: qsTr("Cabinets"); font.pixelSize: 11; color: win.muted }
                    ComboBox {
                        objectName: "arrayModel"
                        Layout.fillWidth: true
                        model: [qsTr("A plain volume")].concat(lineArray.models.map(m => m.maker + " " + m.name))
                        currentIndex: lineArray.real ? lineArray.models.findIndex(m => m.id === lineArray.info.model) + 1 : 0
                        Material.roundedScale: theme.radius
                        onActivated: (i) => plan.setLineArray(lineArray.uuid, "model", i === 0 ? "" : lineArray.models[i - 1].id)
                    }
                    RowLayout {
                        visible: lineArray.real
                        Layout.fillWidth: true
                        spacing: 8
                        Label { text: qsTr("How many") }
                        SpinBox {
                            objectName: "arrayCount"
                            from: 1
                            to: lineArray.info.most || 24
                            value: lineArray.info.count || 1
                            editable: true
                            onValueModified: plan.setLineArray(lineArray.uuid, "count", value)
                        }
                    }
                    RowLayout {
                        visible: lineArray.real
                        Layout.fillWidth: true
                        spacing: 8
                        InspectorField {
                            objectName: "arrayTop"
                            Layout.fillWidth: true
                            label: qsTr("Frame's top")
                            suffix: "m"
                            numeric: true
                            value: inspector.meters(lineArray.info.top)
                            onCommitted: (t) => { const n = inspector.parseNumber(t); if (!isNaN(n) && n > 0) plan.setLineArray(lineArray.uuid, "top", n * 1000) }
                        }
                        InspectorField {
                            objectName: "arraySite"
                            Layout.fillWidth: true
                            label: qsTr("Site, down")
                            suffix: "°"
                            numeric: true
                            value: lineArray.info.site === undefined ? "" : Number(lineArray.info.site).toLocaleString(Qt.locale(), 'f', 1)
                            onCommitted: (t) => { const n = inspector.parseNumber(t); if (!isNaN(n)) plan.setLineArray(lineArray.uuid, "site", n) }
                        }
                    }
                    CheckBox {
                        objectName: "arrayFlown"
                        visible: lineArray.real && lineArray.info.sub === true
                        text: qsTr("Flown")
                        checked: true
                        onToggled: { checked = true; plan.flySubs(lineArray.uuid, false) }
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Hung in one column under their frame, as a line array; not ticked, they stand on the floor")
                    }
                    CheckBox {
                        objectName: "arrayCardioid"
                        visible: lineArray.real && lineArray.info.sub === true && lineArray.info.cardioidBuiltIn !== true
                        text: qsTr("Cardioid: some turned back")
                        checked: lineArray.info.cardioid === true
                        onToggled: plan.setLineArray(lineArray.uuid, "cardioid", checked)
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("The third of every four from the top faces back")
                    }
                    // The angle under each cabinet, from the top one: as its rigging sets them.
                    Label {
                        visible: lineArray.real && (lineArray.info.splays || []).length > 0 && lineArray.info.angles.length > 1
                        text: qsTr("Angles between cabinets")
                        font.pixelSize: 11
                        color: win.muted
                    }
                    GridLayout {
                        visible: lineArray.real && (lineArray.info.angles || []).length > 1
                        Layout.fillWidth: true
                        columns: 2
                        columnSpacing: 8
                        rowSpacing: 2
                        Repeater {
                            model: lineArray.real ? (lineArray.info.splays || []).length : 0
                            RowLayout {
                                required property int index
                                Layout.fillWidth: true
                                spacing: 4
                                Label { text: (index + 1) + "–" + (index + 2); font.pixelSize: 12; color: win.muted; Layout.preferredWidth: 38 }
                                ComboBox {
                                    objectName: "arraySplay" + index
                                    Layout.fillWidth: true
                                    implicitHeight: 34
                                    font.pixelSize: 12
                                    model: (lineArray.info.angles || []).map(a => lineArray.degrees(a))
                                    currentIndex: (lineArray.info.angles || []).indexOf((lineArray.info.splays || [])[index])
                                    Material.roundedScale: theme.radius
                                    onActivated: (i) => plan.setArraySplay(lineArray.uuid, index, lineArray.info.angles[i])
                                }
                            }
                        }
                    }
                    Label {
                        visible: lineArray.real
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        font.pixelSize: 12
                        text: qsTr("%1 m long, its bottom at %2 m").arg(inspector.meters(lineArray.info.length)).arg(inspector.meters(lineArray.info.bottom))
                    }
                    InspectorField {
                        objectName: "arrayFrameKg"
                        visible: lineArray.real
                        Layout.fillWidth: true
                        label: qsTr("%1, weight").arg(lineArray.info.frame || qsTr("Frame"))
                        suffix: "kg"
                        numeric: true
                        value: lineArray.info.frameKg === undefined ? "" : Number(lineArray.info.frameKg).toLocaleString(Qt.locale(), 'f', 1)
                        onCommitted: (t) => { const n = inspector.parseNumber(t); if (!isNaN(n) && n >= 0) plan.setLineArray(lineArray.uuid, "frameKg", n) }
                    }
                    Label {
                        visible: lineArray.real
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        font.pixelSize: 12
                        font.bold: true
                        text: qsTr("%1 in all: %2 × %3 and the frame").arg(lineArray.kg(lineArray.info.kg || 0)).arg(lineArray.info.count || 0).arg(lineArray.kg(lineArray.info.cabinetKg || 0))
                    }
                    Label {
                        visible: lineArray.real && lineArray.info.frameEstimated === true
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        font.pixelSize: 11
                        color: win.danger
                        text: qsTr("The frame's weight is an estimate: give the maker's, from its rigging manual")
                    }
                    Label {
                        visible: lineArray.real
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        font.pixelSize: 11
                        color: win.muted
                        text: lineArray.info.hungOn === true ? qsTr("Hangs on %1: counted in its loads").arg(lineArray.info.hung)
                                                             : qsTr("Under no truss: hung from motors of its own, not counted in a structure's loads")
                    }
                }
                // Walls drawn in pieces (a plan's line in bits): one wall of those in line, joined at their corners.
                Button {
                    objectName: "joinWalls"
                    visible: inspector.info.tapes > 1 && (inspector.info.role === "wall" || inspector.info.role === "barrier")
                    Layout.fillWidth: true
                    text: qsTr("Make walls in line one")
                    flat: true
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    ToolTip.visible: hovered
                    ToolTip.delay: 600
                    ToolTip.text: qsTr("The pieces end to end in a straight line become one wall, so no seam shows in 3D; corners are mitred again")
                    onClicked: {
                        const n = plan.joinWalls(plan.selection)
                        backend.say(n > 0 ? qsTr("%Ln pieces joined into the walls in line with them", "", n) : qsTr("No walls in line end to end there"))
                    }
                }
                // A line or a shape drawn on the plan made into a pipe, a wall…, in its place.
                ColumnLayout {
                    id: becomes
                    objectName: "shapeBecomes"
                    visible: kinds.length > 0
                    Layout.fillWidth: true
                    spacing: 4
                    // Read again as the selection changes.
                    readonly property var kinds: (plan.revision, plan.selection, inspector.info.kind === "shape" ? win.selectionKinds() : [])
                    readonly property var names: ({
                        pipe: qsTr("Pipe"), wall: qsTr("Wall"), barrier: qsTr("Crash barrier"), drape: qsTr("Drape"),
                        door: qsTr("Door"), volume: qsTr("Volume"), sub: qsTr("Sub"), array: qsTr("Line array") })
                    Label { text: qsTr("Becomes"); font.pixelSize: 11; color: win.muted }
                    Flow {
                        Layout.fillWidth: true
                        spacing: 4
                        Repeater {
                            model: becomes.kinds
                            Button {
                                required property string modelData
                                objectName: "becomes_" + modelData
                                text: becomes.names[modelData]
                                font.pixelSize: 12
                                implicitHeight: 32
                                topInset: 0
                                bottomInset: 0
                                focusPolicy: Qt.NoFocus
                                Material.roundedScale: theme.radius
                                onClicked: win.turnSelectionInto(modelData)
                            }
                        }
                    }
                    Button {
                        objectName: "shapeTurnInto"
                        Layout.fillWidth: true
                        text: qsTr("With its settings…")
                        flat: true
                        focusPolicy: Qt.NoFocus
                        font.pixelSize: 12
                        Material.roundedScale: theme.radius
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Its thickness, height, side of the line… set before it is made, in the pick panel")
                        onClicked: win.pickSelection()
                    }
                }
                CheckBox {
                    objectName: "doorFlip"
                    visible: inspector.info.tapes === 1 && parent.shape === "door"
                    text: qsTr("Swings the other way")
                    checked: inspector.info.flip === true
                    onToggled: plan.setSelected("flip", checked)
                }
                // A stage or deck: what is put on the floor over it stands on its top.
                CheckBox {
                    objectName: "boxStage"
                    visible: inspector.info.tapes === 1 && parent.shape === "box"
                    text: qsTr("Stage")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Fixtures and stands put on the floor over it stand on its top")
                    ToolTip.delay: 600
                    checked: inspector.info.stage === true
                    onToggled: plan.setSelected("stage", checked)
                }
                CheckBox {
                    objectName: "boxHeightShown"
                    visible: inspector.info.tapes === 1 && parent.shape === "box"
                    text: qsTr("Its height on the plan")
                    checked: inspector.info.heightHidden !== true
                    onToggled: plan.setSelected("heightHidden", !checked)
                }
                CheckBox {
                    visible: inspector.info.tapes === 1 && (parent.shape === "rect" || parent.shape === "ellipse")
                    text: qsTr("Filled")
                    checked: inspector.info.filled === true
                    onToggled: plan.setSelected("filled", checked)
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label { text: qsTr("Layer"); font.pixelSize: 11; color: win.muted }
                    LayerPicker { Layout.fillWidth: true }
                    Label { text: qsTr("Color"); font.pixelSize: 11; color: win.muted; Layout.topMargin: 8 }
                    ColorSwatches {
                        objectName: "shapeColor"
                        Layout.fillWidth: true
                        current: typeof inspector.info.color === "string" ? inspector.info.color : "-"
                        noneText: qsTr("The layer's color")
                        onPicked: (c) => plan.setSelected("color", c)
                    }
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                    color: win.muted
                    text: parent.note ? qsTr("Drag its text to move the text alone, its arrow to move it whole. Double-click it to change its words.")
                          : parent.dimension ? qsTr("Drag its distance to pull it aside; drag its line to move it whole.")
                          : qsTr("Drag it to move it; R and Shift+R turn it about its middle. It takes its layer's color and prints with it.")
                }
            }

            // One pipe.
            ColumnLayout {
                visible: inspector.info.kind === "pipe"
                Layout.fillWidth: true
                spacing: 10
                LoadSummary { objectName: "pipeLoads"; load: inspector.info.structureLoad || ({}); Layout.bottomMargin: 6 }
                Label {
                    text: inspector.info.pipes > 1 ? qsTr("%Ln pipes", "", inspector.info.pipes) : qsTr("Pipe")
                    font.bold: true
                    font.pixelSize: 14
                }
                // Several pipes of one position (a group, a truss): its name.
                InspectorField {
                    objectName: "positionField"
                    Layout.fillWidth: true
                    visible: inspector.info.pipes > 1 && inspector.info.position !== undefined
                    label: qsTr("Position")
                    value: inspector.asText(inspector.info.position)
                    onCommitted: (t) => plan.setSelected("position", t)
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label { text: qsTr("Layer"); font.pixelSize: 11; color: win.muted }
                    LayerPicker { objectName: "pipeLayerCombo"; Layout.fillWidth: true }
                    Label { text: qsTr("Color"); font.pixelSize: 11; color: win.muted; Layout.topMargin: 8 }
                    ColorSwatches {
                        objectName: "pipeColor"
                        Layout.fillWidth: true
                        current: typeof inspector.info.color === "string" ? inspector.info.color : "-"
                        noneText: qsTr("The layer's color")
                        onPicked: (c) => plan.setSelected("color", c)
                    }
                }
                // Its name and trim on the plan: shown or not; dragged anywhere.
                CheckBox {
                    objectName: "pipeLabelShown"
                    text: qsTr("Name and height on the plan")
                    checked: inspector.info.labelHidden !== true
                    tristate: false
                    onToggled: plan.setSelected("labelHidden", !checked)
                }
                Button {
                    visible: inspector.info.labelsMoved === true
                    text: qsTr("Put the labels back")
                    flat: true
                    focusPolicy: Qt.NoFocus
                    font.pixelSize: 12
                    Material.roundedScale: theme.radius
                    onClicked: plan.resetLabels()
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label { text: qsTr("Structure"); font.pixelSize: 11; color: win.muted }
                    ComboBox {
                        id: trussCombo
                        objectName: "trussCombo"
                        Layout.fillWidth: true
                        implicitHeight: 40
                        topInset: 0
                        bottomInset: 0
                        Material.roundedScale: theme.radius
                        font.pixelSize: 12
                        readonly property var models: [{ id: "", label: qsTr("Pipe ø 48"), detail: "" }].concat(plan.trussModels())
                        model: models.map(m => m.detail ? m.label + "  ·  " + m.detail : m.label)
                        currentIndex: inspector.info.truss === undefined ? -1
                                      : models.findIndex(m => m.id === inspector.info.truss)
                        displayText: currentIndex < 0 ? qsTr("Several") : models[currentIndex].label
                        onActivated: (i) => plan.setSelected("truss", models[i].id)
                    }
                    // A plain pipe's weight, a metre or in all: as given, else ø 48.3 × 4 aluminium's.
                    RowLayout {
                        Layout.fillWidth: true
                        visible: inspector.info.pipeLength !== undefined
                        spacing: 8
                        InspectorField {
                            objectName: "pipeKgPerMeter"
                            Layout.fillWidth: true
                            label: inspector.info.pipeKgGiven === true ? qsTr("Weight, a metre") : qsTr("Weight, a metre (estimated)")
                            suffix: "kg/m"
                            numeric: true
                            value: inspector.info.pipeKgPerMeter === undefined ? "" : Number(inspector.info.pipeKgPerMeter).toLocaleString(Qt.locale(), 'f', 2)
                            onCommitted: (t) => { const n = inspector.parseNumber(t); if (!isNaN(n) && n >= 0) plan.setSelected("pipeKgPerMeter", n) }
                        }
                        InspectorField {
                            objectName: "pipeKg"
                            Layout.fillWidth: true
                            label: qsTr("Weight, %1 m in all").arg(Number((inspector.info.pipeLength || 0) / 1000).toLocaleString(Qt.locale(), 'f', 2))
                            suffix: "kg"
                            numeric: true
                            value: inspector.info.pipeKg === undefined ? "" : Number(inspector.info.pipeKg).toLocaleString(Qt.locale(), 'f', 2)
                            onCommitted: (t) => { const n = inspector.parseNumber(t); if (!isNaN(n) && n >= 0) plan.setSelected("pipeKg", n) }
                        }
                    }
                    // What it takes to build, from the maker's straight lengths.
                    Label {
                        Layout.fillWidth: true
                        visible: (inspector.info.trussParts || "") !== "" || (inspector.info.trussMissing || 0) > 0
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: win.muted
                        text: {
                            const lines = []
                            if (inspector.info.trussParts)
                                lines.push(inspector.info.trussParts)
                            if (inspector.info.trussWeight > 0)
                                lines.push(qsTr("%1 kg of truss").arg(Number(inspector.info.trussWeight).toLocaleString(Qt.locale(), "f", 1)))
                            // The joints, with the maker's kit for each.
                            const joints = inspector.info.trussJoints || 0
                            if (joints > 0) {
                                let line = qsTr("%n joints", "", joints)
                                if (inspector.info.trussKit)
                                    line += " × " + inspector.info.trussKit
                                if (inspector.info.trussKitWeight > 0)
                                    line += " · " + qsTr("%1 kg").arg(Number(inspector.info.trussKitWeight).toLocaleString(Qt.locale(), "f", 2))
                                lines.push(line)
                            }
                            if (inspector.info.outsideLength > 0)
                                lines.push(qsTr("Outside: %1 × %2 m")
                                           .arg(Number(inspector.info.outsideLength / 1000).toLocaleString(Qt.locale(), "f", 3))
                                           .arg(Number(inspector.info.outsideWidth / 1000).toLocaleString(Qt.locale(), "f", 3)))
                            if (inspector.info.trussMissing > 0)
                                lines.push(qsTr("No set of standard lengths makes this run: %1 m too long.")
                                           .arg(Number(inspector.info.trussMissing / 1000).toLocaleString(Qt.locale(), "f", 3)))
                            return lines.join("\n")
                        }
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: inspector.info.pipes === 1
                    spacing: 10
                    InspectorField {
                        Layout.fillWidth: true
                        label: inspector.info.structureSize > 1 && inspector.info.ownName !== true ? qsTr("Position") : qsTr("Name")
                        value: inspector.asText(inspector.info.name)
                        onCommitted: (t) => plan.setSelected("name", t)
                    }
                    // Part of a structure (truss pieces that meet, or grouped): one
                    // position, one name; or this piece named on its own.
                    Label {
                        Layout.fillWidth: true
                        visible: inspector.info.structureSize > 1 && inspector.info.ownName !== true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: win.muted
                        text: qsTr("One position with the %Ln other pieces of its structure: renaming it renames them all", "",
                                   (inspector.info.structureSize || 1) - 1)
                    }
                    CheckBox {
                        objectName: "ownName"
                        visible: inspector.info.ownName === true || inspector.info.structureSize > 1
                        text: inspector.info.ownName === true && inspector.info.structureName
                              ? qsTr("Named on its own, apart from %1").arg(inspector.info.structureName)
                              : qsTr("Name this piece on its own")
                        font.pixelSize: 12
                        focusPolicy: Qt.NoFocus
                        checked: inspector.info.ownName === true
                        onToggled: {
                            plan.setSelected("ownName", checked)
                            checked = Qt.binding(() => inspector.info.ownName === true)
                        }
                    }
                    Label {
                        visible: inspector.info.stand === true
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: win.muted
                        text: qsTr("Stand: EX 50 tube on a %1 round base · its top 1.25 to 2.5 m above it").arg(inspector.info.baseName || "")
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        visible: inspector.info.stand !== true
                        spacing: 8
                        InspectorField {
                            Layout.fillWidth: true
                            visible: inspector.info.corner !== true
                            label: qsTr("Length")
                            suffix: "m"
                            numeric: true
                            value: inspector.meters(inspector.info.length)
                            onCommitted: (t) => inspector.setMeters("length", t)
                        }
                        // Turned on its own length: a square truss on its edge.
                        InspectorField {
                            objectName: "pipeRoll"
                            Layout.fillWidth: true
                            visible: inspector.info.corner !== true && (inspector.info.truss || "") !== ""
                            label: qsTr("Roll")
                            suffix: "°"
                            numeric: true
                            value: inspector.asText(inspector.info.roll)
                            onCommitted: (t) => { const n = inspector.parseNumber(t); if (!isNaN(n)) plan.setSelected("roll", n) }
                        }
                    }
                    Position {
                        objectName: "pipePosition"
                        zKey: inspector.info.stand === true ? "standTop" : "height"
                        zLabel: inspector.info.stand === true ? qsTr("Top") : qsTr("Z trim")
                    }
                    // The same trim from the stage under it, typed either way.
                    InspectorField {
                        objectName: "trimFromStage"
                        Layout.fillWidth: true
                        visible: inspector.info.stand !== true && (inspector.info.stageTop || 0) > 0
                        label: qsTr("Z trim above the stage (%1 m)").arg(inspector.meters(inspector.info.stageTop))
                        suffix: "m"
                        numeric: true
                        value: inspector.info.height === undefined || inspector.info.height === null ? ""
                             : inspector.meters(inspector.info.height - inspector.info.stageTop)
                        onCommitted: (t) => {
                            const n = inspector.parseNumber(t)
                            if (!isNaN(n)) plan.setSelected("height", Math.round(n * 1000) + inspector.info.stageTop)
                        }
                    }
                    Label {
                        font.pixelSize: 12
                        color: win.muted
                        text: qsTr("%Ln fixtures hang on it", "", inspector.info.hung || 0)
                    }
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                    color: win.muted
                    text: qsTr("Fixtures on a pipe move with it. R turns it a quarter turn.")
                }
            }
        }
    }
}
