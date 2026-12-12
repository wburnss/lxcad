#include "gdtf.h"
#include "glb.h"

#include <QDomDocument>
#include <QFileInfo>
#include <QHash>
#include <QPainter>
#include <QImage>
#include <QMatrix4x4>
#include <QRegularExpression>
#include <QVector3D>

#include <algorithm>
#include <cmath>
#include <functional>

#include "ziparchive.h"

int GdtfType::modeIndex(const QString &mode) const {
    for (int i = 0; i < modes.size(); ++i)
        if (modes[i].name == mode)
            return i;
    return -1;
}

QRectF GdtfType::bounds() const {
    QRectF r;
    for (const QRectF &box : outline)
        r = r.isNull() ? box : r.united(box);
    if (r.isNull())
        r = QRectF(-0.15, -0.15, 0.3, 0.3);
    return r;
}

namespace {

// GDTF writes a 4x4 matrix as "{a,b,c,tx}{d,e,f,ty}{g,h,i,tz}{0,0,0,1}",
// rows first, translations in meters in the last column.
QMatrix4x4 parseMatrix(const QString &text) {
    static const QRegularExpression number(QStringLiteral("[-+0-9.eE]+"));
    QList<float> values;
    auto it = number.globalMatch(text);
    while (it.hasNext())
        values.append(it.next().captured().toFloat());
    if (values.size() < 12)
        return {};
    if (values.size() < 16)
        values << 0 << 0 << 0 << 1;
    return QMatrix4x4(values.constData());
}

struct Model {
    double length = 0, width = 0, height = 0;
    QString file;
};

// A fixture made of hundreds of cells (an LED wall) would make the 3D view
// crawl; past this many parts, only the first are kept.
constexpr int kMaxParts = 400;

class TopView {
public:
    TopView(const QDomElement &geometries, const QHash<QString, Model> &models, GdtfType &type)
        : m_models(models), m_type(type) {
        for (QDomElement g = geometries.firstChildElement(); !g.isNull(); g = g.nextSiblingElement())
            m_topLevel.insert(g.attribute(QStringLiteral("Name")), g);
    }

    void draw(const QString &root) {
        QDomElement g = m_topLevel.value(root);
        if (g.isNull() && !m_topLevel.isEmpty())
            g = m_topLevel.begin().value();
        if (!g.isNull())
            visit(g, QMatrix4x4(), QMatrix4x4(), false, 0);
    }

private:
    // A part tipped about its X axis by a focus angle (not a square quarter
    // turn, which is how a model is stood up): the same straightened about
    // its own origin, where it stays.
    static QMatrix4x4 level(const QMatrix4x4 &m, bool *changed) {
        *changed = false;
        if (std::abs(m(0, 0) - 1) > 1e-3 || std::abs(m(1, 0)) > 1e-3 || std::abs(m(2, 0)) > 1e-3
            || std::abs(m(0, 1)) > 1e-3 || std::abs(m(0, 2)) > 1e-3)
            return m;
        const double angle = std::abs(qRadiansToDegrees(std::atan2(m(2, 1), m(1, 1))));
        if (angle < 5 || angle > 85)
            return m;
        *changed = true;
        QMatrix4x4 out;
        out.translate(m(0, 3), m(1, 3), m(2, 3));
        return out;
    }

    void visit(const QDomElement &g, const QMatrix4x4 &parent, const QMatrix4x4 &parentPlan, bool levelled, int depth) {
        if (depth > 32)
            return;
        const QMatrix4x4 local = parseMatrix(g.attribute(QStringLiteral("Position")));
        const QMatrix4x4 world = parent * local;
        bool changed = false;
        const QMatrix4x4 plan = parentPlan * (depth > 0 && g.tagName() != QLatin1String("Beam") ? level(local, &changed) : local);
        levelled = levelled || changed;
        const QString kind = g.tagName();
        if (kind == QLatin1String("Axis"))
            m_type.moving = true;

        // A reference reuses a top-level geometry (a pixel of an LED bar, say)
        // at its own position.
        if (kind == QLatin1String("GeometryReference")) {
            const QDomElement target = m_topLevel.value(g.attribute(QStringLiteral("Geometry")));
            if (!target.isNull())
                visit(target, world, plan, levelled, depth + 1);
            return;
        }

        const auto model = m_models.constFind(g.attribute(QStringLiteral("Model")));
        if (kind == QLatin1String("Beam")) {
            // Its lens, where it shows from above: not on a body set level,
            // which faces the front.
            const QVector3D p = plan.map(QVector3D());
            if (!levelled || std::abs(plan.mapVector(QVector3D(0, 0, -1)).z()) > 0.5)
                m_type.emitters.append(QPointF(p.x(), p.y()));
            const double radius = g.attribute(QStringLiteral("BeamRadius")).toDouble();
            m_type.emitterRadius = std::max(m_type.emitterRadius, radius);
            if (m_type.beams.size() < kMaxParts)
                m_type.beams.append({world, g.attribute(QStringLiteral("BeamAngle"), QStringLiteral("25")).toDouble(),
                                     radius > 0 ? radius : 0.05});
            // A lens with a model of its own (each pixel of a wash's face, say): drawn too.
            if (model != m_models.constEnd() && !model->file.isEmpty() && model->length > 0 && model->width > 0
                && m_type.parts.size() < kMaxParts)
                m_type.parts.append({g.attribute(QStringLiteral("Model")), model->file, QString(), QString(),
                                     QVector3D(float(model->length), float(model->width), float(model->height)), world, plan});
        } else if (model != m_models.constEnd() && model->length > 0 && model->width > 0) {
            // The model's box is centered on its geometry; seen from above,
            // it covers the extent of its eight corners.
            double minX = 1e9, minY = 1e9, maxX = -1e9, maxY = -1e9;
            for (int i = 0; i < 8; ++i) {
                const QVector3D c((i & 1 ? 0.5f : -0.5f) * float(model->length),
                                  (i & 2 ? 0.5f : -0.5f) * float(model->width),
                                  (i & 4 ? 0.5f : -0.5f) * float(model->height));
                const QVector3D p = plan.map(c);
                minX = std::min(minX, double(p.x()));
                maxX = std::max(maxX, double(p.x()));
                minY = std::min(minY, double(p.y()));
                maxY = std::max(maxY, double(p.y()));
            }
            m_type.outline.append(QRectF(QPointF(minX, minY), QPointF(maxX, maxY)));
            if (m_type.parts.size() < kMaxParts)
                m_type.parts.append({g.attribute(QStringLiteral("Model")), model->file, QString(), QString(),
                                     QVector3D(float(model->length), float(model->width), float(model->height)), world, plan});
        }

        for (QDomElement c = g.firstChildElement(); !c.isNull(); c = c.nextSiblingElement())
            if (c.tagName() != QLatin1String("Break") && c.tagName() != QLatin1String("WiringObject")
                && c.tagName() != QLatin1String("Inventory") && c.tagName() != QLatin1String("Structure")
                && c.tagName() != QLatin1String("Support") && c.tagName() != QLatin1String("Magnet"))
                visit(c, world, plan, levelled, depth + 1);
    }

    const QHash<QString, Model> &m_models;
    GdtfType &m_type;
    QHash<QString, QDomElement> m_topLevel;
};

// The channels a mode takes on its first DMX break. A channel on a geometry
// that GeometryReferences reuse (each pixel of a bar) repeats at each
// reference's own offset.
int footprint(const QDomElement &mode, const QDomElement &geometries) {
    QHash<QString, QList<QPair<int, int>>> referenceOffsets; // template name -> (break, offset)
    std::function<void(const QDomElement &)> collect = [&](const QDomElement &g) {
        for (QDomElement c = g.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
            if (c.tagName() == QLatin1String("GeometryReference")) {
                const QString target = c.attribute(QStringLiteral("Geometry"));
                for (QDomElement b = c.firstChildElement(QStringLiteral("Break")); !b.isNull();
                     b = b.nextSiblingElement(QStringLiteral("Break")))
                    referenceOffsets[target].append({b.attribute(QStringLiteral("DMXBreak")).toInt(),
                                                     b.attribute(QStringLiteral("DMXOffset")).toInt()});
            }
            collect(c);
        }
    };
    collect(geometries);

    QHash<int, int> highest; // break -> highest channel used
    int firstBreak = 1 << 30;
    const QDomElement channels = mode.firstChildElement(QStringLiteral("DMXChannels"));
    for (QDomElement ch = channels.firstChildElement(QStringLiteral("DMXChannel")); !ch.isNull();
         ch = ch.nextSiblingElement(QStringLiteral("DMXChannel"))) {
        const QString offsetText = ch.attribute(QStringLiteral("Offset"));
        if (offsetText.isEmpty() || offsetText == QLatin1String("None"))
            continue; // a virtual channel takes no address
        int last = 0;
        for (const QString &part : offsetText.split(QLatin1Char(','), Qt::SkipEmptyParts))
            last = std::max(last, part.trimmed().toInt());
        const QString breakText = ch.attribute(QStringLiteral("DMXBreak"), QStringLiteral("1"));
        const QString geometry = ch.attribute(QStringLiteral("Geometry"));
        const auto refs = referenceOffsets.constFind(geometry);
        if (refs != referenceOffsets.constEnd()) {
            for (const auto &[brk, offset] : *refs) {
                highest[brk] = std::max(highest.value(brk), offset + last - 1);
                firstBreak = std::min(firstBreak, brk);
            }
        } else {
            const int brk = breakText.toInt() > 0 ? breakText.toInt() : 1;
            highest[brk] = std::max(highest.value(brk), last);
            firstBreak = std::min(firstBreak, brk);
        }
    }
    return highest.isEmpty() ? 0 : highest.value(firstBreak);
}

} // namespace

namespace Gdtf {

GdtfType parseDescription(const QByteArray &xml, QString *error) {
    GdtfType type;
    QDomDocument doc;
    const auto parsed = doc.setContent(xml);
    if (!parsed) {
        if (error)
            *error = QStringLiteral("description.xml line %1: %2").arg(parsed.errorLine).arg(parsed.errorMessage);
        return type;
    }
    const QDomElement ft = doc.documentElement().firstChildElement(QStringLiteral("FixtureType"));
    if (ft.isNull()) {
        if (error)
            *error = QStringLiteral("description.xml has no FixtureType");
        return type;
    }
    type.manufacturer = ft.attribute(QStringLiteral("Manufacturer"));
    type.name = ft.attribute(QStringLiteral("Name"));
    type.shortName = ft.attribute(QStringLiteral("ShortName"));
    type.longName = ft.attribute(QStringLiteral("LongName"));
    type.description = ft.attribute(QStringLiteral("Description"));
    type.fixtureTypeId = ft.attribute(QStringLiteral("FixtureTypeID"));
    type.thumbnailName = ft.attribute(QStringLiteral("Thumbnail"));
    if (type.name.isEmpty())
        type.name = type.longName.isEmpty() ? QStringLiteral("Unnamed") : type.longName;

    QHash<QString, Model> models;
    const QDomElement modelList = ft.firstChildElement(QStringLiteral("Models"));
    for (QDomElement m = modelList.firstChildElement(QStringLiteral("Model")); !m.isNull();
         m = m.nextSiblingElement(QStringLiteral("Model")))
        models.insert(m.attribute(QStringLiteral("Name")),
                      {m.attribute(QStringLiteral("Length")).toDouble(),
                       m.attribute(QStringLiteral("Width")).toDouble(),
                       m.attribute(QStringLiteral("Height")).toDouble(),
                       m.attribute(QStringLiteral("File"))});

    const QDomElement geometries = ft.firstChildElement(QStringLiteral("Geometries"));
    const QDomElement modeList = ft.firstChildElement(QStringLiteral("DMXModes"));
    QString rootGeometry;
    for (QDomElement m = modeList.firstChildElement(QStringLiteral("DMXMode")); !m.isNull();
         m = m.nextSiblingElement(QStringLiteral("DMXMode"))) {
        type.modes.append({m.attribute(QStringLiteral("Name")), footprint(m, geometries)});
        if (rootGeometry.isEmpty())
            rootGeometry = m.attribute(QStringLiteral("Geometry"));
    }

    TopView(geometries, models, type).draw(rootGeometry);

    // The first beam describes the fixture's light; a multi-cell fixture
    // repeats the same one.
    const QDomNodeList beams = geometries.elementsByTagName(QStringLiteral("Beam"));
    double beamPower = 0;
    for (int i = 0; i < beams.size(); ++i) {
        const QDomElement b = beams.at(i).toElement();
        if (i == 0) {
            type.beamAngle = b.attribute(QStringLiteral("BeamAngle"), QStringLiteral("25")).toDouble();
            type.fieldAngle = b.attribute(QStringLiteral("FieldAngle"), QString::number(type.beamAngle)).toDouble();
            type.beamType = b.attribute(QStringLiteral("BeamType"), QStringLiteral("Wash"));
            type.luminousFlux = b.attribute(QStringLiteral("LuminousFlux")).toDouble();
        }
        beamPower += b.attribute(QStringLiteral("PowerConsumption")).toDouble();
    }

    const QDomElement props = ft.firstChildElement(QStringLiteral("PhysicalDescriptions"))
                                  .firstChildElement(QStringLiteral("Properties"));
    type.weight = props.firstChildElement(QStringLiteral("Weight")).attribute(QStringLiteral("Value")).toDouble();
    type.power = props.firstChildElement(QStringLiteral("PowerConsumption")).attribute(QStringLiteral("Value")).toDouble();
    if (type.power <= 0) {
        // Newer files put the plug's load on a wiring object instead.
        const QDomNodeList wires = geometries.elementsByTagName(QStringLiteral("WiringObject"));
        for (int i = 0; i < wires.size(); ++i) {
            const QDomElement w = wires.at(i).toElement();
            if (w.attribute(QStringLiteral("ComponentType")) == QLatin1String("Consumer"))
                type.power += w.attribute(QStringLiteral("ElectricalPayLoad")).toDouble();
        }
    }
    if (type.power <= 0)
        type.power = beamPower;

    // Wiring objects (GDTF 1.2) or the older list of connectors.
    const QDomNodeList wires = geometries.elementsByTagName(QStringLiteral("WiringObject"));
    for (int i = 0; i < wires.size(); ++i) {
        const QDomElement w = wires.at(i).toElement();
        const QString line = QStringLiteral("%1: %2").arg(w.attribute(QStringLiteral("Name")), w.attribute(QStringLiteral("ConnectorType")));
        if (!type.connectors.contains(line))
            type.connectors.append(line);
    }
    if (type.connectors.isEmpty()) {
        const QDomNodeList plugs = ft.firstChildElement(QStringLiteral("PhysicalDescriptions"))
                                       .firstChildElement(QStringLiteral("Connectors"))
                                       .elementsByTagName(QStringLiteral("Connector"));
        for (int i = 0; i < plugs.size(); ++i) {
            const QDomElement c = plugs.at(i).toElement();
            type.connectors.append(QStringLiteral("%1: %2").arg(c.attribute(QStringLiteral("Name")), c.attribute(QStringLiteral("Type"))));
        }
    }
    return type;
}

namespace {

// Andrew's monotone chain: the convex hull, counter-clockwise.
QPolygonF hull(QList<QPointF> points) {
    std::sort(points.begin(), points.end(), [](const QPointF &a, const QPointF &b) {
        return a.x() < b.x() || (a.x() == b.x() && a.y() < b.y());
    });
    if (points.size() < 3)
        return QPolygonF(points);
    auto cross = [](const QPointF &o, const QPointF &a, const QPointF &b) {
        return (a.x() - o.x()) * (b.y() - o.y()) - (a.y() - o.y()) * (b.x() - o.x());
    };
    QList<QPointF> h(2 * points.size());
    int k = 0;
    for (qsizetype i = 0; i < points.size(); ++i) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], points[i]) <= 0)
            --k;
        h[k++] = points[i];
    }
    for (qsizetype i = points.size() - 2, t = k + 1; i >= 0; --i) {
        while (k >= t && cross(h[k - 2], h[k - 1], points[i]) <= 0)
            --k;
        h[k++] = points[i];
    }
    h.resize(k - 1);
    return QPolygonF(h);
}

// A mesh's outline from above, holes and all: its triangles drawn flat at a
// millimetre or two a pixel, the covered pixels joined into one shape.
// A chain of points with those off the line by less than `tolerance` taken
// out (Douglas-Peucker), its ends kept.
void simplifyChain(const QPolygonF &points, int first, int last, double tolerance, QList<bool> &keep) {
    if (last <= first + 1)
        return;
    const QPointF a = points[first], b = points[last % points.size()];
    const QPointF d = b - a;
    const double len = std::hypot(d.x(), d.y());
    double worst = -1;
    int at = -1;
    for (int i = first + 1; i < last; ++i) {
        const QPointF v = points[i] - a;
        const double off = len > 0 ? std::abs(v.x() * d.y() - v.y() * d.x()) / len : std::hypot(v.x(), v.y());
        if (off > worst) {
            worst = off;
            at = i;
        }
    }
    if (worst <= tolerance)
        return;
    keep[at] = true;
    simplifyChain(points, first, at, tolerance, keep);
    simplifyChain(points, at, last, tolerance, keep);
}

// A closed outline, its pixel steps smoothed into straight runs.
QPolygonF simplifyLoop(const QPolygonF &loop, double tolerance) {
    const int n = int(loop.size());
    if (n < 4)
        return loop;
    // Split where it is widest: from the first point to the one farthest off.
    int far = 0;
    double best = -1;
    for (int i = 1; i < n; ++i) {
        const QPointF v = loop[i] - loop[0];
        if (v.x() * v.x() + v.y() * v.y() > best) {
            best = v.x() * v.x() + v.y() * v.y();
            far = i;
        }
    }
    QList<bool> keep(n, false);
    keep[0] = keep[far] = true;
    simplifyChain(loop, 0, far, tolerance, keep);
    simplifyChain(loop, far, n, tolerance, keep);
    QPolygonF out;
    for (int i = 0; i < n; ++i)
        if (keep[i])
            out.append(loop[i]);
    return out;
}

double loopArea(const QPolygonF &p) {
    double a = 0;
    for (qsizetype i = 0; i < p.size(); ++i) {
        const QPointF &u = p[i], &v = p[(i + 1) % p.size()];
        a += u.x() * v.y() - v.x() * u.y();
    }
    return std::abs(a) / 2;
}

// The covered (white) pixels of `image` as an outline in meters, `scale`
// pixels a meter from (x0, y0) less a pixel's margin: each covered pixel's
// edges onto uncovered ones, turning the same way round, joined into closed
// loops (the outline and its holes), their steps smoothed and specks left out.
QPainterPath traceImage(const QImage &image, double x0, double y0, double scale) {
    const int w = image.width(), h = image.height();
    auto covered = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h && image.constScanLine(y)[x] >= 128; };
    const int stride = w + 1;
    QList<int> out1((w + 1) * (h + 1), -1), out2((w + 1) * (h + 1), -1);
    auto edge = [&](int ax, int ay, int bx, int by) {
        const int a = ay * stride + ax, b = by * stride + bx;
        (out1[a] < 0 ? out1[a] : out2[a]) = b;
    };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            if (!covered(x, y))
                continue;
            if (!covered(x, y - 1))
                edge(x, y, x + 1, y);
            if (!covered(x + 1, y))
                edge(x + 1, y, x + 1, y + 1);
            if (!covered(x, y + 1))
                edge(x + 1, y + 1, x, y + 1);
            if (!covered(x - 1, y))
                edge(x, y + 1, x, y);
        }
    QPainterPath path;
    path.setFillRule(Qt::OddEvenFill);
    auto meters = [&](int v) { return QPointF(x0 + (v % stride - 1) / scale, y0 + (v / stride - 1) / scale); };
    for (int start = 0; start < out1.size(); ++start) {
        while (out1[start] >= 0) {
            QList<int> loop;
            int v = start;
            do {
                loop.append(v);
                int &next = out2[v] >= 0 ? out2[v] : out1[v];
                const int n = next;
                next = -1;
                v = n;
            } while (v != start && v >= 0 && loop.size() < 4 * (w + 1) * (h + 1));
            // Only its corners: points on a straight run add nothing.
            QPolygonF polygon;
            for (qsizetype k = 0; k < loop.size(); ++k) {
                const int a = loop[(k + loop.size() - 1) % loop.size()], b = loop[k], c = loop[(k + 1) % loop.size()];
                const int dx1 = b % stride - a % stride, dy1 = b / stride - a / stride;
                const int dx2 = c % stride - b % stride, dy2 = c / stride - b / stride;
                if (dx1 != dx2 || dy1 != dy2)
                    polygon.append(meters(b));
            }
            // A pixel's steps become straight lines; a speck of a few pixels goes.
            polygon = simplifyLoop(polygon, 1.1 / scale);
            if (polygon.size() >= 3 && loopArea(polygon) >= 6 / (scale * scale)) {
                path.addPolygon(polygon);
                path.closeSubpath();
            }
        }
    }
    return path;
}

QPainterPath outlineFromAbove(const Glb::Mesh &mesh, const QMatrix4x4 &m) {
    QList<QPointF> flat;
    flat.reserve(mesh.points.size());
    for (const QVector3D &g : mesh.points) {
        // glTF is Y up, GDTF Z up.
        const QVector3D p = m.map(QVector3D(g.x(), -g.z(), g.y()));
        flat.append(QPointF(p.x(), p.y()));
    }
    if (flat.isEmpty())
        return {};
    double x0 = flat[0].x(), x1 = x0, y0 = flat[0].y(), y1 = y0;
    for (const QPointF &p : std::as_const(flat)) {
        x0 = std::min(x0, p.x());
        x1 = std::max(x1, p.x());
        y0 = std::min(y0, p.y());
        y1 = std::max(y1, p.y());
    }
    const double size = std::max(x1 - x0, y1 - y0);
    if (size <= 0)
        return {};
    const double scale = std::min(1000.0, 500.0 / size); // pixels a meter
    const int w = int(std::ceil((x1 - x0) * scale)) + 3, h = int(std::ceil((y1 - y0) * scale)) + 3;
    QImage image(w, h, QImage::Format_Grayscale8);
    image.fill(0);
    {
        QPainter painter(&image);
        painter.setPen(QPen(Qt::white, 0)); // edge-on faces still leave their line
        painter.setBrush(Qt::white);
        auto at = [&](quint32 i) { return QPointF((flat[i].x() - x0) * scale + 1, (flat[i].y() - y0) * scale + 1); };
        for (qsizetype t = 0; t + 2 < mesh.triangles.size(); t += 3) {
            const QPointF tri[3] = {at(mesh.triangles[t]), at(mesh.triangles[t + 1]), at(mesh.triangles[t + 2])};
            painter.drawPolygon(tri, 3);
        }
    }
    return traceImage(image, x0, y0, scale);
}

// All the parts together, from above: the one outline a symbol is drawn round.
QPainterPath unionOutline(const QList<QPainterPath> &parts) {
    QRectF all;
    for (const QPainterPath &p : parts)
        all = all.isNull() ? p.boundingRect() : all.united(p.boundingRect());
    const double size = std::max(all.width(), all.height());
    if (parts.isEmpty() || size <= 0)
        return {};
    const double scale = std::min(1000.0, 600.0 / size);
    const int w = int(std::ceil(all.width() * scale)) + 3, h = int(std::ceil(all.height() * scale)) + 3;
    QImage image(w, h, QImage::Format_Grayscale8);
    image.fill(0);
    {
        QPainter painter(&image);
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::white);
        painter.translate(1, 1);
        painter.scale(scale, scale);
        painter.translate(-all.left(), -all.top());
        for (const QPainterPath &p : parts)
            painter.drawPath(p);
    }
    return traceImage(image, all.left(), all.top(), scale);
}

// Each part's outline from above, level: from its model where it has one, its
// box where not. Nothing if a model is far from its part's size (in other
// units, or turned), as the boxes are right then.
QList<QPainterPath> silhouette(const QString &path, const QList<GdtfPart> &parts) {
    QList<QPainterPath> out;
    bool anyModel = false;
    for (const GdtfPart &part : parts) {
        QList<QPointF> box;
        for (int i = 0; i < 8; ++i) {
            const QVector3D c((i & 1 ? 0.5f : -0.5f) * part.size.x(), (i & 2 ? 0.5f : -0.5f) * part.size.y(),
                              (i & 4 ? 0.5f : -0.5f) * part.size.z());
            const QVector3D p = part.plan.map(c);
            box.append(QPointF(p.x(), p.y()));
        }
        QPainterPath boxPath;
        boxPath.addPolygon(hull(box));
        boxPath.closeSubpath();
        QPainterPath shape;
        if (!part.gltfEntry.isEmpty() || !part.entry3ds.isEmpty()) {
            const QByteArray data = Zip::read(path, part.gltfEntry.isEmpty() ? part.entry3ds : part.gltfEntry);
            if (data.size() < 8 * 1024 * 1024)
                shape = outlineFromAbove(part.gltfEntry.isEmpty() ? Glb::from3ds(data, part.size) : Glb::parse(data), part.plan);
            if (shape.isEmpty())
                return {};
            const QRectF a = shape.boundingRect(), b = boxPath.boundingRect();
            if (b.width() > 0.01 && b.height() > 0.01
                && (a.width() / b.width() < 0.5 || a.width() / b.width() > 1.6 || a.height() / b.height() < 0.5
                    || a.height() / b.height() > 1.6))
                return {};
            anyModel = true;
        }
        out.append(shape.isEmpty() ? boxPath : shape);
    }
    if (!anyModel)
        return {};
    // Bits too small to read at a plan's scale (a knob, a fin) left off, so the
    // symbol shows the fixture's main parts clearly.
    auto area = [](const QPainterPath &p) {
        const QRectF b = p.boundingRect();
        return b.width() * b.height();
    };
    double biggest = 0;
    for (const QPainterPath &p : std::as_const(out))
        biggest = std::max(biggest, area(p));
    QList<QPainterPath> kept;
    for (const QPainterPath &p : std::as_const(out))
        if (area(p) >= biggest * 0.005)
            kept.append(p);
    return kept;
}

} // namespace

GdtfType load(const QString &path, QString *error) {
    QString err;
    const QByteArray xml = Zip::read(path, QStringLiteral("description.xml"), &err);
    if (xml.isNull()) {
        if (error)
            *error = err;
        return {};
    }
    GdtfType type = parseDescription(xml, error);
    if (!type.isValid())
        return type;
    type.path = QFileInfo(path).absoluteFilePath();
    type.fileName = QFileInfo(path).fileName();

    // Which parts have a glTF model in the archive.
    const QStringList entries = Zip::list(path);
    for (GdtfPart &part : type.parts) {
        const QString entry = QStringLiteral("models/gltf/%1.glb").arg(part.file);
        if (!part.file.isEmpty() && entries.contains(entry, Qt::CaseInsensitive))
            part.gltfEntry = entry;
        else if (!part.file.isEmpty())
            for (const QString &e : entries)
                if (e.compare(QStringLiteral("models/3ds/%1.3ds").arg(part.file), Qt::CaseInsensitive) == 0)
                    part.entry3ds = e;
    }
    type.silhouette = silhouette(path, type.parts);
    // Its outline round everything, drawn heavier than the parts inside.
    {
        QList<QPainterPath> parts = type.silhouette;
        if (parts.isEmpty())
            for (const QRectF &r : type.outline) {
                QPainterPath box;
                box.addRect(r);
                parts.append(box);
            }
        type.silhouetteOutline = unionOutline(parts);
    }

    const QString thumb = type.thumbnailName;
    if (!thumb.isEmpty()) {
        for (const char *ext : {"png", "svg"}) {
            const QByteArray data = Zip::read(path, thumb + QLatin1Char('.') + QLatin1String(ext));
            if (!data.isEmpty()) {
                type.thumbnail = data;
                type.thumbnailFormat = QLatin1String(ext);
                break;
            }
        }
    }
    return type;
}

} // namespace Gdtf
