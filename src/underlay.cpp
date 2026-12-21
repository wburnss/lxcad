// The CAD drawings laid under the plan: a venue's DWG or DXF, its lines the
// magnet holds on, and its closed outlines made into volumes.
#include "plan.h"

#include <QCryptographicHash>
#include <QFileInfo>
#include <QUuid>
#include <QtMath>

#include <algorithm>
#include <cmath>

#include "cad.h"

namespace {
QString newId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }

double polygonArea(const QPolygonF &p) {
    double s = 0;
    for (qsizetype i = 0; i < p.size(); ++i)
        s += p[i].x() * p[(i + 1) % p.size()].y() - p[(i + 1) % p.size()].x() * p[i].y();
    return std::abs(s / 2);
}

double distanceToPolyline(const QPointF &p, const QPolygonF &poly, bool closed) {
    double best = 1e300;
    const qsizetype n = poly.size();
    for (qsizetype i = 0; i + (closed ? 0 : 1) < n; ++i) {
        const QPointF a = poly[i], b = poly[(i + 1) % n];
        const QPointF d = b - a;
        const double len2 = d.x() * d.x() + d.y() * d.y();
        const double t = len2 > 0 ? std::clamp(((p.x() - a.x()) * d.x() + (p.y() - a.y()) * d.y()) / len2, 0.0, 1.0) : 0;
        best = std::min(best, QLineF(p, a + d * t).length());
    }
    return best;
}

// A path closed in all but name: its last point back on its first.
bool isClosed(const CadDrawing::Path &path) {
    return path.closed || (path.points.size() > 3 && QLineF(path.points.first(), path.points.last()).length() < 1e-6);
}
} // namespace

QTransform Underlay::transform() const {
    QTransform t;
    t.translate(offset.x(), offset.y());
    t.rotate(rotation);
    t.scale(unitMm, unitMm);
    return t;
}

QVector3D Underlay::roomPoint(const QPointF &q) const {
    const double a = qDegreesToRadians(rotation);
    const double along = (q.x() - base.x()) * unitMm;
    return QVector3D(float(offset.x() + std::cos(a) * along), float(offset.y() + std::sin(a) * along), float((q.y() - base.y()) * unitMm));
}

bool Underlay::viewTransform(const QString &view, QTransform *t) const {
    const Plan::ViewAxes axes = Plan::viewAxes(view);
    const double a = qDegreesToRadians(rotation);
    const QVector3D dir(float(std::cos(a)), float(std::sin(a)), 0);
    // Seen more than 75° off square: a line, not a drawing.
    if (std::abs(QVector3D::dotProduct(dir, axes.right)) < 0.26)
        return false;
    // (u, v) = (x, y) · m + d, affine in the drawing's own coordinates.
    const QVector3D o(float(offset.x()), float(offset.y()), 0);
    const double m11 = unitMm * QVector3D::dotProduct(axes.right, dir), m21 = unitMm * axes.right.z();
    const double m12 = unitMm * QVector3D::dotProduct(axes.up, dir), m22 = unitMm * axes.up.z();
    const double dx = QVector3D::dotProduct(axes.right, o) - m11 * base.x() - m21 * base.y();
    const double dy = QVector3D::dotProduct(axes.up, o) - m12 * base.x() - m22 * base.y();
    *t = QTransform(m11, m12, m21, m22, dx, dy);
    return true;
}

QByteArray Underlay::key() const {
    return data.toLatin1() + QByteArray::number(offset.x()) + ',' + QByteArray::number(offset.y()) + ','
           + QByteArray::number(rotation) + ',' + QByteArray::number(unitMm) + ',' + (ownColors ? "c" : "g") + ','
           + (standing ? "s" + QByteArray::number(base.x()) + ',' + QByteArray::number(base.y()) : QByteArray("f")) + ','
           + hiddenLayers.join(QLatin1Char('|')).toUtf8() + ';';
}

const Underlay *Plan::underlay(const QString &uuid) const {
    for (const Underlay &u : m_underlays)
        if (u.uuid == uuid)
            return &u;
    return nullptr;
}

std::shared_ptr<const CadDrawing> Plan::underlayDrawing(const QString &data) const {
    auto it = m_underlayDrawings.constFind(data);
    if (it != m_underlayDrawings.cend())
        return *it;
    auto drawing = std::make_shared<CadDrawing>();
    if (!m_underlayData.contains(data) || !CadDrawing::unpack(m_underlayData.value(data), drawing.get()))
        return nullptr;
    m_underlayDrawings.insert(data, drawing);
    return drawing;
}

QVariantList Plan::drawings() const {
    QVariantList out;
    for (const Underlay &u : m_underlays)
        out.append(QVariantMap{{QStringLiteral("uuid"), u.uuid}, {QStringLiteral("name"), u.name}, {QStringLiteral("visible"), u.visible},
                               {QStringLiteral("standing"), u.standing}});
    return out;
}

QString Plan::importDrawing(const QString &path) {
    CadDrawing drawing;
    QString error;
    const bool read = Cad::readFile(path, &drawing, &error);
    return layDrawing(path, drawing, read, error);
}

QString Plan::layDrawing(const QString &path, const CadDrawing &drawing, bool read, const QString &error) {
    const QFileInfo info(path);
    if (!read) {
        if (error == QLatin1String("no converter"))
            fail(tr("To open a DWG, install the ODA File Converter or LibreDWG (dwg2dxf), or save the drawing as a DXF"));
        else if (error == QLatin1String("encrypted"))
            fail(tr("%1 is protected: open it once in a PDF reader and print it to a new PDF").arg(info.fileName()));
        else if (error == QLatin1String("scanned"))
            fail(tr("%1 holds only pictures, not lines: it is a scan, there is nothing to pick in it").arg(info.fileName()));
        else if (error == QLatin1String("nothing drawn"))
            fail(tr("Nothing is drawn on the first page of %1").arg(info.fileName()));
        else if (error == QLatin1String("binary DXF"))
            fail(tr("%1 is a binary DXF: save it again as an ASCII DXF").arg(info.fileName()));
        else
            fail(tr("Could not read %1: %2").arg(info.fileName(), error));
        return {};
    }
    const QString uuid = addUnderlay(drawing, info.completeBaseName(), true);
    const Underlay *u = underlay(uuid);
    const double width = drawing.bounds.width() * u->unitMm / 1000, height = drawing.bounds.height() * u->unitMm / 1000;
    emit notice(tr("Laid %1 under the plan: %2 × %3 m").arg(info.fileName(), QLocale().toString(width, 'f', 1),
                                                           QLocale().toString(height, 'f', 1)));
    emit drawingLaid(uuid);
    return uuid;
}

QString Plan::addUnderlay(const CadDrawing &drawing, const QString &name, bool centreIfFar) {
    const QByteArray packed = drawing.pack();
    const QString id = QString::fromLatin1(QCryptographicHash::hash(packed, QCryptographicHash::Sha1).toHex().left(16));
    m_underlayData.insert(id, packed);
    checkpoint();
    Underlay u;
    u.uuid = newId();
    u.name = name;
    u.data = id;
    u.unitMm = drawing.unitMm > 0 ? drawing.unitMm : drawing.guessedUnitMm();
    // A PDF: at 1:100 until its scale is given (a venue printed on A4 to A3 is near that).
    if (drawing.paperMm > 0)
        u.unitMm = drawing.paperMm * 100;
    // A file that says millimetres but would then be a venue a hand wide was
    // drawn in other units (a section drawn in metres, say): the guess wins.
    const double across = std::max(drawing.bounds.width(), drawing.bounds.height());
    if (drawing.unitMm > 0 && across * drawing.unitMm < 2000 && drawing.guessedUnitMm() > drawing.unitMm)
        u.unitMm = drawing.guessedUnitMm();
    // What the file has turned off stays off.
    for (const CadDrawing::Layer &l : drawing.layers)
        if (l.off)
            u.hiddenLayers.append(l.name);
    // Its own 0 well outside what it draws: its middle on the plan's 0 instead.
    const QRectF b = drawing.bounds;
    const double margin = std::max(b.width(), b.height()) * 0.25;
    if (centreIfFar && b.isValid() && !b.adjusted(-margin, -margin, margin, margin).contains(QPointF(0, 0)))
        u.offset = -u.transform().map(b.center());
    m_underlays.append(u);
    commit();
    return u.uuid;
}

void Plan::setUnderlay(const QString &uuid, const QString &key, const QVariant &value) {
    auto it = std::find_if(m_underlays.begin(), m_underlays.end(), [&](const Underlay &u) { return u.uuid == uuid; });
    if (it == m_underlays.end())
        return;
    Underlay u = *it;
    if (key == QLatin1String("name"))
        u.name = value.toString().trimmed().isEmpty() ? u.name : value.toString().trimmed();
    else if (key == QLatin1String("visible"))
        u.visible = value.toBool();
    else if (key == QLatin1String("ownColors"))
        u.ownColors = value.toBool();
    else if (key == QLatin1String("unitMm") && value.toDouble() > 0)
        u.unitMm = value.toDouble();
    else if (key == QLatin1String("scale") && value.toDouble() > 0) {
        // A PDF's 1:n, around its middle so it stays where it is looked at.
        const auto drawing = underlayDrawing(u.data);
        if (!drawing || drawing->paperMm <= 0)
            return;
        const QPointF middle = u.transform().map(drawing->bounds.center());
        u.unitMm = drawing->paperMm * value.toDouble();
        u.offset += middle - u.transform().map(drawing->bounds.center());
    }
    else if (key == QLatin1String("x"))
        u.offset.setX(value.toDouble());
    else if (key == QLatin1String("y"))
        u.offset.setY(value.toDouble());
    else if (key == QLatin1String("rotation"))
        u.rotation = std::fmod(value.toDouble(), 360.0);
    else
        return;
    if (u.name == it->name && u.visible == it->visible && u.ownColors == it->ownColors && u.unitMm == it->unitMm
        && u.offset == it->offset && u.rotation == it->rotation)
        return;
    checkpoint();
    *it = u;
    commit();
}

QVariantMap Plan::underlayInfo(const QString &uuid, int) const {
    const Underlay *u = underlay(uuid);
    if (!u)
        return {};
    const auto drawing = underlayDrawing(u->data);
    QVariantMap info{{QStringLiteral("uuid"), u->uuid}, {QStringLiteral("name"), u->name}, {QStringLiteral("unitMm"), u->unitMm},
                     {QStringLiteral("x"), u->offset.x()}, {QStringLiteral("y"), u->offset.y()},
                     {QStringLiteral("rotation"), u->rotation}, {QStringLiteral("visible"), u->visible},
                     {QStringLiteral("ownColors"), u->ownColors}, {QStringLiteral("standing"), u->standing}};
    if (drawing) {
        info.insert(QStringLiteral("fileUnitMm"), drawing->unitMm);
        info.insert(QStringLiteral("paths"), int(drawing->paths.size()));
        info.insert(QStringLiteral("texts"), int(drawing->texts.size()));
        info.insert(QStringLiteral("width"), drawing->bounds.width() * u->unitMm);
        info.insert(QStringLiteral("height"), drawing->bounds.height() * u->unitMm);
        info.insert(QStringLiteral("skipped"), drawing->skipped);
        info.insert(QStringLiteral("paperMm"), drawing->paperMm);
        if (drawing->paperMm > 0)
            info.insert(QStringLiteral("scale"), u->unitMm / drawing->paperMm);
    }
    return info;
}

QVariantList Plan::underlayLayers(const QString &uuid, int) const {
    const Underlay *u = underlay(uuid);
    const auto drawing = u ? underlayDrawing(u->data) : nullptr;
    if (!drawing)
        return {};
    QList<int> counts(drawing->layers.size(), 0);
    for (const CadDrawing::Path &p : drawing->paths)
        ++counts[p.layer];
    for (const CadDrawing::Text &t : drawing->texts)
        ++counts[t.layer];
    QVariantList out;
    for (qsizetype i = 0; i < drawing->layers.size(); ++i) {
        const CadDrawing::Layer &l = drawing->layers[i];
        out.append(QVariantMap{{QStringLiteral("name"), l.name}, {QStringLiteral("color"), QColor(l.color).name()},
                               {QStringLiteral("visible"), !u->hiddenLayers.contains(l.name)},
                               {QStringLiteral("count"), counts[i]}});
    }
    return out;
}

void Plan::setUnderlayLayer(const QString &uuid, const QString &layer, bool visible) {
    auto it = std::find_if(m_underlays.begin(), m_underlays.end(), [&](const Underlay &u) { return u.uuid == uuid; });
    if (it == m_underlays.end() || it->hiddenLayers.contains(layer) != visible)
        return;
    checkpoint();
    if (visible)
        it->hiddenLayers.removeAll(layer);
    else
        it->hiddenLayers.append(layer);
    commit();
}

void Plan::setUnderlayLayers(const QString &uuid, bool visible) {
    auto it = std::find_if(m_underlays.begin(), m_underlays.end(), [&](const Underlay &u) { return u.uuid == uuid; });
    if (it == m_underlays.end())
        return;
    const auto drawing = underlayDrawing(it->data);
    QStringList hidden;
    if (!visible && drawing)
        for (const CadDrawing::Layer &l : drawing->layers)
            hidden.append(l.name);
    if (hidden == it->hiddenLayers)
        return;
    checkpoint();
    it->hiddenLayers = hidden;
    commit();
}

void Plan::removeUnderlay(const QString &uuid) {
    auto it = std::find_if(m_underlays.begin(), m_underlays.end(), [&](const Underlay &u) { return u.uuid == uuid; });
    if (it == m_underlays.end())
        return;
    checkpoint();
    m_underlays.erase(it);
    commit();
}

void Plan::setUnderlayZero(const QString &uuid, double x, double y) {
    auto it = std::find_if(m_underlays.begin(), m_underlays.end(), [&](const Underlay &u) { return u.uuid == uuid; });
    if (it == m_underlays.end() || (std::abs(x) < 0.5 && std::abs(y) < 0.5))
        return;
    checkpoint();
    it->offset -= QPointF(x, y);
    commit();
}

void Plan::standUnderlay(const QString &uuid, double px, double py, double ax, double ay, double bx, double by) {
    auto it = std::find_if(m_underlays.begin(), m_underlays.end(), [&](const Underlay &u) { return u.uuid == uuid; });
    if (it == m_underlays.end() || QLineF(ax, ay, bx, by).length() < 1)
        return;
    bool invertible = false;
    const QTransform back = it->transform().inverted(&invertible);
    if (!invertible)
        return;
    checkpoint();
    it->base = back.map(QPointF(px, py));
    it->offset = QPointF(ax, ay);
    it->rotation = qRadiansToDegrees(std::atan2(by - ay, bx - ax));
    it->standing = true;
    commit();
}

void Plan::layUnderlayFlat(const QString &uuid) {
    auto it = std::find_if(m_underlays.begin(), m_underlays.end(), [&](const Underlay &u) { return u.uuid == uuid; });
    if (it == m_underlays.end() || !it->standing)
        return;
    checkpoint();
    // Its base point stays where it stood, the drawing laid along the same line.
    const QPointF base = it->base;
    it->standing = false;
    it->base = QPointF();
    it->offset -= it->transform().map(base) - it->offset;
    commit();
}

QVariantMap Plan::underlayPoint(const QString &which, double x, double y, double tolerance) const {
    // "-uuid": any drawing laid flat but that one; else that one alone.
    const bool except = which.startsWith(QLatin1Char('-'));
    const QString uuid = except ? which.mid(1) : which;
    double best = tolerance;
    QPointF found;
    bool any = false;
    for (const Underlay &u : m_underlays) {
        if ((u.uuid == uuid) == except || u.standing || !u.visible)
            continue;
        const auto drawing = underlayDrawing(u.data);
        bool invertible = false;
        const QTransform t = u.transform(), back = t.inverted(&invertible);
        if (!drawing || !invertible)
            continue;
        const QPointF q = back.map(QPointF(x, y));
        const double tol = best / std::max(1e-9, u.unitMm);
        for (const CadDrawing::Path &path : drawing->paths) {
            if (!path.bounds.adjusted(-tol, -tol, tol, tol).contains(q) || u.hiddenLayers.contains(drawing->layers.value(path.layer).name))
                continue;
            for (const QPointF &r : path.points)
                if (const double d = QLineF(q, r).length() * u.unitMm; d <= best) {
                    best = d;
                    found = t.map(r);
                    any = true;
                }
        }
    }
    if (!any)
        return {};
    return {{QStringLiteral("x"), found.x()}, {QStringLiteral("y"), found.y()}};
}

bool Plan::sectionSnap(const QString &view, const QPointF &p, double tolerance, QPointF *to, double *distance) const {
    QByteArray key;
    for (const Underlay &u : m_underlays)
        if (u.visible && u.standing)
            key += u.key();
    if (key.isEmpty())
        return false;
    QList<QPointF> &points = m_sectionPoints[view];
    if (m_sectionPointsFor.value(view) != key) {
        m_sectionPointsFor.insert(view, key);
        points.clear();
        for (const Underlay &u : m_underlays) {
            QTransform t;
            const auto drawing = u.visible && u.standing ? underlayDrawing(u.data) : nullptr;
            if (!drawing || !u.viewTransform(view, &t))
                continue;
            for (const CadDrawing::Path &path : drawing->paths) {
                if (u.hiddenLayers.contains(drawing->layers.value(path.layer).name))
                    continue;
                const qsizetype n = path.points.size();
                if (n > 12 && !isClosed(path)) {
                    points << t.map(path.points.first()) << t.map(path.points[n / 2]) << t.map(path.points.last());
                    continue;
                }
                for (const QPointF &q : path.points)
                    points.append(t.map(q));
            }
        }
        std::sort(points.begin(), points.end(), [](const QPointF &a, const QPointF &b) { return a.x() < b.x(); });
    }
    auto lo = std::lower_bound(points.cbegin(), points.cend(), p.x() - tolerance, [](const QPointF &a, double x) { return a.x() < x; });
    double best = tolerance;
    bool found = false;
    for (auto it = lo; it != points.cend() && it->x() <= p.x() + tolerance; ++it)
        if (const double d = QLineF(p, *it).length(); d <= best) {
            best = d;
            *to = *it;
            found = true;
        }
    if (found && distance)
        *distance = best;
    return found;
}

bool Plan::hasStandingDrawing(int) const {
    return std::any_of(m_underlays.cbegin(), m_underlays.cend(), [](const Underlay &u) { return u.standing && u.visible; });
}

// ---------------------------------------------------------------- the magnet

bool Plan::underlaySnap(const QPointF &p, double tolerance, QPointF *to, double *distance) const {
    // Its points where they are on the plan, sorted across: built again only when a drawing moves.
    QByteArray key;
    for (const Underlay &u : m_underlays)
        if (u.visible && !u.standing)
            key += u.key();
    if (key != m_underlayPointsFor) {
        m_underlayPointsFor = key;
        m_underlayPoints.clear();
        for (const Underlay &u : m_underlays) {
            const auto drawing = u.visible && !u.standing ? underlayDrawing(u.data) : nullptr;
            if (!drawing)
                continue;
            const QTransform t = u.transform();
            QList<bool> shown(drawing->layers.size());
            for (qsizetype i = 0; i < drawing->layers.size(); ++i)
                shown[i] = !u.hiddenLayers.contains(drawing->layers[i].name);
            for (const CadDrawing::Path &path : drawing->paths) {
                if (!shown.value(path.layer))
                    continue;
                // A long arc's many points: its ends only, and its middle.
                const qsizetype n = path.points.size();
                if (n > 12 && !isClosed(path)) {
                    m_underlayPoints << t.map(path.points.first()) << t.map(path.points[n / 2]) << t.map(path.points.last());
                    continue;
                }
                for (const QPointF &q : path.points)
                    m_underlayPoints.append(t.map(q));
            }
        }
        std::sort(m_underlayPoints.begin(), m_underlayPoints.end(), [](const QPointF &a, const QPointF &b) { return a.x() < b.x(); });
    }
    auto lo = std::lower_bound(m_underlayPoints.cbegin(), m_underlayPoints.cend(), p.x() - tolerance,
                               [](const QPointF &a, double x) { return a.x() < x; });
    double best = tolerance;
    bool found = false;
    for (auto it = lo; it != m_underlayPoints.cend() && it->x() <= p.x() + tolerance; ++it) {
        const double d = QLineF(p, *it).length();
        if (d <= best) {
            best = d;
            *to = *it;
            found = true;
        }
    }
    if (found && distance)
        *distance = best;
    return found;
}

// ---------------------------------------------------------------- volumes

QPolygonF Plan::underlayOutlineAt(const QPointF &p, double tolerance) const {
    QPolygonF inside, near;
    double insideArea = 1e300, nearDistance = tolerance;
    for (const Underlay &u : m_underlays) {
        const auto drawing = u.visible && !u.standing ? underlayDrawing(u.data) : nullptr;
        if (!drawing)
            continue;
        const QTransform t = u.transform();
        bool invertible = false;
        const QTransform back = t.inverted(&invertible);
        if (!invertible)
            continue;
        const QPointF q = back.map(p);
        const double tol = tolerance / std::max(1e-9, u.unitMm);
        for (const CadDrawing::Path &path : drawing->paths) {
            if (!isClosed(path) || path.points.size() < 3 || u.hiddenLayers.contains(drawing->layers.value(path.layer).name))
                continue;
            if (!path.bounds.adjusted(-tol, -tol, tol, tol).contains(q))
                continue;
            if (path.points.containsPoint(q, Qt::OddEvenFill)) {
                const double area = polygonArea(path.points) * u.unitMm * u.unitMm;
                if (area < insideArea && area > 1) {
                    insideArea = area;
                    inside = t.map(path.points);
                }
            } else if (const double d = distanceToPolyline(q, path.points, true) * u.unitMm; d <= nearDistance) {
                nearDistance = d;
                near = t.map(path.points);
            }
        }
    }
    // Its line under the pointer comes before what the pointer is inside.
    QPolygonF out = !near.isEmpty() ? near : inside;
    if (out.size() > 1 && out.first() == out.last())
        out.removeLast();
    return out;
}

QVariantList Plan::outlineAt(double x, double y, double tolerance) const {
    QVariantList out;
    for (const QPointF &q : underlayOutlineAt(QPointF(x, y), tolerance))
        out.append(q);
    return out;
}

QString Plan::extrudeOutlineAt(double x, double y, double tolerance, double tall, bool stage, double base) {
    QVariantList points;
    for (const QPointF &q : underlayOutlineAt(QPointF(x, y), tolerance))
        points.append(q);
    return extrudeOutline(points, tall, stage, base);
}

QString Plan::extrudeOutline(const QVariantList &list, double tall, bool stage, double base, const QString &role) {
    QPolygonF outline;
    for (const QVariant &v : list)
        outline.append(v.toPointF());
    if (outline.size() > 1 && outline.first() == outline.last())
        outline.removeLast();
    // Points along a straight side are left out: fewer faces, same block.
    QPolygonF corners;
    for (qsizetype i = 0; i < outline.size(); ++i) {
        const QPointF a = outline[(i + outline.size() - 1) % outline.size()], b = outline[i], c = outline[(i + 1) % outline.size()];
        const double cross = (b.x() - a.x()) * (c.y() - b.y()) - (b.y() - a.y()) * (c.x() - b.x());
        if (QLineF(a, b).length() < 0.5 || std::abs(cross) > 1e-6 * QLineF(a, b).length() * QLineF(b, c).length())
            corners.append(b);
    }
    if (corners.size() < 3)
        return {};
    checkpoint();
    Tape t;
    t.uuid = newId();
    t.kind = QStringLiteral("box");
    t.layer = currentLayer();
    t.tall = std::max(10.0, tall);
    t.base = base;
    t.stage = stage;
    if (Tape::knownRole(role))
        t.role = role;
    t.setOutline(corners);
    // A rectangle stays one: plain, as one drawn by hand.
    if (corners.size() == 4) {
        const QRectF r = corners.boundingRect();
        bool square = true;
        for (const QPointF &c : std::as_const(corners))
            square = square && (std::abs(c.x() - r.left()) < 0.5 || std::abs(c.x() - r.right()) < 0.5)
                     && (std::abs(c.y() - r.top()) < 0.5 || std::abs(c.y() - r.bottom()) < 0.5);
        if (square)
            t.points.clear();
    }
    m_tapes.append(t);
    m_selection = {t.uuid};
    emit selectionChanged();
    commit();
    return t.uuid;
}

QList<QPair<QVector3D, QVector3D>> Plan::underlayLines() const {
    QList<QPair<QVector3D, QVector3D>> out;
    for (const Underlay &u : m_underlays) {
        const auto drawing = u.visible ? underlayDrawing(u.data) : nullptr;
        if (!drawing)
            continue;
        const QTransform t = u.transform();
        // Flat on the floor, 2 mm over it; a section where it stands.
        auto place = [&](const QPointF &q) {
            if (u.standing)
                return u.roomPoint(q);
            const QPointF p = t.map(q);
            return QVector3D(float(p.x()), float(p.y()), 2.0f);
        };
        for (const CadDrawing::Path &path : drawing->paths) {
            if (u.hiddenLayers.contains(drawing->layers.value(path.layer).name) || path.points.size() < 2)
                continue;
            QVector3D last = place(path.points.first());
            const QVector3D first = last;
            for (qsizetype i = 1; i < path.points.size(); ++i) {
                const QVector3D next = place(path.points[i]);
                out.append({last, next});
                last = next;
            }
            if (path.closed && path.points.size() > 2)
                out.append({last, first});
        }
    }
    return out;
}

// ---------------------------------------------------------------- scale and pipes

namespace {

// A straight line of a drawing, in its units: a line, a polyline in line, or
// an outline thin enough to be one (a pipe drawn as a long narrow box).
struct Run {
    QPointF a, b;
    int layer = 0;
    double length() const { return QLineF(a, b).length(); }
};

bool straightOf(const CadDrawing::Path &path, double thick, Run *out) {
    const QPolygonF &pts = path.points;
    if (pts.size() < 2)
        return false;
    auto farthest = [&](const QPointF &from) {
        QPointF best = from;
        double d = -1;
        for (const QPointF &p : pts)
            if (const double l = QLineF(from, p).length(); l > d) {
                d = l;
                best = p;
            }
        return best;
    };
    const QPointF b = farthest(pts.first()), a = farthest(b);
    const double len = QLineF(a, b).length();
    if (len <= 0)
        return false;
    const QPointF dir = (b - a) / len, normal(-dir.y(), dir.x());
    double lo = 0, hi = 0, sideLo = 0, sideHi = 0;
    for (const QPointF &p : pts) {
        const double along = QPointF::dotProduct(p - a, dir), side = QPointF::dotProduct(p - a, normal);
        lo = std::min(lo, along);
        hi = std::max(hi, along);
        sideLo = std::min(sideLo, side);
        sideHi = std::max(sideHi, side);
    }
    if (sideHi - sideLo > thick)
        return false;
    // On the middle of its thickness: a narrow box's axis.
    const QPointF mid = a + normal * ((sideLo + sideHi) / 2);
    out->a = mid + dir * lo;
    out->b = mid + dir * hi;
    out->layer = path.layer;
    return true;
}

// Joins the runs in line with each other: a pipe drawn in pieces, or twice over.
QList<Run> joined(QList<Run> runs, double offLine, double gap) {
    const double parallel = std::sin(qDegreesToRadians(1.0));
    bool changed = true;
    while (changed) {
        changed = false;
        for (qsizetype i = 0; i < runs.size() && !changed; ++i) {
            const double li = runs[i].length();
            if (li <= 0)
                continue;
            const QPointF dir = (runs[i].b - runs[i].a) / li, normal(-dir.y(), dir.x());
            for (qsizetype j = i + 1; j < runs.size(); ++j) {
                const Run &r = runs[j];
                const double lj = r.length();
                if (r.layer != runs[i].layer || lj <= 0)
                    continue;
                const QPointF dj = (r.b - r.a) / lj;
                if (std::abs(dir.x() * dj.y() - dir.y() * dj.x()) > parallel)
                    continue;
                const double sideA = QPointF::dotProduct(r.a - runs[i].a, normal), sideB = QPointF::dotProduct(r.b - runs[i].a, normal);
                if (std::abs(sideA) > offLine || std::abs(sideB) > offLine)
                    continue;
                const double a0 = 0, a1 = li;
                const double b0 = std::min(QPointF::dotProduct(r.a - runs[i].a, dir), QPointF::dotProduct(r.b - runs[i].a, dir));
                const double b1 = std::max(QPointF::dotProduct(r.a - runs[i].a, dir), QPointF::dotProduct(r.b - runs[i].a, dir));
                if (b0 > a1 + gap || b1 < a0 - gap)
                    continue;
                // On the longer one's line, from end to end of both.
                const double side = li >= lj ? 0 : (sideA + sideB) / 2;
                const QPointF base = runs[i].a + normal * side;
                runs[i].a = base + dir * std::min(a0, b0);
                runs[i].b = base + dir * std::max(a1, b1);
                runs.removeAt(j);
                changed = true;
                break;
            }
        }
    }
    return runs;
}

// The runs of a drawing's layer (or all its shown layers for -1), in its units, at least `shortest` long.
QList<Run> runsOf(const CadDrawing &drawing, const Underlay &u, int layer, double shortest) {
    QList<Run> runs;
    const double thick = 150 / std::max(1e-9, u.unitMm);
    for (const CadDrawing::Path &path : drawing.paths) {
        if (layer >= 0 ? path.layer != layer : u.hiddenLayers.contains(drawing.layers.value(path.layer).name))
            continue;
        if (std::max(path.bounds.width(), path.bounds.height()) * u.unitMm < shortest)
            continue;
        Run r;
        if (straightOf(path, thick, &r))
            runs.append(r);
    }
    return runs;
}

double toSegment(const QPointF &p, const QPointF &a, const QPointF &b) {
    const QPointF ab = b - a;
    const double len2 = QPointF::dotProduct(ab, ab);
    const double t = len2 > 0 ? std::clamp(QPointF::dotProduct(p - a, ab) / len2, 0.0, 1.0) : 0;
    return QLineF(p, a + ab * t).length();
}

} // namespace

void Plan::scaleUnderlay(const QString &uuid, double ax, double ay, double bx, double by, double realMm) {
    auto it = std::find_if(m_underlays.begin(), m_underlays.end(), [&](const Underlay &u) { return u.uuid == uuid; });
    const double measured = QLineF(ax, ay, bx, by).length();
    if (it == m_underlays.end() || it->standing || measured < 1 || realMm <= 0)
        return;
    bool invertible = false;
    const QPointF q = it->transform().inverted(&invertible).map(QPointF(ax, ay));
    if (!invertible)
        return;
    checkpoint();
    it->unitMm *= realMm / measured;
    // Point a stays where it was clicked.
    it->offset += QPointF(ax, ay) - it->transform().map(q);
    commit();
    emit notice(tr("The drawing is scaled: that length is now %1 m").arg(QLocale().toString(realMm / 1000, 'f', 2)));
}

int Plan::pipesFromUnderlay(const QString &uuid, const QString &layer, double minLength) {
    const Underlay *u = underlay(uuid);
    const auto drawing = u && !u->standing ? underlayDrawing(u->data) : nullptr;
    if (!drawing)
        return 0;
    int index = -1;
    for (qsizetype i = 0; i < drawing->layers.size(); ++i)
        if (drawing->layers[i].name == layer)
            index = int(i);
    if (index < 0)
        return 0;
    const double unit = std::max(1e-9, u->unitMm);
    // Pieces of a pipe can be short; glyphs and ticks are left out by the length at the end.
    QList<Run> runs = joined(runsOf(*drawing, *u, index, std::min(minLength, 200.0)), 60 / unit, 100 / unit);
    const QTransform t = u->transform();
    QList<QLineF> lines;
    for (const Run &r : std::as_const(runs)) {
        if (r.length() * unit < minLength)
            continue;
        QLineF line(t.map(r.a), t.map(r.b));
        // Left to right, bottom to top, as one draws them.
        if (line.p2().x() < line.p1().x() - 1 || (std::abs(line.dx()) <= 1 && line.p2().y() < line.p1().y()))
            line = QLineF(line.p2(), line.p1());
        bool there = false;
        for (const Pipe &p : std::as_const(m_pipes))
            there = there || (toSegment(line.p1(), p.a, p.b) < 150 && toSegment(line.p2(), p.a, p.b) < 150);
        if (!there)
            lines.append(line);
    }
    if (lines.isEmpty())
        return 0;
    // Numbered across first (bottom to top), then the ones running up and down, left to right.
    std::stable_sort(lines.begin(), lines.end(), [](const QLineF &a, const QLineF &b) {
        const bool acrossA = std::abs(a.dx()) >= std::abs(a.dy()), acrossB = std::abs(b.dx()) >= std::abs(b.dy());
        if (acrossA != acrossB)
            return acrossA;
        return acrossA ? a.center().y() < b.center().y() : a.center().x() < b.center().x();
    });
    checkpoint();
    m_selection.clear();
    for (const QLineF &line : std::as_const(lines)) {
        Pipe p;
        p.uuid = newId();
        p.a = line.p1();
        p.b = line.p2();
        p.height = 6000;
        p.name = tr("LX %1").arg(m_pipes.size() + 1);
        p.layer = m_currentLayer;
        m_pipes.append(p);
        m_selection.append(p.uuid);
    }
    emit selectionChanged();
    commit();
    return int(lines.size());
}

QVariantMap Plan::underlayLineAt(double x, double y, double tolerance) const {
    const QPointF at(x, y);
    double best = tolerance;
    QLineF found;
    for (const Underlay &u : m_underlays) {
        const auto drawing = u.visible && !u.standing ? underlayDrawing(u.data) : nullptr;
        bool invertible = false;
        const QTransform t = u.transform(), back = t.inverted(&invertible);
        if (!drawing || !invertible)
            continue;
        const double unit = std::max(1e-9, u.unitMm);
        const QPointF q = back.map(at);
        const double tol = best / unit;
        // The nearest straight line under the pointer, then the pieces in line with it on its layer.
        Run hit;
        bool any = false;
        for (const CadDrawing::Path &path : drawing->paths) {
            if (!path.bounds.adjusted(-tol, -tol, tol, tol).contains(q) || u.hiddenLayers.contains(drawing->layers.value(path.layer).name))
                continue;
            if (std::max(path.bounds.width(), path.bounds.height()) * unit < 300)
                continue;
            Run r;
            if (!straightOf(path, 150 / unit, &r))
                continue;
            if (const double d = toSegment(q, r.a, r.b) * unit; d <= best) {
                best = d;
                hit = r;
                any = true;
            }
        }
        if (!any)
            continue;
        QList<Run> runs = runsOf(*drawing, u, hit.layer, 200);
        runs.prepend(hit);
        runs = joined(runs, 60 / unit, 100 / unit);
        for (const Run &r : std::as_const(runs))
            if (toSegment(q, r.a, r.b) * unit <= best + 1) {
                found = QLineF(t.map(r.a), t.map(r.b));
                break;
            }
    }
    if (found.isNull())
        return {};
    if (found.p2().x() < found.p1().x() - 1 || (std::abs(found.dx()) <= 1 && found.p2().y() < found.p1().y()))
        found = QLineF(found.p2(), found.p1());
    return {{QStringLiteral("x1"), found.x1()}, {QStringLiteral("y1"), found.y1()},
            {QStringLiteral("x2"), found.x2()}, {QStringLiteral("y2"), found.y2()}};
}

QString Plan::pipeFromUnderlayAt(double x, double y, double tolerance) {
    const QVariantMap line = underlayLineAt(x, y, tolerance);
    if (line.isEmpty())
        return {};
    return addPipe(line.value(QStringLiteral("x1")).toDouble(), line.value(QStringLiteral("y1")).toDouble(),
                   line.value(QStringLiteral("x2")).toDouble(), line.value(QStringLiteral("y2")).toDouble());
}

// ---------------------------------------------------------------- walls, doors, drapes

namespace {

// The circle through three points: false when they are in line.
bool circleThrough(const QPointF &a, const QPointF &b, const QPointF &c, QPointF *centre, double *radius) {
    const double d = 2 * (a.x() * (b.y() - c.y()) + b.x() * (c.y() - a.y()) + c.x() * (a.y() - b.y()));
    if (std::abs(d) < 1e-12)
        return false;
    const double a2 = QPointF::dotProduct(a, a), b2 = QPointF::dotProduct(b, b), c2 = QPointF::dotProduct(c, c);
    *centre = QPointF((a2 * (b.y() - c.y()) + b2 * (c.y() - a.y()) + c2 * (a.y() - b.y())) / d,
                      (a2 * (c.x() - b.x()) + b2 * (a.x() - c.x()) + c2 * (b.x() - a.x())) / d);
    *radius = QLineF(*centre, a).length();
    return true;
}

// A path's length end to end along its longest way, when it runs one way
// (a wave, a zigzag: a drape as drawn): no wider across than a sixth of it.
bool runsAlong(const QPolygonF &pts, QLineF *out) {
    if (pts.size() < 2)
        return false;
    auto farthest = [&](const QPointF &from) {
        QPointF best = from;
        double d = -1;
        for (const QPointF &p : pts)
            if (const double l = QLineF(from, p).length(); l > d) {
                d = l;
                best = p;
            }
        return best;
    };
    const QPointF b = farthest(pts.first()), a = farthest(b);
    const double len = QLineF(a, b).length();
    if (len <= 0)
        return false;
    const QPointF dir = (b - a) / len, normal(-dir.y(), dir.x());
    double lo = 0, hi = 0, sLo = 0, sHi = 0;
    for (const QPointF &p : pts) {
        lo = std::min(lo, QPointF::dotProduct(p - a, dir));
        hi = std::max(hi, QPointF::dotProduct(p - a, dir));
        sLo = std::min(sLo, QPointF::dotProduct(p - a, normal));
        sHi = std::max(sHi, QPointF::dotProduct(p - a, normal));
    }
    if (sHi - sLo > (hi - lo) / 6)
        return false;
    const QPointF mid = a + normal * ((sLo + sHi) / 2);
    *out = QLineF(mid + dir * lo, mid + dir * hi);
    return true;
}

QPointF rotated(const QPointF &p, const QPointF &around, double degrees) {
    const double r = qDegreesToRadians(degrees);
    const QPointF d = p - around;
    return around + QPointF(d.x() * std::cos(r) - d.y() * std::sin(r), d.x() * std::sin(r) + d.y() * std::cos(r));
}

QVariantList toList(const QPolygonF &p) {
    QVariantList out;
    for (const QPointF &q : p)
        out.append(q);
    return out;
}

} // namespace

namespace {

// What a path of a drawing laid under the plan can become: its points as
// laid, whether it is straight (and its whole run), a door, a drape.
QVariantMap elementOf(const QList<Tape> &tapes, const Underlay &underlay, const CadDrawing &drawingRef,
                      const CadDrawing::Path &pathRef, const QPointF &at) {
    const Underlay *u = &underlay;
    const CadDrawing *drawing = &drawingRef;
    const CadDrawing::Path *path = &pathRef;
    const QTransform t = u->transform();
    const double unit = std::max(1e-9, u->unitMm);
    const bool closed = isClosed(*path);
    QPolygonF points = t.map(path->points);
    if (closed && points.size() > 1 && points.first() == points.last())
        points.removeLast();
    QVariantMap out{{QStringLiteral("points"), toList(points)}, {QStringLiteral("closed"), closed}};
    // A straight line, or a narrow box: its run, pieces in line joined.
    Run hit;
    const bool straight = straightOf(*path, 150 / unit, &hit) && hit.length() * unit >= 100;
    out.insert(QStringLiteral("straight"), straight);
    if (straight) {
        QList<Run> runs = runsOf(*drawing, *u, path->layer, 200);
        runs.prepend(hit);
        runs = joined(runs, 60 / unit, 100 / unit);
        const QPointF q = t.inverted().map(at);
        Run whole = hit;
        double nearest = 1e300;
        for (const Run &r : std::as_const(runs))
            if (const double d = toSegment(q, r.a, r.b); d < nearest) {
                nearest = d;
                whole = r;
            }
        QLineF line(t.map(whole.a), t.map(whole.b));
        if (line.p2().x() < line.p1().x() - 1 || (std::abs(line.dx()) <= 1 && line.p2().y() < line.p1().y()))
            line = QLineF(line.p2(), line.p1());
        out.insert(QStringLiteral("x1"), line.x1());
        out.insert(QStringLiteral("y1"), line.y1());
        out.insert(QStringLiteral("x2"), line.x2());
        out.insert(QStringLiteral("y2"), line.y2());
        out.insert(QStringLiteral("door"), QVariantMap{{QStringLiteral("x1"), line.x1()}, {QStringLiteral("y1"), line.y1()},
                                                       {QStringLiteral("x2"), line.x2()}, {QStringLiteral("y2"), line.y2()},
                                                       {QStringLiteral("flip"), false}});
    } else if (!closed && points.size() >= 5) {
        // A door's swing: a quarter of a circle about its hinge.
        QPointF centre;
        double radius = 0;
        const QPointF p0 = points.first(), pm = points[points.size() / 2], p1 = points.last();
        bool round = circleThrough(p0, pm, p1, &centre, &radius) && radius >= 400 && radius <= 3000;
        for (const QPointF &p : std::as_const(points))
            round = round && std::abs(QLineF(centre, p).length() - radius) < radius * 0.08;
        const double span = round ? std::abs(QLineF(centre, p0).angleTo(QLineF(centre, p1))) : 0;
        const double sweep = span > 180 ? 360 - span : span;
        if (round && sweep > 60 && sweep < 120) {
            // The opening runs along the wall: the end in line with a wall
            // drawn through the hinge (running on behind it or past that end,
            // where a leaf drawn open stops at its own length), else the end
            // nearest a wall's line, else the last.
            QPointF along = p1, leaf = p0;
            bool drawn = false;
            for (const QPointF &end : {p0, p1}) {
                const QPointF dir = (end - centre) / radius;
                for (const CadDrawing::Path &other : drawing->paths) {
                    if (&other == path || u->hiddenLayers.contains(drawing->layers.value(other.layer).name))
                        continue;
                    Run r;
                    if (!straightOf(other, 50 / unit, &r) || r.length() * unit < 100)
                        continue;
                    const QLineF line(t.map(r.a), t.map(r.b));
                    const QPointF ld = (line.p2() - line.p1()) / std::max(1e-9, line.length());
                    if (std::abs(ld.x() * dir.y() - ld.y() * dir.x()) > std::sin(qDegreesToRadians(3.0)))
                        continue;
                    if (std::abs((line.x1() - centre.x()) * dir.y() - (line.y1() - centre.y()) * dir.x()) > 60)
                        continue;
                    const double s1 = QPointF::dotProduct(line.p1() - centre, dir), s2 = QPointF::dotProduct(line.p2() - centre, dir);
                    if (std::min(s1, s2) < -0.2 * radius || std::max(s1, s2) > 1.2 * radius) {
                        along = end;
                        leaf = end == p0 ? p1 : p0;
                        drawn = true;
                        break;
                    }
                }
                if (drawn)
                    break;
            }
            double wallBest = drawn ? -1 : 1e300;
            for (const Tape &w : tapes) {
                if (!w.isWall())
                    continue;
                const QPointF c = (w.a + w.b) / 2, dir = rotated(QPointF(1, 0), QPointF(), w.rotation);
                for (const QPointF &end : {p0, p1}) {
                    const double side = std::abs((end.x() - c.x()) * dir.y() - (end.y() - c.y()) * dir.x())
                                        + std::abs((centre.x() - c.x()) * dir.y() - (centre.y() - c.y()) * dir.x());
                    if (side < wallBest && side < w.size().height() + 400) {
                        wallBest = side;
                        along = end;
                        leaf = end == p0 ? p1 : p0;
                    }
                }
            }
            const QPointF d = along - centre, l = leaf - centre;
            const bool left = d.x() * l.y() - d.y() * l.x() > 0;
            out.insert(QStringLiteral("door"), QVariantMap{{QStringLiteral("x1"), centre.x()}, {QStringLiteral("y1"), centre.y()},
                                                           {QStringLiteral("x2"), along.x()}, {QStringLiteral("y2"), along.y()},
                                                           {QStringLiteral("flip"), !left}});
        }
    }
    // A drape as drawn: a line, a wave or a zigzag, end to end; a wave drawn
    // a hump at a time is followed from piece to piece, end near end (CAD
    // prints leave gaps between them), on its layer.
    QPolygonF chain = points;
    const bool hump = path->points.size() >= 3 && std::max(path->bounds.width(), path->bounds.height()) * unit <= 600;
    if (!closed && (!straight || hump)) {
        const double touch = 200 / unit;
        QList<const CadDrawing::Path *> left;
        for (const CadDrawing::Path &other : drawing->paths)
            // Humps: small curved pieces, not the lines and ticks around them.
            if (&other != path && other.layer == path->layer && !isClosed(other) && other.points.size() >= 3
                && std::max(other.bounds.width(), other.bounds.height()) * unit <= 600)
                left.append(&other);
        QPointF head = path->points.first(), tail = path->points.last();
        QPolygonF local = path->points;
        bool grew = true;
        while (grew && local.size() < 20000) {
            grew = false;
            for (qsizetype i = 0; i < left.size(); ++i) {
                const QPolygonF &o = left[i]->points;
                auto near = [&](const QPointF &a, const QPointF &b) { return QLineF(a, b).length() <= touch; };
                QPolygonF piece;
                bool atTail = true;
                if (near(o.first(), tail))
                    piece = o;
                else if (near(o.last(), tail))
                    piece = QPolygonF(QList<QPointF>(o.crbegin(), o.crend()));
                else if (near(o.last(), head)) {
                    piece = o;
                    atTail = false;
                } else if (near(o.first(), head)) {
                    piece = QPolygonF(QList<QPointF>(o.crbegin(), o.crend()));
                    atTail = false;
                } else
                    continue;
                if (atTail) {
                    local += piece;
                    tail = local.last();
                } else {
                    local = piece + local;
                    head = local.first();
                }
                left.removeAt(i);
                grew = true;
                break;
            }
        }
        chain = t.map(local);
    }
    QLineF along;
    // Strayed into what is near it (a word, a symbol): the piece alone.
    const bool chained = !closed && runsAlong(chain, &along);
    if (!closed && (chained || runsAlong(points, &along)) && along.length() >= 500) {
        if (along.p2().x() < along.p1().x() - 1 || (std::abs(along.dx()) <= 1 && along.p2().y() < along.p1().y()))
            along = QLineF(along.p2(), along.p1());
        out.insert(QStringLiteral("drape"), QVariantMap{{QStringLiteral("x1"), along.x1()}, {QStringLiteral("y1"), along.y1()},
                                                        {QStringLiteral("x2"), along.x2()}, {QStringLiteral("y2"), along.y2()}});
    }
    return out;
}

} // namespace

QVariantMap Plan::underlayElementAt(double x, double y, double tolerance) const {
    const QPointF at(x, y);
    double best = tolerance, insideArea = 1e300;
    const Underlay *nearU = nullptr, *insideU = nullptr;
    const CadDrawing::Path *nearPath = nullptr, *insidePath = nullptr;
    std::shared_ptr<const CadDrawing> nearDrawing, insideDrawing;
    for (const Underlay &u : m_underlays) {
        const auto drawing = u.visible && !u.standing ? underlayDrawing(u.data) : nullptr;
        bool invertible = false;
        const QTransform back = u.transform().inverted(&invertible);
        if (!drawing || !invertible)
            continue;
        const double unit = std::max(1e-9, u.unitMm);
        const QPointF q = back.map(at);
        const double tol = tolerance / unit;
        for (const CadDrawing::Path &path : drawing->paths) {
            if (!path.bounds.adjusted(-tol, -tol, tol, tol).contains(q) || u.hiddenLayers.contains(drawing->layers.value(path.layer).name))
                continue;
            const bool closed = isClosed(path);
            if (const double d = distanceToPolyline(q, path.points, closed) * unit; d <= best) {
                best = d;
                nearU = &u;
                nearPath = &path;
                nearDrawing = drawing;
            } else if (closed && path.points.size() >= 3 && path.points.containsPoint(q, Qt::OddEvenFill)) {
                const double area = polygonArea(path.points) * unit * unit;
                if (area > 1 && area < insideArea) {
                    insideArea = area;
                    insideU = &u;
                    insidePath = &path;
                    insideDrawing = drawing;
                }
            }
        }
    }
    const Underlay *u = nearPath ? nearU : insideU;
    const CadDrawing::Path *path = nearPath ? nearPath : insidePath;
    const auto drawing = nearPath ? nearDrawing : insideDrawing;
    if (!path)
        return {};
    return elementOf(m_tapes, *u, *drawing, *path, at);
}

QVariantList Plan::underlayElementsIn(double x1, double y1, double x2, double y2) const {
    const QRectF box = QRectF(QPointF(x1, y1), QPointF(x2, y2)).normalized();
    QVariantList out;
    for (const Underlay &u : m_underlays) {
        const auto drawing = u.visible && !u.standing ? underlayDrawing(u.data) : nullptr;
        if (!drawing)
            continue;
        const QTransform t = u.transform();
        for (const CadDrawing::Path &path : drawing->paths) {
            if (path.points.size() < 2 || u.hiddenLayers.contains(drawing->layers.value(path.layer).name))
                continue;
            const QPolygonF on = t.map(path.points);
            const QRectF b = on.boundingRect();
            if (b.left() < box.left() || b.right() > box.right() || b.top() < box.top() || b.bottom() > box.bottom())
                continue;
            out.append(elementOf(m_tapes, u, *drawing, path, (on[0] + on[1]) / 2));
            if (out.size() >= 500)
                return out;
        }
    }
    return out;
}

QVariantList Plan::underlayLayerElements(const QString &uuid, const QString &layer) const {
    QVariantList out;
    for (const Underlay &u : m_underlays) {
        const auto drawing = u.uuid == uuid && !u.standing ? underlayDrawing(u.data) : nullptr;
        if (!drawing)
            continue;
        const QTransform t = u.transform();
        for (const CadDrawing::Path &path : drawing->paths) {
            if (path.points.size() < 2 || drawing->layers.value(path.layer).name != layer)
                continue;
            const QPolygonF on = t.map(path.points);
            out.append(elementOf(m_tapes, u, *drawing, path, (on[0] + on[1]) / 2));
            if (out.size() >= 2000)
                return out;
        }
    }
    return out;
}

QVariantList Plan::shapeElementsIn(double x1, double y1, double x2, double y2) const {
    const QRectF box = QRectF(QPointF(x1, y1), QPointF(x2, y2)).normalized();
    QVariantList out;
    for (const Tape &t : m_tapes) {
        const bool kind = t.kind == QLatin1String("line") || t.kind == QLatin1String("arrow") || t.kind == QLatin1String("rect")
                          || t.kind == QLatin1String("ellipse");
        if (!kind || !t.onPlan() || !isVisible(t))
            continue;
        const QRectF b = t.outline().boundingRect();
        if (b.left() >= box.left() && b.right() <= box.right() && b.top() >= box.top() && b.bottom() <= box.bottom())
            out.append(shapeElement(t.uuid));
    }
    return out;
}

namespace {

// ---------------------------------------------------------------- wall geometry

// A wall's end cut: a line through `p` along `d`; unset, square to the wall.
struct Cut {
    bool set = false;
    QPointF p, d;
};

Cut cutAt(const QPointF &p, const QPointF &d) {
    Cut c;
    c.set = true;
    c.p = p;
    c.d = d;
    return c;
}

// A wall as its centre line, from s to e, `th` thick, its ends cut so.
struct WallLine {
    QPointF s, e;
    double th = 200, base = 0;
    QString role;
    Cut cs, ce;
    int tape = -1;      // its index in the plan's tapes, -1: a new one
    bool touched = false;
    bool gone = false;  // made part of another in line with it

    QPointF dir() const { return (e - s) / std::max(1e-9, QLineF(s, e).length()); }
    QPointF normal() const { const QPointF d = dir(); return QPointF(-d.y(), d.x()); }
};

double cross(const QPointF &a, const QPointF &b) { return a.x() * b.y() - a.y() * b.x(); }

// Where the line through p along d meets the one through q along e; false when parallel.
bool meet(const QPointF &p, const QPointF &d, const QPointF &q, const QPointF &e, QPointF *at) {
    const double c = cross(d, e);
    if (std::abs(c) < 1e-9)
        return false;
    *at = p + d * (cross(q - p, e) / c);
    return true;
}

// A wall box's centre line and end cuts, from its outline in its own axes.
WallLine axisOf(const Tape &t, int index) {
    WallLine w;
    w.tape = index;
    w.base = t.base;
    w.role = t.role;
    QPolygonF local;
    for (const QPointF &p : t.outline())
        local.append(rotated(p, QPointF(), -t.rotation));
    const QRectF r = local.boundingRect();
    const double cy = r.center().y();
    w.th = r.height();
    QPointF lt(1e300, 0), lb(1e300, 0), rt(-1e300, 0), rb(-1e300, 0);
    int tops = 0, bottoms = 0;
    for (const QPointF &p : std::as_const(local)) {
        if (p.y() > cy) {
            ++tops;
            if (p.x() < lt.x()) lt = p;
            if (p.x() > rt.x()) rt = p;
        } else {
            ++bottoms;
            if (p.x() < lb.x()) lb = p;
            if (p.x() > rb.x()) rb = p;
        }
    }
    QPointF s(r.left(), cy), e(r.right(), cy);
    if (tops >= 2 && bottoms >= 2) {
        s = QPointF((lt.x() + lb.x()) / 2, cy);
        e = QPointF((rt.x() + rb.x()) / 2, cy);
        if (std::abs(lt.x() - lb.x()) > 1)
            w.cs = cutAt(rotated(s, QPointF(), t.rotation), rotated(lt - lb, QPointF(), t.rotation));
        if (std::abs(rt.x() - rb.x()) > 1)
            w.ce = cutAt(rotated(e, QPointF(), t.rotation), rotated(rt - rb, QPointF(), t.rotation));
    }
    w.s = rotated(s, QPointF(), t.rotation);
    w.e = rotated(e, QPointF(), t.rotation);
    return w;
}

// Its outline: its two faces, cut at its ends.
QPolygonF quadOf(const WallLine &w) {
    const QPointF d = w.dir(), n = w.normal();
    auto corner = [&](double side, const QPointF &end, const Cut &cut) {
        const QPointF from = w.s + n * (side * w.th / 2);
        QPointF at;
        if (cut.set && std::abs(cross(d, cut.d / std::max(1e-9, QLineF(QPointF(), cut.d).length()))) > std::sin(qDegreesToRadians(12.0))
            && meet(from, d, cut.p, cut.d, &at) && QLineF(at, end + n * (side * w.th / 2)).length() < 4 * w.th)
            return at;
        return end + n * (side * w.th / 2);
    };
    return QPolygonF({corner(1, w.s, w.cs), corner(1, w.e, w.ce), corner(-1, w.e, w.ce), corner(-1, w.s, w.cs)});
}

// The walls in `active` meeting others: two ends mitred on the line halving
// their angle, an end on a side stopped on that side's face.
void joinLines(QList<WallLine> &walls, const QList<int> &active) {
    const double parallel = std::sin(qDegreesToRadians(10.0));
    for (int i : active) {
        if (walls[i].gone)
            continue;
        for (int end = 0; end < 2; ++end) {
            WallLine &w = walls[i];
            const QPointF at = end ? w.e : w.s, far = end ? w.s : w.e;
            int best = -1, bestEnd = 0;
            double bestDistance = 1e300;
            bool tee = false;
            for (qsizetype j = 0; j < walls.size(); ++j) {
                const WallLine &o = walls[j];
                if (j == i || o.gone || o.role != w.role || std::abs(o.base - w.base) > 10 || std::abs(cross(w.dir(), o.dir())) < parallel)
                    continue;
                const double reach = std::max(w.th, o.th) + 50;
                for (int oe = 0; oe < 2; ++oe)
                    if (const double dd = QLineF(at, oe ? o.e : o.s).length(); dd <= reach && dd < bestDistance) {
                        best = int(j);
                        bestEnd = oe;
                        bestDistance = dd;
                        tee = false;
                    }
                // On its side, away from its ends.
                const double len = QLineF(o.s, o.e).length(), u = QPointF::dotProduct(at - o.s, o.dir());
                const double off = std::abs(QPointF::dotProduct(at - o.s, o.normal()));
                if (best != int(j) && u > o.th / 2 && u < len - o.th / 2 && off <= o.th / 2 + w.th / 2 + 50 && off < bestDistance) {
                    best = int(j);
                    bestDistance = off;
                    tee = true;
                }
            }
            if (best < 0)
                continue;
            WallLine &o = walls[best];
            QPointF j;
            if (!meet(w.s, w.dir(), o.s, o.dir(), &j))
                continue;
            if (tee) {
                // Stopped on the face of the other toward it.
                const double toward = QPointF::dotProduct(far - o.s, o.normal()) >= 0 ? 1 : -1;
                const QPointF faceAt = o.s + o.normal() * (toward * o.th / 2);
                QPointF stop;
                if (!meet(w.s, w.dir(), faceAt, o.dir(), &stop))
                    continue;
                (end ? w.e : w.s) = stop;
                (end ? w.ce : w.cs) = cutAt(stop, o.dir());
                w.touched = true;
                continue;
            }
            const QPointF oFar = bestEnd ? o.s : o.e;
            if (QLineF(j, at).length() > 3 * (w.th + o.th) || QLineF(j, bestEnd ? o.e : o.s).length() > 3 * (w.th + o.th))
                continue;
            const QPointF uw = (far - j) / std::max(1e-9, QLineF(far, j).length()), uo = (oFar - j) / std::max(1e-9, QLineF(oFar, j).length());
            QPointF mitre = uw + uo;
            if (QLineF(QPointF(), mitre).length() < 1e-6)
                continue;
            (end ? w.e : w.s) = j;
            (end ? w.ce : w.cs) = cutAt(j, mitre);
            (bestEnd ? o.e : o.s) = j;
            (bestEnd ? o.ce : o.cs) = cutAt(j, mitre);
            w.touched = o.touched = true;
        }
    }
}

// Walls in line end to end (a plan's line drawn in pieces): one wall of
// them, else their end faces meet inside the wall and show through it in 3D.
// What is kept is a wall already on the plan when there is one; `active`
// gets it, to be joined to the others again.
void mergeInLine(QList<WallLine> &walls, QList<int> &active) {
    const double parallel = std::sin(qDegreesToRadians(1.5)), touch = 60;
    bool merged = true;
    while (merged) {
        merged = false;
        for (int i : std::as_const(active)) {
            if (walls[i].gone)
                continue;
            for (qsizetype j = 0; j < walls.size() && !merged; ++j) {
                WallLine &a = walls[i], &b = walls[j];
                if (j == i || b.gone || b.role != a.role || std::abs(b.base - a.base) > 10 || std::abs(b.th - a.th) > 1
                    || std::abs(cross(a.dir(), b.dir())) > parallel)
                    continue;
                const double off = std::max(15.0, a.th * 0.1);
                if (std::abs(QPointF::dotProduct(b.s - a.s, a.normal())) > off || std::abs(QPointF::dotProduct(b.e - a.s, a.normal())) > off)
                    continue;
                // Along a: a from 0 to its length, b's ends where they fall.
                const double la = QLineF(a.s, a.e).length();
                const double u1 = QPointF::dotProduct(b.s - a.s, a.dir()), u2 = QPointF::dotProduct(b.e - a.s, a.dir());
                const double lo = std::min(u1, u2), hi = std::max(u1, u2);
                if (lo > la + touch || hi < -touch)
                    continue;
                // The new ends, each with the cut of the end it was.
                QPointF s = a.s, e = a.e;
                Cut cs = a.cs, ce = a.ce;
                if (lo < 0) {
                    s = a.s + a.dir() * lo;
                    cs = u1 < u2 ? b.cs : b.ce;
                }
                if (hi > la) {
                    e = a.s + a.dir() * hi;
                    ce = u1 < u2 ? b.ce : b.cs;
                }
                // Kept: the one on the plan already, else a.
                WallLine &keep = b.tape >= 0 && a.tape < 0 ? b : a;
                WallLine &drop = &keep == &a ? b : a;
                const bool same = QPointF::dotProduct(keep.dir(), a.dir()) > 0;
                keep.s = same ? s : e;
                keep.e = same ? e : s;
                keep.cs = same ? cs : ce;
                keep.ce = same ? ce : cs;
                keep.touched = true;
                drop.gone = true;
                const int kept = &keep == &a ? i : int(j);
                if (!active.contains(kept))
                    active.append(kept);
                merged = true;
            }
            if (merged)
                break;
        }
    }
}

double signedArea(const QPolygonF &p) {
    double s = 0;
    for (qsizetype i = 0; i < p.size(); ++i)
        s += cross(p[i], p[(i + 1) % p.size()]);
    return s / 2;
}

// Lines and outlines as runs: open ones meeting end to end joined, closed
// when they come back on themselves.
QList<QPair<QPolygonF, bool>> runsFrom(const QVariantList &elements) {
    QList<QPair<QPolygonF, bool>> closed;
    QList<QPolygonF> open;
    for (const QVariant &v : elements) {
        const QVariantMap e = v.toMap();
        QPolygonF pts;
        for (const QVariant &q : e.value(QStringLiteral("points")).toList())
            if (pts.isEmpty() || QLineF(pts.last(), q.toPointF()).length() > 1)
                pts.append(q.toPointF());
        if (pts.size() < 2)
            continue;
        if (e.value(QStringLiteral("closed")).toBool() && pts.size() > 2) {
            if (QLineF(pts.first(), pts.last()).length() <= 1)
                pts.removeLast();
            closed.append({pts, true});
        } else
            open.append(pts);
    }
    const double touch = 60;
    bool grew = true;
    while (grew) {
        grew = false;
        for (qsizetype i = 0; i < open.size() && !grew; ++i)
            for (qsizetype j = 0; j < open.size() && !grew; ++j) {
                if (i == j)
                    continue;
                QPolygonF &a = open[i];
                QPolygonF b = open[j];
                auto reversed = [](const QPolygonF &p) { return QPolygonF(QList<QPointF>(p.crbegin(), p.crend())); };
                if (QLineF(a.last(), b.first()).length() <= touch)
                    a += b.mid(1);
                else if (QLineF(a.last(), b.last()).length() <= touch)
                    a += reversed(b).mid(1);
                else
                    continue;
                open.removeAt(j);
                grew = true;
            }
    }
    QList<QPair<QPolygonF, bool>> out = closed;
    for (QPolygonF &p : open) {
        if (p.size() > 2 && QLineF(p.first(), p.last()).length() <= touch) {
            p.removeLast();
            out.append({p, true});
        } else
            out.append({p, false});
    }
    return out;
}

// The centre lines of the walls along those runs: a side each, set off the line by half its thickness.
QList<WallLine> linesAlong(const QVariantList &elements, double thick, const QString &role, int side, double base) {
    QList<WallLine> out;
    for (const auto &[pts, closed] : runsFrom(elements)) {
        // Outside an outline is on the right of it when it runs anticlockwise.
        const double towardLeft = closed ? (signedArea(pts) > 0 ? -side : side) : side;
        const qsizetype n = pts.size(), sides = closed ? n : n - 1;
        for (qsizetype i = 0; i < sides; ++i) {
            WallLine w;
            w.s = pts[i];
            w.e = pts[(i + 1) % n];
            if (QLineF(w.s, w.e).length() < 1)
                continue;
            // Points along a straight stretch: one wall on.
            if (!out.isEmpty() && i > 0) {
                WallLine &last = out.last();
                if (QLineF(last.e, w.s).length() < 1 && std::abs(cross(last.dir(), w.dir())) < 1e-3 && QPointF::dotProduct(last.dir(), w.dir()) > 0) {
                    last.e = w.e + last.normal() * (towardLeft * thick / 2);
                    continue;
                }
            }
            w.th = thick;
            w.base = base;
            w.role = role;
            const QPointF shift = w.normal() * (towardLeft * thick / 2);
            w.s += shift;
            w.e += shift;
            out.append(w);
        }
    }
    return out;
}

// Keeps what is on the side x ≤ k (`below`) or x ≥ k of a polygon.
QPolygonF clipX(const QPolygonF &poly, double k, bool below) {
    QPolygonF out;
    const qsizetype n = poly.size();
    auto inside = [&](const QPointF &p) { return below ? p.x() <= k : p.x() >= k; };
    for (qsizetype i = 0; i < n; ++i) {
        const QPointF a = poly[i], b = poly[(i + 1) % n];
        if (inside(a))
            out.append(a);
        if (inside(a) != inside(b) && std::abs(b.x() - a.x()) > 1e-12) {
            const double t = (k - a.x()) / (b.x() - a.x());
            out.append(a + (b - a) * t);
        }
    }
    return out;
}

QList<WallLine> Plan_wallsOf(const QList<Tape> &tapes, const QString &role) {
    QList<WallLine> out;
    for (qsizetype i = 0; i < tapes.size(); ++i)
        if (tapes[i].isBox() && tapes[i].role == role && tapes[i].onPlan())
            out.append(axisOf(tapes[i], int(i)));
    return out;
}

} // namespace

QString Plan::addWall(const QVariantList &list, bool closed, double thick, double tall, const QString &role, double base) {
    const QStringList made = addWalls({QVariantMap{{QStringLiteral("points"), list}, {QStringLiteral("closed"), closed}}}, thick, tall, role, 0, base);
    return made.value(0);
}

QStringList Plan::addWalls(const QVariantList &elements, double thick, double tall, const QString &role, int side, double base) {
    const QString r = role == QLatin1String("barrier") ? role : QStringLiteral("wall");
    if (thick <= 0 || tall <= 0)
        return {};
    QList<WallLine> walls = Plan_wallsOf(m_tapes, r);
    const qsizetype first = walls.size();
    walls += linesAlong(elements, thick, r, std::clamp(side, -1, 1), base);
    if (walls.size() == first)
        return {};
    QList<int> active;
    for (qsizetype i = first; i < walls.size(); ++i)
        active.append(int(i));
    mergeInLine(walls, active);
    joinLines(walls, active);
    checkpoint();
    // Those it meets, mitred or stopped too; those it made longer; those made part of another, gone.
    QStringList made;
    QList<int> goneTapes;
    for (const WallLine &w : std::as_const(walls)) {
        if (w.tape < 0)
            continue;
        if (w.gone) {
            goneTapes.append(w.tape);
            continue;
        }
        if (w.touched) {
            Tape &t = m_tapes[w.tape];
            t.setOutlineTurned(quadOf(w), qRadiansToDegrees(std::atan2(w.dir().y(), w.dir().x())));
            // Made longer by the new: picked with them.
            if (std::any_of(active.cbegin(), active.cend(), [&](int k) { return walls[k].tape == w.tape; }))
                made.append(t.uuid);
        }
    }
    qsizetype fresh = 0;
    for (qsizetype i = first; i < walls.size(); ++i)
        fresh += walls[i].gone ? 0 : 1;
    const QString group = fresh > 1 ? newId() : QString();
    for (qsizetype i = first; i < walls.size(); ++i) {
        const WallLine &w = walls[i];
        if (w.gone)
            continue;
        Tape t;
        t.uuid = newId();
        t.kind = QStringLiteral("box");
        t.role = r;
        t.heightHidden = r == QLatin1String("wall");
        t.base = base;
        t.tall = tall;
        t.layer = currentLayer();
        t.group = group;
        t.setOutlineTurned(quadOf(w), qRadiansToDegrees(std::atan2(w.dir().y(), w.dir().x())));
        m_tapes.append(t);
        made.append(t.uuid);
    }
    std::sort(goneTapes.begin(), goneTapes.end(), std::greater<int>());
    for (int k : std::as_const(goneTapes))
        m_tapes.removeAt(k);
    m_selection = made;
    emit selectionChanged();
    commit();
    return made;
}

QVariantList Plan::wallFootprints(const QVariantList &elements, double thick, const QString &role, int side) const {
    const QString r = role == QLatin1String("barrier") ? role : QStringLiteral("wall");
    QList<WallLine> walls = Plan_wallsOf(m_tapes, r);
    const qsizetype first = walls.size();
    walls += linesAlong(elements, thick, r, std::clamp(side, -1, 1), 0);
    QList<int> active;
    for (qsizetype i = first; i < walls.size(); ++i)
        active.append(int(i));
    mergeInLine(walls, active);
    joinLines(walls, active);
    QVariantList out;
    for (int i : std::as_const(active))
        if (!walls[i].gone)
            out.append(QVariant(toList(quadOf(walls[i]))));
    return out;
}

int Plan::joinWalls(const QStringList &uuids) {
    QSet<int> goneTapes;
    QHash<int, QPolygonF> outlines;
    for (const QString &r : {QStringLiteral("wall"), QStringLiteral("barrier")}) {
        QList<WallLine> walls = Plan_wallsOf(m_tapes, r);
        QList<int> active;
        for (qsizetype i = 0; i < walls.size(); ++i)
            if (uuids.contains(m_tapes[walls[i].tape].uuid))
                active.append(int(i));
        if (active.isEmpty())
            continue;
        mergeInLine(walls, active);
        joinLines(walls, active);
        for (const WallLine &w : std::as_const(walls)) {
            if (w.gone)
                goneTapes.insert(w.tape);
            else if (w.touched)
                outlines.insert(w.tape, quadOf(w));
        }
    }
    if (goneTapes.isEmpty() && outlines.isEmpty())
        return 0;
    checkpoint();
    for (auto it = outlines.cbegin(); it != outlines.cend(); ++it) {
        const QPolygonF &q = it.value();
        const QPointF d = q[1] - q[0];
        m_tapes[it.key()].setOutlineTurned(q, qRadiansToDegrees(std::atan2(d.y(), d.x())));
    }
    QList<int> order(goneTapes.cbegin(), goneTapes.cend());
    std::sort(order.begin(), order.end(), std::greater<int>());
    for (int k : std::as_const(order)) {
        m_selection.removeAll(m_tapes[k].uuid);
        m_tapes.removeAt(k);
    }
    emit selectionChanged();
    commit();
    return int(order.size());
}

QString Plan::addDoor(double x1, double y1, double x2, double y2, double tall, bool flip) {
    const QLineF opening(x1, y1, x2, y2);
    if (opening.length() < 200)
        return {};
    Tape door;
    door.uuid = newId();
    door.kind = QStringLiteral("door");
    door.a = opening.p1();
    door.b = opening.p2();
    door.tall = tall > 0 ? tall : 2100;
    door.flip = flip;
    door.layer = currentLayer();
    // The wall it is in: in line with it and over it, its middle line or a face.
    auto wallFor = [&](const QPointF &from, const QPointF &to) -> int {
        const QPointF dd = (to - from) / std::max(1e-9, QLineF(from, to).length());
        for (qsizetype i = 0; i < m_tapes.size(); ++i) {
            const Tape &w = m_tapes[i];
            if (!w.isWall() || !w.onPlan())
                continue;
            const WallLine l = axisOf(w, int(i));
            const double len = QLineF(l.s, l.e).length(), u = QPointF::dotProduct((from + to) / 2 - l.s, l.dir());
            if (std::abs(cross(dd, l.dir())) < std::sin(qDegreesToRadians(5.0))
                && std::abs(QPointF::dotProduct(from - l.s, l.normal())) <= l.th / 2 + 100
                && std::abs(QPointF::dotProduct(to - l.s, l.normal())) <= l.th / 2 + 100 && u > 0 && u < len)
                return int(i);
        }
        return -1;
    };
    // A swing read the other way round (its leaf taken for the opening): a
    // quarter turn about the hinge puts it in the wall, the leaf where it was.
    if (wallFor(door.a, door.b) < 0)
        for (double turn : {90.0, -90.0}) {
            const QPointF along = rotated(door.b, door.a, turn);
            if (wallFor(door.a, along) >= 0) {
                const QPointF o = along - door.a, leaf = door.b - door.a;
                door.flip = cross(o, leaf) < 0;
                door.b = along;
                break;
            }
        }
    checkpoint();
    // The walls it lies in, cut: what is left either side, and a lintel over it.
    QList<Tape> kept;
    for (qsizetype i = 0; i < m_tapes.size(); ++i) {
        const Tape &w = m_tapes[i];
        bool cut = false;
        if (w.isWall() && w.onPlan() && wallFor(door.a, door.b) >= 0) {
            const WallLine l = axisOf(w, int(i));
            const QPointF dd = (door.b - door.a) / QLineF(door.a, door.b).length();
            const bool inLine = std::abs(cross(dd, l.dir())) < std::sin(qDegreesToRadians(5.0));
            const bool over = std::abs(QPointF::dotProduct(door.a - l.s, l.normal())) <= l.th / 2 + 100
                              && std::abs(QPointF::dotProduct(door.b - l.s, l.normal())) <= l.th / 2 + 100;
            QPolygonF local;
            for (const QPointF &p : w.outline())
                local.append(rotated(p, QPointF(), -w.rotation));
            const QRectF r = local.boundingRect();
            double u0 = rotated(door.a, QPointF(), -w.rotation).x(), u1 = rotated(door.b, QPointF(), -w.rotation).x();
            if (u0 > u1)
                std::swap(u0, u1);
            u0 = std::max(u0, r.left());
            u1 = std::min(u1, r.right());
            if (inLine && over && u1 - u0 >= 100) {
                cut = true;
                if (door.group.isEmpty())
                    door.group = w.group.isEmpty() ? newId() : w.group;
                auto piece = [&](const QPolygonF &part, double base, double high) {
                    if (part.size() < 3 || part.boundingRect().width() < 10 || high < 10)
                        return;
                    Tape p = w;
                    p.uuid = newId();
                    p.group = door.group;
                    p.base = base;
                    p.tall = high;
                    QPolygonF world;
                    for (const QPointF &q : part)
                        world.append(rotated(q, QPointF(), w.rotation));
                    p.setOutlineTurned(world, w.rotation);
                    kept.append(p);
                };
                piece(clipX(local, u0, true), w.base, w.tall);
                piece(clipX(local, u1, false), w.base, w.tall);
                const double lintel = std::max(w.base, door.tall);
                piece(clipX(clipX(local, u0, false), u1, true), lintel, w.base + w.tall - lintel);
                if (!w.group.isEmpty() && w.group != door.group)
                    for (Tape &k : kept)
                        if (k.group == w.group)
                            k.group = door.group;
            }
        }
        if (!cut)
            kept.append(w);
    }
    m_tapes = kept;
    m_tapes.append(door);
    m_selection = {door.uuid};
    emit selectionChanged();
    commit();
    return door.uuid;
}

QVariantMap Plan::shapeElement(const QString &uuid) const {
    for (const Tape &t : m_tapes) {
        if (t.uuid != uuid || !t.onPlan())
            continue;
        const bool line = t.kind == QLatin1String("line") || t.kind == QLatin1String("arrow");
        const bool area = t.kind == QLatin1String("rect") || t.kind == QLatin1String("ellipse");
        if (!line && !area)
            return {};
        QVariantMap out{{QStringLiteral("source"), t.uuid}, {QStringLiteral("closed"), area}, {QStringLiteral("straight"), line}};
        if (line) {
            out.insert(QStringLiteral("points"), QVariantList{t.a, t.b});
            const QVariantMap run{{QStringLiteral("x1"), t.a.x()}, {QStringLiteral("y1"), t.a.y()},
                                  {QStringLiteral("x2"), t.b.x()}, {QStringLiteral("y2"), t.b.y()}};
            out.insert(run);
            QVariantMap door = run;
            door.insert(QStringLiteral("flip"), false);
            out.insert(QStringLiteral("door"), door);
            out.insert(QStringLiteral("drape"), run);
        } else
            out.insert(QStringLiteral("points"), toList(t.outline()));
        return out;
    }
    return {};
}

QVariantMap Plan::shapeElementAt(double x, double y, double tolerance) const {
    const QPointF at(x, y);
    double best = tolerance, insideArea = 1e300;
    QString nearest, inside;
    for (const Tape &t : m_tapes) {
        const bool line = t.kind == QLatin1String("line") || t.kind == QLatin1String("arrow");
        const bool area = t.kind == QLatin1String("rect") || t.kind == QLatin1String("ellipse");
        if (!t.onPlan() || (!line && !area) || !isVisible(t))
            continue;
        const QPolygonF o = t.outline();
        if (const double d = distanceToPolyline(at, o, area); d <= best) {
            best = d;
            nearest = t.uuid;
        } else if (area && o.containsPoint(at, Qt::OddEvenFill) && polygonArea(o) < insideArea) {
            insideArea = polygonArea(o);
            inside = t.uuid;
        }
    }
    return shapeElement(!nearest.isEmpty() ? nearest : inside);
}

void Plan::removeShapes(const QStringList &uuids) {
    if (!std::any_of(m_tapes.cbegin(), m_tapes.cend(), [&](const Tape &t) { return uuids.contains(t.uuid); }))
        return;
    checkpoint();
    m_tapes.erase(std::remove_if(m_tapes.begin(), m_tapes.end(), [&](const Tape &t) { return uuids.contains(t.uuid); }), m_tapes.end());
    m_selection.erase(std::remove_if(m_selection.begin(), m_selection.end(), [&](const QString &u) { return uuids.contains(u); }),
                      m_selection.end());
    emit selectionChanged();
    commit();
}

namespace {

// A polyline's straight run end to end, when it has one: every point within
// `thick` of the line through its two farthest points (a line, a narrow box).
bool straightRun(const QPolygonF &pts, double thick, QLineF *out) {
    if (pts.size() < 2)
        return false;
    QPointF a = pts.first(), b = a;
    double far = -1;
    for (const QPointF &p : pts)
        for (const QPointF &q : pts)
            if (const double l = QLineF(p, q).length(); l > far) {
                far = l;
                a = p;
                b = q;
            }
    if (far < 100)
        return false;
    const QPointF dir = (b - a) / far, normal(-dir.y(), dir.x());
    double lo = 0, hi = 0;
    for (const QPointF &p : pts) {
        lo = std::min(lo, QPointF::dotProduct(p - a, normal));
        hi = std::max(hi, QPointF::dotProduct(p - a, normal));
    }
    if (hi - lo > thick)
        return false;
    const QPointF shift = normal * ((lo + hi) / 2);
    *out = QLineF(a + shift, b + shift);
    return true;
}

QLineF leftToRight(QLineF l) {
    if (l.p2().x() < l.p1().x() - 1 || (std::abs(l.dx()) <= 1 && l.p2().y() < l.p1().y()))
        l = QLineF(l.p2(), l.p1());
    return l;
}

QVariantMap lineMap(const QLineF &l) {
    return {{QStringLiteral("x1"), l.x1()}, {QStringLiteral("y1"), l.y1()}, {QStringLiteral("x2"), l.x2()}, {QStringLiteral("y2"), l.y2()}};
}

} // namespace

QVariantMap Plan::joinElements(const QVariantList &elements) const {
    QVariantList parts, sources;
    QList<QPolygonF> pieces;
    QList<bool> shut;
    for (const QVariant &v : elements) {
        const QVariantMap e = v.toMap();
        if (e.contains(QStringLiteral("sources")))
            sources += e.value(QStringLiteral("sources")).toList();
        else if (e.contains(QStringLiteral("source")))
            sources.append(e.value(QStringLiteral("source")));
        // One joined before: its parts, each.
        const QVariantList inner = e.contains(QStringLiteral("parts")) ? e.value(QStringLiteral("parts")).toList() : QVariantList{e};
        for (const QVariant &w : inner) {
            const QVariantMap part = w.toMap();
            QPolygonF pts;
            for (const QVariant &q : part.value(QStringLiteral("points")).toList())
                pts.append(q.toPointF());
            if (pts.size() < 2)
                continue;
            const bool closed = part.value(QStringLiteral("closed")).toBool() || part.value(QStringLiteral("open")) == false;
            parts.append(QVariantMap{{QStringLiteral("points"), toList(pts)}, {QStringLiteral("closed"), closed}});
            pieces.append(pts);
            shut.append(closed);
        }
    }
    if (pieces.isEmpty())
        return {};
    const QList<QPair<QPolygonF, bool>> runs = runsFrom(parts);
    QVariantList runList;
    qsizetype longest = 0;
    for (qsizetype i = 0; i < runs.size(); ++i) {
        runList.append(QVariantMap{{QStringLiteral("points"), toList(runs[i].first)}, {QStringLiteral("closed"), runs[i].second}});
        if (runs[i].first.size() > runs[longest].first.size())
            longest = i;
    }
    QVariantMap out{{QStringLiteral("points"), toList(runs[longest].first)},
                    {QStringLiteral("closed"), runs.size() == 1 && runs[0].second},
                    {QStringLiteral("parts"), runList}};
    if (!sources.isEmpty())
        out.insert(QStringLiteral("sources"), sources);

    QPolygonF all;
    for (const QPolygonF &p : std::as_const(pieces))
        all += p;
    QLineF line;
    const bool straight = straightRun(all, 150, &line);
    out.insert(QStringLiteral("straight"), straight);
    if (straight) {
        line = leftToRight(line);
        out.insert(lineMap(line));
        QVariantMap door = lineMap(line);
        door.insert(QStringLiteral("flip"), false);
        out.insert(QStringLiteral("door"), door);
    }

    // A door: a quarter circle (in one piece or several end to end), its
    // leaf a straight line from the hinge to one end of it, the opening
    // running to the other.
    QList<QLineF> lines;
    QVariantList curved;
    for (qsizetype i = 0; i < pieces.size(); ++i) {
        QLineF l;
        if (straightRun(pieces[i], 150, &l))
            lines.append(l);
        else if (!shut[i])
            curved.append(QVariantMap{{QStringLiteral("points"), toList(pieces[i])}, {QStringLiteral("closed"), false}});
    }
    for (const auto &[arc, closed] : runsFrom(curved)) {
        if (closed || arc.size() < 3)
            continue;
        QPointF centre;
        double radius = 0;
        const QPointF p0 = arc.first(), pm = arc[arc.size() / 2], p1 = arc.last();
        bool round = circleThrough(p0, pm, p1, &centre, &radius) && radius >= 400 && radius <= 3000;
        for (const QPointF &p : arc)
            round = round && std::abs(QLineF(centre, p).length() - radius) < radius * 0.08;
        const double span = round ? std::abs(QLineF(centre, p0).angleTo(QLineF(centre, p1))) : 0;
        const double sweep = span > 180 ? 360 - span : span;
        if (!round || sweep <= 60 || sweep >= 120)
            continue;
        QPointF along = p1, leaf = p0;
        bool found = false;
        const double near = std::max(100.0, radius * 0.15);
        // The leaf: from the hinge to one end.
        for (const QLineF &l : std::as_const(lines)) {
            for (const QPointF &end : {p0, p1}) {
                const bool fits = (QLineF(l.p1(), centre).length() < near && QLineF(l.p2(), end).length() < near)
                                  || (QLineF(l.p2(), centre).length() < near && QLineF(l.p1(), end).length() < near);
                if (fits) {
                    leaf = end;
                    along = end == p0 ? p1 : p0;
                    found = true;
                    break;
                }
            }
            if (found)
                break;
        }
        // Else a wall's line through the hinge toward one end: the opening.
        for (qsizetype k = 0; !found && k < lines.size(); ++k) {
            const QLineF &l = lines[k];
            const QPointF ld = (l.p2() - l.p1()) / std::max(1e-9, l.length());
            for (const QPointF &end : {p0, p1}) {
                const QPointF dir = (end - centre) / radius;
                if (std::abs(ld.x() * dir.y() - ld.y() * dir.x()) > std::sin(qDegreesToRadians(5.0))
                    || std::abs((l.x1() - centre.x()) * dir.y() - (l.y1() - centre.y()) * dir.x()) > 100)
                    continue;
                along = end;
                leaf = end == p0 ? p1 : p0;
                found = true;
                break;
            }
        }
        // Else the end nearest a wall laid.
        double wallBest = found ? -1 : 1e300;
        for (const Tape &w : m_tapes) {
            if (!w.isWall())
                continue;
            const QPointF c = (w.a + w.b) / 2, dir = rotated(QPointF(1, 0), QPointF(), w.rotation);
            for (const QPointF &end : {p0, p1}) {
                const double side = std::abs((end.x() - c.x()) * dir.y() - (end.y() - c.y()) * dir.x())
                                    + std::abs((centre.x() - c.x()) * dir.y() - (centre.y() - c.y()) * dir.x());
                if (side < wallBest && side < w.size().height() + 400) {
                    wallBest = side;
                    along = end;
                    leaf = end == p0 ? p1 : p0;
                }
            }
        }
        const QPointF d = along - centre, l = leaf - centre;
        const bool left = d.x() * l.y() - d.y() * l.x() > 0;
        QVariantMap door = lineMap(QLineF(centre, along));
        door.insert(QStringLiteral("flip"), !left);
        out.insert(QStringLiteral("door"), door);
        // Walls made of it leave the door out: its swing and its leaf are
        // not walls, and a wall ending on them stops square, not mitred.
        QVariantList wallParts;
        for (qsizetype i = 0; i < pieces.size(); ++i) {
            bool swing = !shut[i];
            for (const QPointF &p : std::as_const(pieces[i]))
                swing = swing && std::abs(QLineF(centre, p).length() - radius) < radius * 0.08;
            QLineF l;
            const bool isLeaf = straightRun(pieces[i], 150, &l)
                                && ((QLineF(l.p1(), centre).length() < near && QLineF(l.p2(), leaf).length() < near)
                                    || (QLineF(l.p2(), centre).length() < near && QLineF(l.p1(), leaf).length() < near));
            if (!swing && !isLeaf)
                wallParts.append(QVariantMap{{QStringLiteral("points"), toList(pieces[i])}, {QStringLiteral("closed"), shut[i]}});
        }
        QVariantList wallRuns;
        for (const auto &[pts, closed] : runsFrom(wallParts))
            wallRuns.append(QVariantMap{{QStringLiteral("points"), toList(pts)}, {QStringLiteral("closed"), closed}});
        out.insert(QStringLiteral("wallParts"), wallRuns);
        break;
    }

    // A drape: all of it running one way.
    QLineF run;
    if (!out.value(QStringLiteral("closed")).toBool() && runsAlong(all, &run) && run.length() >= 500)
        out.insert(QStringLiteral("drape"), lineMap(leftToRight(run)));
    return out;
}
