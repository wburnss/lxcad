#include "gdtf.h"
#include "glb.h"

#include <QDomDocument>
#include <QFileInfo>
#include <QHash>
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
            visit(g, QMatrix4x4(), 0);
    }

private:
    void visit(const QDomElement &g, const QMatrix4x4 &parent, int depth) {
        if (depth > 32)
            return;
        const QMatrix4x4 world = parent * parseMatrix(g.attribute(QStringLiteral("Position")));
        const QString kind = g.tagName();
        if (kind == QLatin1String("Axis"))
            m_type.moving = true;

        // A reference reuses a top-level geometry (a pixel of an LED bar, say)
        // at its own position.
        if (kind == QLatin1String("GeometryReference")) {
            const QDomElement target = m_topLevel.value(g.attribute(QStringLiteral("Geometry")));
            if (!target.isNull())
                visit(target, world, depth + 1);
            return;
        }

        const auto model = m_models.constFind(g.attribute(QStringLiteral("Model")));
        if (kind == QLatin1String("Beam")) {
            const QVector3D p = world.map(QVector3D());
            m_type.emitters.append(QPointF(p.x(), p.y()));
            const double radius = g.attribute(QStringLiteral("BeamRadius")).toDouble();
            m_type.emitterRadius = std::max(m_type.emitterRadius, radius);
            if (m_type.beams.size() < kMaxParts)
                m_type.beams.append({world, g.attribute(QStringLiteral("BeamAngle"), QStringLiteral("25")).toDouble(),
                                     radius > 0 ? radius : 0.05});
        } else if (model != m_models.constEnd() && model->length > 0 && model->width > 0) {
            // The model's box is centered on its geometry; seen from above,
            // it covers the extent of its eight corners.
            double minX = 1e9, minY = 1e9, maxX = -1e9, maxY = -1e9;
            for (int i = 0; i < 8; ++i) {
                const QVector3D c((i & 1 ? 0.5f : -0.5f) * float(model->length),
                                  (i & 2 ? 0.5f : -0.5f) * float(model->width),
                                  (i & 4 ? 0.5f : -0.5f) * float(model->height));
                const QVector3D p = world.map(c);
                minX = std::min(minX, double(p.x()));
                maxX = std::max(maxX, double(p.x()));
                minY = std::min(minY, double(p.y()));
                maxY = std::max(maxY, double(p.y()));
            }
            m_type.outline.append(QRectF(QPointF(minX, minY), QPointF(maxX, maxY)));
            if (m_type.parts.size() < kMaxParts)
                m_type.parts.append({g.attribute(QStringLiteral("Model")), model->file, QString(),
                                     QVector3D(float(model->length), float(model->width), float(model->height)), world});
        }

        for (QDomElement c = g.firstChildElement(); !c.isNull(); c = c.nextSiblingElement())
            if (c.tagName() != QLatin1String("Break") && c.tagName() != QLatin1String("WiringObject")
                && c.tagName() != QLatin1String("Inventory") && c.tagName() != QLatin1String("Structure")
                && c.tagName() != QLatin1String("Support") && c.tagName() != QLatin1String("Magnet"))
                visit(c, world, depth + 1);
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

// Each part's shape from above: its model's hull where it has one, its box
// where not. Nothing if a model is far from its part's size (in other units,
// or turned), as the boxes are right then.
QList<QPolygonF> silhouette(const QString &path, const QList<GdtfPart> &parts) {
    QList<QPolygonF> out;
    bool anyModel = false;
    for (const GdtfPart &part : parts) {
        QList<QPointF> box;
        for (int i = 0; i < 8; ++i) {
            const QVector3D c((i & 1 ? 0.5f : -0.5f) * part.size.x(), (i & 2 ? 0.5f : -0.5f) * part.size.y(),
                              (i & 4 ? 0.5f : -0.5f) * part.size.z());
            const QVector3D p = part.world.map(c);
            box.append(QPointF(p.x(), p.y()));
        }
        const QPolygonF boxHull = hull(box);
        QPolygonF shape;
        if (!part.gltfEntry.isEmpty()) {
            const QByteArray data = Zip::read(path, part.gltfEntry);
            if (data.size() < 8 * 1024 * 1024) {
                const Glb::Mesh mesh = Glb::parse(data);
                QList<QPointF> points;
                points.reserve(mesh.points.size());
                // glTF is Y up, GDTF Z up.
                for (const QVector3D &g : mesh.points) {
                    const QVector3D p = part.world.map(QVector3D(g.x(), -g.z(), g.y()));
                    points.append(QPointF(p.x(), p.y()));
                }
                shape = hull(points);
            }
            if (shape.size() < 3)
                return {};
            const QRectF a = shape.boundingRect(), b = boxHull.boundingRect();
            if (b.width() > 0.01 && b.height() > 0.01
                && (a.width() / b.width() < 0.5 || a.width() / b.width() > 1.6 || a.height() / b.height() < 0.5
                    || a.height() / b.height() > 1.6))
                return {};
            anyModel = true;
        }
        out.append(shape.size() >= 3 ? shape : boxHull);
    }
    return anyModel ? out : QList<QPolygonF>();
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
    }
    type.silhouette = silhouette(path, type.parts);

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
