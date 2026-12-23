import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// GDTF Share: sign in, search, download into the library.
Popup {
    id: dialog
    objectName: "shareDialog"
    anchors.centerIn: Overlay.overlay
    width: Math.min(1100, win.width - 80)
    height: Math.min(760, win.height - 80)
    modal: true
    focus: true
    padding: 20
    readonly property var share: backend.share
    function formatSize(bytes) {
        return bytes >= 1e6 ? qsTr("%1 MB").arg(Math.round(bytes / 1e5) / 10) : qsTr("%1 kB").arg(Math.max(1, Math.round(bytes / 1e3)))
    }
    background: Rectangle {
        color: theme.background
        border.color: win.line
        radius: theme.radius
    }
    onOpened: {
        share.checkUpdates()
        if (share.signedIn || share.total > 0) query.forceActiveFocus()
        else userField.forceActiveFocus()
    }
    // Newer revisions are worked out whenever the list comes in; once they are
    // downloaded, the open plan moves onto them.
    Connections {
        target: dialog.share
        function onResultsChanged() { if (!dialog.share.updating) dialog.share.checkUpdates() }
        function onLibraryUpdated(replaced) { plan.relinkTypes() }
    }

    ColumnLayout {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            Label { text: "GDTF Share"; font.bold: true; font.pixelSize: 18 }
            Item { Layout.fillWidth: true }
            BusyIndicator { running: dialog.share.busy; visible: running; Layout.preferredHeight: 28; Layout.preferredWidth: 28 }
            Label {
                visible: dialog.share.signedIn
                text: qsTr("Signed in as %1").arg(dialog.share.user)
                color: win.muted
                font.pixelSize: 12
            }
            Button {
                visible: dialog.share.signedIn
                text: qsTr("Sign out")
                flat: true
                Material.roundedScale: theme.radius
                focusPolicy: Qt.NoFocus
                onClicked: dialog.share.signOut()
            }
            Button {
                visible: dialog.share.signedIn
                text: qsTr("Refresh")
                flat: true
                Material.roundedScale: theme.radius
                focusPolicy: Qt.NoFocus
                onClicked: dialog.share.refresh()
            }
        }

        // Signing in.
        ColumnLayout {
            visible: !dialog.share.signedIn
            Layout.fillWidth: true
            spacing: 8
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: win.muted
                text: qsTr("Sign in with your GDTF Share account to download fixture types. The password stays in your keyring.")
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                TextField {
                    id: userField
                    objectName: "shareUser"
                    Layout.fillWidth: true
                    placeholderText: qsTr("User name")
                    Material.roundedScale: theme.radius
                    onAccepted: passwordField.forceActiveFocus()
                }
                TextField {
                    id: passwordField
                    objectName: "sharePassword"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Password")
                    echoMode: TextInput.Password
                    Material.roundedScale: theme.radius
                    onAccepted: dialog.share.signIn(userField.text, passwordField.text, remember.checked)
                }
                Button {
                    id: signInButton
                    text: qsTr("Sign in")
                    highlighted: true
                    enabled: !dialog.share.busy
                    Material.roundedScale: theme.radius
                    onClicked: dialog.share.signIn(userField.text, passwordField.text, remember.checked)
                    contentItem: Label {
                        text: signInButton.text
                        font: signInButton.font
                        color: theme.accentForeground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
            CheckBox {
                id: remember
                checked: true
                text: qsTr("Remember me on this computer")
            }
        }

        // Newer revisions of what the library holds.
        Rectangle {
            objectName: "shareUpdates"
            visible: dialog.share.updates.length > 0
            Layout.fillWidth: true
            implicitHeight: updatesRow.implicitHeight + 20
            radius: Math.min(6, theme.radius)
            color: win.panel
            border.color: win.line
            RowLayout {
                id: updatesRow
                x: 12
                y: 10
                width: parent.width - 24
                spacing: 12
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: qsTr("%Ln newer revisions for your library: %1", "", dialog.share.updates.length)
                          .arg([...new Set(dialog.share.updates.map(u => u.label))].join(", "))
                }
                Button {
                    text: dialog.share.updating ? qsTr("Updating…") : qsTr("Update")
                    enabled: dialog.share.signedIn && !dialog.share.updating && dialog.share.queueTotal === 0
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
                    Material.roundedScale: theme.radius
                    Material.foreground: theme.accentForeground
                    onClicked: dialog.share.updateLibrary()
                }
            }
        }

        Label {
            Layout.fillWidth: true
            visible: dialog.share.status !== ""
            text: dialog.share.status
            wrapMode: Text.Wrap
            color: dialog.share.statusIsError ? win.danger : win.muted
        }

        // Searching, and whose files: the manufacturer's, users', or both.
        RowLayout {
            Layout.fillWidth: true
            visible: dialog.share.total > 0
            spacing: 8
            TextField {
                id: query
                objectName: "shareQuery"
                Layout.fillWidth: true
                placeholderText: qsTr("Search %Ln fixture types by maker or name", "", dialog.share.total)
                Material.roundedScale: theme.radius
                onTextChanged: dialog.share.query = text
                Keys.onDownPressed: results.incrementCurrentIndex()
                Keys.onUpPressed: results.decrementCurrentIndex()
                onAccepted: if (results.currentItem && !results.currentItem.modelData.inLibrary)
                                dialog.share.download(results.currentItem.modelData.rid)
            }
            CheckBox {
                objectName: "shareShowManufacturer"
                text: qsTr("Manufacturer")
                checked: dialog.share.showManufacturer
                focusPolicy: Qt.NoFocus
                onToggled: dialog.share.showManufacturer = checked
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: qsTr("List files made by the manufacturer")
            }
            CheckBox {
                objectName: "shareShowUser"
                text: qsTr("User")
                checked: dialog.share.showUser
                focusPolicy: Qt.NoFocus
                onToggled: dialog.share.showUser = checked
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: qsTr("List files made by GDTF Share users")
            }
        }

        // Ticked fixture types, downloaded together.
        RowLayout {
            objectName: "shareBatch"
            Layout.fillWidth: true
            visible: dialog.share.total > 0
            spacing: 8
            CheckBox {
                id: allBox
                objectName: "shareCheckAll"
                // The whole of GDTF Share is some 15 GB: ticking all needs a search first.
                readonly property bool searched: dialog.share.query.trim() !== ""
                enabled: dialog.share.queueTotal === 0 && ((searched && dialog.share.checkableMatches > 0) || dialog.share.checkedCount > 0)
                checkState: dialog.share.checkedCount === 0 ? Qt.Unchecked
                          : dialog.share.checkedCount >= dialog.share.checkableMatches ? Qt.Checked : Qt.PartiallyChecked
                nextCheckState: function() { return checkState === Qt.Unchecked ? Qt.Checked : Qt.Unchecked }
                text: dialog.share.checkedCount > 0
                      ? qsTr("%Ln ticked · %1", "", dialog.share.checkedCount).arg(dialog.formatSize(dialog.share.checkedSize))
                      : searched ? qsTr("Tick all %Ln matches not in the library", "", dialog.share.checkableMatches)
                      : qsTr("Search a maker to tick all its fixture types at once")
                focusPolicy: Qt.NoFocus
                onClicked: dialog.share.checkAll(checkState === Qt.Checked)
            }
            Button {
                id: makersButton
                objectName: "shareManufacturersLatest"
                property var latest: ({ count: 0, size: 0 })
                function refresh() { latest = dialog.share.manufacturersLatest() }
                Component.onCompleted: refresh()
                Connections {
                    target: dialog.share
                    function onResultsChanged() { makersButton.refresh() }
                }
                visible: dialog.share.queueTotal === 0 && latest.count > 0
                text: qsTr("Tick the manufacturers' latest")
                flat: true
                Material.roundedScale: theme.radius
                focusPolicy: Qt.NoFocus
                onClicked: dialog.share.checkManufacturersLatest()
                ToolTip.visible: hovered
                ToolTip.delay: 400
                ToolTip.text: qsTr("The latest revision the manufacturer made of every fixture type not in the library: %Ln files, %1", "", latest.count)
                              .arg(dialog.formatSize(latest.size))
            }
            Item { Layout.fillWidth: true }
            Label {
                visible: dialog.share.queueTotal > 0
                text: qsTr("Downloading %1 of %2…").arg(Math.min(dialog.share.queueDone + 1, dialog.share.queueTotal)).arg(dialog.share.queueTotal)
                color: win.muted
            }
            ProgressBar {
                visible: dialog.share.queueTotal > 0
                Layout.preferredWidth: 120
                from: 0
                to: Math.max(1, dialog.share.queueTotal)
                value: dialog.share.queueDone
            }
            Button {
                visible: dialog.share.queueTotal > 0
                text: qsTr("Stop")
                flat: true
                Material.roundedScale: theme.radius
                focusPolicy: Qt.NoFocus
                onClicked: dialog.share.cancelDownloads()
            }
            Button {
                id: batchButton
                objectName: "shareDownloadChecked"
                visible: dialog.share.queueTotal === 0 && dialog.share.checkedCount > 0
                enabled: dialog.share.signedIn && dialog.share.downloading === "" && !dialog.share.updating
                text: qsTr("Download %Ln", "", dialog.share.checkedCount)
                highlighted: true
                // Drawn by hand: Material writes it white whatever the accent.
                contentItem: Label {
                    text: parent.text
                    font: parent.font
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    color: parent.enabled ? theme.accentForeground : parent.Material.hintTextColor
                }
                Material.roundedScale: theme.radius
                Material.foreground: theme.accentForeground
                focusPolicy: Qt.NoFocus
                onClicked: dialog.share.downloadChecked()
            }
        }

        ListView {
            id: results
            objectName: "shareResults"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: dialog.share.results
            highlightMoveDuration: 0
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                id: item
                required property var modelData
                required property int index
                width: ListView.view.width
                height: Math.max(58, row.implicitHeight + 8)
                radius: Math.min(4, theme.radius)
                color: ListView.isCurrentItem ? (theme.colors.selection || Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.2)) : "transparent"
                TapHandler { onTapped: results.currentIndex = item.index }
                RowLayout {
                    id: row
                    anchors.fill: parent
                    anchors.leftMargin: 2
                    anchors.rightMargin: 10
                    spacing: 4
                    CheckBox {
                        objectName: "shareCheck"
                        checked: item.modelData.checked || item.modelData.inLibrary
                        enabled: !item.modelData.inLibrary && dialog.share.queueTotal === 0
                        focusPolicy: Qt.NoFocus
                        onClicked: dialog.share.setChecked(item.modelData.rid, checked)
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 1
                        RowLayout {
                            spacing: 8
                            Layout.fillWidth: true
                            // The API's terms: say who made the file.
                            Rectangle {
                                Layout.alignment: Qt.AlignTop
                                Layout.topMargin: 1
                                radius: Math.min(4, theme.radius)
                                color: item.modelData.byManufacturer ? theme.accent : "transparent"
                                border.color: item.modelData.byManufacturer ? theme.accent : win.muted
                                Layout.preferredHeight: 18
                                Layout.preferredWidth: badge.implicitWidth + 10
                                Label {
                                    id: badge
                                    anchors.centerIn: parent
                                    text: item.modelData.byManufacturer ? qsTr("Manufacturer") : qsTr("User")
                                    font.pixelSize: 10
                                    color: item.modelData.byManufacturer ? theme.accentForeground : win.muted
                                }
                            }
                            Label {
                                text: item.modelData.manufacturer + " · " + item.modelData.fixture
                                font.bold: true
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            text: item.modelData.size > 0 ? item.modelData.revision + " · " + dialog.formatSize(item.modelData.size) : item.modelData.revision
                            elide: Text.ElideRight
                            font.pixelSize: 11
                            color: win.muted
                        }
                        Label {
                            Layout.fillWidth: true
                            text: item.modelData.modes
                            elide: Text.ElideRight
                            font.pixelSize: 11
                            color: win.muted
                        }
                    }
                    Button {
                        text: item.modelData.inLibrary ? qsTr("In the library") : qsTr("Download")
                        enabled: !item.modelData.inLibrary && dialog.share.signedIn && dialog.share.downloading === "" && dialog.share.queueTotal === 0
                        flat: true
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        onClicked: dialog.share.download(item.modelData.rid)
                    }
                }
            }
            Label {
                anchors.centerIn: parent
                visible: results.count === 0 && dialog.share.total > 0
                color: win.muted
                text: qsTr("Nothing matches")
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Label {
                visible: dialog.share.matches > dialog.share.results.length
                text: qsTr("Showing %1 of %2; type more to narrow it down").arg(dialog.share.results.length).arg(dialog.share.matches)
                color: win.muted
                font.pixelSize: 11
            }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignRight
                text: qsTr("Saved in %1").arg(backend.library.folder)
                elide: Text.ElideMiddle
                color: win.muted
                font.pixelSize: 11
            }
            Label {
                text: "·"
                color: win.muted
                font.pixelSize: 11
            }
            Label {
                text: qsTr("Powered by GDTF")
                color: win.muted
                font.pixelSize: 11
            }
        }
    }
}
