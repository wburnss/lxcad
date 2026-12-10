#include "planrenderer.h"

#include <QFontMetricsF>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>

#include <cmath>

#include "library.h"
#include "plan.h"
#include "truss.h"

namespace PlanRenderer {

QTransform transform(const QRectF &viewport, const QPointF &center, double pxPerMeter) {
    const double s = pxPerMeter / 1000.0;
    QTransform t;
    t.translate(viewport.center().x(), viewport.center().y());
    t.scale(s, -s);
    t.translate(-center.x(), -center.y());
    return t;
}

void paintSymbol(QPainter &painter, const GdtfType *type, const QPointF &at, double pxPerMeter,
                 double rotation, const QColor &fill, const QColor &ink, double lineWidth) {
    painter.save();
    painter.translate(at);
    painter.rotate(-rotation);
    painter.scale(pxPerMeter, -pxPerMeter);
    QPen pen(ink, lineWidth);
    pen.setCosmetic(true);
    painter.setPen(pen);
    painter.setBrush(fill);
    if (!type || type->outline.isEmpty()) {
        // Without dimensions: a circle for a known type, a crossed box for a missing one.
        const QRectF box = type ? QRectF(-0.14, -0.14, 0.28, 0.28) : QRectF(-0.15, -0.15, 0.3, 0.3);
        if (type)
            painter.drawEllipse(box);
        else
            painter.drawRect(box);
        if (!type) {
            painter.drawLine(box.topLeft(), box.bottomRight());
            painter.drawLine(box.topRight(), box.bottomLeft());
        }
    } else {
        // Parts are drawn biggest first, so a lens on a head stays visible.
        QList<QRectF> parts = type->outline;
        std::sort(parts.begin(), parts.end(), [](const QRectF &a, const QRectF &b) {
            return a.width() * a.height() > b.width() * b.height();
        });
        for (const QRectF &r : parts)
            painter.drawRect(r);
    }
    if (type) {
        // The lenses: one circle per beam, sized by the beam's radius.
        const double radius = std::clamp(type->emitterRadius, 0.012, 0.2);
        painter.setBrush(Qt::NoBrush);
        if (type->emitters.size() <= 64)
            for (const QPointF &e : type->emitters)
                painter.drawEllipse(e, radius, radius);
        if (type->moving) {
            // A moving head gets a cross through its center.
            const QRectF b = type->bounds();
            const double r = std::min(b.width(), b.height()) * 0.18;
            painter.drawLine(QPointF(-r, 0), QPointF(r, 0));
            painter.drawLine(QPointF(0, -r), QPointF(0, r));
        }
    }
    painter.restore();
}

QColor tint(const QColor &c) {
    constexpr double k = 0.6;
    return QColor::fromRgbF(c.redF() + (1 - c.redF()) * k, c.greenF() + (1 - c.greenF()) * k,
                            c.blueF() + (1 - c.blueF()) * k);
}

namespace {

// A truss seen from above: its chords, the diagonals of its faces, and a
// plate across at each joint between the maker's straight lengths.
void paintTruss(QPainter &painter, const QTransform &t, const Pipe &p, const TrussModel &truss, const QColor &ink,
                const PlanStyle &style, double pxPerMeter) {
    const double len = p.length();
    if (len <= 0)
        return;
    const QPointF d = (p.b - p.a) / len, n(-d.y(), d.x());
    auto at = [&](double s, double y) { return t.map(p.a + d * s + n * y); };
    const double half = truss.width / 2, cy = std::max(0.0, half - truss.chord / 2);
    const double mmPx = pxPerMeter / 1000;

    QColor body = ink;
    body.setAlphaF(0.16);
    painter.setPen(Qt::NoPen);
    painter.setBrush(body);
    painter.drawPolygon(QPolygonF{at(0, -half), at(len, -half), at(len, half), at(0, half)});
    painter.setBrush(Qt::NoBrush);

    const double chordPx = std::max(style.lineWidth * 1.3, truss.chord * mmPx * 0.6);
    QPen chordPen(ink, chordPx);
    chordPen.setCapStyle(Qt::FlatCap);
    QList<double> ys = {-cy, cy};
    if (truss.shape == TrussModel::Triangle)
        ys.append(0);
    painter.setPen(chordPen);
    for (double y : std::as_const(ys))
        painter.drawLine(at(0, y), at(len, y));

    // The pieces it is built from, or the whole run when the lengths don't add up.
    const QList<double> joints = truss.joints(len);

    // The diagonals, once they are big enough to tell apart.
    QPen bracePen(ink, std::max(style.lineWidth * 0.8, chordPx * 0.5));
    bracePen.setCapStyle(Qt::RoundCap);
    painter.setPen(bracePen);
    const double pitch = truss.shape == TrussModel::Ladder ? std::max(250.0, truss.width) : truss.width;
    for (int i = 0; i + 1 < joints.size(); ++i) {
        const double s0 = joints[i], s1 = joints[i + 1];
        const int panels = std::max(1, int(std::lround((s1 - s0) / pitch)));
        const double step = (s1 - s0) / panels;
        if (step * mmPx < 5)
            continue;
        for (int k = 0; k < panels; ++k) {
            const double a = s0 + k * step, b = a + step;
            const double from = k % 2 ? cy : -cy;
            switch (truss.shape) {
            case TrussModel::Ladder:
                if (k > 0)
                    painter.drawLine(at(a, -cy), at(a, cy));
                break;
            case TrussModel::Triangle:
                painter.drawLine(at(a, from), at(b, 0));
                painter.drawLine(at(a, -from), at(b, 0));
                break;
            default:
                painter.drawLine(at(a, from), at(b, -from));
                break;
            }
        }
    }
    // Plates across at the ends and joints.
    if (half * 2 * mmPx >= 4) {
        QPen plate(ink, std::max(style.lineWidth * 1.5, chordPx));
        plate.setCapStyle(Qt::FlatCap);
        painter.setPen(plate);
        for (double s : std::as_const(joints))
            painter.drawLine(at(s, -half), at(s, half));
    }
}

double niceStep(double pxPerMeter) {
    for (double step : {0.5, 1.0, 2.0, 5.0, 10.0, 20.0, 50.0})
        if (step * pxPerMeter >= 24)
            return step;
    return 100;
}

// A measuring tape: the line, a tick every step with the distance from its
// zero (its start, or its middle), smaller ticks between, and its whole
// length past its end.
void paintTape(QPainter &painter, const Tape &tape, const QTransform &t, const QColor &ink, const PlanStyle &style,
               const QFont &font, const QFont &bold) {
    const double pxPerMeter = t.m11() * 1000;
    const double meters = tape.length() / 1000.0;
    const QPointF a = t.map(tape.a), b = t.map(tape.b);
    const QLineF line(a, b);
    if (line.length() < 2)
        return;
    const QPointF dir = (b - a) / line.length();
    // The ticks stand to the left of the way it runs, upstage for one drawn left to right.
    QPointF normal(dir.y(), -dir.x());

    // Numbered ticks far enough apart for their labels; smaller ones between when there is room.
    double step = 100;
    for (double s : {0.5, 1.0, 2.0, 5.0, 10.0, 20.0, 50.0})
        if (s * pxPerMeter >= style.labelPx * 3.2) {
            step = s;
            break;
        }
    const double minor = step / (step == 0.5 || step == 5 || step == 50 ? 5 : step == 2 || step == 20 ? 4 : 2);
    const bool showMinor = minor * pxPerMeter >= 5;

    QPen pen(ink, style.lineWidth * 1.5);
    pen.setCapStyle(Qt::FlatCap);
    painter.setPen(pen);
    painter.drawLine(line);
    const double major = style.labelPx * 0.8, small = style.labelPx * 0.4;
    painter.setPen(QPen(ink, style.lineWidth));
    // Distances are counted from the zero, out each way it runs.
    const double zero = tape.centered ? meters / 2 : 0;
    const int sides = tape.centered ? 2 : 1;
    const double reach = meters - zero;
    if (showMinor)
        for (int side = 0; side < sides; ++side)
            for (double m = minor; m < reach - 1e-6; m += minor) {
                if (std::fmod(m + 1e-6, step) < 1e-4)
                    continue;
                const QPointF p = a + dir * ((zero + (side ? -m : m)) * pxPerMeter);
                painter.drawLine(p, p + normal * small);
            }
    painter.setFont(font);
    const QLocale locale;
    for (int side = 0; side < sides; ++side)
        for (double m = side ? step : 0; m <= reach + 1e-6; m += step) {
            const QPointF p = a + dir * ((zero + (side ? -m : m)) * pxPerMeter);
            painter.drawLine(p, p + normal * major);
            const QPointF at = p + normal * (major + style.labelPx * 0.75);
            painter.drawText(QRectF(at.x() - 40, at.y() - style.labelPx * 0.7, 80, style.labelPx * 1.4), Qt::AlignCenter,
                             locale.toString(m, 'g', 4));
        }
    // The zero of a centered tape gets a longer tick.
    if (tape.centered) {
        const QPointF z = a + dir * (zero * pxPerMeter);
        painter.drawLine(z - normal * major, z + normal * major);
    }
    // Both ends get a full tick, and the whole length is written past the end.
    painter.drawLine(b, b + normal * major);
    painter.drawLine(a - normal * small, a + normal * major);
    painter.drawLine(b - normal * small, b + normal * major);
    painter.setFont(bold);
    const QString total = QStringLiteral("%1 m").arg(locale.toString(meters, 'f', 2));
    const double w = QFontMetricsF(bold).horizontalAdvance(total) + style.labelPx;
    const QPointF end = b + dir * (w / 2 + style.labelPx * 0.4);
    painter.drawText(QRectF(end.x() - w / 2, end.y() - style.labelPx * 0.8, w, style.labelPx * 1.6), Qt::AlignCenter, total);
}

void paintGrid(QPainter &painter, const QTransform &t, const QRectF &viewport, const PlanStyle &style) {
    const QTransform inv = t.inverted();
    const QRectF area = inv.mapRect(viewport);
    const double pxPerMeter = t.m11() * 1000;
    const double step = niceStep(pxPerMeter) * 1000;
    QPen pen(style.grid, style.lineWidth);
    painter.setPen(pen);
    for (double x = std::floor(area.left() / step) * step; x <= area.right(); x += step)
        painter.drawLine(t.map(QPointF(x, area.top())), t.map(QPointF(x, area.bottom())));
    for (double y = std::floor(area.top() / step) * step; y <= area.bottom(); y += step)
        painter.drawLine(t.map(QPointF(area.left(), y)), t.map(QPointF(area.right(), y)));

    // The center line and the setting line (Y = 0, the stage edge), dashed.
    QPen axis(style.muted, style.lineWidth, Qt::DashDotLine);
    painter.setPen(axis);
    painter.drawLine(t.map(QPointF(0, area.top())), t.map(QPointF(0, area.bottom())));
    painter.drawLine(t.map(QPointF(area.left(), 0)), t.map(QPointF(area.right(), 0)));
    QFont font = painter.font();
    font.setPixelSize(int(std::max(8.0, style.labelPx * 0.85)));
    painter.setFont(font);
    const QPointF cl = t.map(QPointF(0, area.top()));
    painter.drawText(QRectF(cl.x() - 30, cl.y() - style.labelPx * 2, 60, style.labelPx * 1.6),
                     Qt::AlignCenter, QStringLiteral("CL"));
}

} // namespace

void paint(QPainter &painter, const Plan &plan, const QTransform &t, const QRectF &viewport, const PlanStyle &style) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.fillRect(viewport, style.background);
    painter.setClipRect(viewport);
    if (style.showGrid)
        paintGrid(painter, t, viewport, style);

    const double pxPerMeter = t.m11() * 1000;
    QFont font = painter.font();
    font.setPixelSize(int(std::round(style.labelPx)));
    QFont bold = font;
    bold.setBold(true);
    const Library *library = plan.library();

    // Pipes: a thick line with the name at the start and the trim height at the end.
    for (const Pipe &p : plan.pipes()) {
        if (!plan.isVisible(p))
            continue;
        const bool selected = style.showSelection && plan.isSelected(p.uuid);
        const QPointF a = t.map(p.a), b = t.map(p.b);
        const QColor color(plan.colorOf(p));
        const QColor ink = selected ? style.accent : color.isValid() ? color : style.ink;
        const TrussModel *truss = TrussModel::find(p.truss);
        if (truss && truss->shape != TrussModel::Tube) {
            paintTruss(painter, t, p, *truss, ink, style, pxPerMeter);
        } else {
            QPen pen(ink, std::max(style.lineWidth * 3, (truss ? truss->chord : 50) / 1000.0 * pxPerMeter));
            pen.setCapStyle(Qt::FlatCap);
            painter.setPen(pen);
            painter.drawLine(a, b);
        }
        painter.setFont(bold);
        const QPointF left = a.x() <= b.x() ? a : b, right = a.x() <= b.x() ? b : a;
        const double h = style.labelPx * 1.6;
        painter.setPen(ink);
        painter.drawText(QRectF(left.x() - 400 - style.labelPx, left.y() - h / 2, 400, h),
                         Qt::AlignRight | Qt::AlignVCenter, p.name);
        painter.setFont(font);
        painter.setPen(style.muted);
        painter.drawText(QRectF(right.x() + style.labelPx, right.y() - h / 2, 400, h), Qt::AlignLeft | Qt::AlignVCenter,
                         QStringLiteral("+%1 m").arg(p.height / 1000.0, 0, 'f', 2));
    }

    // Measuring tapes, between the pipes and the fixtures.
    for (const Tape &tape : plan.tapes()) {
        if (!plan.isVisible(tape))
            continue;
        const bool selected = style.showSelection && plan.isSelected(tape.uuid);
        const QColor color(plan.colorOf(tape));
        paintTape(painter, tape, t, selected ? style.accent : color.isValid() ? color : style.tape, style, font, bold);
    }

    // Fixtures, then their labels on top.
    for (const Fixture &f : plan.fixtures()) {
        if (!plan.isVisible(f))
            continue;
        const GdtfType *type = library ? library->visual(f.type) : nullptr;
        const bool selected = style.showSelection && plan.isSelected(f.uuid);
        // A fixture given a color has it as its outline and a paler tint of it as its body.
        const QColor color(plan.colorOf(f));
        const QColor ink = selected ? style.accent : color.isValid() ? color : style.ink;
        const QColor fill = selected ? style.accent : color.isValid() ? tint(color) : style.symbolFill;
        paintSymbol(painter, type, t.map(f.pos), pxPerMeter, f.rotation, fill, ink,
                    style.lineWidth * (selected || color.isValid() ? 2 : 1));
    }

    const QFontMetricsF metrics(bold);
    for (const Fixture &f : plan.fixtures()) {
        if (!plan.isVisible(f))
            continue;
        const GdtfType *type = library ? library->visual(f.type) : nullptr;
        const QRectF b = type ? type->bounds() : QRectF(-0.15, -0.15, 0.3, 0.3);
        const double reach = std::max(b.width(), b.height()) / 2 * pxPerMeter;
        const QPointF at = t.map(f.pos);
        const bool conflict = plan.hasConflict(f.uuid);

        // The Fixture ID in a bubble just downstage of the symbol.
        if (f.fixtureId > 0) {
            const QString id = QString::number(f.fixtureId);
            const double d = std::max(metrics.horizontalAdvance(id) + style.labelPx * 0.7, style.labelPx * 1.7);
            const QRectF bubble(at.x() - d / 2, at.y() + reach + style.labelPx * 0.3, d, style.labelPx * 1.7);
            painter.setPen(QPen(conflict ? style.conflict : style.ink, style.lineWidth));
            painter.setBrush(conflict ? style.conflict : style.background);
            painter.drawRoundedRect(bubble, bubble.height() / 2, bubble.height() / 2);
            painter.setFont(bold);
            painter.setPen(conflict ? QColor(Qt::white) : style.ink);
            painter.drawText(bubble, Qt::AlignCenter, id);
        }
        // The patch just upstage of it.
        if (style.showPatch && f.address > 0) {
            painter.setFont(font);
            painter.setPen(conflict ? style.conflict : style.muted);
            const double h = style.labelPx * 1.4;
            painter.drawText(QRectF(at.x() - 100, at.y() - reach - h - style.labelPx * 0.2, 200, h),
                             Qt::AlignHCenter | Qt::AlignBottom,
                             QStringLiteral("%1.%2").arg(f.universe).arg(f.address, 3, 10, QLatin1Char('0')));
        }
    }
    painter.restore();
}

} // namespace PlanRenderer
