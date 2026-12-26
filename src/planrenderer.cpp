#include "planrenderer.h"
#include "props.h"
#include "linearray.h"
#include "subwoofer.h"
#include "barrier.h"
#include <QPolygonF>

#include <QFontMetricsF>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>

#include <cmath>

#include "cad.h"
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

// A pipe's name in an elevation, with how low and how high its truss reaches when asked.
static QString labelWithHeights(const ElevationItem &item, const PlanStyle &style) {
    if (!style.showHeights || item.heights.isEmpty())
        return item.label;
    return item.label.isEmpty() ? item.heights : item.label + QStringLiteral("   ") + item.heights;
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
    // Lines inside the outline: between the ink and the fill, so they read
    // as detail under the outline.
    const QColor inner = QColor::fromRgbF(ink.redF() * 0.6 + fill.redF() * 0.4, ink.greenF() * 0.6 + fill.greenF() * 0.4,
                                          ink.blueF() * 0.6 + fill.blueF() * 0.4, ink.alphaF());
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
        // Parts are drawn biggest first, so a lens on a head stays visible: as
        // their 3D models' shapes from above, or their boxes.
        QList<QPainterPath> parts = type->silhouette;
        if (parts.isEmpty())
            for (const QRectF &r : type->outline) {
                QPainterPath box;
                box.addRect(r);
                parts.append(box);
            }
        auto area = [](const QPainterPath &p) {
            const QRectF b = p.boundingRect();
            return b.width() * b.height();
        };
        std::sort(parts.begin(), parts.end(), [&](const QPainterPath &a, const QPainterPath &b) { return area(a) > area(b); });
        // The parts inside with a fine line, the fixture's outline round them
        // heavier, so its shape reads first.
        QPen fine = pen;
        fine.setWidthF(lineWidth * 0.6);
        fine.setColor(inner);
        painter.setPen(fine);
        for (const QPainterPath &p : parts)
            painter.drawPath(p);
        if (!type->silhouetteOutline.isEmpty()) {
            QPen bold = pen;
            bold.setWidthF(lineWidth * 1.6);
            bold.setJoinStyle(Qt::RoundJoin);
            painter.setPen(bold);
            painter.setBrush(Qt::NoBrush);
            painter.drawPath(type->silhouetteOutline);
            painter.setBrush(fill);
        }
        painter.setPen(pen);
    }
    if (type) {
        // Its front, where GDTF draws it facing the viewer (-Y): a small
        // wedge on that edge, so which way it hangs can be read off the plan.
        const QRectF b = type->outline.isEmpty() ? QRectF(-0.14, -0.14, 0.28, 0.28) : type->bounds();
        const double s = std::clamp(std::min(b.width(), b.height()) * 0.22, 0.03, 0.09);
        const QPointF edge(b.center().x(), b.top());
        painter.save();
        painter.setBrush(ink);
        painter.drawPolygon(QPolygonF{edge + QPointF(-s * 0.7, 0), edge + QPointF(s * 0.7, 0), edge + QPointF(0, -s * 0.8)});
        painter.restore();
        // The lenses: one circle per beam, sized by the beam's radius.
        const double radius = std::clamp(type->emitterRadius, 0.012, 0.2);
        painter.setBrush(Qt::NoBrush);
        QPen lens = pen;
        lens.setWidthF(lineWidth * 0.6);
        lens.setColor(inner);
        painter.setPen(lens);
        if (type->emitters.size() <= 12) {
            for (const QPointF &e : type->emitters)
                painter.drawEllipse(e, radius, radius);
        } else {
            // Many: one circle round them all, a grid of dots would be a blur.
            QRectF all;
            for (const QPointF &e : type->emitters)
                all = all.isNull() ? QRectF(e, QSizeF(0.0001, 0.0001)) : all.united(QRectF(e, QSizeF(0.0001, 0.0001)));
            const double r = std::max(all.width(), all.height()) / 2 + radius;
            painter.drawEllipse(all.center(), r, r);
        }
        painter.setPen(pen);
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

namespace {
QPolygonF convexHull(QList<QPointF> points);
}

// A line array from above: each cabinet's outline dashed (it is overhead), its
// frame, an arrow the way it faces, and what it is.
void paintLineArray(QPainter &painter, const QTransform &t, const Tape &shape, const QColor &ink, const PlanStyle &style) {
    const ArrayShape s = LineArray::shape(shape);
    const ArrayModel *m = ArrayModel::find(shape.arrayModel);
    if (!m || s.cabinets.isEmpty())
        return;
    auto seen = [&](const ArrayShape::Box &b) {
        QList<QPointF> pts;
        for (const QVector3D &c : b)
            pts.append(t.map(QPointF(c.x(), c.y())));
        return convexHull(pts);
    };
    QColor fill = ink;
    fill.setAlphaF(0.14);
    QPen dashed(ink, style.lineWidth * 1.2);
    dashed.setStyle(Qt::DashLine);
    painter.setPen(dashed);
    painter.setBrush(fill);
    for (const ArrayShape::Box &b : s.cabinets)
        painter.drawPolygon(seen(b));
    painter.setPen(QPen(ink, style.lineWidth * 1.5));
    painter.setBrush(Qt::NoBrush);
    painter.drawPolygon(seen(s.frame));
    // The way it faces: from its frame's front edge, out.
    const QPointF front = (QPointF(s.frame[0].x(), s.frame[0].y()) + QPointF(s.frame[1].x(), s.frame[1].y())) / 2;
    const QPointF back = (QPointF(s.frame[4].x(), s.frame[4].y()) + QPointF(s.frame[5].x(), s.frame[5].y())) / 2;
    const QPointF a = t.map(front), dir = t.map(front + (front - back)) - a;
    const double len = std::hypot(dir.x(), dir.y());
    if (len > 1) {
        const QPointF u = dir / len, n(-u.y(), u.x());
        const double head = std::clamp(len * 0.6, 4.0, style.labelPx * 1.2);
        const QPointF tip = a + u * std::max(len, head * 1.6);
        painter.drawLine(a, tip);
        painter.setBrush(ink);
        painter.drawPolygon(QPolygonF{tip, tip - u * head + n * head * 0.45, tip - u * head - n * head * 0.45});
    }
    // What it is, over its frame when it has room.
    const QRectF r = seen(s.frame).boundingRect().united(seen(s.cabinets.last()).boundingRect());
    QFont font = painter.font();
    font.setPixelSize(int(std::round(std::clamp(std::min(r.width(), r.height()) * 0.35, 6.0, style.labelPx))));
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(ink);
    QString label = QStringLiteral("%1 × %2").arg(m->name).arg(shape.arrayCount);
    if (const SubModel *flown = SubModel::find(m->id); flown && shape.subCardioid && !flown->cardioid)
        label += QStringLiteral(" · ") + Plan::tr("cardioid");
    if (r.width() > 16 && r.height() > 6)
        painter.drawText(r, Qt::AlignCenter, label);
}

// A prop from above: each of its volumes, what is higher drawn over what is
// lower, a little ink in each, as a furniture plan draws a chair or someone.
void paintProp(QPainter &painter, const QTransform &t, const Tape &shape, const QColor &ink, const PlanStyle &style) {
    const PropShape &prop = Props::shape(shape.propModel);
    const QVector3D size = prop.size;
    if (size.x() <= 0 || size.y() <= 0)
        return;
    const QSizeF box = shape.size();
    const QPointF c = shape.middle();
    const QTransform local = QTransform().translate(c.x(), c.y()).rotate(shape.rotation).scale(box.width() / size.x(), box.height() / size.y()) * t;
    const auto mix = [&](double share) {
        const QColor b = style.background;
        return QColor::fromRgbF(float(b.redF() + (ink.redF() - b.redF()) * share), float(b.greenF() + (ink.greenF() - b.greenF()) * share),
                                float(b.blueF() + (ink.blueF() - b.blueF()) * share));
    };
    // Clothes, wood: light; skin lighter; black parts dark; an instrument, metal between.
    const std::array<QColor, Props::PartCount> fills{mix(0.16), mix(0.08), mix(0.45), mix(0.28), mix(0.3)};
    QPen pen(ink, style.lineWidth * 0.8);
    pen.setJoinStyle(Qt::RoundJoin);
    painter.setPen(pen);
    for (const PropShape::Outline &o : prop.plan) {
        painter.setBrush(fills[size_t(std::clamp(o.part, 0, int(Props::PartCount) - 1))]);
        painter.drawPath(local.map(o.path));
    }
}

// A block of subs from above: each column of them, an arrow the way each
// fires (both ways in a column with one turned back), and what they are.
void paintSubs(QPainter &painter, const QTransform &t, const Tape &shape, const QColor &ink, const PlanStyle &style) {
    const SubShape s = Subwoofer::shape(shape);
    const SubModel *m = SubModel::find(shape.subModel);
    if (!m || s.cabinets.isEmpty())
        return;
    QColor fill = ink;
    fill.setAlphaF(0.18);
    painter.setPen(QPen(ink, style.lineWidth * 1.5));
    auto arrow = [&](const QPointF &from, const QPointF &dir) {
        const double len = std::hypot(dir.x(), dir.y());
        if (len < 3)
            return;
        const QPointF u = dir / len, n(-u.y(), u.x());
        const double head = std::min(len * 0.45, style.labelPx * 0.9);
        const QPointF tip = from + dir;
        painter.drawLine(from, tip);
        painter.drawPolygon(QPolygonF{tip, tip - u * head + n * head * 0.5, tip - u * head - n * head * 0.5});
    };
    QRectF all;
    for (int i = 0; i < shape.subCount; ++i) {
        // The column's cabinets: its footprint is any of them seen from above.
        QPolygonF foot;
        bool ahead = false, back = false;
        QPointF middle, front;
        for (int j = 0; j < shape.subStack; ++j) {
            const SubShape::Cabinet &c = s.cabinets[i * shape.subStack + j];
            (c.turned ? back : ahead) = true;
            if (foot.isEmpty()) {
                for (int k : {0, 1, 5, 4})
                    foot << t.map(QPointF(c.box[k].x(), c.box[k].y()));
                const QPointF f = (QPointF(c.box[0].x(), c.box[0].y()) + QPointF(c.box[1].x(), c.box[1].y())) / 2;
                const QPointF b = (QPointF(c.box[4].x(), c.box[4].y()) + QPointF(c.box[5].x(), c.box[5].y())) / 2;
                middle = t.map((f + b) / 2);
                front = t.map(c.turned ? b : f) - middle;
            }
        }
        painter.setBrush(fill);
        painter.drawPolygon(foot);
        all = all.united(foot.boundingRect());
        // Its arrows from the middle: forward, and back when one is turned.
        painter.setBrush(ink);
        const QPointF forward = s.cabinets[i * shape.subStack].turned ? -front : front;
        if (ahead)
            arrow(middle, forward * 0.8);
        if (back)
            arrow(middle, -forward * 0.8);
    }
    QFont font = painter.font();
    font.setPixelSize(int(std::round(std::clamp(std::min(all.width(), all.height()) * 0.3, 6.0, style.labelPx))));
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(ink);
    QString label = shape.subStack > 1 ? QStringLiteral("%1 × %2 × %3").arg(m->name).arg(shape.subCount).arg(shape.subStack)
                                       : QStringLiteral("%1 × %2").arg(m->name).arg(shape.subCount);
    if (shape.subCardioid && !m->cardioid)
        label += QStringLiteral(" · ") + Plan::tr("cardioid");
    // Beside the block, on its back side, so the arrows stay clear.
    const QFontMetricsF fm(font);
    if (all.width() > 16)
        painter.drawText(QRectF(all.center().x() - fm.horizontalAdvance(label), all.bottom() + 2, fm.horizontalAdvance(label) * 2, fm.height()),
                         Qt::AlignHCenter | Qt::AlignTop, label);
}

// A crash barrier from above: its outline, its foot plate tinted on its
// audience side, its panel, and the joints of its sections.
void paintBarrier(QPainter &painter, const QTransform &t, const Tape &shape, const QColor &ink, const PlanStyle &style) {
    const Barrier::Layout l = Barrier::layout(shape);
    const QPointF edge = l.middle + l.audience * (l.depth / 2), stage = -l.audience;
    const double panel = std::clamp(l.depth * 0.5, 150.0, std::max(150.0, l.depth - 100));
    auto at = [&](double x, double s) { return t.map(edge + l.along * x + stage * s); };
    const double half = l.length / 2;
    QColor fill = ink;
    fill.setAlphaF(0.12);
    painter.setPen(Qt::NoPen);
    painter.setBrush(fill);
    painter.drawPolygon(QPolygonF{at(-half, 0), at(half, 0), at(half, panel), at(-half, panel)});
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(ink, style.lineWidth));
    painter.drawPolygon(QPolygonF{at(-half, 0), at(half, 0), at(half, l.depth), at(-half, l.depth)});
    const double step = l.length / l.sections;
    for (int i = 1; i < l.sections; ++i)
        painter.drawLine(at(-half + i * step, panel), at(-half + i * step, l.depth));
    painter.setPen(QPen(ink, style.lineWidth * 2.5, Qt::SolidLine, Qt::FlatCap));
    painter.drawLine(at(-half, panel), at(half, panel));
}

void paintShape(QPainter &painter, const QTransform &t, const Tape &shape, const QColor &ink, const PlanStyle &style) {
    if (shape.isNote()) {
        paintNote(painter, t, shape, ink, style);
        return;
    }
    if (shape.isDimension()) {
        paintDimension(painter, t, shape, ink, style);
        return;
    }
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    QPen pen(ink, style.lineWidth * 1.5);
    pen.setJoinStyle(Qt::MiterJoin);
    painter.setPen(pen);
    const QPolygonF outline = t.map(shape.outline());
    if (shape.isLineArray()) {
        paintLineArray(painter, t, shape, ink, style);
        painter.restore();
        return;
    }
    if (shape.isSubBlock()) {
        paintSubs(painter, t, shape, ink, style);
        painter.restore();
        return;
    }
    if (shape.isProp() && shape.onPlan()) {
        paintProp(painter, t, shape, ink, style);
        painter.restore();
        return;
    }
    if (shape.isBarrier() && shape.onPlan()) {
        paintBarrier(painter, t, shape, ink, style);
        painter.restore();
        return;
    }
    if (shape.isDoor()) {
        // A door: its leaf open square to the opening, and the arc it swings along.
        const QPointF hinge = t.map(shape.a), end = t.map(shape.b);
        const QLineF opening(hinge, end);
        if (opening.length() > 2) {
            const QPointF d = (end - hinge) / opening.length();
            // Left of a→b on the plan (y up) is right of it on the screen (y down), unless the view mirrors.
            const bool mirrored = t.determinant() > 0;
            const QPointF left = mirrored ? QPointF(-d.y(), d.x()) : QPointF(d.y(), -d.x());
            const QPointF tip = hinge + (shape.flip ? -left : left) * opening.length();
            painter.drawLine(hinge, tip);
            QPen thin(ink, style.lineWidth * 0.8);
            painter.setPen(thin);
            const double r = opening.length();
            const double a0 = QLineF(hinge, end).angle(), a1 = QLineF(hinge, tip).angle();
            double sweep = a1 - a0;
            if (sweep > 180)
                sweep -= 360;
            if (sweep < -180)
                sweep += 360;
            painter.drawArc(QRectF(hinge.x() - r, hinge.y() - r, 2 * r, 2 * r), int(a0 * 16), int(sweep * 16));
        }
        painter.restore();
        return;
    }
    if (shape.isArea()) {
        QColor fill = ink;
        fill.setAlphaF(shape.isWall() ? 0.55 : shape.isBox() ? 0.16 : 0.12);
        painter.setBrush(shape.filled || shape.isBox() ? QBrush(fill) : Qt::NoBrush);
        // A hung line array, or a lintel over a door, is overhead: dashed, as CAD draws what is above.
        const bool lintel = shape.isWall() && shape.base > 10;
        if (lintel)
            painter.setBrush(Qt::NoBrush);
        if (shape.isBox() && (shape.role == QLatin1String("array") || lintel)) {
            QPen dashed = pen;
            dashed.setStyle(Qt::DashLine);
            painter.setPen(dashed);
        }
        painter.drawPolygon(outline);
        painter.setPen(pen);
        if (shape.isBox() && shape.role == QLatin1String("barrier") && outline.size() >= 3) {
            // A crash barrier: hatched, as venue plans draw it.
            QColor hatch = ink;
            hatch.setAlphaF(0.6);
            QBrush lines(hatch, Qt::BDiagPattern);
            painter.setBrush(lines);
            painter.setPen(Qt::NoPen);
            painter.drawPolygon(outline);
            painter.setPen(pen);
        }
        if (shape.isBox() && (shape.role == QLatin1String("sub") || shape.role == QLatin1String("array")) && outline.size() >= 3) {
            // What it is, in its middle, when it is big enough to hold it.
            const QRectF r = outline.boundingRect();
            QFont font = painter.font();
            font.setPixelSize(int(std::round(std::clamp(std::min(r.width(), r.height()) * 0.45, 6.0, style.labelPx))));
            font.setBold(true);
            painter.setFont(font);
            if (r.width() > 10 && r.height() > 6)
                painter.drawText(r, Qt::AlignCenter, shape.role == QLatin1String("sub") ? QStringLiteral("SUB") : QStringLiteral("LA"));
        }
        if (shape.isBox() && outline.size() >= 3 && !shape.heightHidden && shape.role != QLatin1String("sub")
            && shape.role != QLatin1String("array")) {
            // A box: its top height in its middle, as a riser is marked.
            QFont font = painter.font();
            font.setPixelSize(int(std::round(style.labelPx)));
            font.setBold(true);
            painter.setFont(font);
            const QString top = QStringLiteral("+%1 m").arg(QLocale().toString((shape.base + shape.tall) / 1000.0, 'f', 2));
            const QPointF c = outline.boundingRect().center();
            painter.drawText(QRectF(c.x() - 60, c.y() - style.labelPx, 120, style.labelPx * 2), Qt::AlignCenter, top);
        }
    } else if (outline.size() == 2) {
        const QPointF a = outline[0], b = outline[1];
        const QLineF line(a, b);
        if (shape.isDrape() && line.length() > 4) {
            // A drape: a wave along it, a fold every 15 cm or so.
            const QPointF dir = (b - a) / line.length(), normal(-dir.y(), dir.x());
            const double pxPerMm = std::sqrt(std::abs(t.determinant()));
            const double fold = std::max(6.0, 150 * pxPerMm), amp = std::max(2.5, 40 * pxPerMm);
            const int n = std::max(2, int(std::round(line.length() / fold)));
            QPainterPath path(a);
            for (int i = 0; i < n; ++i) {
                const QPointF p0 = a + dir * (line.length() * i / n), p1 = a + dir * (line.length() * (i + 1) / n);
                const double side = i % 2 ? -1 : 1;
                path.cubicTo(p0 + (p1 - p0) / 3 + normal * amp * side, p0 + (p1 - p0) * 2 / 3 + normal * amp * side, p1);
            }
            painter.setBrush(Qt::NoBrush);
            QPen wave(ink, style.lineWidth * 2);
            painter.setPen(wave);
            painter.drawPath(path);
        } else {
            painter.drawLine(line);
        }
        if (shape.kind == QLatin1String("arrow") && line.length() > 4) {
            const QPointF dir = (b - a) / line.length(), normal(-dir.y(), dir.x());
            const double head = std::min(line.length() / 2, style.labelPx * 1.1);
            painter.setBrush(ink);
            painter.drawPolygon(QPolygonF{b, b - dir * head + normal * head * 0.45, b - dir * head - normal * head * 0.45});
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

// One straight run of truss from `from` to `to`, seen from above, built from
// `joints` (mm along it, ends included): tubes for chords, the diagonals of
// the top face with those of the bottom one showing through, a rung at each
// node, and the couplers where its pieces bolt together.
void paintRun(QPainter &painter, const QTransform &t, QPointF from, QPointF to, const QList<double> &joints,
              const TrussModel &truss, const QColor &ink, const PlanStyle &style, double pxPerMeter, bool startPlate) {
    const double len = QLineF(from, to).length();
    if (len <= 0)
        return;
    const QPointF d = (to - from) / len, n(-d.y(), d.x());
    auto at = [&](double s, double y) { return t.map(from + d * s + n * y); };
    const double half = truss.width / 2, cy = std::max(0.0, half - truss.chord / 2);
    const double mmPx = pxPerMeter / 1000;
    const bool fine = truss.width * mmPx >= 6; // big enough to show its bars

    QColor body = ink;
    body.setAlphaF(0.14);
    painter.setPen(Qt::NoPen);
    painter.setBrush(body);
    painter.drawPolygon(QPolygonF{at(0, -half), at(len, -half), at(len, half), at(0, half)});
    painter.setBrush(Qt::NoBrush);

    QList<double> ys = {-cy, cy};
    if (truss.shape == TrussModel::Triangle)
        ys.append(0);
    const double chordPx = std::max(style.lineWidth * 1.3, truss.chord * mmPx);
    const double bracePx = std::max(style.lineWidth * 0.75, chordPx * truss.braceDiameter() / truss.chord * 0.93);
    const double thinPx = std::max(style.lineWidth * 0.5, chordPx * 0.28);
    const bool open = truss.openBottom && truss.shape == TrussModel::Triangle;
    // An open bottom's cross tubes, seen between the sloping faces.
    const double traversePx = std::max(style.lineWidth * 0.75, truss.rungDiameter() * mmPx);
    QColor through = ink; // the bottom face, seen through the top
    through.setAlphaF(ink.alphaF() * 0.45);

    if (fine) {
        const double pitch = truss.lacingPitch();
        QPen brace(ink, bracePx, Qt::SolidLine, Qt::RoundCap);
        QPen rung(ink, thinPx, Qt::SolidLine, Qt::FlatCap);
        QPen below(through, thinPx, Qt::SolidLine, Qt::RoundCap);
        for (int i = 0; i + 1 < joints.size(); ++i) {
            const double s0 = joints[i], s1 = joints[i + 1];
            const int panels = std::max(1, int(std::lround((s1 - s0) / pitch)));
            const double step = (s1 - s0) / panels;
            if (open) {
                painter.setPen(QPen(through, traversePx, Qt::SolidLine, Qt::FlatCap));
                for (double x : truss.traversesIn(s1 - s0))
                    painter.drawLine(at(s0 + x, -cy), at(s0 + x, cy));
            }
            if (step * mmPx < 4)
                continue;
            for (int k = 0; k < panels; ++k) {
                const double a = s0 + k * step, b = a + step;
                const double y0 = k % 2 ? cy : -cy;
                if (k > 0 && !open) {
                    painter.setPen(rung);
                    painter.drawLine(at(a, -cy), at(a, cy));
                }
                switch (truss.shape) {
                case TrussModel::Triangle:
                    // The two sloping faces meet on the top chord; the bottom shows through.
                    if (!open) {
                        painter.setPen(below);
                        painter.drawLine(at(a, -y0), at(b, y0));
                    }
                    painter.setPen(brace);
                    if ((k % 2 == 0) != open) {
                        painter.drawLine(at(a, -cy), at(b, 0));
                        painter.drawLine(at(a, cy), at(b, 0));
                    } else {
                        painter.drawLine(at(a, 0), at(b, -cy));
                        painter.drawLine(at(a, 0), at(b, cy));
                    }
                    break;
                case TrussModel::Ladder:
                    painter.setPen(brace);
                    painter.drawLine(at(a, y0), at(b, -y0));
                    break;
                default:
                    // Crossed: the top face's diagonal over the bottom one's.
                    painter.setPen(below);
                    painter.drawLine(at(a, -y0), at(b, y0));
                    painter.setPen(brace);
                    painter.drawLine(at(a, y0), at(b, -y0));
                    break;
                }
            }
        }
    }

    // The chords: tubes, with a light line down the middle once they are wide enough.
    QPen chord(ink, chordPx, Qt::SolidLine, Qt::FlatCap);
    painter.setPen(chord);
    for (double y : std::as_const(ys))
        painter.drawLine(at(0, y), at(len, y));
    if (chordPx >= 3.5) {
        QPen shine(PlanRenderer::tint(ink), chordPx * 0.3, Qt::SolidLine, Qt::FlatCap);
        painter.setPen(shine);
        for (double y : std::as_const(ys))
            painter.drawLine(at(0, y), at(len, y));
    }

    // Couplers on each chord where pieces meet, and an end plate across.
    if (fine) {
        // The coupling on every chord: receivers or forks, and their pins.
        const TrussModel::Coupling &k = truss.coupling;
        const double cl = k.sleeve, cw = (k.sleeveDiameter > 0 ? k.sleeveDiameter : truss.chord + 6) / 2;
        const double reach = truss.chord / 2 + 10;
        const QPen pinPen(ink, std::max(style.lineWidth * 0.75, k.pin * mmPx), Qt::SolidLine, Qt::FlatCap);
        for (int i = 0; i < joints.size(); ++i) {
            const double s = joints[i];
            if (i == 0 && !startPlate)
                continue;
            const double s0 = std::max(0.0, s - cl), s1 = std::min(len, s + cl);
            painter.setPen(Qt::NoPen);
            painter.setBrush(ink);
            for (double y : std::as_const(ys))
                painter.drawPolygon(QPolygonF{at(s0, y - cw), at(s1, y - cw), at(s1, y + cw), at(s0, y + cw)});
            if (k.kind == TrussModel::Coupling::Fork)
                continue; // its pin goes on top of the plate, below
            painter.setBrush(Qt::NoBrush);
            painter.setPen(pinPen);
            for (double y : std::as_const(ys))
                for (const double x : {s - k.pinAt, s + k.pinAt})
                    if (x >= 0 && x <= len)
                        painter.drawLine(at(x, y - reach), at(x, y + reach));
        }
        painter.setBrush(Qt::NoBrush);
        QPen plate(ink, std::max(style.lineWidth, chordPx * 0.5), Qt::SolidLine, Qt::FlatCap);
        painter.setPen(plate);
        for (int i = 0; i < joints.size(); ++i)
            if (i > 0 || startPlate)
                painter.drawLine(at(joints[i], -half), at(joints[i], half));
        if (k.kind == TrussModel::Coupling::Fork) {
            // Each fork's pin, laid across it, over the plate.
            painter.setPen(pinPen);
            const double r = cw * 1.5;
            for (int i = 0; i < joints.size(); ++i)
                if (i > 0 || startPlate)
                    for (double y : std::as_const(ys))
                        painter.drawLine(at(joints[i], y - r), at(joints[i], y + r));
        }
    } else {
        QPen edge(ink, std::max(style.lineWidth, chordPx * 0.5), Qt::SolidLine, Qt::FlatCap);
        painter.setPen(edge);
        painter.drawLine(at(0, -half), at(0, half));
        painter.drawLine(at(len, -half), at(len, half));
    }
}

QPolygonF convexHull(QList<QPointF> points) {
    std::sort(points.begin(), points.end(), [](const QPointF &a, const QPointF &b) {
        return a.x() < b.x() || (a.x() == b.x() && a.y() < b.y());
    });
    if (points.size() < 3)
        return QPolygonF(points);
    auto cross = [](const QPointF &o, const QPointF &a, const QPointF &b) {
        return (a.x() - o.x()) * (b.y() - o.y()) - (a.y() - o.y()) * (b.x() - o.x());
    };
    QList<QPointF> hull;
    for (int pass = 0; pass < 2; ++pass) {
        const qsizetype start = hull.size();
        for (qsizetype i = 0; i < points.size(); ++i) {
            const QPointF &p = points[pass ? points.size() - 1 - i : i];
            while (hull.size() >= start + 2 && cross(hull[hull.size() - 2], hull.last(), p) <= 0)
                hull.removeLast();
            hull.append(p);
        }
        hull.removeLast();
    }
    return QPolygonF(hull);
}

} // namespace

void paintTruss(QPainter &painter, const QTransform &t, const Pipe &p, const TrussModel &truss, const QColor &ink,
                const PlanStyle &style, double pxPerMeter) {
    if (!p.isCorner()) {
        paintRun(painter, t, p.a, p.b, truss.joints(p.length(), p.parts), truss, ink, style, pxPerMeter, true);
        return;
    }
    // A corner: its legs out from a block at the node.
    const double half = truss.width / 2, off = truss.hubOffset(p.corner, p.ways);
    QList<QPointF> hub;
    for (const QPointF &end : p.legEnds()) {
        const double leg = QLineF(p.a, end).length();
        if (leg <= off)
            continue;
        const QPointF d = (end - p.a) / leg, n(-d.y(), d.x());
        const QPointF start = p.a + d * off;
        paintRun(painter, t, start, end, {0, leg - off}, truss, ink, style, pxPerMeter, false);
        hub << start + n * half << start - n * half;
    }
    // The outside of a bend: where the outer edges of its two legs meet.
    if (p.ways == 2) {
        const QList<QPointF> ends = p.legEnds();
        QPointF bisector = (ends[0] - p.a) / QLineF(p.a, ends[0]).length() + (ends[1] - p.a) / QLineF(p.a, ends[1]).length();
        const double size = std::hypot(bisector.x(), bisector.y());
        const double s = std::sin(qDegreesToRadians(std::abs(p.corner)) / 2);
        if (size > 1e-6 && s > 1e-3)
            hub << p.a - bisector / size * (half / s);
    }
    const QPolygonF block = convexHull(hub);
    QColor body = ink;
    body.setAlphaF(0.3);
    painter.setBrush(body);
    painter.setPen(QPen(ink, std::max(style.lineWidth * 1.3, truss.chord * pxPerMeter / 1000 * 0.6)));
    painter.drawPolygon(t.map(block));
    painter.setBrush(Qt::NoBrush);
    // Braced across, corner to corner.
    if (truss.width * pxPerMeter / 1000 >= 6) {
        painter.setPen(QPen(ink, std::max(style.lineWidth * 0.6, truss.chord * pxPerMeter / 1000 * 0.3)));
        const QPointF c = t.map(p.a);
        for (const QPointF &corner : block)
            painter.drawLine(c, t.map(corner));
    }
}


// A filled arrowhead with its point at `tip`, coming along `dir` (a unit vector).
static void arrowHead(QPainter &painter, const QPointF &tip, const QPointF &dir, double size, const QColor &ink) {
    const QPointF normal(-dir.y(), dir.x());
    painter.save();
    painter.setPen(Qt::NoPen);
    painter.setBrush(ink);
    painter.drawPolygon(QPolygonF{tip, tip - dir * size + normal * size * 0.35, tip - dir * size - normal * size * 0.35});
    painter.restore();
}

QRectF paintNote(QPainter &painter, const QTransform &t, const Tape &note, const QColor &ink, const PlanStyle &style) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    QFont font = painter.font();
    const double px = style.labelPx * 1.2 * note.textSize;
    font.setPixelSize(std::max(1, int(std::round(px))));
    painter.setFont(font);
    const QString text = note.text.isEmpty() ? QStringLiteral("…") : note.text;
    const QPointF at = t.map(note.a);
    QRectF box = QFontMetricsF(font).boundingRect(QRectF(0, 0, 1e5, 1e5), Qt::AlignLeft, text);
    box.moveCenter(at);
    const QRectF frame = box.adjusted(-px * 0.35, -px * 0.2, px * 0.35, px * 0.2);
    // The arrow leaves its frame on the side facing what it points at.
    const QPointF tip = t.map(note.b);
    if (QLineF(at, tip).length() > 2 && !frame.contains(tip)) {
        const QPointF d = tip - at;
        const double sx = d.x() != 0 ? frame.width() / 2 / std::abs(d.x()) : 1e9;
        const double sy = d.y() != 0 ? frame.height() / 2 / std::abs(d.y()) : 1e9;
        const QPointF from = at + d * std::min(sx, sy);
        painter.setPen(QPen(ink, style.lineWidth * 1.2));
        painter.drawLine(from, tip);
        const double len = QLineF(from, tip).length();
        if (len > 1)
            arrowHead(painter, tip, (tip - from) / len, std::min(len, px * 0.9), ink);
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(style.background);
    painter.drawRect(frame);
    painter.setPen(ink);
    painter.drawText(box, Qt::AlignLeft, text);
    painter.restore();
    return frame;
}

void paintMagnet(QPainter &painter, const QPointF &at, double size, const QColor &body, const QColor &poles) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const double r = size * 0.3, w = size * 0.26;
    const double top = at.y() - size / 2, bottom = top + size * 0.94, cy = top + w / 2 + r;
    QPainterPath path(QPointF(at.x() - r, bottom));
    path.lineTo(at.x() - r, cy);
    path.arcTo(QRectF(at.x() - r, cy - r, 2 * r, 2 * r), 180, -180);
    path.lineTo(at.x() + r, bottom);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(body, w, Qt::SolidLine, Qt::FlatCap));
    painter.drawPath(path);
    painter.setPen(QPen(poles, w * 0.55, Qt::SolidLine, Qt::FlatCap));
    for (const double x : {at.x() - r, at.x() + r})
        painter.drawLine(QPointF(x, bottom - size * 0.2), QPointF(x, bottom - 1));
    painter.restore();
}

QString dimensionText(const Tape &dimension) {
    const QString distance = QLocale().toString(dimension.length() / 1000.0, 'f', 2) + QStringLiteral(" m");
    return dimension.text.isEmpty() ? distance : dimension.text + QLatin1Char(' ') + distance;
}

QRectF paintDimension(QPainter &painter, const QTransform &t, const Tape &dimension, const QColor &ink, const PlanStyle &style) {
    const QPointF a = t.map(dimension.a), b = t.map(dimension.b);
    const QLineF onPlan = dimension.dimensionLine();
    const QPointF da = t.map(onPlan.p1()), db = t.map(onPlan.p2());
    const double len = QLineF(da, db).length();
    if (len < 2)
        return {};
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const QPen pen(ink, style.lineWidth);
    painter.setPen(pen);
    const QPointF dir = (db - da) / len;
    // The extension lines, from just off the points measured to just past the line.
    const QPointF out = da - a;
    const double reach = std::hypot(out.x(), out.y());
    if (reach > 4) {
        const QPointF e = out / reach;
        const double gap = std::min(reach / 3, style.labelPx * 0.25), past = style.labelPx * 0.35;
        painter.drawLine(a + e * gap, da + e * past);
        painter.drawLine(b + e * gap, db + e * past);
    }
    // The line, an arrow at each end; outside them when it is too short for both.
    const double px = style.labelPx * dimension.textSize;
    const double head = px * 0.7;
    if (len > head * 2.6) {
        painter.drawLine(da, db);
        arrowHead(painter, da, -dir, head, ink);
        arrowHead(painter, db, dir, head, ink);
    } else {
        painter.drawLine(da - dir * head * 2, db + dir * head * 2);
        arrowHead(painter, da, dir, head, ink);
        arrowHead(painter, db, -dir, head, ink);
    }
    // The distance along it, on its outer side, never upside down.
    QFont font = painter.font();
    font.setPixelSize(std::max(1, int(std::round(px))));
    painter.setFont(font);
    const QString text = dimensionText(dimension);
    const QFontMetricsF metrics(font);
    const double w = metrics.horizontalAdvance(text), h = metrics.height();
    double angle = qRadiansToDegrees(std::atan2(dir.y(), dir.x()));
    if (angle > 90.01 || angle < -89.99)
        angle += 180;
    const QPointF mid = (da + db) / 2;
    // Which way is "above" the text once turned upright, and whether that is the outer side.
    const QPointF up(std::sin(qDegreesToRadians(angle)), -std::cos(qDegreesToRadians(angle)));
    const double outer = reach > 4 && (out.x() * up.x() + out.y() * up.y()) < 0 ? -1 : 1;
    const QPointF centre = mid + up * outer * (h / 2 + px * 0.15);
    painter.translate(centre);
    painter.rotate(angle);
    const QRectF local(-w / 2 - 2, -h / 2, w + 4, h);
    painter.setPen(Qt::NoPen);
    painter.setBrush(style.background);
    painter.drawRect(local);
    painter.setPen(ink);
    painter.drawText(local, Qt::AlignCenter, text);
    const QRectF box = painter.transform().mapRect(local);
    painter.restore();
    // In the painter's own coordinates, where the labels are kept.
    return painter.transform().inverted().mapRect(box);
}


namespace {

double niceStep(double pxPerMeter) {
    for (double step : {0.5, 1.0, 2.0, 5.0, 10.0, 20.0, 50.0})
        if (step * pxPerMeter >= 24)
            return step;
    return 100;
}

// A measuring tape: the line, a tick every step with the distance from its
// zero (its start, or its middle), and smaller ticks between.
void paintTape(QPainter &painter, const Tape &tape, const QTransform &t, const QColor &ink, const PlanStyle &style,
               const QFont &font, const QFont &) {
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
    // Both ends get a full tick.
    painter.drawLine(b, b + normal * major);
    painter.drawLine(a - normal * small, a + normal * major);
    painter.drawLine(b - normal * small, b + normal * major);
}

// A pipe's trim: "+6.00 m", or from one end to the other when it slopes,
// "+5.21 → +5.89 m"; a truss rolled on its length says so, "+6.00 m ⟲ 29°".
QString trimText(const Pipe &p) {
    // A stand: where its top is, what stands on it.
    if (p.isStand())
        return QStringLiteral("+%1 m").arg(p.standTop() / 1000.0, 0, 'f', 2);
    QString text = p.isLevel() ? QStringLiteral("+%1 m").arg(p.height / 1000.0, 0, 'f', 2)
                               : QStringLiteral("+%1 → +%2 m").arg(p.height / 1000.0, 0, 'f', 2).arg((p.height + p.rise) / 1000.0, 0, 'f', 2);
    if (std::abs(std::remainder(p.roll, 360.0)) >= 0.5)
        text += QStringLiteral(" ⟲ %1°").arg(qRound(std::remainder(p.roll, 360.0)));
    return text;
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

PlanStyle sheetStyle(double dpmm, bool small) {
    PlanStyle style;
    style.labelPx = 2.6 * dpmm;
    // Finer on the smaller sheet, where the drawing is smaller too.
    style.lineWidth = (small ? 0.12 : 0.18) * dpmm;
    style.showSelection = false;
    style.grid = QColor(232, 232, 232);
    style.sheet = true;
    style.dpmm = dpmm;
    style.solidSymbols = true;
    style.patchTags = true;
    return style;
}

} // namespace PlanRenderer

namespace {
// The stage directions round a drawing, faint, in the middle of its edges:
// `left` and `right` written up the sides.
void paintDirections(QPainter &painter, const QRectF &viewport, const PlanStyle &style, const QString &top,
                     const QString &bottom, const QString &left, const QString &right) {
    painter.save();
    QFont font = painter.font();
    font.setPixelSize(int(std::max(8.0, style.labelPx * 0.95)));
    font.setBold(true);
    font.setCapitalization(QFont::AllUppercase);
    font.setLetterSpacing(QFont::PercentageSpacing, 112);
    painter.setFont(font);
    painter.setPen(style.muted);
    const double h = style.labelPx * 1.8, m = style.labelPx * 0.4;
    if (!top.isEmpty())
        painter.drawText(QRectF(viewport.left(), viewport.top() + m, viewport.width(), h), Qt::AlignHCenter | Qt::AlignTop, top);
    if (!bottom.isEmpty())
        painter.drawText(QRectF(viewport.left(), viewport.bottom() - m - h, viewport.width(), h), Qt::AlignHCenter | Qt::AlignBottom, bottom);
    auto side = [&](const QString &text, bool atLeft) {
        if (text.isEmpty())
            return;
        painter.save();
        // Read from the bottom up on the left, from the top down on the right.
        painter.translate(atLeft ? viewport.left() + m : viewport.right() - m, viewport.center().y());
        painter.rotate(atLeft ? -90 : 90);
        painter.drawText(QRectF(-viewport.height() / 2, 0, viewport.height(), h), Qt::AlignHCenter | Qt::AlignTop, text);
        painter.restore();
    };
    side(left, true);
    side(right, false);
    painter.restore();
}
} // namespace

namespace PlanRenderer {

namespace {
// The hoists over the rig: from above a ring with a cross in it, in an
// elevation its body over the truss on its chain; by each, what it holds of
// what it may (in the conflict color past it, muted when slack).
// Trusses on hoists as they hang still on their chains: moved and turned to
// balance, their bending made larger to be seen (×1, 2, 5, 10…), over where
// they are drawn; each chain to its anchor.
void paintHanging(QPainter &painter, const Plan &plan, const QTransform &t, const PlanStyle &style, const QString &view) {
    if (!style.showHanging || plan.hoists().isEmpty())
        return;
    const auto at = [&](const QVector3D &p) { return t.map(view.isEmpty() ? QPointF(p.x(), p.y()) : Plan::project(view, p)); };
    const double pxPerMm = std::hypot(t.m11(), t.m12());
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    QFont font = painter.font();
    font.setPixelSize(int(std::max(8.0, style.labelPx * 0.85)));
    painter.setFont(font);
    for (const Plan::StructureLoad &s : plan.structureLoads()) {
        if (!s.ok || s.hungNodes.isEmpty())
            continue;
        double biggest = 0;
        for (const QVector3D &d : s.bend)
            biggest = std::max(biggest, double(d.length()));
        double amplify = 1;
        for (const double step : {1.0, 2.0, 5.0, 10.0, 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0})
            if (biggest * pxPerMm * step <= 14)
                amplify = step;
        const auto node = [&](int k, const QVector3D &fallback) {
            return k < 0 || k >= s.hungNodes.size() ? fallback : s.hungNodes[k] + s.bend.value(k) * float(amplify);
        };
        QColor ink = style.accent;
        QPen pen(ink, std::max(1.5, style.lineWidth * 2.2), Qt::SolidLine, Qt::RoundCap);
        pen.setCosmetic(true);
        // Coloured where it bends hard, the accent elsewhere.
        QRectF bounds;
        for (const Plan::LoadSegment &g : s.segments) {
            const QPointF a = at(node(g.na, g.a)), b = at(node(g.nb, g.b));
            QPen segment = pen;
            segment.setColor(g.ratio > 1 ? style.conflict : ink);
            painter.setPen(segment);
            painter.drawLine(a, b);
            bounds = bounds.isNull() ? QRectF(a, b).normalized() : bounds.united(QRectF(a, b).normalized());
        }
        // Its chains, from where they hold it to their anchors.
        QPen chain(ink, 1, Qt::DashLine);
        chain.setCosmetic(true);
        painter.setPen(chain);
        for (const Plan::HoistLoad &h : s.hoists)
            if (!h.slack && h.node >= 0 && h.node < s.hungNodes.size())
                painter.drawLine(at(node(h.node, h.at)), at(h.anchor));
        painter.setPen(ink);
        QString label = Plan::tr("As it hangs");
        if (amplify > 1)
            label += QStringLiteral(" · ") + Plan::tr("bending ×%1").arg(QLocale().toString(qRound(amplify)));
        if (s.settle >= 1)
            label += QStringLiteral(" · ") + Plan::tr("moved %1 mm").arg(QLocale().toString(qRound(s.settle)));
        painter.drawText(QRectF(bounds.left(), bounds.bottom() + 4, 600, font.pixelSize() * 1.6), Qt::AlignLeft | Qt::AlignTop, label);
    }
    painter.restore();
}

void paintHoists(QPainter &painter, const Plan &plan, const QTransform &t, const PlanStyle &style, const QString &view) {
    if (plan.hoists().isEmpty())
        return;
    struct Held { double kg = 0; bool slack = false, known = false; };
    QHash<QString, Held> held;
    for (const Plan::StructureLoad &s : plan.structureLoads())
        for (const Plan::HoistLoad &h : s.hoists)
            held.insert(h.uuid, {h.kg, h.slack, s.ok});
    const double pxPerMm = std::hypot(t.m11(), t.m12());
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    QFont font = painter.font();
    font.setPixelSize(int(std::max(8.0, style.labelPx * 0.9)));
    painter.setFont(font);
    QList<QRectF> taken;
    for (const Hoist &h : plan.hoists()) {
        const Pipe *on = plan.pipe(h.pipe);
        if (!on || !plan.isVisible(*on))
            continue;
        const QVector3D at = plan.hoistPoint(h);
        const Held load = held.value(h.uuid);
        const bool over = load.known && load.kg > h.capacity;
        const bool selected = style.showSelection && plan.isSelected(h.uuid);
        const QColor ink = selected ? style.accent : over ? style.conflict : style.ink;
        QPen pen(ink, style.lineWidth * (selected ? 2 : 1.4));
        pen.setCosmetic(true);
        if (load.slack)
            pen.setStyle(Qt::DashLine);
        painter.setPen(pen);
        QPointF labelAt;
        if (view.isEmpty()) {
            const QPointF c = t.map(QPointF(at.x(), at.y()));
            const double r = std::max(6.0, 150 * pxPerMm);
            painter.setBrush(style.background);
            painter.drawEllipse(c, r, r);
            const double k = r * 0.62;
            painter.drawLine(c + QPointF(-k, -k), c + QPointF(k, k));
            painter.drawLine(c + QPointF(-k, k), c + QPointF(k, -k));
            labelAt = c + QPointF(r + 3, -r);
            // Hung from somewhere not straight over it: its chain leans there.
            const QPointF anchor = t.map(QPointF(h.anchor.x(), h.anchor.y()));
            if (QLineF(c, anchor).length() > r) {
                QPen lean = pen;
                lean.setStyle(Qt::DashLine);
                painter.setPen(lean);
                painter.drawLine(c + (anchor - c) * (r / QLineF(c, anchor).length()), anchor);
                painter.drawLine(anchor + QPointF(-4, -4), anchor + QPointF(4, 4));
                painter.drawLine(anchor + QPointF(-4, 4), anchor + QPointF(4, -4));
                painter.setPen(pen);
            }
        } else {
            // From the truss's top up to where it is hung, leaning there if it is
            // not straight over: its body just under the anchor, its chain down to
            // the truss; or, climbing, its body on the truss and its chain on up.
            const QVector3D top = at + QVector3D(0, 0, float(on->halfSection()));
            QVector3D up = h.anchor - top;
            if (up.length() < 900)
                up = QVector3D(0, 0, 1800);
            const QVector3D dir = up.normalized();
            const double low = h.climbing ? 350 : up.length() - 750, high = low + 400;
            const QPointF base = t.map(Plan::project(view, top));
            const QPointF bodyLow = t.map(Plan::project(view, top + dir * float(low)));
            const QPointF bodyHigh = t.map(Plan::project(view, top + dir * float(high)));
            const QPointF roof = t.map(Plan::project(view, top + up));
            painter.drawLine(base, bodyLow);
            painter.drawLine(bodyHigh, roof);
            const double w = std::max(6.0, 130 * pxPerMm);
            painter.setBrush(style.background);
            const QPointF mid = (bodyLow + bodyHigh) / 2;
            const double lean = qRadiansToDegrees(std::atan2(bodyHigh.x() - bodyLow.x(), bodyLow.y() - bodyHigh.y()));
            painter.save();
            painter.translate(mid);
            painter.rotate(lean);
            const double tall = QLineF(bodyLow, bodyHigh).length();
            painter.drawRect(QRectF(-w, -tall / 2, 2 * w, tall));
            painter.restore();
            // Where it is hung: a short beam.
            painter.drawLine(roof + QPointF(-w, 0), roof + QPointF(w, 0));
            // Its label by its body when it climbs; else on its chain a metre over
            // the truss, where the truss is seen (its body may be up in the roof).
            if (h.climbing) {
                labelAt = QPointF(std::max(bodyLow.x(), bodyHigh.x()) + w + 3, std::min(bodyLow.y(), bodyHigh.y()));
            } else {
                const QPointF onChain = t.map(Plan::project(view, top + dir * float(std::min(1000.0, low))));
                labelAt = QPointF(std::max(base.x(), onChain.x()) + w + 3, onChain.y());
            }
        }
        if (!style.showHoistLabels && !selected)
            continue;
        painter.setPen(selected ? style.accent : over ? style.conflict : load.slack ? style.muted : style.ink);
        const QString text = !load.known ? h.name
                           : load.slack ? Plan::tr("%1 · slack").arg(h.name)
                                        : Plan::tr("%1 · %2 / %3 kg").arg(h.name).arg(std::round(load.kg)).arg(std::round(h.capacity));
        // Hoists seen one behind the other: their labels one under the other.
        QRectF box(labelAt, QSizeF(QFontMetricsF(font).horizontalAdvance(text) + 4, style.labelPx * 1.3));
        if (!view.isEmpty()) // over the hoist's body, clear of the truss's own labels below
            box.moveBottom(labelAt.y());
        for (int round = 0; round < 50; ++round) {
            bool moved = false;
            for (const QRectF &other : std::as_const(taken))
                if (other.intersects(box)) {
                    box.moveBottom(other.top() - 1);
                    moved = true;
                }
            if (!moved)
                break;
        }
        taken.append(box);
        painter.drawText(box, Qt::AlignLeft | Qt::AlignVCenter, text);
    }
    painter.restore();
}
} // namespace

namespace {
bool focused(const Underlay &u, const PlanStyle &style) {
    if (style.underlayFocus.isEmpty())
        return true;
    if (style.underlayFocus.startsWith(QLatin1Char('+')))
        return style.underlayFocus.mid(1) == u.uuid;
    return style.underlayFocus.mid(1) != u.uuid;
}

// One drawing, its units to device pixels by `m`.
void paintDrawing(QPainter &painter, const Underlay &u, const CadDrawing *drawing, const QTransform &m, const QRectF &viewport,
                  const PlanStyle &style) {
    {
        bool invertible = false;
        const QTransform back = m.inverted(&invertible);
        if (!invertible)
            return;
        const QRectF seen = back.mapRect(viewport);
        const double pxPerUnit = std::sqrt(std::abs(m.determinant()));
        // A line shorter than this is a dot on screen: one point of it is enough.
        const double dot = 0.6 / std::max(1e-12, pxPerUnit);
        QList<bool> shown(drawing->layers.size());
        for (qsizetype i = 0; i < drawing->layers.size(); ++i)
            shown[i] = !u.hiddenLayers.contains(drawing->layers[i].name);
        // In grey, between the ink and the paper, so the rig reads over it; or in its own colors.
        const QColor grey = QColor::fromRgbF(style.ink.redF() * 0.42 + style.background.redF() * 0.58,
                                             style.ink.greenF() * 0.42 + style.background.greenF() * 0.58,
                                             style.ink.blueF() * 0.42 + style.background.blueF() * 0.58);
        auto colorFor = [&](QRgb rgb) {
            if (!u.ownColors)
                return grey;
            QColor c(rgb);
            // White on the screen's dark ground is black on paper, as in CAD.
            const double contrast = std::abs(c.lightnessF() - style.background.lightnessF());
            return contrast < 0.25 ? style.ink : c;
        };
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setBrush(Qt::NoBrush);
        painter.setTransform(m, true);
        QPen pen(grey, style.lineWidth * (style.sheet ? 0.6 : 0.8));
        pen.setCosmetic(true);
        QRgb lastColor = 0;
        bool lastDashed = false;
        pen.setColor(colorFor(0));
        painter.setPen(pen);
        for (const CadDrawing::Path &path : drawing->paths) {
            // Not QRectF::intersects: a straight line across or up has empty bounds, which it never finds.
            const QRectF &pb = path.bounds;
            if (!shown.value(path.layer) || pb.right() < seen.left() - dot || pb.left() > seen.right() + dot
                || pb.bottom() < seen.top() - dot || pb.top() > seen.bottom() + dot)
                continue;
            const QRgb rgb = drawing->colorOf(path);
            if (rgb != lastColor || path.dashed != lastDashed) {
                lastColor = rgb;
                lastDashed = path.dashed;
                pen.setColor(colorFor(rgb));
                pen.setStyle(path.dashed ? Qt::DashLine : Qt::SolidLine);
                painter.setPen(pen);
            }
            if (path.bounds.width() < dot && path.bounds.height() < dot) {
                painter.drawPoint(path.bounds.center());
                continue;
            }
            if (path.closed)
                painter.drawPolygon(path.points);
            else
                painter.drawPolyline(path.points);
        }
        painter.restore();
        // Its texts, the size the drawing has them, those too small to read left out.
        painter.save();
        painter.setRenderHint(QPainter::TextAntialiasing);
        QFont font = painter.font();
        font.setPixelSize(100);
        const QFontMetricsF metrics(font);
        const double cap = metrics.capHeight() > 0 ? metrics.capHeight() : 70;
        for (const CadDrawing::Text &text : drawing->texts) {
            if (!shown.value(text.layer))
                continue;
            const double px = text.height * pxPerUnit;
            if (px < (style.sheet ? 1.2 * style.dpmm : 4) || !seen.adjusted(-text.height * 40, -text.height * 40, text.height * 40, text.height * 40).contains(text.at))
                continue;
            const double a = qDegreesToRadians(text.rotation);
            const QPointF at = m.map(text.at), along = m.map(text.at + QPointF(std::cos(a), std::sin(a))) - at;
            painter.setTransform(QTransform());
            painter.translate(at);
            painter.rotate(qRadiansToDegrees(std::atan2(along.y(), along.x())));
            const double k = px / cap;
            painter.scale(k, k);
            painter.setFont(font);
            painter.setPen(colorFor(drawing->colorOf(text)));
            const QStringList lines = text.text.split(QLatin1Char('\n'));
            const double step = cap * 1.667;
            const double n = double(lines.size() - 1);
            const double first = text.valign == 3 ? cap : text.valign == 2 ? cap / 2 - n * step / 2 : text.valign == 1 ? -n * step : 0;
            for (qsizetype i = 0; i < lines.size(); ++i) {
                const double w = metrics.horizontalAdvance(lines[i]);
                const double x = text.halign == 1 ? -w / 2 : text.halign == 2 ? -w : 0;
                painter.drawText(QPointF(x, first + i * step), lines[i]);
            }
        }
        painter.restore();
    }
}
} // namespace

void paintUnderlays(QPainter &painter, const Plan &plan, const QTransform &t, const QRectF &viewport, const PlanStyle &style) {
    for (const Underlay &u : plan.underlays()) {
        const auto drawing = u.visible && focused(u, style) ? plan.underlayDrawing(u.data) : nullptr;
        if (!drawing)
            continue;
        if (!u.standing) {
            paintDrawing(painter, u, drawing.get(), u.transform() * t, viewport, style);
            continue;
        }
        // A section standing: the line it stands on, dashed and dotted, and its name.
        const QPointF a = u.roomPoint(QPointF(drawing->bounds.left(), u.base.y())).toPointF(),
                      b = u.roomPoint(QPointF(drawing->bounds.right(), u.base.y())).toPointF();
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing);
        QPen pen(style.muted, style.lineWidth * 1.4, Qt::DashDotLine);
        pen.setCosmetic(true);
        painter.setPen(pen);
        painter.drawLine(t.map(a), t.map(b));
        QFont font = painter.font();
        font.setPixelSize(int(std::max(8.0, style.labelPx * 0.85)));
        painter.setFont(font);
        const QPointF from = t.map(a), to = t.map(b);
        painter.translate(from);
        double angle = qRadiansToDegrees(std::atan2(to.y() - from.y(), to.x() - from.x()));
        const bool flip = angle > 90 || angle < -90;
        painter.rotate(flip ? angle + 180 : angle);
        const double length = QLineF(from, to).length();
        painter.drawText(QRectF(flip ? -length : 0, -style.labelPx * 1.6, length, style.labelPx * 1.5), Qt::AlignHCenter | Qt::AlignBottom,
                         Plan::tr("Section: %1").arg(u.name));
        painter.restore();
    }
}

void paintStandingUnderlays(QPainter &painter, const Plan &plan, const QTransform &t, const QRectF &viewport, const PlanStyle &style,
                            const QString &view) {
    for (const Underlay &u : plan.underlays()) {
        QTransform m;
        const auto drawing = u.visible && u.standing && focused(u, style) ? plan.underlayDrawing(u.data) : nullptr;
        if (drawing && u.viewTransform(view, &m))
            paintDrawing(painter, u, drawing.get(), m * t, viewport, style);
    }
}

void paint(QPainter &painter, const Plan &plan, const QTransform &t, const QRectF &viewport, const PlanStyle &style,
           QList<LabelBox> *labels) {
    auto record = [labels](const QString &uuid, const char *part, const QRectF &rect) {
        if (labels)
            labels->append({uuid, QString::fromLatin1(part), rect});
    };
    // A label moved off its place in plan millimetres, in device pixels.
    // A moved label's offset: plan millimetres on screen, the paper's on the sheet
    // (so a zoom keeps it by what it belongs to); +y is up, upstage.
    auto shift = [&t, &style](const QPointF &mm) {
        if (mm.isNull())
            return QPointF();
        return style.sheet ? QPointF(mm.x() * style.dpmm, -mm.y() * style.dpmm) : t.map(mm) - t.map(QPointF());
    };
    // A thin line back to what a moved label belongs to.
    auto leader = [&painter, &style](const QPointF &from, const QRectF &to) {
        const QPointF c = to.center();
        if (QLineF(from, c).length() < style.labelPx * 2.5)
            return;
        // To the label's edge, not its middle.
        const QPointF d = from - c;
        const double sx = d.x() != 0 ? to.width() / 2 / std::abs(d.x()) : 1e9, sy = d.y() != 0 ? to.height() / 2 / std::abs(d.y()) : 1e9;
        painter.save();
        painter.setPen(QPen(style.muted, style.lineWidth * 0.8, Qt::DotLine));
        painter.drawLine(from, c + d * std::min({sx, sy, 1.0}));
        painter.restore();
    };
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.fillRect(viewport, style.background);
    painter.setClipRect(viewport);
    if (style.showGrid)
        paintGrid(painter, t, viewport, style);
    // The venue's drawing, under everything else.
    if (style.showUnderlay && style.underlayImage) {
        painter.save();
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.setTransform(style.underlayImageTransform, true);
        painter.drawImage(QPointF(0, 0), *style.underlayImage);
        painter.restore();
    } else if (style.showUnderlay) {
        paintUnderlays(painter, plan, t, viewport, style);
    }

    const double pxPerMeter = t.m11() * 1000;
    QFont font = painter.font();
    font.setPixelSize(int(std::round(style.labelPx)));
    QFont bold = font;
    bold.setBold(true);
    const Library *library = plan.library();

    // Shapes lie under everything else: the stage, risers, set pieces, drapes.
    for (const Tape &shape : plan.tapes()) {
        if (shape.isTape() || shape.isAnnotation() || !shape.onPlan() || !plan.isVisible(shape))
            continue;
        const bool selected = style.showSelection && plan.isSelected(shape.uuid);
        const QColor color(plan.colorOf(shape));
        paintShape(painter, t, shape, selected ? style.accent : color.isValid() ? color : style.ink, style);
    }

    // Pipes: a thick line with the name at the start and the trim height at the end.
    // A structure carries its name once, on its head; its other pieces a
    // trim of their own only where it differs.
    const QHash<QString, int> heads = plan.structureHeads();
    PlanStyle structure = style;
    structure.lineWidth *= style.structureLine;
    for (const Pipe &p : plan.pipes()) {
        if (!plan.isVisible(p))
            continue;
        const bool selected = style.showSelection && plan.isSelected(p.uuid);
        const QPointF a = t.map(p.a), b = t.map(p.b);
        const QColor color(plan.colorOf(p));
        const QColor ink = selected ? style.accent : color.isValid() ? color : style.ink;
        const TrussModel *truss = TrussModel::find(p.truss);
        // Its outline as heavy as the page draws the structure.
        const double lw = structure.lineWidth;
        if (const StandBase *base = p.isStand() ? StandBase::find(p.base) : nullptr) {
            // A stand's round base, under its tube.
            const double r = base->diameter / 2 / 1000 * pxPerMeter;
            painter.setPen(QPen(ink, lw * 0.9));
            painter.setBrush(style.background);
            painter.drawEllipse(a, r, r);
            painter.setBrush(Qt::NoBrush);
        }
        if (truss && truss->shape != TrussModel::Tube) {
            // As Capture prints it: every tube white in a black outline,
            // its true width, the upper ones over the lower.
            QList<Plan::TubeLine> tubes;
            Plan::pipeOutline(p, QStringLiteral("top"), nullptr, nullptr, &tubes);
            std::stable_sort(tubes.begin(), tubes.end(), [](const auto &x, const auto &y) { return x.height < y.height; });
            const double outline = lw * 0.9;
            for (const Plan::TubeLine &tube : std::as_const(tubes)) {
                const QLineF l = t.map(tube.line);
                const double w = std::max(lw, tube.diameter / 1000.0 * pxPerMeter);
                // One seen end on (a pin across, from the side) is a ring.
                const Qt::PenCapStyle cap = l.length() < 0.5 ? Qt::RoundCap : Qt::FlatCap;
                painter.setPen(QPen(ink, w + 2 * outline, Qt::SolidLine, cap));
                painter.drawLine(l);
                painter.setPen(QPen(style.background, w, Qt::SolidLine, cap));
                painter.drawLine(l);
            }
        } else if (!p.isLevel() || std::abs(p.roll) > 0.01) {
            // Sloped, stood up or rolled: its outline as it is seen from above, chords and all.
            QList<QLineF> lines;
            QColor body = ink;
            body.setAlphaF(0.14);
            painter.setPen(QPen(ink, lw * 0.9));
            painter.setBrush(style.background); // a tube, hollow as the rest
            for (const QPolygonF &poly : Plan::pipeOutline(p, QStringLiteral("top"), &lines))
                painter.drawPolygon(t.map(poly));
            painter.setPen(QPen(ink, lw * 0.7));
            for (const QLineF &l : lines)
                painter.drawLine(t.map(l));
            painter.setBrush(Qt::NoBrush);
        } else if (truss && truss->shape != TrussModel::Tube) {
            PlanRenderer::paintTruss(painter, t, p, *truss, ink, structure, pxPerMeter);
        } else {
            QPen pen(ink, std::max(lw * 3, (truss ? truss->chord : 50) / 1000.0 * pxPerMeter));
            pen.setCapStyle(p.isCorner() ? Qt::RoundCap : Qt::FlatCap);
            {
                // A tube, the background's color in an outline.
                const double w = std::max(lw * 2, (truss ? truss->chord : 50) / 1000.0 * pxPerMeter);
                pen.setWidthF(w + 2 * lw * 0.9);
                painter.setPen(pen);
                for (const QPointF &end : p.legEnds())
                    painter.drawLine(a, t.map(end));
                pen.setColor(style.background);
                pen.setWidthF(w);
            }
            painter.setPen(pen);
            for (const QPointF &end : p.legEnds())
                painter.drawLine(a, t.map(end));
        }
        // A corner carries no name or trim of its own on the plan, and any
        // pipe can have them hidden.
        if (p.isCorner() || p.labelHidden)
            continue;
        const Pipe &head = plan.pipes()[heads.value(p.uuid, int(&p - plan.pipes().data()))];
        const QString name = head.uuid == p.uuid ? p.name : QString();
        if (name.isEmpty() && head.uuid != p.uuid && trimText(head) == trimText(p))
            continue;
        const QPointF moved = shift(style.sheet ? p.sheetLabelOffset : p.labelOffset);
        // On the sheet its name and trim can be bigger or smaller than the rest.
        const double lp = style.labelPx * (style.sheet ? p.sheetLabelSize : 1);
        QFont pf = font, pb = bold;
        pf.setPixelSize(std::max(1, int(std::round(lp))));
        pb.setPixelSize(std::max(1, int(std::round(lp))));
        // A truss has its name and trim beside its middle, clear of the corners at its ends.
        if (truss && truss->shape != TrussModel::Tube) {
            const QPointF mid = (a + b) / 2;
            const QLineF run(a, b);
            const bool across = std::abs(b.x() - a.x()) >= std::abs(b.y() - a.y());
            QPointF normal = run.length() > 0 ? QPointF(-(b.y() - a.y()), b.x() - a.x()) / run.length() : QPointF(0, -1);
            // Above a run that goes across, to the left of one that goes up.
            if ((across && normal.y() > 0) || (!across && normal.x() > 0))
                normal = -normal;
            const double clear = truss->width / 2 / 1000 * pxPerMeter + lp * 0.9;
            const QString height = trimText(p);
            const QFontMetricsF nameMetrics(pb), heightMetrics(pf);
            const double gap = lp * 0.6;
            const double w = nameMetrics.horizontalAdvance(name) + gap + heightMetrics.horizontalAdvance(height);
            const double h = lp * 1.6;
            QPointF at = mid + normal * clear;
            // The text's box sits on that side of the point.
            QRectF box(0, 0, w, h);
            if (across)
                box.moveCenter(QPointF(at.x(), at.y() - h / 2 + (normal.y() > 0 ? h : 0)));
            else
                box.moveTopRight(QPointF(at.x(), at.y() - h / 2));
            box.translate(moved);
            if (!moved.isNull())
                leader(mid, box);
            record(p.uuid, "name", box);
            painter.setFont(pb);
            painter.setPen(ink);
            painter.drawText(box, Qt::AlignLeft | Qt::AlignVCenter, name);
            painter.setFont(pf);
            painter.setPen(style.muted);
            painter.drawText(box, Qt::AlignRight | Qt::AlignVCenter, height);
            continue;
        }
        painter.setFont(pb);
        QPointF left = a.x() <= b.x() ? a : b, right = a.x() <= b.x() ? b : a;
        // A stand's name and top on either side of its base.
        if (const StandBase *base = p.isStand() ? StandBase::find(p.base) : nullptr) {
            const double r = base->diameter / 2 / 1000 * pxPerMeter;
            left -= QPointF(r, 0);
            right += QPointF(r, 0);
        }
        const double h = lp * 1.6;
        const QString height = trimText(p);
        const double nameW = QFontMetricsF(pb).horizontalAdvance(name), heightW = QFontMetricsF(pf).horizontalAdvance(height);
        QRectF nameBox(left.x() - nameW - lp, left.y() - h / 2, nameW, h);
        QRectF heightBox(right.x() + lp, right.y() - h / 2, heightW, h);
        if (!moved.isNull()) {
            // Moved, the name and the trim go together, the name first.
            const double gap = lp * 0.6;
            QRectF both(0, 0, nameW + gap + heightW, h);
            both.moveCenter(nameBox.center() + moved);
            nameBox.moveTopLeft(both.topLeft());
            heightBox.moveTopRight(both.topRight());
            leader((a + b) / 2, both);
        }
        painter.setPen(ink);
        painter.drawText(nameBox.adjusted(-2, 0, 2, 0), Qt::AlignRight | Qt::AlignVCenter, name);
        painter.setFont(pf);
        painter.setPen(style.muted);
        painter.drawText(heightBox.adjusted(-2, 0, 2, 0), Qt::AlignLeft | Qt::AlignVCenter, height);
        if (!name.isEmpty())
            record(p.uuid, "name", nameBox);
        record(p.uuid, "name", heightBox);
    }

    // Measuring tapes, between the pipes and the fixtures.
    for (const Tape &tape : plan.tapes()) {
        if (!tape.isTape() || !tape.onPlan() || !plan.isVisible(tape))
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
        const bool solid = style.solidSymbols && color.isValid() && !selected;
        const QColor ink = selected ? style.accent : solid ? style.ink : color.isValid() ? color : style.ink;
        const QColor fill = selected ? style.accent : solid ? color : color.isValid() ? tint(color) : style.symbolFill;
        // Flat on the plan, however it is tipped: the front and side views show that.
        paintSymbol(painter, type, t.map(f.pos), pxPerMeter, f.rotation, fill, ink,
                    style.lineWidth * style.fixtureLine * (selected || color.isValid() ? 2 : 1));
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
        const QPointF idOffset = style.sheet ? f.sheetIdOffset : f.idOffset;
        const QPointF patchOffset = style.sheet ? f.sheetPatchOffset : f.patchOffset;

        // The Fixture ID in a bubble just downstage of the symbol, unless moved.
        if (f.fixtureId > 0 && style.showIds) {
            const QString id = QString::number(f.fixtureId);
            // On the sheet a label can be bigger or smaller than the rest.
            const double px = style.labelPx * (style.sheet ? f.sheetIdSize : 1);
            QFont idFont = bold;
            idFont.setPixelSize(std::max(1, int(std::round(px))));
            const double d = std::max(QFontMetricsF(idFont).horizontalAdvance(id) + px * 0.7, px * 1.7);
            const QRectF bubble = QRectF(at.x() - d / 2, at.y() + reach + style.labelPx * 0.3, d, px * 1.7)
                                      .translated(shift(idOffset));
            if (!idOffset.isNull())
                leader(at, bubble);
            record(f.uuid, "id", bubble);
            painter.setPen(QPen(conflict ? style.conflict : style.ink, style.lineWidth));
            painter.setBrush(conflict ? style.conflict : style.background);
            painter.drawRoundedRect(bubble, bubble.height() / 2, bubble.height() / 2);
            painter.setFont(idFont);
            painter.setPen(conflict ? QColor(Qt::white) : style.ink);
            painter.drawText(bubble, Qt::AlignCenter, id);
        }
        // The patch just upstage of it; in bold on the sheet, its size its own.
        if (style.showPatch && f.address > 0 && style.patchTags) {
            const double px = style.labelPx * f.sheetPatchSize;
            QFont patchFont = bold;
            patchFont.setPixelSize(std::max(1, int(std::round(px))));
            const QString patch = QStringLiteral("%1.%2").arg(f.universe).arg(f.address, 3, 10, QLatin1Char('0'));
            const double h = px * 1.3;
            const double w = QFontMetricsF(patchFont).horizontalAdvance(patch) + 4;
            const QRectF box = QRectF(at.x() - w / 2, at.y() - reach - h - style.labelPx * 0.1, w, h).translated(shift(patchOffset));
            if (!patchOffset.isNull())
                leader(at, box);
            painter.setFont(patchFont);
            painter.setPen(conflict ? style.conflict : style.ink);
            painter.drawText(box, Qt::AlignCenter, patch);
            record(f.uuid, "patch", box);
        } else if (style.showPatch && f.address > 0) {
            painter.setFont(font);
            painter.setPen(conflict ? style.conflict : style.muted);
            const double h = style.labelPx * 1.4;
            const QString patch = QStringLiteral("%1.%2").arg(f.universe).arg(f.address, 3, 10, QLatin1Char('0'));
            const double w = QFontMetricsF(font).horizontalAdvance(patch) + 4;
            const QRectF box = QRectF(at.x() - w / 2, at.y() - reach - h - style.labelPx * 0.2, w, h).translated(shift(patchOffset));
            if (!patchOffset.isNull()) {
                leader(at, box);
                painter.setPen(conflict ? style.conflict : style.muted);
            }
            painter.drawText(box, Qt::AlignHCenter | Qt::AlignBottom, patch);
            record(f.uuid, "patch", box);
        }
    }

    // Notes and dimensions, over everything.
    for (const Tape &note : plan.tapes()) {
        if (!note.isAnnotation() || !note.onPlan() || !plan.isVisible(note))
            continue;
        const bool selected = style.showSelection && plan.isSelected(note.uuid);
        const QColor color(plan.colorOf(note));
        const QColor ink = selected ? style.accent : color.isValid() ? color : style.ink;
        const QRectF box = note.isNote() ? paintNote(painter, t, note, ink, style) : paintDimension(painter, t, note, ink, style);
        record(note.uuid, note.isNote() ? "note" : "dimension", box);
    }
    paintHanging(painter, plan, t, style, QString());
    paintHoists(painter, plan, t, style, QString());
    // The audience below the plan: its right, stage left, on the right.
    if (style.showDirections)
        paintDirections(painter, viewport, style, Plan::tr("Upstage"), Plan::tr("Downstage"), Plan::tr("Stage right"),
                        Plan::tr("Stage left"));
    painter.restore();
}

} // namespace PlanRenderer

namespace PlanRenderer {

void paintElevation(QPainter &painter, const Plan &plan, const QTransform &t, const QRectF &viewport,
                    const PlanStyle &style, const QString &view, const std::function<void()> &rig,
                    QList<LabelBox> *labels) {
    auto record = [labels](const QString &uuid, const char *part, const QRectF &rect) {
        if (labels)
            labels->append({uuid, QString::fromLatin1(part), rect});
    };
    // A label moved on the sheet: by paper millimetres, +y up; a thin line back to what it names.
    auto shift = [&style](const QPointF &mm) {
        return style.sheet && !mm.isNull() ? QPointF(mm.x() * style.dpmm, -mm.y() * style.dpmm) : QPointF();
    };
    auto leader = [&painter, &style](const QRectF &from, const QRectF &to) {
        const QPointF a = from.center(), c = to.center();
        if (QLineF(a, c).length() < style.labelPx * 2.5)
            return;
        painter.save();
        painter.setPen(QPen(style.muted, style.lineWidth * 0.6, Qt::DashLine));
        painter.drawLine(a, c);
        painter.restore();
    };
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(viewport, style.background);
    const QRectF area = t.inverted().mapRect(viewport);
    const double pxPerMeter = t.m11() * 1000;
    const double step = niceStep(pxPerMeter) * 1000;
    // The grid, the centre line (front) or the setting line (side), and under the floor shaded.
    if (style.showGrid) {
        painter.setPen(QPen(style.grid, style.lineWidth));
        for (double x = std::floor(area.left() / step) * step; x <= area.right(); x += step)
            painter.drawLine(t.map(QPointF(x, area.top())), t.map(QPointF(x, area.bottom())));
        for (double y = std::floor(area.top() / step) * step; y <= area.bottom(); y += step)
            painter.drawLine(t.map(QPointF(area.left(), y)), t.map(QPointF(area.right(), y)));
        painter.setPen(QPen(style.muted, style.lineWidth, Qt::DashDotLine));
        painter.drawLine(t.map(QPointF(0, std::max(0.0, area.top()))), t.map(QPointF(0, area.bottom())));
    }
    const QPointF floorLeft = t.map(QPointF(area.left(), 0)), floorRight = t.map(QPointF(area.right(), 0));
    QColor under = style.muted;
    under.setAlphaF(0.12);
    painter.fillRect(QRectF(QPointF(viewport.left(), floorLeft.y()), viewport.bottomRight()).normalized(), under);
    // A section of the venue standing in the room, seen square on: under the rig.
    if (style.showUnderlay && style.underlayImage) {
        painter.save();
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.setTransform(style.underlayImageTransform, true);
        painter.drawImage(QPointF(0, 0), *style.underlayImage);
        painter.restore();
    } else if (style.showUnderlay) {
        paintStandingUnderlays(painter, plan, t, viewport, style, view);
    }
    painter.setPen(QPen(style.ink, style.lineWidth * 2));
    painter.drawLine(floorLeft, floorRight);
    QFont font = painter.font();
    font.setPixelSize(int(std::max(8.0, style.labelPx * 0.85)));
    painter.setFont(font);
    painter.setPen(style.muted);
    // Where the audience is, from the side; else the floor.
    if (view == QLatin1String("sideLeft"))
        painter.drawText(QRectF(viewport.right() - 124, floorLeft.y() + 2, 120, style.labelPx * 1.6), Qt::AlignRight | Qt::AlignTop,
                         Plan::tr("Audience →"));
    else
        painter.drawText(QRectF(viewport.left() + 4, floorLeft.y() + 2, 120, style.labelPx * 1.6), Qt::AlignLeft | Qt::AlignTop,
                         view == QLatin1String("side") ? Plan::tr("← Audience") : Plan::tr("Floor"));

    const double lw = style.lineWidth;
    if (rig) {
        painter.save();
        rig();
        painter.restore();
    }
    for (const ElevationItem &item : plan.elevation(view)) {
        const QColor own = item.color.isEmpty() ? style.ink : QColor(item.color);
        const QColor ink = item.selected && style.showSelection ? style.accent : item.conflict ? style.conflict : own;
        if (item.kind == QLatin1String("fixture")) {
            const QColor fill = item.selected ? tint(style.accent) : item.color.isEmpty() ? style.symbolFill : tint(own);
            if (!rig && !item.shapes.isEmpty()) {
                // As the top view draws it: its parts filled with a fine line
                // between the ink and the fill, its outline round all of them heavier.
                const QColor inner = QColor::fromRgbF(ink.redF() * 0.6 + fill.redF() * 0.4, ink.greenF() * 0.6 + fill.greenF() * 0.4,
                                                      ink.blueF() * 0.6 + fill.blueF() * 0.4, ink.alphaF());
                QPainterPath all;
                all.setFillRule(Qt::WindingFill);
                painter.setBrush(fill);
                painter.setPen(QPen(inner, lw * style.fixtureLine * 0.6));
                for (const QPolygonF &poly : item.shapes) {
                    const QPolygonF on = t.map(poly);
                    painter.drawPolygon(on);
                    all.addPolygon(on);
                    all.closeSubpath();
                }
                QPen bold(ink, lw * style.fixtureLine * (item.selected ? 2.2 : 1.6));
                bold.setJoinStyle(Qt::RoundJoin);
                painter.setPen(bold);
                painter.setBrush(Qt::NoBrush);
                painter.drawPath(!item.outline.isEmpty() ? t.map(item.outline) : item.shapes.size() > 1 ? all.simplified() : all);
            }
            // On the sheet, its patch under it when asked for.
            if (style.sheet && style.showPatch && !item.patch.isEmpty()) {
                const QRectF bounds = t.mapRect(item.bounds());
                QFont small = painter.font();
                small.setPixelSize(int(std::max(6.0, style.labelPx * 0.8 * item.patchSize)));
                painter.setFont(small);
                const QFontMetricsF m(small);
                const double w = m.horizontalAdvance(item.patch) + 4, h = m.height();
                const QRectF box = QRectF(bounds.center().x() - w / 2, bounds.bottom() + 2, w, h).translated(shift(item.patchOffset));
                if (!item.patchOffset.isNull())
                    leader(bounds, box);
                painter.setPen(style.ink);
                painter.drawText(box, Qt::AlignCenter, item.patch);
                record(item.uuid, "patch", box);
                painter.setFont(font);
            }
            if (!item.label.isEmpty() && style.showIds) {
                const QRectF bounds = t.mapRect(item.bounds());
                const double r = style.labelPx * 0.85 * (style.sheet ? item.idSize : 1);
                const QRectF bubble = QRectF(bounds.center().x() - r, bounds.top() - 2 * r - 3, 2 * r, 2 * r).translated(shift(item.idOffset));
                if (!item.idOffset.isNull())
                    leader(bounds, bubble);
                record(item.uuid, "id", bubble);
                painter.setPen(QPen(ink, lw));
                painter.setBrush(style.background);
                painter.drawEllipse(bubble);
                painter.setPen(style.ink);
                QFont idFont = font;
                idFont.setPixelSize(std::max(1, int(std::round(font.pixelSize() * (style.sheet ? item.idSize : 1)))));
                painter.setFont(idFont);
                painter.drawText(bubble, Qt::AlignCenter, item.label);
                painter.setFont(font);
            }
            continue;
        }
        if (rig) {
            // Drawn already: only its name over it.
            if (!item.label.isEmpty() || (style.showHeights && !item.heights.isEmpty())) {
                const QRectF b = t.mapRect(item.bounds());
                QFont nameFont = font;
                nameFont.setPixelSize(std::max(1, int(std::round(font.pixelSize() * item.idSize))));
                painter.setFont(nameFont);
                const QString text = labelWithHeights(item, style);
                const double w = QFontMetricsF(nameFont).horizontalAdvance(text) + 4, h = nameFont.pixelSize() * 1.6;
                const QRectF box = QRectF(b.left(), b.top() - style.labelPx * 1.8, w, h).translated(shift(item.idOffset));
                if (!item.idOffset.isNull())
                    leader(b, box);
                painter.setPen(style.ink);
                painter.drawText(box, Qt::AlignLeft | Qt::AlignBottom, text);
                painter.setFont(font);
                record(item.uuid, "name", box);
            }
            continue;
        }
        if (!item.tubes.isEmpty()) {
            // A truss: every tube white in a black outline, as the top view draws it.
            const double outline = style.lineWidth * style.structureLine * (item.selected ? 1.6 : 0.9);
            for (const ElevationItem::Tube &tube : item.tubes) {
                const QLineF l = t.map(tube.line);
                const double w = std::max(style.lineWidth, tube.diameter / 1000.0 * pxPerMeter);
                const Qt::PenCapStyle cap = l.length() < 0.5 ? Qt::RoundCap : Qt::FlatCap;
                painter.setPen(QPen(ink, w + 2 * outline, Qt::SolidLine, cap));
                painter.drawLine(l);
                painter.setPen(QPen(style.background, w, Qt::SolidLine, cap));
                painter.drawLine(l);
            }
            if (const QString text = labelWithHeights(item, style); !text.isEmpty()) {
                const QRectF b = t.mapRect(item.bounds());
                painter.setPen(style.ink);
                painter.drawText(QRectF(b.left(), b.top() - style.labelPx * 1.8, std::max(b.width(), 400.0), style.labelPx * 1.6),
                                 Qt::AlignLeft | Qt::AlignBottom, text);
            }
            continue;
        }
        QColor fill = item.kind == QLatin1String("pipe") ? style.background : style.muted;
        fill.setAlphaF(item.kind == QLatin1String("drape") ? 0.3 : item.kind == QLatin1String("box") ? 0.25 : 1);
        const double weight = item.kind == QLatin1String("pipe") ? style.structureLine : 1;
        painter.setPen(QPen(ink, lw * weight * (item.selected ? 2 : 1.2)));
        painter.setBrush(fill);
        for (const QPolygonF &poly : item.shapes)
            painter.drawPolygon(t.map(poly));
        // A drape's folds, straight down.
        if (item.kind == QLatin1String("drape")) {
            const QRectF b = t.mapRect(item.bounds());
            QColor fold = ink;
            fold.setAlphaF(0.35);
            painter.setPen(QPen(fold, lw * 0.6));
            for (double x = b.left() + 6; x < b.right() - 3; x += std::max(8.0, pxPerMeter * 0.4))
                painter.drawLine(QPointF(x, b.top() + 2), QPointF(x, b.bottom() - 2));
        }
        painter.setPen(QPen(ink, lw * weight * 0.7));
        for (const QLineF &l : item.lines)
            painter.drawLine(t.map(l));
        if (const QString text = labelWithHeights(item, style); !text.isEmpty()) {
            const QRectF b = t.mapRect(item.bounds());
            painter.setPen(style.ink);
            painter.drawText(QRectF(b.left(), b.top() - style.labelPx * 1.8, std::max(b.width(), 400.0), style.labelPx * 1.6),
                             Qt::AlignLeft | Qt::AlignBottom, text);
        }
    }
    // What was drawn in this view: its shapes, then its notes and dimensions over everything.
    for (const bool annotations : {false, true})
        for (const Tape &shape : plan.tapes()) {
            if (shape.view != view || shape.isAnnotation() != annotations || !plan.isVisible(shape))
                continue;
            const bool selected = style.showSelection && plan.isSelected(shape.uuid);
            const QColor color(plan.colorOf(shape));
            const QColor ink = selected ? style.accent : color.isValid() ? color : style.ink;
            if (shape.isNote())
                record(shape.uuid, "note", paintNote(painter, t, shape, ink, style));
            else if (shape.isDimension())
                record(shape.uuid, "dimension", paintDimension(painter, t, shape, ink, style));
            else
                paintShape(painter, t, shape, ink, style);
        }
    paintHanging(painter, plan, t, style, view);
    paintHoists(painter, plan, t, style, view);
    // Heights up the left edge, over the drawing: a ruler on a light band,
    // a tick each step with its height, smaller ones between.
    {
        painter.save();
        QFont rulerFont = painter.font();
        rulerFont.setPixelSize(int(std::max(9.0, style.labelPx * 1.0)));
        rulerFont.setBold(true);
        painter.setFont(rulerFont);
        const QLocale locale;
        const int decimals = step < 1000 ? 1 : 0;
        const QFontMetricsF fm(rulerFont);
        const double textW = fm.horizontalAdvance(locale.toString(std::max(std::abs(area.top()), std::abs(area.bottom())) / 1000.0, 'f', decimals)
                                                  + QStringLiteral(" m")) + 2;
        const double tick = style.labelPx * 0.7;
        const double left = viewport.left();
        const double edge = left + 4 + textW + 4 + tick; // the ruler's line
        const double floorY = std::min(floorLeft.y(), viewport.bottom());
        QColor band = style.background;
        band.setAlphaF(0.82);
        painter.fillRect(QRectF(left, viewport.top(), edge - left, floorY - viewport.top()), band);
        painter.setPen(QPen(style.ink, style.lineWidth * 1.4));
        painter.drawLine(QPointF(edge, viewport.top()), QPointF(edge, floorY));
        // Smaller ticks: five or two to a step, when there is room.
        const double stepPx = step * t.m11();
        const int parts = stepPx >= 60 ? 5 : stepPx >= 24 ? 2 : 1;
        painter.setPen(QPen(style.ink, style.lineWidth));
        for (double z = std::max(0.0, std::floor(area.top() / step) * step); z <= area.bottom(); z += step / parts) {
            const double y = t.map(QPointF(area.left(), z)).y();
            if (y > floorY + 0.5 || y < viewport.top())
                continue;
            painter.drawLine(QPointF(edge - tick * 0.45, y), QPointF(edge, y));
        }
        painter.setPen(QPen(style.ink, style.lineWidth * 1.4));
        for (double z = std::max(0.0, std::ceil(area.top() / step) * step); z <= area.bottom(); z += step) {
            const double y = t.map(QPointF(area.left(), z)).y();
            if (y > floorY + 0.5 || y < viewport.top())
                continue;
            painter.drawLine(QPointF(edge - tick, y), QPointF(edge, y));
            // Clear of the view's name in its corner, and the floor's own label.
            if (z <= 0 || y < viewport.top() + style.labelPx * 3)
                continue;
            painter.drawText(QRectF(left + 4, y - style.labelPx, textW, style.labelPx * 2), Qt::AlignRight | Qt::AlignVCenter,
                             locale.toString(z / 1000.0, 'f', decimals) + QStringLiteral(" m"));
        }
        painter.restore();
    }
    // Which way is which, in the bottom corners (the heights run up the left edge).
    if (style.showDirections) {
        const bool front = view == QLatin1String("front"), back = view == QLatin1String("back");
        const bool fromRight = view == QLatin1String("side");
        const QString left = front ? Plan::tr("Stage right") : back ? Plan::tr("Stage left")
                           : fromRight ? Plan::tr("Downstage") : Plan::tr("Upstage");
        const QString right = front ? Plan::tr("Stage left") : back ? Plan::tr("Stage right")
                            : fromRight ? Plan::tr("Upstage") : Plan::tr("Downstage");
        painter.save();
        QFont font = painter.font();
        font.setPixelSize(int(std::max(8.0, style.labelPx * 0.95)));
        font.setBold(true);
        font.setCapitalization(QFont::AllUppercase);
        font.setLetterSpacing(QFont::PercentageSpacing, 112);
        painter.setFont(font);
        painter.setPen(style.muted);
        const double m = style.labelPx * 0.5;
        const QRectF corner = viewport.adjusted(m, m, -m, -m);
        painter.drawText(corner, Qt::AlignLeft | Qt::AlignBottom, left);
        painter.drawText(corner, Qt::AlignRight | Qt::AlignBottom, right);
        painter.restore();
    }
    painter.restore();
}

} // namespace PlanRenderer
