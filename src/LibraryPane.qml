import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtCore

// The fixture types: a search, the list, the mode new fixtures get, and
// the ways to add more.
Rectangle {
    id: pane
    color: win.panel

    // The list shows the library, or the external one (a folder looked at, never written to).
    property bool external: false
    readonly property bool showingExternal: external && backend.externalLibrary !== null
    readonly property var lib: showingExternal ? backend.externalLibrary : backend.library
    readonly property var filter: showingExternal ? backend.externalFilter : backend.libraryFilter
    readonly property string currentFileName: list.currentIndex >= 0 && filter ? filter.fileNameAt(list.currentIndex) : ""
    readonly property var currentInfo: currentFileName !== "" && lib && lib.count >= 0 ? lib.info(currentFileName) : ({})
    readonly property string currentLabel: currentInfo.label || ""
    readonly property var currentModes: currentInfo.modes || []
    readonly property string currentMode: modeBox.currentIndex >= 0 && modeBox.currentIndex < currentModes.length
                                          ? currentModes[modeBox.currentIndex].name : ""
    // Brands start folded and open with a click on their heading; a search shows everything.
    property var folded: ({})
    function isFolded(brand) { return backend.libraryFilter.query.trim() === "" && folded[brand] !== false }
    function toggleFolded(brand) {
        const next = Object.assign({}, folded)
        next[brand] = !isFolded(brand)
        folded = next
    }
    signal placeRequested()
    signal shareRequested()

    function focusSearch() { search.forceActiveFocus(); search.selectAll() }
    // A type of the external library is copied into the library before it is used.
    function ready() {
        return currentFileName !== "" && (!showingExternal || backend.copyToLibrary(currentFileName))
    }
    function place() { if (ready()) placeRequested() }
    onShowingExternalChanged: list.currentIndex = -1
    // Picking another external type while hanging: it is the one hung next.
    onCurrentFileNameChanged: if (showingExternal && win.tool === "place" && currentFileName !== "") backend.copyToLibrary(currentFileName)

    Binding { target: backend.externalFilter; property: "query"; value: search.text; when: backend.externalFilter !== null }
    Binding { target: backend.externalFilter; property: "hideShapeless"; value: uiSettings.hideShapeless; when: backend.externalFilter !== null }
    Binding { target: backend.libraryFilter; property: "hideShapeless"; value: uiSettings.hideShapeless }
    // The filters keep one row of a folded brand, for its heading.
    readonly property var openBrands: Object.keys(folded).filter(b => folded[b] === false)
    Binding { target: backend.libraryFilter; property: "openBrands"; value: pane.openBrands }
    Binding { target: backend.externalFilter; property: "openBrands"; value: pane.openBrands; when: backend.externalFilter !== null }

    // A fixture type's own menu, from a right click on it in the list.
    AppMenu {
        id: typeMenu
        objectName: "libraryTypeMenu"
        property string fileName: ""
        property string label: ""
        // Fixtures of the open plan that are of it: those keep it in the library.
        readonly property int used: fileName !== "" && opened ? backend.plan.fixturesOfType(fileName) : 0
        MenuItem {
            text: qsTr("Place in the plan")
            onTriggered: pane.place()
        }
        MenuItem {
            objectName: "copyTypeItem"
            visible: pane.showingExternal
            height: visible ? implicitHeight : 0
            text: qsTr("Copy into the library")
            onTriggered: backend.copyToLibrary(typeMenu.fileName)
        }
        MenuSeparator { visible: !pane.showingExternal }
        MenuItem {
            objectName: "deleteTypeItem"
            visible: !pane.showingExternal
            height: visible ? implicitHeight : 0
            text: typeMenu.used > 0 ? qsTr("In use by %Ln fixtures of this plan", "", typeMenu.used)
                                    : qsTr("Delete from the library…")
            enabled: typeMenu.used === 0
            onTriggered: {
                deleteTypeDialog.fileName = typeMenu.fileName
                deleteTypeDialog.label = typeMenu.label
                deleteTypeDialog.open()
            }
        }
    }

    Dialog {
        id: deleteTypeDialog
        objectName: "deleteTypeDialog"
        property string fileName: ""
        property string label: ""
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Delete %1?").arg(label)
        Material.roundedScale: theme.radius
        background: Rectangle { color: theme.background; border.color: win.line; radius: theme.radius }
        Label {
            width: 340
            wrapMode: Text.Wrap
            color: win.muted
            font.pixelSize: 12
            text: qsTr("Its file goes to the trash, out of the library folder:\n%1").arg(deleteTypeDialog.fileName)
        }
        footer: DialogButtonBox {
            Button {
                text: qsTr("Cancel")
                flat: true
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            Button {
                objectName: "deleteTypeConfirm"
                text: qsTr("Delete")
                highlighted: true
                Material.accent: win.danger
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        onAccepted: backend.library.remove(fileName)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 10
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: qsTr("Fixture types")
                font.bold: true
                font.pixelSize: 14
            }
            ToolButton {
                objectName: "libraryMenuButton"
                text: "⋯"
                implicitWidth: 32
                implicitHeight: 28
                focusPolicy: Qt.NoFocus
                ToolTip.visible: hovered && !libraryMenu.visible
                ToolTip.text: qsTr("Library folder: %1").arg(backend.library.folder)
                ToolTip.delay: 600
                onClicked: libraryMenu.popup()
                AppMenu {
                    id: libraryMenu
                    MenuItem { text: qsTr("Library folder…"); onTriggered: backend.chooseLibraryFolder() }
                    MenuItem {
                        text: qsTr("Open the library folder")
                        onTriggered: Qt.openUrlExternally("file://" + backend.library.folder)
                    }
                    MenuItem {
                        text: qsTr("Back to the standard folder")
                        enabled: backend.library.folderChosen
                        onTriggered: backend.useStandardLibraryFolder()
                    }
                    MenuSeparator {}
                    MenuItem {
                        objectName: "externalLibraryItem"
                        text: qsTr("External library…")
                        onTriggered: backend.chooseExternalFolder()
                    }
                    MenuItem {
                        text: qsTr("Close the external library")
                        enabled: backend.externalLibrary !== null
                        onTriggered: { pane.external = false; backend.setExternalFolder("") }
                    }
                }
            }
        }

        // Which library the list shows, when there is an external one.
        RowLayout {
            objectName: "librarySource"
            Layout.fillWidth: true
            visible: backend.externalLibrary !== null
            spacing: 4
            Repeater {
                model: [false, true]
                Button {
                    required property bool modelData
                    readonly property bool on: pane.external === modelData
                    objectName: modelData ? "showExternal" : "showLibrary"
                    Layout.fillWidth: true
                    implicitHeight: 32
                    flat: !on
                    highlighted: on
                    // Drawn by hand: lit, Material writes it white whatever the accent.
                    contentItem: Label {
                        text: parent.text
                        font: parent.font
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        color: !parent.enabled ? parent.Material.hintTextColor : parent.highlighted ? theme.accentForeground : parent.Material.foreground
                    }
                    Material.roundedScale: theme.radius
                    Material.foreground: on ? theme.accentForeground : theme.foreground
                    focusPolicy: Qt.NoFocus
                    text: modelData ? qsTr("External · %L1").arg(backend.externalLibrary ? backend.externalLibrary.count : 0)
                                    : qsTr("Library · %L1").arg(backend.library.count)
                    ToolTip.visible: hovered
                    ToolTip.delay: 600
                    ToolTip.text: modelData && backend.externalLibrary ? backend.externalFolder : backend.library.folder
                    onClicked: pane.external = modelData
                }
            }
        }

        TextField {
            id: search
            objectName: "librarySearch"
            Layout.fillWidth: true
            placeholderText: qsTr("Search")
            implicitHeight: 40
            topPadding: 8
            bottomPadding: 8
            Material.roundedScale: theme.radius
            Material.containerStyle: Material.Outlined
            onTextChanged: backend.libraryFilter.query = text
            Keys.onDownPressed: list.incrementCurrentIndex()
            Keys.onUpPressed: list.decrementCurrentIndex()
            Keys.onEscapePressed: { text = ""; planFocus.forceActiveFocus() }
            onAccepted: if (list.count > 0) { if (list.currentIndex < 0) list.currentIndex = 0; pane.place(); planFocus.forceActiveFocus() }
        }
        CheckBox {
            objectName: "hideShapeless"
            Layout.topMargin: -6
            Layout.bottomMargin: -6
            text: qsTr("Only types with a 3D shape")
            font.pixelSize: 12
            checked: uiSettings.hideShapeless
            focusPolicy: Qt.NoFocus
            onToggled: uiSettings.hideShapeless = checked
            ToolTip.visible: hovered
            ToolTip.delay: 600
            ToolTip.text: qsTr("Leave out the types whose file has no 3D shape (drawn as a guessed box)")
        }
        // Somewhere for the keyboard to go that isn't a field.
        Item { id: planFocus; focus: false }

        ListView {
            id: list
            objectName: "libraryList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: pane.filter
            spacing: 0  // rows of a folded brand are 0 high: spacing would still add up
            currentIndex: -1
            highlightMoveDuration: 0
            ScrollBar.vertical: ScrollBar {}

            // A heading for each maker, staying at the top while its fixtures scroll by.
            section.property: "brand"
            section.criteria: ViewSection.FullString
            section.labelPositioning: ViewSection.InlineLabels | ViewSection.CurrentLabelAtStart
            section.delegate: Rectangle {
                id: heading
                required property string section
                readonly property bool isFolded: pane.isFolded(section)
                width: ListView.view.width
                height: 30
                color: win.panel
                HoverHandler { cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: pane.toggleFolded(heading.section) }
                Label {
                    id: chevron
                    anchors.right: parent.right
                    anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter
                    text: heading.isFolded ? "▸" : "▾"
                    color: win.muted
                }
                Label {
                    anchors.left: parent.left
                    anchors.leftMargin: 4
                    anchors.verticalCenter: parent.verticalCenter
                    text: parent.section
                    font.bold: true
                    font.pixelSize: 12
                    font.capitalization: Font.AllUppercase
                    font.letterSpacing: 0.6
                    color: win.muted
                }
                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: win.line
                }
            }

            delegate: Rectangle {
                id: row
                required property int index
                required property string label
                required property string name
                required property string manufacturer
                required property string fileName
                required property var modes
                required property bool moving
                required property bool hasThumbnail
                required property string brand
                required property bool shapeless
                readonly property bool isFolded: pane.isFolded(brand)
                readonly property bool inLibrary: pane.showingExternal && backend.library.count >= 0 && backend.library.rowOf(fileName) >= 0
                width: ListView.view.width
                height: isFolded ? 0 : 54
                visible: !isFolded
                radius: Math.min(4, theme.radius)
                color: ListView.isCurrentItem ? theme.colors.selection || Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.25)
                     : hover.hovered ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05) : "transparent"

                HoverHandler { id: hover }
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 6
                    anchors.rightMargin: 8
                    spacing: 10
                    Rectangle {
                        Layout.preferredWidth: 40
                        Layout.preferredHeight: 40
                        radius: Math.min(4, theme.radius)
                        color: "white"
                        Image {
                            anchors.fill: parent
                            anchors.margins: 2
                            visible: row.hasThumbnail
                            // Read from its file, away from the window: a catalogue's are not kept in memory.
                            asynchronous: true
                            source: row.hasThumbnail && !row.isFolded ? "image://gdtf/" + encodeURIComponent(row.fileName) : ""
                            sourceSize: Qt.size(80, 80)
                            fillMode: Image.PreserveAspectFit
                            smooth: true
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label {
                            Layout.fillWidth: true
                            text: row.name
                            elide: Text.ElideRight
                            font.pixelSize: 13
                            font.bold: row.ListView.isCurrentItem
                        }
                        Label {
                            Layout.fillWidth: true
                            // The maker is in the heading; a different spelling of it shows here.
                            text: (row.manufacturer !== row.brand ? row.manufacturer + " · " : "") + qsTr("%Ln modes", "", row.modes.length)
                                  + (row.shapeless ? " · " + qsTr("no 3D shape") : "")
                                  + (row.inLibrary ? " · " + qsTr("in the library") : "")
                            elide: Text.ElideRight
                            font.pixelSize: 11
                            color: win.muted
                        }
                    }
                }
                TapHandler {
                    onTapped: list.currentIndex = row.index
                    onDoubleTapped: { list.currentIndex = row.index; pane.place() }
                }
                // Right click: what can be done with the type, deleting it included.
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: {
                        list.currentIndex = row.index
                        typeMenu.fileName = row.fileName
                        typeMenu.label = row.name
                        typeMenu.popup()
                    }
                }
            }

            Label {
                anchors.centerIn: parent
                width: parent.width - 24
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                visible: list.count === 0 && !(pane.lib && pane.lib.loading)
                color: win.muted
                text: pane.showingExternal ? (backend.externalLibrary.count === 0 ? qsTr("No .gdtf files in %1").arg(backend.externalFolder) : qsTr("Nothing matches"))
                      : backend.library.count === 0
                      ? qsTr("No fixture types yet. Press I to add .gdtf files, or G to get them from GDTF Share.")
                      : qsTr("Nothing matches")
            }
        }

        // The mode new fixtures of this type get.
        ComboBox {
            id: modeBox
            objectName: "modeBox"
            Layout.fillWidth: true
            visible: pane.currentModes.length > 0
            Material.roundedScale: theme.radius
            model: pane.currentModes.map(m => qsTr("%1 (%Ln ch)", "", m.footprint).arg(m.name))
            font.pixelSize: 12
            onModelChanged: currentIndex = 0
        }

        Button {
            id: hangButton
            Layout.fillWidth: true
            enabled: pane.currentFileName !== ""
            text: qsTr("Hang on the plan")
            highlighted: true
            Material.roundedScale: theme.radius
            focusPolicy: Qt.NoFocus
            onClicked: pane.place()
            contentItem: Label {
                text: hangButton.text
                font: hangButton.font
                color: theme.accentForeground
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
        }
        // The fixtures picked on the plan become this type, in this mode, where they are.
        Button {
            id: replaceButton
            objectName: "replaceSelected"
            readonly property int picked: plan.selectionInfo.fixtures || 0
            Layout.fillWidth: true
            enabled: pane.currentFileName !== "" && picked > 0
            text: picked > 0 ? qsTr("Replace the %Ln selected", "", picked) : qsTr("Replace the selected")
            Material.roundedScale: theme.radius
            focusPolicy: Qt.NoFocus
            ToolTip.visible: hovered
            ToolTip.text: qsTr("They keep their place, numbers, patch and gel: check the patch if the footprint changes")
            ToolTip.delay: 500
            onClicked: {
                if (!pane.ready()) return
                const n = plan.replaceSelectedType(pane.currentFileName, pane.currentMode)
                backend.say(n > 0 ? qsTr("%Ln fixtures replaced", "", n) : qsTr("Already of this type and mode"))
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Button {
                Layout.fillWidth: true
                text: qsTr("Add .gdtf…")
                flat: true
                Material.roundedScale: theme.radius
                focusPolicy: Qt.NoFocus
                onClicked: backend.chooseGdtf()
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("GDTF Share…")
                flat: true
                Material.roundedScale: theme.radius
                focusPolicy: Qt.NoFocus
                onClicked: pane.shareRequested()
            }
        }

        // Drag up to give the layers more room, double-click for the fitted size.
        Item {
            id: layersHandle
            objectName: "layersHandle"
            Layout.fillWidth: true
            Layout.topMargin: -2
            implicitHeight: 9
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width
                height: handleArea.containsMouse || handleArea.pressed ? 2 : 1
                color: handleArea.containsMouse || handleArea.pressed ? theme.accent : win.line
            }
            MouseArea {
                id: handleArea
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.SizeVerCursor
                property real startY: 0
                property real startHeight: 0
                onPressed: (mouse) => {
                    startY = mapToItem(pane, mouse.x, mouse.y).y
                    startHeight = layers.currentListHeight
                }
                onPositionChanged: (mouse) => {
                    if (!pressed) return
                    const dy = mapToItem(pane, mouse.x, mouse.y).y - startY
                    // Keep room for the fixture list above.
                    const most = Math.max(34, pane.height - 380)
                    layers.listHeight = Math.round(Math.max(34, Math.min(most, startHeight - dy)))
                }
                onReleased: uiSettings.layersHeight = layers.listHeight
                onDoubleClicked: { layers.listHeight = -1; uiSettings.layersHeight = -1 }
            }
            ToolTip.visible: handleArea.containsMouse && !handleArea.pressed
            ToolTip.text: qsTr("Drag to resize the layers, double-click to fit")
            ToolTip.delay: 800
        }
        LayersPanel {
            id: layers
            Layout.fillWidth: true
            listHeight: uiSettings.layersHeight
        }
    }

    Settings {
        id: uiSettings
        location: StandardPaths.writableLocation(StandardPaths.AppConfigLocation) + "/ui.ini"
        category: "LibraryPane"
        property real layersHeight: -1
        property bool hideShapeless: false
    }
}
