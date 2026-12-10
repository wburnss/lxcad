#include "sheetview.h"

#include <QPainter>

#include "plan.h"

namespace {
// Room around the sheet, in pixels, and the paper's margins, in millimetres.
constexpr double kGap = 24;
constexpr double kMargin = 10;
}

SheetView::SheetView(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
}

void SheetView::setPlan(Plan *plan) {
    if (m_plan == plan)
        return;
    if (m_plan)
        disconnect(m_plan, nullptr, this, nullptr);
    m_plan = plan;
    if (m_plan)
        connect(m_plan, &Plan::changed, this, [this] { update(); });
    emit planChanged();
    update();
}

void SheetView::zoomAt(double factor, double x, double y) {
    const double zoom = std::clamp(m_zoom * factor, 1.0, 12.0);
    const double f = zoom / m_zoom;
    // The point under the pointer stays put: offsets from the center scale with the zoom.
    const QPointF c(width() / 2, height() / 2);
    const QPointF p(x, y);
    m_pan = p - c - (p - c - m_pan) * f;
    m_zoom = zoom;
    if (m_zoom <= 1.0001)
        m_pan = {};
    update();
}

void SheetView::panBy(double dx, double dy) {
    if (m_zoom <= 1.0001)
        return;
    m_pan += QPointF(dx, dy);
    update();
}

void SheetView::reset() {
    m_zoom = 1;
    m_pan = {};
    update();
}

void SheetView::paint(QPainter *painter) {
    if (!m_plan || width() <= 2 * kGap || height() <= 2 * kGap)
        return;
    const QSizeF paper = m_plan->paperSize();
    const double dpmm = std::min((width() - 2 * kGap) / paper.width(), (height() - 2 * kGap) / paper.height()) * m_zoom;
    const QSizeF size = paper * dpmm;
    const QRectF sheet(QPointF((width() - size.width()) / 2, (height() - size.height()) / 2) + m_pan, size);

    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor(0, 0, 0, 60));
    painter->drawRect(sheet.translated(3, 4));
    painter->setBrush(Qt::white);
    painter->drawRect(sheet);
    m_plan->paintSheet(*painter, sheet.adjusted(kMargin * dpmm, kMargin * dpmm, -kMargin * dpmm, -kMargin * dpmm), dpmm);
}
