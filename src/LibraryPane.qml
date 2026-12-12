import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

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
    // Brands folded away by a click on their heading; a search shows everything.
    property var folded: ({})
    function isFolded(brand) { return backend.libraryFilter.query.trim() === "" && folded[brand] === true }
    function toggleFolded(brand) {
        const next = Object.assign({}, folded)
        next[brand] = !next[brand]
        folded = next
    }
    signal placeRequested()
    signal shareRequested()

    function focusSearch() { search.forceActiveFocus(); search.selectAll() }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 10
        spacing: 8

        Label {
            text: qsTr("Fixture types")
            font.bold: true
            font.pixelSize: 14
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
            spacing: 2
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
                readonly property bool isFolded: pane.isFolded(brand)
                width: ListView.view.width
                height: isFolded ? 0 : 52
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

        Rectangle { Layout.fillWidth: true; Layout.topMargin: 4; implicitHeight: 1; color: win.line }
        LayersPanel { Layout.fillWidth: true }
    }
}
