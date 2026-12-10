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
                width: ListView.view.width
                height: 52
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
                            text: row.manufacturer + " · " + qsTr("%Ln modes", "", row.modes.length)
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
