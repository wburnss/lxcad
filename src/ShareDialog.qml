import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// GDTF Share: sign in, search, download into the library.
Popup {
    id: dialog
    objectName: "shareDialog"
    anchors.centerIn: Overlay.overlay
    width: Math.min(820, win.width - 80)
    height: Math.min(640, win.height - 80)
    modal: true
    focus: true
    padding: 20
    readonly property var share: backend.share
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
                    enabled: dialog.share.signedIn && !dialog.share.updating
                    highlighted: true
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

        // Searching.
        TextField {
            id: query
            objectName: "shareQuery"
            Layout.fillWidth: true
            visible: dialog.share.total > 0
            placeholderText: qsTr("Search %Ln fixture types by maker or name", "", dialog.share.total)
            Material.roundedScale: theme.radius
            onTextChanged: dialog.share.query = text
            Keys.onDownPressed: results.incrementCurrentIndex()
            Keys.onUpPressed: results.decrementCurrentIndex()
            onAccepted: if (results.currentItem && !results.currentItem.modelData.inLibrary)
                            dialog.share.download(results.currentItem.modelData.rid)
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
                height: 58
                radius: Math.min(4, theme.radius)
                color: ListView.isCurrentItem ? (theme.colors.selection || Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.2)) : "transparent"
                TapHandler { onTapped: results.currentIndex = item.index }
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    spacing: 10
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 1
                        RowLayout {
                            spacing: 8
                            Layout.fillWidth: true
                            Label {
                                text: item.modelData.manufacturer + " · " + item.modelData.fixture
                                font.bold: true
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                                Layout.maximumWidth: implicitWidth
                            }
                            // The API's terms: say who made the file.
                            Rectangle {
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
                            Item { Layout.fillWidth: true }
                        }
                        Label {
                            Layout.fillWidth: true
                            text: item.modelData.revision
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
                        enabled: !item.modelData.inLibrary && dialog.share.signedIn && dialog.share.downloading === ""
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
            Item { Layout.fillWidth: true }
            Label {
                text: qsTr("Powered by GDTF")
                color: win.muted
                font.pixelSize: 11
            }
        }
    }
}
