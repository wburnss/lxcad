#include "mvr.h"

#include <QCoreApplication>
#include <QDomDocument>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineF>
#include <QRegularExpression>
#include <QUuid>
#include <QVector3D>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>

#include "library.h"
#include "plan.h"
#include "truss.h"
#include "ziparchive.h"

namespace {

// MVR writes a placement as four row vectors "{ux,uy,uz}{vx,vy,vz}{wx,wy,wz}{ox,oy,oz}":
// the local axes and the origin, in millimetres.
struct Placement {
    QVector3D u{1, 0, 0}, v{0, 1, 0}, w{0, 0, 1}, o;

    QVector3D direction(const QVector3D &d) const { return u * d.x() + v * d.y() + w * d.z(); }
    QVector3D point(const QVector3D &p) const { return o + direction(p); }
    // This placement inside a parent's.
    Placement within(const Placement &parent) const {
        return {parent.direction(u), parent.direction(v), parent.direction(w), parent.point(o)};
    }
};

Placement parsePlacement(const QString &text) {
    static const QRegularExpression number(QStringLiteral("[-+0-9.eE]+"));
    QList<float> n;
    auto it = number.globalMatch(text);
    while (it.hasNext())
        n.append(it.next().captured().toFloat());
    Placement p;
    if (n.size() >= 12) {
        p.u = {n[0], n[1], n[2]};
        p.v = {n[3], n[4], n[5]};
        p.w = {n[6], n[7], n[8]};
        p.o = {n[9], n[10], n[11]};
    }
    return p;
}

QString num(double v) {
    // A turn worked out in floats leaves crumbs where there should be a 0.
    if (std::abs(v) < 1e-6)
        v = 0;
    return QString::number(v, 'g', 9);
}

QString formatPlacement(const QVector3D &u, const QVector3D &v, const QVector3D &w, const QVector3D &o) {
    return QStringLiteral("{%1,%2,%3}{%4,%5,%6}{%7,%8,%9}{%10,%11,%12}")
        .arg(num(u.x()), num(u.y()), num(u.z()), num(v.x()), num(v.y()), num(v.z()),
             num(w.x()), num(w.y()), num(w.z()), num(o.x()), num(o.y()), num(o.z()));
}

// A plain square tube along X, in meters as glTF wants, for a pipe.
// A box along x: a 48 mm pipe, or the outline of a truss, standing on its trim height.
QByteArray pipeGlb(double lengthMm, double widthMm = 48, double heightMm = 0) {
    const float hx = float(lengthMm / 2000.0), h = float(widthMm / 2000.0);
    // glTF has y up: the height runs along y, the width along z.
    const float z0 = heightMm > 0 ? 0.f : -h, z1 = heightMm > 0 ? float(heightMm / 1000.0) : h;
    const float corners[8][3] = {
        {-hx, z0, -h}, {hx, z0, -h}, {hx, z1, -h}, {-hx, z1, -h},
        {-hx, z0, h},  {hx, z0, h},  {hx, z1, h},  {-hx, z1, h},
    };
    const quint16 indices[36] = {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4,
                                 2, 3, 7, 2, 7, 6, 1, 2, 6, 1, 6, 5, 3, 0, 4, 3, 4, 7};
    QByteArray bin(reinterpret_cast<const char *>(corners), sizeof corners);
    bin.append(reinterpret_cast<const char *>(indices), sizeof indices);
    while (bin.size() % 4)
        bin.append('\0');

    const QJsonObject gltf{
        {QStringLiteral("asset"), QJsonObject{{QStringLiteral("version"), QStringLiteral("2.0")},
                                              {QStringLiteral("generator"), QStringLiteral("rigplan")}}},
        {QStringLiteral("scene"), 0},
        {QStringLiteral("scenes"), QJsonArray{QJsonObject{{QStringLiteral("nodes"), QJsonArray{0}}}}},
        {QStringLiteral("nodes"), QJsonArray{QJsonObject{{QStringLiteral("mesh"), 0}}}},
        {QStringLiteral("meshes"), QJsonArray{QJsonObject{{QStringLiteral("primitives"), QJsonArray{QJsonObject{
            {QStringLiteral("attributes"), QJsonObject{{QStringLiteral("POSITION"), 0}}},
            {QStringLiteral("indices"), 1}}}}}}},
        {QStringLiteral("buffers"), QJsonArray{QJsonObject{{QStringLiteral("byteLength"), int(bin.size())}}}},
        {QStringLiteral("bufferViews"), QJsonArray{
            QJsonObject{{QStringLiteral("buffer"), 0}, {QStringLiteral("byteOffset"), 0}, {QStringLiteral("byteLength"), int(sizeof corners)}, {QStringLiteral("target"), 34962}},
            QJsonObject{{QStringLiteral("buffer"), 0}, {QStringLiteral("byteOffset"), int(sizeof corners)}, {QStringLiteral("byteLength"), int(sizeof indices)}, {QStringLiteral("target"), 34963}}}},
        {QStringLiteral("accessors"), QJsonArray{
            QJsonObject{{QStringLiteral("bufferView"), 0}, {QStringLiteral("componentType"), 5126}, {QStringLiteral("count"), 8},
                        {QStringLiteral("type"), QStringLiteral("VEC3")},
                        {QStringLiteral("min"), QJsonArray{-hx, z0, -h}}, {QStringLiteral("max"), QJsonArray{hx, z1, h}}},
            QJsonObject{{QStringLiteral("bufferView"), 1}, {QStringLiteral("componentType"), 5123}, {QStringLiteral("count"), 36},
                        {QStringLiteral("type"), QStringLiteral("SCALAR")}}}},
    };
    QByteArray json = QJsonDocument(gltf).toJson(QJsonDocument::Compact);
    while (json.size() % 4)
        json.append(' ');

    QByteArray out;
    auto u32 = [&out](quint32 v) {
        const quint32 le = qToLittleEndian(v);
        out.append(reinterpret_cast<const char *>(&le), 4);
    };
    u32(0x46546C67); // "glTF"
    u32(2);
    u32(quint32(12 + 8 + json.size() + 8 + bin.size()));
    u32(quint32(json.size()));
    u32(0x4E4F534A); // "JSON"
    out.append(json);
    u32(quint32(bin.size()));
    u32(0x004E4942); // "BIN\0"
    out.append(bin);
    return out;
}

struct Box {
    QVector3D min{1e9f, 1e9f, 1e9f}, max{-1e9f, -1e9f, -1e9f};
    bool valid() const { return min.x() <= max.x(); }
    void add(const QVector3D &p) {
        min = QVector3D(std::min(min.x(), p.x()), std::min(min.y(), p.y()), std::min(min.z(), p.z()));
        max = QVector3D(std::max(max.x(), p.x()), std::max(max.y(), p.y()), std::max(max.z(), p.z()));
    }
};

// The bounding box of a .glb, in millimetres and MVR's Z-up axes, from its
// accessors' min and max.
Box glbBox(const QByteArray &data) {
    Box box;
    if (data.size() < 20 || qFromLittleEndian<quint32>(data.constData()) != 0x46546C67)
        return box;
    const quint32 jsonLength = qFromLittleEndian<quint32>(data.constData() + 12);
    const QJsonObject gltf = QJsonDocument::fromJson(data.mid(20, jsonLength)).object();
    const QJsonArray accessors = gltf.value(QStringLiteral("accessors")).toArray();
    for (const QJsonValue &mesh : gltf.value(QStringLiteral("meshes")).toArray())
        for (const QJsonValue &prim : mesh.toObject().value(QStringLiteral("primitives")).toArray()) {
            const int a = prim.toObject().value(QStringLiteral("attributes")).toObject().value(QStringLiteral("POSITION")).toInt(-1);
            if (a < 0 || a >= accessors.size())
                continue;
            const QJsonArray mn = accessors[a].toObject().value(QStringLiteral("min")).toArray();
            const QJsonArray mx = accessors[a].toObject().value(QStringLiteral("max")).toArray();
            if (mn.size() < 3 || mx.size() < 3)
                continue;
            // glTF is Y-up; MVR is Z-up.
            for (const QJsonArray &c : {mn, mx})
                box.add(QVector3D(float(c[0].toDouble()), float(-c[2].toDouble()), float(c[1].toDouble())) * 1000);
        }
    return box;
}

// Little-endian values in a .3ds file, read only when they are inside it.
template <typename T>
T readLe(const QByteArray &data, qsizetype pos) {
    T value{};
    if (pos >= 0 && pos + qsizetype(sizeof(T)) <= data.size())
        std::memcpy(&value, data.constData() + pos, sizeof(T));
    return qFromLittleEndian(value);
}

// The bounding box of a .3ds file's vertices, in its own units (MVR: mm).
Box box3ds(const QByteArray &data) {
    Box box;
    if (data.size() < 16)
        return box;
    std::function<void(qsizetype, qsizetype, int)> walk = [&](qsizetype from, qsizetype to, int depth) {
        qsizetype pos = from;
        while (pos + 6 <= to && depth < 8) {
            const quint16 id = readLe<quint16>(data, pos);
            const quint32 length = readLe<quint32>(data, pos + 2);
            if (length < 6 || pos + qsizetype(length) > to)
                return;
            const qsizetype body = pos + 6, end = pos + length;
            if (id == 0x4D4D || id == 0x3D3D || id == 0x4100) {
                walk(body, end, depth + 1);
            } else if (id == 0x4000) {
                qsizetype p = body;
                while (p < end && data[p] != '\0')
                    ++p;
                walk(p + 1, end, depth + 1);
            } else if (id == 0x4110 && body + 2 <= end) {
                const quint16 count = readLe<quint16>(data, body);
                for (int i = 0; i < count && body + 2 + (i + 1) * 12 <= end; ++i) {
                    const qsizetype v = body + 2 + i * 12;
                    box.add(QVector3D(readLe<float>(data, v), readLe<float>(data, v + 4), readLe<float>(data, v + 8)));
                }
            }
            pos = end;
        }
    };
    walk(0, data.size(), 0);
    return box;
}

QString text(const QDomElement &parent, const char *tag) {
    return parent.firstChildElement(QLatin1String(tag)).text().trimmed();
}

// A pipe from its two ends at their trim heights.
void setEnds(Pipe &p, const QVector3D &a, const QVector3D &b) {
    p.a = QPointF(a.x(), a.y());
    p.b = QPointF(b.x(), b.y());
    p.height = a.z();
    p.rise = b.z() - a.z();
    // Within a tenth of a millimetre is level; so is an end within one of the other.
    if (std::abs(p.rise) < 0.1)
        p.rise = 0;
    for (QPointF *q : {&p.a, &p.b})
        *q = QPointF(std::round(q->x() * 1000) / 1000, std::round(q->y() * 1000) / 1000);
    p.height = std::round(p.height * 1000) / 1000;
    p.rise = std::round(p.rise * 1000) / 1000;
}

struct Reader {
    Plan &plan;
    QString path;
    QHash<QString, QDomElement> symdefs;
    QHash<QString, Box> boxes; // geometry file -> box
    QList<Pipe> pipes;
    QList<Fixture> fixtures;
    QString layer; // the uuid of the layer being read
    QString group; // the outermost GroupObject being read, if any
    // Rig Plan writes one GroupObject per layer a group has things in, under
    // one name: read back from its own files, they are one group again.
    bool joinGroupsByName = false;
    QHash<QString, QString> groupByName;
    int skipped = 0;
    QStringList missingTypes;

    Box geometryBox(const QString &file) {
        if (boxes.contains(file))
            return boxes.value(file);
        const QByteArray data = Zip::read(path, file);
        Box b;
        if (file.endsWith(QLatin1String(".glb"), Qt::CaseInsensitive))
            b = glbBox(data);
        else if (file.endsWith(QLatin1String(".3ds"), Qt::CaseInsensitive))
            b = box3ds(data);
        boxes.insert(file, b);
        return b;
    }

    // The box of an object's geometry, in its own coordinates.
    Box objectBox(const QDomElement &object) {
        Box box;
        const QDomElement geometries = object.firstChildElement(QStringLiteral("Geometries"));
        for (QDomElement g = geometries.firstChildElement(); !g.isNull(); g = g.nextSiblingElement()) {
            const Placement local = parsePlacement(text(g, "Matrix"));
            QList<QPair<QString, Placement>> files;
            if (g.tagName() == QLatin1String("Geometry3D")) {
                files.append({g.attribute(QStringLiteral("fileName")), local});
            } else if (g.tagName() == QLatin1String("Symbol")) {
                const QDomElement def = symdefs.value(g.attribute(QStringLiteral("symdef")));
                const QDomElement list = def.firstChildElement(QStringLiteral("ChildList"));
                for (QDomElement c = list.firstChildElement(QStringLiteral("Geometry3D")); !c.isNull();
                     c = c.nextSiblingElement(QStringLiteral("Geometry3D")))
                    files.append({c.attribute(QStringLiteral("fileName")), parsePlacement(text(c, "Matrix")).within(local)});
            }
            for (const auto &[file, placement] : files) {
                const Box b = geometryBox(file);
                if (!b.valid())
                    continue;
                for (int i = 0; i < 8; ++i)
                    box.add(placement.point(QVector3D(i & 1 ? b.max.x() : b.min.x(), i & 2 ? b.max.y() : b.min.y(),
                                                      i & 4 ? b.max.z() : b.min.z())));
            }
        }
        return box;
    }

    void visit(const QDomElement &list, const Placement &parent) {
        for (QDomElement e = list.firstChildElement(); !e.isNull(); e = e.nextSiblingElement()) {
            const Placement here = parsePlacement(text(e, "Matrix")).within(parent);
            const QString tag = e.tagName();
            if (tag == QLatin1String("Fixture"))
                readFixture(e, here);
            else if (tag == QLatin1String("Truss"))
                readTruss(e, here);
            else if (tag != QLatin1String("GroupObject"))
                ++skipped;
            // What a group holds goes in one group; a group inside it is part of it.
            const QString outer = group;
            if (tag == QLatin1String("GroupObject") && group.isEmpty()) {
                group = e.attribute(QStringLiteral("uuid"), QUuid::createUuid().toString(QUuid::WithoutBraces));
                const QString name = e.attribute(QStringLiteral("name"));
                if (joinGroupsByName && !name.isEmpty()) {
                    if (groupByName.contains(name))
                        group = groupByName.value(name);
                    else
                        groupByName.insert(name, group);
                }
            }
            visit(e.firstChildElement(QStringLiteral("ChildList")), here);
            group = outer;
        }
    }

    void readFixture(const QDomElement &e, const Placement &at) {
        Fixture f;
        f.uuid = e.attribute(QStringLiteral("uuid"), QUuid::createUuid().toString(QUuid::WithoutBraces));
        f.layer = layer;
        f.name = e.attribute(QStringLiteral("name"));
        QString spec = text(e, "GDTFSpec");
        if (!spec.isEmpty() && !spec.endsWith(QLatin1String(".gdtf"), Qt::CaseInsensitive))
            spec += QStringLiteral(".gdtf");
        Library *library = plan.library();
        if (library && !spec.isEmpty() && !library->type(spec)) {
            const QByteArray data = Zip::read(path, spec);
            if (data.isEmpty() || !library->addData(spec, data))
                if (!missingTypes.contains(spec))
                    missingTypes.append(spec);
        }
        f.type = spec;
        f.mode = text(e, "GDTFMode");
        bool ok = false;
        f.fixtureId = text(e, "FixtureIDNumeric").toInt(&ok);
        if (!ok || f.fixtureId == 0)
            f.fixtureId = text(e, "FixtureID").toInt();
        f.unit = text(e, "UnitNumber").toInt();
        const QDomElement addresses = e.firstChildElement(QStringLiteral("Addresses"));
        for (QDomElement a = addresses.firstChildElement(QStringLiteral("Address")); !a.isNull();
             a = a.nextSiblingElement(QStringLiteral("Address"))) {
            if (a.attribute(QStringLiteral("break"), QStringLiteral("0")) != QLatin1String("0"))
                continue;
            const QString value = a.text().trimmed();
            if (value.contains(QLatin1Char('.'))) {
                f.universe = value.section(QLatin1Char('.'), 0, 0).toInt();
                f.address = value.section(QLatin1Char('.'), 1, 1).toInt();
            } else if (const int absolute = value.toInt(); absolute > 0) {
                f.universe = (absolute - 1) / 512 + 1;
                f.address = (absolute - 1) % 512 + 1;
            }
        }
        f.pos = QPointF(at.o.x(), at.o.y());
        f.z = at.o.z();
        // Its whole orientation; one whose beam leaves upward stands on the floor.
        f.standing = at.w.normalized().z() < -0.5f;
        f.setOrientation(QQuaternion::fromAxes(at.u.normalized(), at.v.normalized(), at.w.normalized()));
        if (f.name.isEmpty() && library)
            if (const GdtfType *t = library->type(f.type))
                f.name = t->shortName.isEmpty() ? t->name : t->shortName;
        f.group = group;
        fixtures.append(f);
    }

    void readTruss(const QDomElement &e, const Placement &at) {
        // One of our corners: "asd-sz290_corner90x2_hub.glb" at its node.
        {
            static const QRegularExpression hub(QStringLiteral("^(.+)_corner(-?[0-9.]+)x([234])_hub\\.glb$"));
            const QRegularExpressionMatch m = hub.match(e.firstChildElement(QStringLiteral("Geometries"))
                                                            .firstChildElement(QStringLiteral("Geometry3D"))
                                                            .attribute(QStringLiteral("fileName")));
            const TrussModel *truss = m.hasMatch() ? TrussModel::find(m.captured(1)) : nullptr;
            const TrussModel::Corner *c = truss ? truss->corner(m.captured(2).toDouble(), m.captured(3).toInt()) : nullptr;
            const QVector3D dir = at.u.normalized();
            if (c && at.u.length() > 1e-6f) {
                Pipe p;
                p.uuid = e.attribute(QStringLiteral("uuid"), QUuid::createUuid().toString(QUuid::WithoutBraces));
                p.layer = layer;
                p.name = e.attribute(QStringLiteral("name"));
                p.truss = truss->id;
                p.corner = m.captured(2).toDouble();
                p.ways = m.captured(3).toInt();
                // The block's frame, round the middle of its section, back to the node at its trim.
                const float half = float(truss->height / 2);
                const QVector3D node = at.point(QVector3D(0, 0, half)) - QVector3D(0, 0, half);
                const QVector3D end = node + dir * float(c->leg);
                setEnds(p, node, end);
                p.setAcross(at.v.normalized());
                p.group = group;
                pipes.append(p);
                return;
            }
        }
        const Box local = objectBox(e);
        if (!local.valid()) {
            ++skipped;
            return;
        }
        // One of ours, "asd-sz290_8000mm.glb": the series, its box along its
        // local x from the trim up; its whole frame comes back, sloped, stood up or rolled.
        const QString ours = e.firstChildElement(QStringLiteral("Geometries"))
                                 .firstChildElement(QStringLiteral("Geometry3D"))
                                 .attribute(QStringLiteral("fileName"))
                                 .section(QLatin1Char('_'), 0, 0);
        if (const TrussModel *model = TrussModel::find(ours); model && at.u.length() > 1e-6f) {
            Pipe p;
            p.uuid = e.attribute(QStringLiteral("uuid"), QUuid::createUuid().toString(QUuid::WithoutBraces));
            p.layer = layer;
            p.name = e.attribute(QStringLiteral("name"));
            p.truss = model->id;
            const float half = float(model->height / 2);
            const QVector3D along = at.u.normalized();
            const QVector3D middle = at.point(QVector3D((local.min.x() + local.max.x()) / 2, (local.min.y() + local.max.y()) / 2,
                                                        local.min.z() + half))
                                     - QVector3D(0, 0, half);
            const float len = (local.max.x() - local.min.x()) * at.u.length();
            setEnds(p, middle - along * len / 2, middle + along * len / 2);
            p.setAcross(at.v.normalized());
            p.group = group;
            pipes.append(p);
            return;
        }
        // Anyone else's: the pipe runs along whichever local axis is longest seen from above.
        const QVector3D extent = local.max - local.min;
        const QVector3D axes[3] = {at.u, at.v, at.w};
        int longest = 0;
        double best = -1;
        for (int i = 0; i < 3; ++i) {
            const double horizontal = extent[i] * std::hypot(axes[i].x(), axes[i].y()) / std::max(1e-6f, axes[i].length());
            if (horizontal > best) {
                best = horizontal;
                longest = i;
            }
        }
        const QVector3D center = at.point((local.min + local.max) / 2);
        QVector3D dir = axes[longest];
        dir.setZ(0);
        if (dir.length() < 1e-6f)
            return;
        dir.normalize();
        Pipe p;
        p.uuid = e.attribute(QStringLiteral("uuid"), QUuid::createUuid().toString(QUuid::WithoutBraces));
        p.layer = layer;
        p.name = e.attribute(QStringLiteral("name"));
        const QVector3D half = dir * float(best / 2);
        p.a = QPointF(center.x() - half.x(), center.y() - half.y());
        p.b = QPointF(center.x() + half.x(), center.y() + half.y());
        p.height = at.point(QVector3D((local.min.x() + local.max.x()) / 2, (local.min.y() + local.max.y()) / 2, local.max.z())).z();
        if (p.height < center.z())
            p.height = center.z();
        p.group = group;
        pipes.append(p);
    }

    // Truss sections bolted end to end become one pipe.
    void mergePipes() {
        bool merged = true;
        while (merged) {
            merged = false;
            for (int i = 0; i < pipes.size() && !merged; ++i)
                for (int j = i + 1; j < pipes.size() && !merged; ++j) {
                    Pipe &a = pipes[i];
                    const Pipe &b = pipes[j];
                    if (a.layer != b.layer || a.truss != b.truss || a.group != b.group || a.isCorner() || b.isCorner()
                        || !a.isLevel() || !b.isLevel() || std::abs(a.roll - b.roll) > 0.5
                        || std::abs(a.height - b.height) > 100)
                        continue;
                    const QLineF la(a.a, a.b), lb(b.a, b.b);
                    const double angle = std::fmod(std::abs(la.angleTo(lb)), 180.0);
                    if (std::min(angle, 180 - angle) > 2)
                        continue;
                    const QPointF ends[4] = {a.a, a.b, b.a, b.b};
                    // Collinear and touching: the farthest two ends span both.
                    const QPointF dir = (a.b - a.a) / std::max(1e-6, la.length());
                    const QPointF normal(-dir.y(), dir.x());
                    if (std::abs(QPointF::dotProduct(b.a - a.a, normal)) > 100 || std::abs(QPointF::dotProduct(b.b - a.a, normal)) > 100)
                        continue;
                    double lo = 1e18, hi = -1e18, sum = 0;
                    for (const QPointF &p : ends) {
                        const double t = QPointF::dotProduct(p - a.a, dir);
                        lo = std::min(lo, t);
                        hi = std::max(hi, t);
                    }
                    sum = la.length() + lb.length();
                    if (hi - lo > sum + 150)
                        continue;
                    a.b = a.a + dir * hi;
                    a.a = a.a + dir * lo;
                    if (a.name.isEmpty())
                        a.name = b.name;
                    pipes.removeAt(j);
                    merged = true;
                }
        }
        int n = 0;
        for (Pipe &p : pipes)
            if (p.name.isEmpty())
                p.name = Plan::tr("Truss %1").arg(++n);
    }
};

} // namespace

bool Mvr::write(const Plan &plan, const QString &path, QString *error) {
    QList<QPair<QString, QByteArray>> files;
    QStringList specs;
    Library *library = plan.library();

    QString xml;
    xml += QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\"?>\n");
    xml += QStringLiteral("<GeneralSceneDescription verMajor=\"1\" verMinor=\"6\" provider=\"rigplan\" providerVersion=\"%1\">\n")
               .arg(QCoreApplication::applicationVersion().toHtmlEscaped());
    xml += QStringLiteral("  <UserData/>\n  <Scene>\n    <AUXData/>\n    <Layers>\n");

    const auto escape = [](const QString &s) { return s.toHtmlEscaped(); };
    QHash<QString, QString> models;
    // Groups are numbered as they first come, and keep their uuid in the
    // first layer they have things in.
    QStringList groupOrder;
    QSet<QString> groupWritten;
    auto noteGroup = [&groupOrder](const QString &g) {
        if (!g.isEmpty() && !groupOrder.contains(g))
            groupOrder.append(g);
    };
    for (const Pipe &p : plan.pipes()) noteGroup(p.group);
    for (const Fixture &f : plan.fixtures()) noteGroup(f.group);
    for (const Layer &layer : plan.layerList()) {
        xml += QStringLiteral("      <Layer uuid=\"%1\" name=\"%2\">\n        <ChildList>\n").arg(layer.uuid, escape(layer.name));
        // What goes in a group is written into it, at the end of the layer.
        QString loose;
        QHash<QString, QString> grouped;
        for (const Pipe &p : plan.pipes()) {
            const int length = qRound(p.trueLength());
            if (p.layer != layer.uuid || length <= 0)
                continue;
            QString &xml = p.group.isEmpty() ? loose : grouped[p.group];
            const TrussModel *truss = TrussModel::find(p.truss);
            if (truss && p.isCorner()) {
                // A corner: its block at the node, then a box down each leg. The block's
                // file name says what it is, so it reads back as the same corner.
                const QString hub = QStringLiteral("%1_corner%2x%3_hub.glb").arg(truss->id).arg(p.corner).arg(p.ways);
                if (!models.contains(hub)) {
                    models.insert(hub, hub);
                    files.append({hub, pipeGlb(truss->width, truss->width, truss->height)});
                }
                // Its frame at the node: tipped, sloped or rolled as it is, round the middle of its section.
                QVector3D along, across, up;
                p.frame(&along, &across, &up);
                const float half = float(p.halfSection());
                const QVector3D o = p.a3() + QVector3D(0, 0, half) - up * half;
                xml += QStringLiteral("          <Truss uuid=\"%1\" name=\"%2\">\n            <Matrix>%3</Matrix>\n            <Geometries>\n")
                           .arg(p.uuid, escape(p.name), formatPlacement(along, across, up, o));
                xml += QStringLiteral("              <Geometry3D fileName=\"%1\"/>\n").arg(hub);
                const double off = truss->hubOffset(p.corner, p.ways);
                const int leg = qRound(p.trueLength() - off);
                if (leg > 0) {
                    const QString key = QStringLiteral("%1_%2mm").arg(truss->id).arg(leg);
                    if (!models.contains(key)) {
                        models.insert(key, key + QStringLiteral(".glb"));
                        files.append({key + QStringLiteral(".glb"), pipeGlb(leg, truss->width, truss->height)});
                    }
                    for (int i = 0; i < p.ways; ++i) {
                        const double r = qDegreesToRadians(p.corner * i);
                        const float c = float(std::cos(r)), s = float(std::sin(r));
                        const float along = float(off + leg / 2.0);
                        xml += QStringLiteral("              <Geometry3D fileName=\"%1\">\n                <Matrix>%2</Matrix>\n              </Geometry3D>\n")
                                   .arg(models.value(key), formatPlacement({c, s, 0}, {-s, c, 0}, {0, 0, 1}, {c * along, s * along, 0}));
                    }
                }
                xml += QStringLiteral("            </Geometries>\n          </Truss>\n");
                continue;
            }
            const QString key = QStringLiteral("%1_%2mm").arg(truss ? truss->id : QStringLiteral("pipe")).arg(length);
            if (!models.contains(key)) {
                const QString name = key + QStringLiteral(".glb");
                models.insert(key, name);
                files.append({name, truss ? pipeGlb(length, truss->width, truss->height) : pipeGlb(length)});
            }
            // Its whole frame: sloped, stood up or rolled, round the middle of its section.
            QVector3D along, v, w;
            p.frame(&along, &v, &w);
            const float half = float(p.halfSection());
            const QVector3D o = (p.a3() + p.b3()) / 2 + QVector3D(0, 0, half) - w * half;
            xml += QStringLiteral("          <Truss uuid=\"%1\" name=\"%2\">\n            <Matrix>%3</Matrix>\n"
                                  "            <Geometries>\n              <Geometry3D fileName=\"%4\"/>\n"
                                  "            </Geometries>\n          </Truss>\n")
                       .arg(p.uuid, escape(p.name), formatPlacement(along, v, w, o), models.value(key));
        }
        for (const Fixture &f : plan.fixtures()) {
            if (f.layer != layer.uuid)
                continue;
            QString &xml = f.group.isEmpty() ? loose : grouped[f.group];
            const QQuaternion q = f.orientation();
            xml += QStringLiteral("          <Fixture uuid=\"%1\" name=\"%2\">\n").arg(f.uuid, escape(f.name));
            xml += QStringLiteral("            <Matrix>%1</Matrix>\n")
                       .arg(formatPlacement(q.rotatedVector({1, 0, 0}), q.rotatedVector({0, 1, 0}), q.rotatedVector({0, 0, 1}),
                                            {float(f.pos.x()), float(f.pos.y()), float(f.z)}));
            xml += QStringLiteral("            <GDTFSpec>%1</GDTFSpec>\n            <GDTFMode>%2</GDTFMode>\n")
                       .arg(escape(f.type), escape(f.mode));
            xml += QStringLiteral("            <FixtureID>%1</FixtureID>\n            <FixtureIDNumeric>%1</FixtureIDNumeric>\n")
                       .arg(f.fixtureId);
            xml += QStringLiteral("            <UnitNumber>%1</UnitNumber>\n").arg(f.unit);
            xml += QStringLiteral("            <Addresses>\n");
            if (f.address > 0)
                xml += QStringLiteral("              <Address break=\"0\">%1</Address>\n").arg((f.universe - 1) * 512 + f.address);
            xml += QStringLiteral("            </Addresses>\n");
            xml += QStringLiteral("          </Fixture>\n");
            if (!specs.contains(f.type))
                specs.append(f.type);
        }
        xml += loose;
        for (const QString &g : std::as_const(groupOrder)) {
            if (!grouped.contains(g))
                continue;
            // A group in several layers: the same name in each, a uuid of its own in the others.
            const QString uuid = groupWritten.contains(g)
                                     ? QUuid::createUuidV5(QUuid::fromString(g), layer.uuid).toString(QUuid::WithoutBraces)
                                     : g;
            groupWritten.insert(g);
            // Its members, four spaces further in.
            QString members;
            for (const QString &line : grouped.value(g).split(QLatin1Char('\n'), Qt::SkipEmptyParts))
                members += QStringLiteral("    ") + line + QLatin1Char('\n');
            xml += QStringLiteral("          <GroupObject uuid=\"%1\" name=\"%2\">\n            <Matrix>%3</Matrix>\n            <ChildList>\n")
                       .arg(uuid, escape(Plan::tr("Group %1").arg(groupOrder.indexOf(g) + 1)),
                            formatPlacement({1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}));
            xml += members;
            xml += QStringLiteral("            </ChildList>\n          </GroupObject>\n");
        }
        xml += QStringLiteral("        </ChildList>\n      </Layer>\n");
    }
    xml += QStringLiteral("    </Layers>\n  </Scene>\n</GeneralSceneDescription>\n");

    for (const QString &spec : specs) {
        const GdtfType *t = library ? library->type(spec) : nullptr;
        QFile file(t ? t->path : QString());
        if (!t || !file.open(QIODevice::ReadOnly)) {
            if (error)
                *error = Plan::tr("%1 is missing from the library, so the scene would be incomplete").arg(spec);
            return false;
        }
        files.append({spec, file.readAll()});
    }
    files.prepend({QStringLiteral("GeneralSceneDescription.xml"), xml.toUtf8()});
    return Zip::write(path, files, error);
}

bool Mvr::read(Plan &plan, const QString &path, QString *error, QString *summary) {
    const QByteArray xml = Zip::read(path, QStringLiteral("GeneralSceneDescription.xml"), error);
    if (xml.isNull())
        return false;
    QDomDocument doc;
    const auto parsed = doc.setContent(xml);
    if (!parsed) {
        if (error)
            *error = Plan::tr("The scene description is not valid XML: %1").arg(parsed.errorMessage);
        return false;
    }
    const QDomElement scene = doc.documentElement().firstChildElement(QStringLiteral("Scene"));
    if (scene.isNull()) {
        if (error)
            *error = Plan::tr("The file has no scene");
        return false;
    }
    Reader reader{plan, path, {}, {}, {}, {}, {}, {}, false, {}, 0, {}};
    reader.joinGroupsByName = doc.documentElement().attribute(QStringLiteral("provider")) == QLatin1String("rigplan");
    QList<Layer> planLayers;
    const QDomElement aux = scene.firstChildElement(QStringLiteral("AUXData"));
    for (QDomElement s = aux.firstChildElement(QStringLiteral("Symdef")); !s.isNull(); s = s.nextSiblingElement(QStringLiteral("Symdef")))
        reader.symdefs.insert(s.attribute(QStringLiteral("uuid")), s);
    const QDomElement layers = scene.firstChildElement(QStringLiteral("Layers"));
    for (QDomElement layer = layers.firstChildElement(QStringLiteral("Layer")); !layer.isNull();
         layer = layer.nextSiblingElement(QStringLiteral("Layer"))) {
        // Layers holding fixtures or trusses become the plan's layers.
        reader.layer = layer.attribute(QStringLiteral("uuid"), QUuid::createUuid().toString(QUuid::WithoutBraces));
        const qsizetype before = reader.fixtures.size() + reader.pipes.size();
        reader.visit(layer.firstChildElement(QStringLiteral("ChildList")), parsePlacement(text(layer, "Matrix")));
        if (reader.fixtures.size() + reader.pipes.size() > before) {
            QString name = layer.attribute(QStringLiteral("name")).trimmed();
            if (name.isEmpty())
                name = Plan::tr("Layer %1").arg(planLayers.size() + 1);
            planLayers.append({reader.layer, name, true});
        }
    }
    reader.mergePipes();

    // Each fixture hangs on the pipe right above it, keeping its own height.
    for (Fixture &f : reader.fixtures) {
        double best = 450;
        for (const Pipe &p : reader.pipes) {
            const QPointF ab = p.b - p.a;
            const double len2 = QPointF::dotProduct(ab, ab);
            const double t = len2 > 0 ? std::clamp(QPointF::dotProduct(f.pos - p.a, ab) / len2, 0.0, 1.0) : 0;
            const double d = QLineF(f.pos, p.a + ab * t).length();
            if (d < best && std::abs(p.height - f.z) < 1500) {
                best = d;
                f.pipe = p.uuid;
            }
        }
    }

    Plan scratch(nullptr);
    scratch.m_pipes = reader.pipes;
    scratch.m_fixtures = reader.fixtures;
    scratch.m_layers = planLayers;
    scratch.ensureLayers();
    QJsonObject json = scratch.toJson();
    json.insert(QStringLiteral("title"), QFileInfo(path).completeBaseName());

    plan.clear();
    plan.fromJson(json);
    plan.commit();
    emit plan.filePathChanged();

    if (summary) {
        QStringList parts;
        parts.append(Plan::tr("%n fixtures", "", int(reader.fixtures.size())));
        parts.append(Plan::tr("%n pipes or trusses", "", int(reader.pipes.size())));
        *summary = parts.join(QStringLiteral(", "));
        if (reader.skipped > 0)
            *summary += QStringLiteral(". ") + Plan::tr("%n other objects left out", "", reader.skipped);
        if (!reader.missingTypes.isEmpty())
            *summary += QStringLiteral(". ") + Plan::tr("Missing fixture types: %1").arg(reader.missingTypes.join(QStringLiteral(", ")));
    }
    return true;
}
