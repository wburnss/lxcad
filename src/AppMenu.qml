import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// A menu as wide as its widest item, so no text is cut (Qt's stays 200 px
// whatever its items say), up to most of the window.
Menu {
    id: menu
    Material.roundedScale: theme.radius
    width: {
        let w = 200
        for (let i = 0; i < count; ++i) {
            const item = itemAt(i)
            if (item && item.implicitWidth > w) w = item.implicitWidth
        }
        return Math.min(w + leftPadding + rightPadding, Math.max(320, (parent && parent.Window.window ? parent.Window.window.width : 900) - 40))
    }
}
