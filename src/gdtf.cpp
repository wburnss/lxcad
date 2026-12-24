#include "gdtf.h"
#include "glb.h"

#include <QDomDocument>
#include <QFileInfo>
#include <QHash>
#include <QLocale>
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
// translations in meters in the last column. Each row's first three numbers are
// one of the geometry's axes (u, v, w), as in an MVR: that is how grandMA3 and
// the manufacturers' files have it. The files LXCAD made up to 6.0.2 had them
// down the columns instead (\a columns).
QMatrix4x4 parseMatrix(const QString &text, bool columns) {
    static const QRegularExpression number(QStringLiteral("[-+0-9.eE]+"));
    QList<float> values;
    auto it = number.globalMatch(text);
    while (it.hasNext())
        values.append(it.next().captured().toFloat());
    if (values.size() < 12)
        return {};
    if (values.size() < 16)
        values << 0 << 0 << 0 << 1;
    if (!columns) {
        std::swap(values[1], values[4]);
        std::swap(values[2], values[8]);
        std::swap(values[6], values[9]);
    }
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
        : m_geometries(geometries), m_models(models), m_type(type), m_columns(type.axesInColumns) {
        for (QDomElement g = geometries.firstChildElement(); !g.isNull(); g = g.nextSiblingElement())
            m_topLevel.insert(g.attribute(QStringLiteral("Name")), g);
    }

    void draw(const QString &root) {
        QDomElement g = m_topLevel.value(root);
        if (g.isNull() && !m_topLevel.isEmpty())
            g = m_topLevel.begin().value();
        m_type.joints.append({g.isNull() ? QString() : g.attribute(QStringLiteral("Name")), -1, QMatrix4x4()});
        if (!g.isNull()) {
            m_body = handTiltedBody(g);
            visit(g, QMatrix4x4(), QMatrix4x4(), false, 0, {0, {}, -1, 0});
        }
    }

private:
    bool hasModel(const QDomElement &g) const {
        const auto model = m_models.constFind(g.attribute(QStringLiteral("Model")));
        return model != m_models.constEnd() && model->length > 0 && model->width > 0;
    }

    // A model in it or under it.
    bool holdsModel(const QDomElement &g, int depth = 0) const {
        if (hasModel(g))
            return true;
        if (depth > 32)
            return false;
        for (QDomElement c = g.firstChildElement(); !c.isNull(); c = c.nextSiblingElement())
            if (c.tagName() == QLatin1String("Geometry") && holdsModel(c, depth + 1))
                return true;
        return false;
    }

    // The body a hand tilts on its yoke: in a fixture with no axis and no pan
    // or tilt channel, whose root (the yoke) has a model, the one geometry
    // with a model in it or under it that the root holds (a geometry on the
    // knobs' axis, the pivot, the body's model under it; or the body itself,
    // turned about its origin). None when it holds several or references (the
    // cells of a bar).
    QDomElement handTiltedBody(const QDomElement &root) const {
        if (!m_geometries.elementsByTagName(QStringLiteral("Axis")).isEmpty() || !hasModel(root))
            return {};
        for (const GdtfMode &mode : std::as_const(m_type.modes))
            for (const GdtfChannel &c : mode.channels)
                for (const GdtfFunction &fn : c.functions)
                    if (fn.attribute.startsWith(QLatin1String("Pan")) || fn.attribute.startsWith(QLatin1String("Tilt")))
                        return {};
        QDomElement body;
        for (QDomElement c = root.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
            if (c.tagName() == QLatin1String("GeometryReference"))
                return {};
            if (c.tagName() != QLatin1String("Geometry") || !holdsModel(c))
                continue; // its beam, its wiring and the like
            if (!body.isNull())
                return {};
            body = c;
        }
        return body;
    }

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

    // Where a geometry is in the tree: its joint, the geometries down to it
    // (root first), and inside a reference, where the referenced ones start
    // and the reference's DMX offset.
    struct Context {
        int joint = 0;
        QStringList chain;
        int referenceStart = -1;
        int referenceOffset = 0;
    };

    void visit(const QDomElement &g, const QMatrix4x4 &parent, const QMatrix4x4 &parentPlan, bool levelled, int depth,
               Context context) {
        if (depth > 32)
            return;
        const QMatrix4x4 local = parseMatrix(g.attribute(QStringLiteral("Position")), m_columns);
        const QMatrix4x4 world = parent * local;
        bool changed = false;
        const QMatrix4x4 plan = parentPlan * (depth > 0 && g.tagName() != QLatin1String("Beam") ? level(local, &changed) : local);
        levelled = levelled || changed;
        const QString kind = g.tagName();
        if (kind != QLatin1String("GeometryReference"))
            context.chain.append(g.attribute(QStringLiteral("Name")));
        if (!m_body.isNull() && g == m_body && m_type.joints.size() < kMaxParts) {
            m_type.joints.append({g.attribute(QStringLiteral("Name")), context.joint, world, context.referenceOffset, false});
            context.joint = int(m_type.joints.size()) - 1;
            m_type.tiltJoint = context.joint;
        }
        if (kind == QLatin1String("Axis")) {
            m_type.moving = true;
            if (m_type.joints.size() < kMaxParts) {
                m_type.joints.append({g.attribute(QStringLiteral("Name")), context.joint, world, context.referenceOffset,
                                      context.referenceStart >= 0});
                context.joint = int(m_type.joints.size()) - 1;
            }
        }

        // A reference reuses a top-level geometry (a pixel of an LED bar, say)
        // at its own position.
        if (kind == QLatin1String("GeometryReference")) {
            const QDomElement target = m_topLevel.value(g.attribute(QStringLiteral("Geometry")));
            if (!target.isNull()) {
                Context inside = context;
                inside.referenceStart = int(context.chain.size());
                inside.referenceOffset = 0;
                for (QDomElement b = g.firstChildElement(QStringLiteral("Break")); !b.isNull();
                     b = b.nextSiblingElement(QStringLiteral("Break")))
                    if (b.attribute(QStringLiteral("DMXBreak"), QStringLiteral("1")).toInt() <= 1) {
                        inside.referenceOffset = b.attribute(QStringLiteral("DMXOffset")).toInt();
                        break;
                    }
                visit(target, world, plan, levelled, depth + 1, inside);
            }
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
            if (m_type.beams.size() < kMaxParts) {
                GdtfBeam beam{world, g.attribute(QStringLiteral("BeamAngle"), QStringLiteral("25")).toDouble(),
                              radius > 0 ? radius : 0.05};
                beam.joint = context.joint;
                for (qsizetype i = context.chain.size() - 1; i >= 0; --i)
                    beam.chain.append(context.chain[i]);
                beam.referenceFrom = context.referenceStart >= 0 ? int(context.chain.size()) - context.referenceStart : 0;
                beam.referenceOffset = context.referenceOffset;
                m_type.beams.append(beam);
            }
            // A lens with a model of its own (each pixel of a wash's face, say): drawn too.
            if (model != m_models.constEnd() && !model->file.isEmpty() && model->length > 0 && model->width > 0
                && m_type.parts.size() < kMaxParts)
                m_type.parts.append({g.attribute(QStringLiteral("Model")), model->file, QString(), QString(),
                                     QVector3D(float(model->length), float(model->width), float(model->height)), world, plan,
                                     context.joint});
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
                                     QVector3D(float(model->length), float(model->width), float(model->height)), world, plan,
                                     context.joint});
        }

        for (QDomElement c = g.firstChildElement(); !c.isNull(); c = c.nextSiblingElement())
            if (c.tagName() != QLatin1String("Break") && c.tagName() != QLatin1String("WiringObject")
                && c.tagName() != QLatin1String("Inventory") && c.tagName() != QLatin1String("Structure")
                && c.tagName() != QLatin1String("Support") && c.tagName() != QLatin1String("Magnet"))
                visit(c, world, plan, levelled, depth + 1, context);
    }

    QDomElement m_geometries;
    QDomElement m_body;
    const QHash<QString, Model> &m_models;
    GdtfType &m_type;
    bool m_columns;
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

// A mode's channels on its first break, their functions in DMX order.
QList<GdtfChannel> channelsOf(const QDomElement &mode) {
    QList<GdtfChannel> out;
    const QDomElement channels = mode.firstChildElement(QStringLiteral("DMXChannels"));
    for (QDomElement ch = channels.firstChildElement(QStringLiteral("DMXChannel")); !ch.isNull();
         ch = ch.nextSiblingElement(QStringLiteral("DMXChannel"))) {
        const QString offsetText = ch.attribute(QStringLiteral("Offset"));
        if (offsetText.isEmpty() || offsetText == QLatin1String("None"))
            continue;
        const int brk = ch.attribute(QStringLiteral("DMXBreak"), QStringLiteral("1")).toInt();
        if (brk > 1)
            continue;
        GdtfChannel channel;
        channel.geometry = ch.attribute(QStringLiteral("Geometry"));
        for (const QString &part : offsetText.split(QLatin1Char(','), Qt::SkipEmptyParts))
            channel.offsets.append(part.trimmed().toInt());
        if (channel.offsets.isEmpty() || channel.offsets.size() > 4)
            continue;
        const int bytes = channel.bytes();
        const QString initial = ch.attribute(QStringLiteral("InitialFunction")).section(QLatin1Char('.'), -1);
        bool initialFound = false;
        for (QDomElement lc = ch.firstChildElement(QStringLiteral("LogicalChannel")); !lc.isNull();
             lc = lc.nextSiblingElement(QStringLiteral("LogicalChannel"))) {
            for (QDomElement cf = lc.firstChildElement(QStringLiteral("ChannelFunction")); !cf.isNull();
                 cf = cf.nextSiblingElement(QStringLiteral("ChannelFunction"))) {
                GdtfFunction f;
                f.attribute = cf.attribute(QStringLiteral("Attribute"), lc.attribute(QStringLiteral("Attribute")));
                f.name = cf.attribute(QStringLiteral("Name"));
                f.from = Gdtf::dmxValue(cf.attribute(QStringLiteral("DMXFrom"), QStringLiteral("0/1")), bytes);
                f.physicalFrom = cf.attribute(QStringLiteral("PhysicalFrom"), QStringLiteral("0")).toDouble();
                f.physicalTo = cf.attribute(QStringLiteral("PhysicalTo"), QStringLiteral("1")).toDouble();
                f.defaultValue = Gdtf::dmxValue(cf.attribute(QStringLiteral("Default"), cf.attribute(QStringLiteral("DMXFrom"))), bytes);
                f.wheel = cf.attribute(QStringLiteral("Wheel"));
                f.emitter = cf.attribute(QStringLiteral("Emitter"));
                for (QDomElement cs = cf.firstChildElement(QStringLiteral("ChannelSet")); !cs.isNull();
                     cs = cs.nextSiblingElement(QStringLiteral("ChannelSet"))) {
                    GdtfChannelSet set;
                    set.from = Gdtf::dmxValue(cs.attribute(QStringLiteral("DMXFrom"), QStringLiteral("0/1")), bytes);
                    set.name = cs.attribute(QStringLiteral("Name"));
                    set.wheelSlot = std::max(0, cs.attribute(QStringLiteral("WheelSlotIndex")).toInt());
                    set.hasPhysical = cs.hasAttribute(QStringLiteral("PhysicalFrom"));
                    set.physical = cs.attribute(QStringLiteral("PhysicalFrom")).toDouble();
                    f.sets.append(set);
                }
                if (!initialFound && !initial.isEmpty() && f.name == initial) {
                    channel.initial = f.defaultValue;
                    initialFound = true;
                }
                channel.functions.append(f);
            }
        }
        if (channel.functions.isEmpty())
            continue;
        std::stable_sort(channel.functions.begin(), channel.functions.end(),
                         [](const GdtfFunction &a, const GdtfFunction &b) { return a.from < b.from; });
        if (ch.hasAttribute(QStringLiteral("Default")))
            channel.initial = Gdtf::dmxValue(ch.attribute(QStringLiteral("Default")), bytes);
        else if (!initialFound)
            channel.initial = channel.functions.first().defaultValue;
        out.append(channel);
    }
    return out;
}

} // namespace

int GdtfChannel::functionAt(qint64 value) const {
    int at = 0;
    for (int i = 0; i < functions.size(); ++i)
        if (functions[i].from <= value)
            at = i;
    return at;
}

qint64 GdtfChannel::functionEnd(int index) const {
    for (int i = index + 1; i < functions.size(); ++i)
        if (functions[i].from > functions[index].from)
            return functions[i].from - 1;
    return maximum();
}

namespace Gdtf {

qint64 dmxValue(const QString &text, int bytes) {
    const qint64 value = text.section(QLatin1Char('/'), 0, 0).toLongLong();
    const int given = std::clamp(text.contains(QLatin1Char('/')) ? text.section(QLatin1Char('/'), 1).toInt() : 1, 1, 4);
    if (value < 0)
        return 0;
    return given >= bytes ? value >> (8 * (given - bytes)) : value << (8 * (bytes - given));
}

QColor cieColor(const QString &xyY) {
    const QStringList v = xyY.split(QLatin1Char(','));
    if (v.size() < 2)
        return QColor(Qt::white);
    const double x = v[0].toDouble(), y = v[1].toDouble();
    if (y <= 0)
        return QColor(Qt::white);
    const double X = x / y, Y = 1, Z = (1 - x - y) / y;
    double r = 3.2406 * X - 1.5372 * Y - 0.4986 * Z;
    double g = -0.9689 * X + 1.8758 * Y + 0.0415 * Z;
    double b = 0.0557 * X - 0.2040 * Y + 1.0570 * Z;
    r = std::max(0.0, r);
    g = std::max(0.0, g);
    b = std::max(0.0, b);
    const double top = std::max({r, g, b, 1e-6});
    auto gamma = [](double c) { return c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1 / 2.4) - 0.055; };
    return QColor::fromRgbF(float(gamma(r / top)), float(gamma(g / top)), float(gamma(b / top)));
}

// Its beam leaves along the body's -Y, out of the lens: in the files made up
// to 6.0.2 its axes, read as rows, would send it out of the back.
bool axesInColumns(const QString &description, const QDomElement &geometries) {
    if (!description.contains(QLatin1String("made by LXCAD"), Qt::CaseInsensitive)
        && !description.contains(QLatin1String("made by Rig Plan"), Qt::CaseInsensitive))
        return false;
    const QDomNodeList beams = geometries.elementsByTagName(QStringLiteral("Beam"));
    return !beams.isEmpty() && parseMatrix(beams.at(0).toElement().attribute(QStringLiteral("Position")), true)(1, 2) > 0.5f;
}

QByteArray axesInRows(const QByteArray &xml) {
    static const QRegularExpression position(QStringLiteral(
        "( Position=\"\\{)([^,{}\"]+),([^,{}\"]+),([^,{}\"]+)(,[^{}\"]*\\}\\{)([^,{}\"]+),([^,{}\"]+),([^,{}\"]+)(,[^{}\"]*\\}\\{)"
        "([^,{}\"]+),([^,{}\"]+),([^,{}\"]+)(,)"));
    return QString::fromUtf8(xml).replace(position, QStringLiteral("\\1\\2,\\6,\\10\\5\\3,\\7,\\11\\9\\4,\\8,\\12\\13")).toUtf8();
}

QByteArray shuttersOpen(const QByteArray &xml) {
    static const QRegularExpression open(QStringLiteral(
        "(<ChannelFunction Name=\"(?:Open|No function)[^\"]*\" Attribute=\"Shutter1\"[^>]* PhysicalFrom=)\"0\"( PhysicalTo=\"1\")"));
    static const QRegularExpression closed(QStringLiteral(
        "(<ChannelFunction Name=\"Closed\" Attribute=\"Shutter1\"[^>]* PhysicalFrom=\"0\" PhysicalTo=)\"1\""));
    return QString::fromUtf8(xml).replace(open, QStringLiteral("\\1\"1\"\\2")).replace(closed, QStringLiteral("\\1\"0\"")).toUtf8();
}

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
         m = m.nextSiblingElement(QStringLiteral("Model"))) {
        Model model{m.attribute(QStringLiteral("Length")).toDouble(), m.attribute(QStringLiteral("Width")).toDouble(),
                    m.attribute(QStringLiteral("Height")).toDouble(), m.attribute(QStringLiteral("File"))};
        // A part with no size and no 3D file (a file with its DMX alone) would
        // not be seen at all: a small moving head's, to see where it is.
        if (model.file.isEmpty() && model.length <= 0 && model.width <= 0 && model.height <= 0) {
            model.length = 0.3;
            model.width = 0.3;
            model.height = 0.4;
            type.sizeGuessed = true;
        }
        models.insert(m.attribute(QStringLiteral("Name")), model);
    }

    const QDomElement geometries = ft.firstChildElement(QStringLiteral("Geometries"));
    const QDomElement modeList = ft.firstChildElement(QStringLiteral("DMXModes"));
    QString rootGeometry;
    for (QDomElement m = modeList.firstChildElement(QStringLiteral("DMXMode")); !m.isNull();
         m = m.nextSiblingElement(QStringLiteral("DMXMode"))) {
        type.modes.append({m.attribute(QStringLiteral("Name")), footprint(m, geometries), channelsOf(m)});
        if (rootGeometry.isEmpty())
            rootGeometry = m.attribute(QStringLiteral("Geometry"));
    }

    type.axesInColumns = axesInColumns(type.description, geometries);
    TopView(geometries, models, type).draw(rootGeometry);

    // The zoom's reach: every Zoom function of every mode, narrowest to
    // widest. Virtual channels too (no DMX address): a zoom turned by hand
    // is told so.
    for (QDomElement m = modeList.firstChildElement(QStringLiteral("DMXMode")); !m.isNull();
         m = m.nextSiblingElement(QStringLiteral("DMXMode"))) {
        const QDomElement channels = m.firstChildElement(QStringLiteral("DMXChannels"));
        for (QDomElement ch = channels.firstChildElement(QStringLiteral("DMXChannel")); !ch.isNull();
             ch = ch.nextSiblingElement(QStringLiteral("DMXChannel")))
            for (QDomElement lc = ch.firstChildElement(QStringLiteral("LogicalChannel")); !lc.isNull();
                 lc = lc.nextSiblingElement(QStringLiteral("LogicalChannel")))
                for (QDomElement cf = lc.firstChildElement(QStringLiteral("ChannelFunction")); !cf.isNull();
                     cf = cf.nextSiblingElement(QStringLiteral("ChannelFunction"))) {
                    if (cf.attribute(QStringLiteral("Attribute"), lc.attribute(QStringLiteral("Attribute"))) != QLatin1String("Zoom"))
                        continue;
                    const double from = cf.attribute(QStringLiteral("PhysicalFrom"), QStringLiteral("0")).toDouble();
                    const double to = cf.attribute(QStringLiteral("PhysicalTo"), QStringLiteral("1")).toDouble();
                    if (std::abs(to - from) <= 0.5)
                        continue;
                    const double lo = std::min(from, to), hi = std::max(from, to);
                    if (!type.hasZoom()) {
                        type.zoomFrom = lo;
                        type.zoomTo = hi;
                    } else {
                        type.zoomFrom = std::min(type.zoomFrom, lo);
                        type.zoomTo = std::max(type.zoomTo, hi);
                    }
                }
    }

    const QDomElement wheels = ft.firstChildElement(QStringLiteral("Wheels"));
    for (QDomElement w = wheels.firstChildElement(QStringLiteral("Wheel")); !w.isNull();
         w = w.nextSiblingElement(QStringLiteral("Wheel"))) {
        QList<QColor> colors;
        QStringList names, media;
        for (QDomElement sl = w.firstChildElement(QStringLiteral("Slot")); !sl.isNull();
             sl = sl.nextSiblingElement(QStringLiteral("Slot"))) {
            colors.append(sl.hasAttribute(QStringLiteral("Color")) ? cieColor(sl.attribute(QStringLiteral("Color"))) : QColor(Qt::white));
            names.append(sl.attribute(QStringLiteral("Name")));
            media.append(sl.attribute(QStringLiteral("MediaFileName")));
        }
        const QString name = w.attribute(QStringLiteral("Name"));
        type.wheels.insert(name, colors);
        type.wheelNames.insert(name, names);
        type.wheelMedia.insert(name, media);
    }
    const QDomNodeList emitters = ft.firstChildElement(QStringLiteral("PhysicalDescriptions"))
                                      .firstChildElement(QStringLiteral("Emitters")).elementsByTagName(QStringLiteral("Emitter"));
    for (int i = 0; i < emitters.size(); ++i) {
        const QDomElement e = emitters.at(i).toElement();
        if (e.hasAttribute(QStringLiteral("Color")))
            type.emitterColors.insert(e.attribute(QStringLiteral("Name")), cieColor(e.attribute(QStringLiteral("Color"))));
    }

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

// Triangles laid flat, three corners each (meters): what they cover.
QPainterPath outlineOfCorners(const QList<QPointF> &flat) {
    if (flat.size() < 3)
        return {};
    double x0 = flat[0].x(), x1 = x0, y0 = flat[0].y(), y1 = y0;
    for (const QPointF &p : flat) {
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
        painter.setPen(QPen(Qt::white, 0));
        painter.setBrush(Qt::white);
        auto at = [&](const QPointF &p) { return QPointF((p.x() - x0) * scale + 1, (p.y() - y0) * scale + 1); };
        for (qsizetype t = 0; t + 2 < flat.size(); t += 3) {
            const QPointF tri[3] = {at(flat[t]), at(flat[t + 1]), at(flat[t + 2])};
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
QList<QPainterPath> silhouette(const QString &path, QList<GdtfPart> &parts) {
    QList<QPainterPath> out;
    bool anyModel = false;
    // Off in size: no model is kept, the boxes are right then.
    const auto dropModels = [&] {
        for (GdtfPart &p : parts)
            p.mesh.clear();
        return QList<QPainterPath>();
    };
    for (GdtfPart &part : parts) {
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
            if (data.size() < 8 * 1024 * 1024) {
                Glb::Mesh mesh = part.gltfEntry.isEmpty() ? Glb::from3ds(data, part.size) : Glb::parse(data);
                // Drawn in millimetres (or such): brought to metres, as in the 3D view.
                if (!part.gltfEntry.isEmpty() && part.modelScale != 1)
                    for (QVector3D &p : mesh.points)
                        p *= float(part.modelScale);
                shape = outlineFromAbove(mesh, part.plan);
                // Kept for the elevations, which see it from any side (glTF is Y up, GDTF Z up).
                part.mesh.clear();
                part.mesh.reserve(mesh.triangles.size());
                for (const quint32 i : mesh.triangles)
                    if (i < quint32(mesh.points.size())) {
                        const QVector3D &g = mesh.points[i];
                        part.mesh.append(QVector3D(g.x(), -g.z(), g.y()));
                    }
                part.mesh.resize(part.mesh.size() - part.mesh.size() % 3);
            }
            const QRectF a = shape.boundingRect(), b = boxPath.boundingRect();
            if (shape.isEmpty())
                return dropModels();
            if (b.width() > 0.01 && b.height() > 0.01
                && (a.width() / b.width() < 0.5 || a.width() / b.width() > 1.6 || a.height() / b.height() < 0.5
                    || a.height() / b.height() > 1.6)) {
                // This part's model off in size (a pixel drawn larger than said):
                // its box for it, the others keep their shapes.
                part.mesh.clear();
                shape = QPainterPath();
            } else {
                anyModel = true;
            }
        }
        out.append(shape.isEmpty() ? boxPath : shape);
    }
    if (!anyModel)
        return dropModels();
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
    // A glTF model drawn in millimetres (or such): its units, each model once.
    {
        QHash<QString, double> units;
        for (GdtfPart &part : type.parts) {
            if (part.gltfEntry.isEmpty())
                continue;
            const QString key = part.gltfEntry + QLatin1Char('|') + part.model;
            if (!units.contains(key)) {
                const QByteArray data = Zip::read(path, part.gltfEntry);
                units.insert(key, data.size() < 8 * 1024 * 1024 ? Glb::unitScale(Glb::parse(data), part.size) : 1.0);
            }
            part.modelScale = units.value(key);
        }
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

GdtfType light(const GdtfType &t) {
    GdtfType kept;
    kept.fileName = t.fileName;
    kept.path = t.path;
    kept.manufacturer = t.manufacturer;
    kept.name = t.name;
    kept.shortName = t.shortName;
    kept.longName = t.longName;
    kept.description = t.description;
    kept.fixtureTypeId = t.fixtureTypeId;
    for (const GdtfMode &m : t.modes)
        kept.modes.append(GdtfMode{m.name, m.footprint, {}});
    kept.moving = t.moving;
    kept.weight = t.weight;
    kept.power = t.power;
    kept.beamAngle = t.beamAngle;
    kept.zoomFrom = t.zoomFrom;
    kept.zoomTo = t.zoomTo;
    kept.beamType = t.beamType;
    kept.sizeGuessed = t.sizeGuessed;
    kept.connectors = t.connectors;
    kept.thumbnailName = t.thumbnailName;
    kept.thumbnailFormat = t.thumbnailFormat;
    return kept;
}

GdtfType loadLight(const QString &path, QString *error) {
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
    if (!type.thumbnailName.isEmpty()) {
        const QStringList entries = Zip::list(path);
        for (const char *ext : {"png", "svg"})
            if (entries.contains(type.thumbnailName + QLatin1Char('.') + QLatin1String(ext))) {
                type.thumbnailFormat = QLatin1String(ext);
                break;
            }
    }
    return light(type);
}

} // namespace Gdtf

namespace Gdtf {
QPainterPath outlineOf(const QList<QPointF> &corners) {
    return outlineOfCorners(corners);
}
} // namespace Gdtf

QString GdtfType::beamText() const {
    const QLocale locale;
    if (hasZoom())
        return locale.toString(zoomFrom, 'g', 3) + QChar(0x2013) + locale.toString(zoomTo, 'g', 3);
    return beamAngle > 0 ? locale.toString(beamAngle, 'g', 3) : QString();
}

QMatrix4x4 GdtfType::tiltTurn(double degrees) const {
    if (tiltJoint <= 0 || tiltJoint >= joints.size() || degrees == 0)
        return {};
    const QMatrix4x4 &rest = joints[tiltJoint].rest;
    QMatrix4x4 turn;
    turn.rotate(float(degrees), 1, 0, 0);
    return rest * turn * rest.inverted();
}
