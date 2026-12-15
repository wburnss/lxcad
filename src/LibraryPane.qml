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

    readonly property string currentFileName: list.currentIndex >= 0 ? backend.libraryFilter.fileNameAt(list.currentIndex) : ""
    readonly property var currentInfo: currentFileName !== "" && backend.library.count >= 0 ? backend.library.info(currentFileName) : ({})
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

    // A fixture type's own menu, from a right click on it in the list.
    Menu {
        id: typeMenu
        objectName: "libraryTypeMenu"
        property string fileName: ""
        property string label: ""
        // Fixtures of the open plan that are of it: those keep it in the library.
        readonly property int used: fileName !== "" && opened ? backend.plan.fixturesOfType(fileName) : 0
        MenuItem {
            text: qsTr("Place in the plan")
            onTriggered: pane.placeRequested()
        }
        MenuSeparator {}
        MenuItem {
            objectName: "deleteTypeItem"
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
                Menu {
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
            onAccepted: if (list.count > 0) { if (list.currentIndex < 0) list.currentIndex = 0; pane.placeRequested(); planFocus.forceActiveFocus() }
        }
        // Somewhere for the keyboard to go that isn't a field.
        Item { id: planFocus; focus: false }

        ListView {
            id: list
            objectName: "libraryList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: backend.libraryFilter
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
                            source: row.hasThumbnail ? "image://gdtf/" + encodeURIComponent(row.fileName) : ""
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
                            elide: Text.ElideRight
                            font.pixelSize: 11
                            color: win.muted
                        }
                    }
                }
                TapHandler {
                    onTapped: list.currentIndex = row.index
                    onDoubleTapped: { list.currentIndex = row.index; pane.placeRequested() }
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
                visible: list.count === 0 && !backend.library.loading
                color: win.muted
                text: backend.library.count === 0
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
            onClicked: pane.placeRequested()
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
    }
}
