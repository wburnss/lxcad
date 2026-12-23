import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// Unpatching what was clicked: the fixture itself, its sub-group, its group
// (each with how many of its fixtures are patched), or the whole selection.
AppMenu {
    id: menu
    title: qsTr("Unpatch")
    // The fixture (or anything in a group) it is for.
    property string uuid
    property var choices: []
    function refresh() { choices = uuid !== "" ? backend.plan.unpatchChoices(uuid) : [] }
    onAboutToShow: refresh()
    Material.roundedScale: theme.radius
    Instantiator {
        model: menu.choices
        delegate: MenuItem {
            required property var modelData
            required property int index
            objectName: "unpatchChoice" + index
            text: modelData.fixtures > 1 ? qsTr("%1: %2 of %3 patched").arg(modelData.label).arg(modelData.patched).arg(modelData.fixtures)
                                         : modelData.label
            enabled: modelData.patched > 0
            onTriggered: {
                const n = backend.plan.unpatchNode(modelData.node)
                backend.say(qsTr("%Ln fixtures unpatched", "", n))
            }
        }
        onObjectAdded: (index, object) => menu.insertItem(index, object)
        onObjectRemoved: (index, object) => menu.removeItem(object)
    }
    MenuSeparator { visible: menu.choices.length > 0 }
    MenuItem {
        objectName: "unpatchSelection"
        text: qsTr("The selection (%Ln fixtures)", "", backend.plan.selectionInfo.fixtures || 0)
        enabled: (backend.plan.selectionInfo.fixtures || 0) > 0
        onTriggered: backend.plan.unpatchSelection()
    }
}
