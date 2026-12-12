import QtQuick

// A horseshoe magnet, open side down, its poles pale: drawn as the plan draws
// the one where something holds (PlanRenderer::paintMagnet).
Canvas {
    id: icon
    property color color: theme.foreground
    property color poles: theme.background
    implicitWidth: 18
    implicitHeight: 18
    onColorChanged: requestPaint()
    onPolesChanged: requestPaint()
    onPaint: {
        const ctx = getContext("2d")
        ctx.reset()
        const s = Math.min(width, height), cx = width / 2, top = (height - s) / 2
        const r = s * 0.3, w = s * 0.26, bottom = top + s * 0.94, cy = top + w / 2 + r
        ctx.lineWidth = w
        ctx.lineCap = "butt"
        ctx.strokeStyle = icon.color
        ctx.beginPath()
        ctx.moveTo(cx - r, bottom)
        ctx.lineTo(cx - r, cy)
        ctx.arc(cx, cy, r, Math.PI, 0, false)
        ctx.lineTo(cx + r, bottom)
        ctx.stroke()
        // The poles: a band at the end of each leg.
        ctx.strokeStyle = icon.poles
        ctx.lineWidth = w * 0.55
        const band = s * 0.2
        for (const x of [cx - r, cx + r]) {
            ctx.beginPath()
            ctx.moveTo(x, bottom - band)
            ctx.lineTo(x, bottom - 1)
            ctx.stroke()
        }
    }
}
