#include "planview.h"

#include <QImage>
#include <QPainter>
#include <QQuickWindow>

#include <algorithm>
#include <cmath>

#include "library.h"
#include "planrenderer.h"
#include "plan.h"
#include "truss.h"

PlanView::PlanView(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
    m_underlayTimer = new QTimer(this);
    m_underlayTimer->setSingleShot(true);
    m_underlayTimer->setInterval(140);
    connect(m_underlayTimer, &QTimer::timeout, this, [this] {
        renderUnderlay();
        update();
    });
    setAcceptedMouseButtons(Qt::NoButton);
    for (auto signal : {&PlanView::viewChanged, &PlanView::styleChanged, &PlanView::overlayChanged})
        connect(this, signal, this, [this] { update(); });
}

void PlanView::setPlan(Plan *plan) {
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

void PlanView::setPxPerMeter(double value) {
    value = std::clamp(value, 2.0, 2000.0);
    if (qFuzzyCompare(value, m_pxPerMeter))
        return;
    m_pxPerMeter = value;
    emit viewChanged();
}

void PlanView::setCenterX(double value) {
    if (qFuzzyCompare(value, m_center.x()))
        return;
    m_center.setX(value);
    emit viewChanged();
}

void PlanView::setCenterY(double value) {
    if (qFuzzyCompare(value, m_center.y()))
        return;
    m_center.setY(value);
    emit viewChanged();
}

QTransform PlanView::transform() const {
    return PlanRenderer::transform(QRectF(0, 0, width(), height()), m_center, m_pxPerMeter);
}

QPointF PlanView::toPlan(double x, double y) const {
    return transform().inverted().map(QPointF(x, y));
}

QPointF PlanView::toView(double x, double y) const {
    return transform().map(QPointF(x, y));
}

void PlanView::zoomAt(double factor, double x, double y) {
    // The plan point under the pointer stays under it.
    const QPointF before = toPlan(x, y);
    setPxPerMeter(m_pxPerMeter * factor);
    const QPointF after = toPlan(x, y);
    m_center += before - after;
    emit viewChanged();
}

void PlanView::panBy(double dx, double dy) {
    m_center += QPointF(-dx, dy) * (1000.0 / m_pxPerMeter);
    emit viewChanged();
}

void PlanView::fit() {
    if (!m_plan || width() <= 0 || height() <= 0)
        return;
    const QRectF r = (m_view == QLatin1String("top") ? shown().extent() : m_plan->extentInView(m_view)).adjusted(-1500, -1500, 1500, 1500);
    m_pxPerMeter = std::clamp(std::min(width() / r.width(), height() / r.height()) * 1000, 2.0, 2000.0);
    m_center = r.center();
    emit viewChanged();
}

QPointF PlanView::snapped(double x, double y, double step) const {
    if (step <= 0)
        return {x, y};
    return {std::round(x / step) * step, std::round(y / step) * step};
}

const Plan &PlanView::shown() const {
    return shownFlat() ? m_plan->laidFlat() : *m_plan;
}

bool PlanView::shownFlat() const {
    return m_laidFlat && m_plan && m_view == QLatin1String("top");
}

PlanStyle PlanView::style() const {
    PlanStyle style;
    style.background = m_background;
    style.ink = m_foreground;
    style.muted = m_muted;
    QColor grid = m_foreground;
    grid.setAlphaF(0.07);
    style.grid = grid;
    style.accent = m_accent;
    style.conflict = m_conflict;
    QColor fill = m_foreground;
    fill.setAlphaF(0.08);
    style.symbolFill = fill;
    style.labelPx = std::clamp(m_pxPerMeter * 0.22, 10.0, 15.0);
    style.showPatch = m_showPatch;
    style.underlayFocus = m_underlayFocus;
    // Laid flat, it is not where it hangs.
    style.showHanging = m_showHanging && !shownFlat();
    style.showDirections = m_plan && m_plan->sheetLabelShown(m_view, QStringLiteral("directions"));
    style.showHeights = m_plan && m_plan->sheetLabelShown(m_view, QStringLiteral("heights"));
    // As on the sheet's view of that side: the back as the front, either side as the side.
    const QString sheet = m_view == QLatin1String("back") ? QStringLiteral("front")
                          : m_view == QLatin1String("sideLeft") ? QStringLiteral("side") : m_view;
    style.showHoistLabels = !(m_plan && m_plan->sheetLabelShown(sheet, QStringLiteral("hoistsHidden")));
    return style;
}

QVariantMap PlanView::labelAt(double x, double y) const {
    if (!m_plan)
        return {};
    // Drawn again where nothing shows, to see where the labels went.
    QImage scratch(1, 1, QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&scratch);
    QList<PlanRenderer::LabelBox> labels;
    PlanStyle quick = style();
    quick.showUnderlay = false; // it has no labels, and takes long to draw
    if (m_view == QLatin1String("top"))
        PlanRenderer::paint(painter, shown(), transform(), QRectF(0, 0, width(), height()), quick, &labels);
    else
        PlanRenderer::paintElevation(painter, *m_plan, transform(), QRectF(0, 0, width(), height()), style(), m_view, [] {}, &labels);
    // The last drawn is on top.
    for (int i = int(labels.size()) - 1; i >= 0; --i)
        if (labels[i].rect.adjusted(-3, -3, 3, 3).contains(QPointF(x, y)))
            return {{QStringLiteral("uuid"), labels[i].uuid}, {QStringLiteral("part"), labels[i].part}};
    return {};
}

QByteArray PlanView::underlayContentKey() const {
    QByteArray key;
    if (!m_plan)
        return key;
    // In an elevation, only the sections standing show.
    const bool top = m_view == QLatin1String("top");
    for (const Underlay &u : m_plan->underlays())
        if (u.visible && (top || u.standing) && !(m_underlayFocus == QLatin1Char('-') + u.uuid)
            && !(m_underlayFocus.startsWith(QLatin1Char('+')) && m_underlayFocus.mid(1) != u.uuid))
            key += u.key();
    if (!key.isEmpty())
        key += m_view.toLatin1() + m_background.name().toLatin1() + m_foreground.name().toLatin1();
    return key;
}

void PlanView::renderUnderlay() {
    const QByteArray content = underlayContentKey();
    const qreal dpr = window() ? window()->effectiveDevicePixelRatio() : 1.0;
    const QSize size(int(std::ceil(width() * dpr)), int(std::ceil(height() * dpr)));
    const QTransform t = transform();
    m_underlayContent = content;
    m_underlayKey = content + QByteArray::number(size.width()) + 'x' + QByteArray::number(size.height()) + '@'
                    + QByteArray::number(t.m11()) + ',' + QByteArray::number(t.dx()) + ',' + QByteArray::number(t.dy());
    m_underlayTransform = t;
    if (content.isEmpty() || size.isEmpty()) {
        m_underlayImage = QImage();
        return;
    }
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.scale(dpr, dpr);
    if (m_view == QLatin1String("top"))
        PlanRenderer::paintUnderlays(p, *m_plan, t, QRectF(0, 0, width(), height()), style());
    else
        PlanRenderer::paintStandingUnderlays(p, *m_plan, t, QRectF(0, 0, width(), height()), style(), m_view);
    p.end();
    image.setDevicePixelRatio(dpr);
    m_underlayImage = image;
}

void PlanView::paint(QPainter *painter) {
    if (!m_plan)
        return;
    PlanStyle style = this->style();
    const QRectF viewport(0, 0, width(), height());
    const QTransform t = transform();
    {
        // The drawings from their picture: made again at once when they
        // changed, else (the view moved) the old one moved along until it stops.
        const QByteArray content = underlayContentKey();
        if (content.isEmpty()) {
            m_underlayImage = QImage();
            m_underlayContent.clear();
        } else {
            const qreal dpr = window() ? window()->effectiveDevicePixelRatio() : 1.0;
            const QByteArray key = content + QByteArray::number(int(std::ceil(width() * dpr))) + 'x'
                                   + QByteArray::number(int(std::ceil(height() * dpr))) + '@' + QByteArray::number(t.m11()) + ','
                                   + QByteArray::number(t.dx()) + ',' + QByteArray::number(t.dy());
            if (content != m_underlayContent || m_underlayImage.isNull()) {
                renderUnderlay();
            } else if (key != m_underlayKey) {
                // paint() runs on the render thread: the timer, the window's, is started from there.
                QMetaObject::invokeMethod(m_underlayTimer, qOverload<>(&QTimer::start), Qt::QueuedConnection);
            }
            if (!m_underlayImage.isNull()) {
                style.underlayImage = &m_underlayImage;
                // The old view's pixels to the new one's.
                style.underlayImageTransform = m_underlayTransform.inverted() * t;
            }
        }
    }
    // An elevation, or the plan; then what is being drawn, the band and the magnet over either.
    const bool top = m_view == QLatin1String("top");
    if (top)
        PlanRenderer::paint(*painter, shown(), t, viewport, style);
    else
        PlanRenderer::paintElevation(*painter, *m_plan, t, viewport, style, m_view);

    painter->setRenderHint(QPainter::Antialiasing);
    if (!m_ghostType.isEmpty() && top) {
        const GdtfType *type = m_plan->library() ? m_plan->library()->visual(m_ghostType) : nullptr;
        QColor ink = m_accent;
        ink.setAlphaF(0.8);
        QColor ghostFill = m_accent;
        ghostFill.setAlphaF(0.2);
        // Over a pipe, the preview sits where the fixture will snap.
        QPointF at = m_ghostAt, on;
        if (!m_plan->snapToPipe(at, 600, &on).isEmpty())
            at = on;
        PlanRenderer::paintSymbol(*painter, type, t.map(at), m_pxPerMeter, 0, ghostFill, ink, 1.5);
    }
    if (m_pipePreview && !m_pipeShape.isEmpty()) {
        Tape shape;
        shape.kind = m_pipeShape;
        shape.a = m_pipeFrom;
        shape.b = m_pipeTo;
        if (shape.isNote()) {
            // Written where the pointer is, pointing back at the first click.
            std::swap(shape.a, shape.b);
            shape.text = tr("Note");
        }
        PlanStyle style;
        style.labelPx = 12;
        PlanRenderer::paintShape(*painter, t, shape, m_accent, style);
        painter->setPen(m_accent);
        QFont font = painter->font();
        font.setPixelSize(13);
        painter->setFont(font);
        const QLocale locale;
        const QString size = shape.isAnnotation() ? QString()
                           : shape.isArea()
                                 ? QStringLiteral("%1 × %2 m").arg(locale.toString(shape.size().width() / 1000.0, 'f', 2),
                                                                   locale.toString(shape.size().height() / 1000.0, 'f', 2))
                                 : locale.toString(shape.length() / 1000.0, 'f', 2) + QStringLiteral(" m");
        const QPointF b = t.map(m_pipeTo);
        painter->drawText(QRectF(b.x() + 10, b.y() - 24, 160, 20), Qt::AlignLeft | Qt::AlignVCenter, size);
    } else if (m_pipePreview) {
        const QPointF a = t.map(m_pipeFrom), b = t.map(m_pipeTo);
        if (const TrussModel *truss = TrussModel::find(m_pipeTruss)) {
            Pipe section;
            section.a = m_pipeFrom;
            section.b = m_pipeTo;
            section.truss = m_pipeTruss;
            section.parts = {section.length()};
            section.corner = m_pipeCorner;
            section.ways = m_pipeWays;
            PlanStyle style;
            PlanRenderer::paintTruss(*painter, t, section, *truss, m_accent, style, m_pxPerMeter);
            // Where it bolts on.
            if (m_pipeSnapped) {
                painter->setPen(Qt::NoPen);
                painter->setBrush(m_accent);
                painter->drawEllipse(m_pipeWays > 0 ? b : a, 5, 5);
                painter->setBrush(Qt::NoBrush);
            }
        } else {
            QPen pen(m_accent, std::max(3.0, 0.05 * m_pxPerMeter));
            pen.setCapStyle(Qt::FlatCap);
            painter->setPen(pen);
            painter->drawLine(a, b);
        }
        painter->setPen(m_accent);
        QFont font = painter->font();
        font.setPixelSize(13);
        painter->setFont(font);
        const double meters = QLineF(m_pipeFrom, m_pipeTo).length() / 1000.0;
        painter->drawText(QRectF(b.x() + 10, b.y() - 24, 120, 20), Qt::AlignLeft | Qt::AlignVCenter,
                          QLocale().toString(meters, 'f', 2) + QStringLiteral(" m"));
    }
    QList<QPair<QVariantList, bool>> lit{{m_outline, m_outlineOpen}};
    for (const QVariant &v : std::as_const(m_outlines))
        lit.append({v.toMap().value(QStringLiteral("points")).toList(), v.toMap().value(QStringLiteral("open")).toBool()});
    if (m_view == QLatin1String("top"))
        for (const QVariant &f : std::as_const(m_footprints)) {
            QPolygonF footprint;
            for (const QVariant &v : f.toList())
                footprint.append(transform().map(v.toPointF()));
            QColor fill = m_accent;
            fill.setAlphaF(0.15);
            painter->setPen(QPen(m_accent, 1.5, Qt::DashLine));
            painter->setBrush(fill);
            painter->drawPolygon(footprint);
            painter->setBrush(Qt::NoBrush);
        }
    for (const auto &[points, open] : std::as_const(lit)) {
    if (points.size() < (open ? 2 : 3) || m_view != QLatin1String("top"))
        continue;
    {
        QPolygonF outline;
        for (const QVariant &v : std::as_const(points))
            outline.append(transform().map(v.toPointF()));
        if (open) {
            painter->setPen(QPen(m_accent, 4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter->drawPolyline(outline);
        } else {
            QColor fill = m_accent;
            fill.setAlphaF(0.22);
            painter->setPen(QPen(m_accent, 2));
            painter->setBrush(fill);
            painter->drawPolygon(outline);
            painter->setBrush(Qt::NoBrush);
        }
    }
    }
    if (!m_band.isNull()) {
        QColor fillBand = m_accent;
        fillBand.setAlphaF(0.12);
        painter->setPen(QPen(m_accent, 1, Qt::DashLine));
        painter->setBrush(fillBand);
        painter->drawRect(m_band.normalized());
    }
    if (m_snapShown) {
        // The point held, and a magnet beside it.
        const QPointF at = t.map(m_snapMark);
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(QPen(style.background, 1.5));
        painter->setBrush(m_accent);
        painter->drawEllipse(at, 3.5, 3.5);
        PlanRenderer::paintMagnet(*painter, at + QPointF(13, -13), 16, m_accent, style.background);
    }
}
