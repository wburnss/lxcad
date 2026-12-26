import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The user guide, in English or French: its sections on the left, searched,
// the one picked on the right.
Popup {
    id: guide
    objectName: "guide"
    anchors.centerIn: Overlay.overlay
    width: Math.min(parent ? parent.width - 80 : 1000, 1100)
    height: parent ? parent.height - 80 : 700
    modal: true
    focus: true
    padding: 0
    background: Rectangle {
        color: theme.background
        border.color: win.line
        radius: theme.radius
    }

    // The language shown: the one chosen, else the app's own.
    readonly property string language: backend.guideLanguage !== "" ? backend.guideLanguage
                                      : (translator.language || "").startsWith("fr") ? "fr" : "en"
    // Its sections: { title, text } a "## " heading each, the opening one first.
    readonly property var sections: {
        const text = backend.guide(language)
        const out = []
        let title = "", body = []
        for (const line of text.split("\n")) {
            if (line.startsWith("## ")) {
                out.push({ title: title, text: body.join("\n") })
                title = line.slice(3).trim()
                body = ["## " + title]
            } else if (line.startsWith("# ")) {
                title = line.slice(2).trim()
                body = [line]
            } else {
                body.push(line)
            }
        }
        out.push({ title: title, text: body.join("\n") })
        return out.filter(s => s.title !== "")
    }
    property int current: 0
    property string search: ""
    // The sections the search finds (all of them without one), by their index.
    readonly property var shown: {
        const q = search.trim().toLowerCase()
        const out = []
        for (let i = 0; i < sections.length; ++i)
            if (q === "" || sections[i].text.toLowerCase().indexOf(q) >= 0) out.push(i)
        return out
    }
    // What the search finds, or the language changed: on the first found
    // when the one shown is not among them.
    onShownChanged: if (shown.length > 0 && shown.indexOf(current) < 0) showSection(shown[0])
    onOpened: searchField.forceActiveFocus()

    function showSection(i) { current = i; page.contentItem.contentY = 0 }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        // F1 again closes it: the window's shortcut does not reach a modal
        // popup; the search field passes it up here.
        focus: true
        Keys.onPressed: (event) => { if (event.key === Qt.Key_F1) { guide.close(); event.accepted = true } }

        // Its sections, and what to look for in them.
        ColumnLayout {
            Layout.preferredWidth: 250
            Layout.fillHeight: true
            Layout.margins: 16
            spacing: 10
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                Repeater {
                    model: [{ code: "en", text: "English" }, { code: "fr", text: "Français" }]
                    Button {
                        required property var modelData
                        objectName: "guideLanguage_" + modelData.code
                        readonly property bool on: guide.language === modelData.code
                        text: modelData.text
                        highlighted: on
                        flat: !on
                        focusPolicy: Qt.NoFocus
                        font.pixelSize: 12
                        implicitHeight: 32
                        topInset: 0
                        bottomInset: 0
                        Material.roundedScale: theme.radius
                        contentItem: Label {
                            text: parent.text
                            font: parent.font
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            color: parent.on ? theme.accentForeground : theme.foreground
                        }
                        onClicked: backend.guideLanguage = modelData.code
                    }
                }
            }
            TextField {
                id: searchField
                objectName: "guideSearch"
                Layout.fillWidth: true
                placeholderText: guide.language === "fr" ? "Rechercher…" : "Search…"
                font.pixelSize: 13
                onTextChanged: guide.search = text
                Keys.onEscapePressed: text !== "" ? text = "" : guide.close()
            }
            ListView {
                objectName: "guideSections"
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 2
                model: guide.shown
                ScrollBar.vertical: ScrollBar {}
                delegate: ItemDelegate {
                    required property int modelData
                    width: ListView.view.width
                    height: 34
                    highlighted: guide.current === modelData
                    contentItem: Label {
                        text: guide.sections[modelData].title
                        elide: Text.ElideRight
                        font.pixelSize: 13
                        font.bold: guide.current === modelData
                        color: guide.current === modelData ? theme.accentText : theme.foreground
                        verticalAlignment: Text.AlignVCenter
                    }
                    onClicked: guide.showSection(modelData)
                }
            }
            Label {
                Layout.fillWidth: true
                text: "LXPlot " + backend.version
                color: win.muted
                font.pixelSize: 11
            }
        }
        Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: win.line }

        // The section picked.
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            RowLayout {
                Layout.fillWidth: true
                Layout.margins: 8
                Item { Layout.fillWidth: true }
                ToolButton {
                    objectName: "guideClose"
                    text: "✕"
                    focusPolicy: Qt.NoFocus
                    onClicked: guide.close()
                }
            }
            ScrollView {
                id: page
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.leftMargin: 28
                Layout.rightMargin: 12
                Layout.bottomMargin: 16
                clip: true
                contentWidth: availableWidth
                TextArea {
                    objectName: "guideText"
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.Wrap
                    textFormat: TextEdit.MarkdownText
                    text: guide.sections.length > 0 ? guide.sections[Math.min(guide.current, guide.sections.length - 1)].text : ""
                    font.pixelSize: 14
                    color: theme.foreground
                    background: null
                    rightPadding: 16
                    onLinkActivated: (link) => Qt.openUrlExternally(link)
                }
            }
        }
    }
}
