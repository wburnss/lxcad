#include "sheetview.h"

#include <QImage>
#include <QPainter>

#include "plan.h"
#include "planrenderer.h"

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
        connect(m_plan, &Plan::changed, this, [this] {
            countPages();
            update();
        });
    countPages();
    emit planChanged();
    update();
}

void SheetView::setPage(int page) {
    page = std::clamp(page, 0, std::max(0, m_pageCount - 1));
    if (page == m_page)
        return;
    m_page = page;
    emit pageChanged();
    update();
}

void SheetView::countPages() {
    // The plan, the 3D drawing, then the report's pages.
    const int n = 2 + (m_plan ? m_plan->reportPageCount() : 0);
    if (n != m_pageCount) {
        m_pageCount = n;
        emit pageCountChanged();
    }
    if (m_page >= m_pageCount)
        setPage(m_pageCount - 1);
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

QRectF SheetView::content(double *dpmmOut) const {
    if (!m_plan || width() <= 2 * kGap || height() <= 2 * kGap)
        return {};
    const QSizeF paper = m_plan->paperSize();
    const double dpmm = std::min((width() - 2 * kGap) / paper.width(), (height() - 2 * kGap) / paper.height()) * m_zoom;
    const QSizeF size = paper * dpmm;
    const QRectF sheet(QPointF((width() - size.width()) / 2, (height() - size.height()) / 2) + m_pan, size);
    if (dpmmOut)
        *dpmmOut = dpmm;
    return sheet.adjusted(kMargin * dpmm, kMargin * dpmm, -kMargin * dpmm, -kMargin * dpmm);
}

QVariantMap SheetView::labelAt(double x, double y) const {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (m_page != 0 || page.isEmpty())
        return {};
    QRectF drawing;
    const QTransform t = m_plan->sheetTransform(page, dpmm, nullptr, &drawing);
    // Drawn again where nothing shows, to see where the labels went.
    QImage scratch(1, 1, QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&scratch);
    QList<PlanRenderer::LabelBox> labels;
    PlanRenderer::paint(painter, *m_plan, t, drawing, PlanRenderer::sheetStyle(dpmm), &labels);
    for (int i = int(labels.size()) - 1; i >= 0; --i)
        if (labels[i].rect.adjusted(-2, -2, 2, 2).contains(QPointF(x, y)))
            return {{QStringLiteral("uuid"), labels[i].uuid}, {QStringLiteral("part"), labels[i].part}};
    return {};
}

QPointF SheetView::toPlan(double x, double y) const {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (page.isEmpty())
        return {};
    return m_plan->sheetTransform(page, dpmm).inverted().map(QPointF(x, y));
}

void SheetView::paint(QPainter *painter) {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (page.isEmpty())
        return;
    const QRectF sheet = page.adjusted(-kMargin * dpmm, -kMargin * dpmm, kMargin * dpmm, kMargin * dpmm);
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor(0, 0, 0, 60));
    painter->drawRect(sheet.translated(3, 4));
    painter->setBrush(Qt::white);
    painter->drawRect(sheet);
    if (m_page == 0)
        m_plan->paintSheet(*painter, page, dpmm);
    else if (m_page == 1)
        m_plan->paintSketchPage(*painter, page, dpmm);
    else
        m_plan->paintReport(*painter, page, dpmm, m_page - 2);
}
