#include "mvr.h"
#include "props.h"

#include <QColor>
#include <QCryptographicHash>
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
#include <QTemporaryDir>
#include <QUuid>
#include <QVector3D>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>

#include "drapegeometry.h"
#include "glb.h"
#include "modelimport.h"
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

// Triangles to write as a .glb, in MVR's axes (Z up) and millimetres.
struct MeshOut {
    QList<QVector3D> points;
    QList<quint32> triangles;

    quint32 add(const QVector3D &p) {
        points.append(p);
        return quint32(points.size() - 1);
    }
    void quad(const QVector3D &a, const QVector3D &b, const QVector3D &c, const QVector3D &d) {
        const quint32 i = add(a);
        add(b);
        add(c);
        add(d);
        triangles << i << i + 1 << i + 2 << i << i + 2 << i + 3;
    }
    // A round tube from a to b, open at its ends.
    void tube(const QVector3D &a, const QVector3D &b, float diameter, int sides) {
        const QVector3D axis = b - a;
        if (axis.lengthSquared() < 1e-6f)
            return;
        const QVector3D d = axis.normalized();
        const QVector3D other = std::abs(d.z()) < 0.9f ? QVector3D(0, 0, 1) : QVector3D(1, 0, 0);
        const QVector3D u = QVector3D::crossProduct(d, other).normalized(), v = QVector3D::crossProduct(d, u);
        const quint32 first = quint32(points.size());
        for (int i = 0; i < sides; ++i) {
            const double t = 2 * M_PI * i / sides;
            const QVector3D n = (u * float(std::cos(t)) + v * float(std::sin(t))) * (diameter / 2);
            add(a + n);
            add(b + n);
        }
        for (int i = 0; i < sides; ++i) {
            const quint32 j = first + 2 * i, k = first + 2 * ((i + 1) % sides);
            triangles << j << j + 1 << k + 1 << j << k + 1 << k;
        }
    }
    void cuboid(const QVector3D &lo, const QVector3D &hi) {
        const auto c = [&](int i) { return QVector3D(i & 1 ? hi.x() : lo.x(), i & 2 ? hi.y() : lo.y(), i & 4 ? hi.z() : lo.z()); };
        quad(c(0), c(2), c(3), c(1)); // bottom
        quad(c(4), c(5), c(7), c(6)); // top
        quad(c(0), c(1), c(5), c(4));
        quad(c(2), c(6), c(7), c(3));
        quad(c(0), c(4), c(6), c(2));
        quad(c(1), c(3), c(7), c(5));
    }
    // A closed round slab, its axis up z from `bottom` to `top`.
    void disc(const QVector3D &bottom, float radius, float thickness, int sides = 32) {
        const quint32 first = quint32(points.size());
        for (int i = 0; i < sides; ++i) {
            const double t = 2 * M_PI * i / sides;
            const QVector3D r(float(std::cos(t)) * radius, float(std::sin(t)) * radius, 0);
            add(bottom + r);
            add(bottom + r + QVector3D(0, 0, thickness));
        }
        const quint32 low = add(bottom), high = add(bottom + QVector3D(0, 0, thickness));
        for (int i = 0; i < sides; ++i) {
            const quint32 j = first + 2 * i, k = first + 2 * ((i + 1) % sides);
            triangles << j << k << k + 1 << j << k + 1 << j + 1 << low << k << j << high << j + 1 << k + 1;
        }
    }
    // Every point from the world into a frame at `o` with axes u, v, w.
    void toLocal(const QVector3D &o, const QVector3D &u, const QVector3D &v, const QVector3D &w) {
        for (QVector3D &p : points) {
            const QVector3D d = p - o;
            p = QVector3D(QVector3D::dotProduct(d, u), QVector3D::dotProduct(d, v), QVector3D::dotProduct(d, w));
        }
    }
    // Kept inside a box: the outline a reader takes it for is exactly that.
    void clamp(const QVector3D &lo, const QVector3D &hi) {
        for (QVector3D &p : points)
            p = QVector3D(std::clamp(p.x(), lo.x(), hi.x()), std::clamp(p.y(), lo.y(), hi.y()), std::clamp(p.z(), lo.z(), hi.z()));
    }
};

// A mesh in MVR's axes and millimetres as a .glb.
QByteArray meshGlb(const MeshOut &mesh, const QColor &color) {
    Glb::Mesh out;
    out.points.reserve(mesh.points.size());
    // MVR (x, y, z) is glTF (x, z, -y).
    for (const QVector3D &p : mesh.points)
        out.points.append(QVector3D(p.x(), p.z(), -p.y()) / 1000);
    out.triangles = mesh.triangles;
    return Glb::write(out, color);
}

// A .gdtf as it goes in a scene: its .3ds models given as .glb too. Desks draw
// glTF; some (grandMA3 2.5) put a plain box in place of a .3ds. Each is fitted
// to its part as LXPlot draws it, and the .3ds it replaces left out so a
// reader cannot pick it. One LXCAD made up to 6.0.2 has its rotations set
// right (Gdtf::axesInRows), its shutters too (Gdtf::shuttersOpen). The file as it was when there is nothing to do, or
// on any failure.
QByteArray gdtfForDesks(const GdtfType &type, const QByteArray &data) {
    QHash<QString, QVector3D> sizes; // a model file's name (no extension, lower case) -> its part's size
    for (const GdtfPart &part : type.parts)
        if (!part.entry3ds.isEmpty() && part.gltfEntry.isEmpty())
            sizes.insert(QFileInfo(part.entry3ds).completeBaseName().toLower(), part.size);
    if (sizes.isEmpty() && !type.axesInColumns)
        return data;
    QTemporaryDir dir;
    if (!dir.isValid())
        return data;
    const QString in = dir.filePath(QStringLiteral("in.gdtf")), out = dir.filePath(QStringLiteral("out.gdtf"));
    {
        QFile f(in);
        if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size())
            return data;
    }
    QList<QPair<QString, QByteArray>> entries;
    bool changed = false;
    for (const QString &name : Zip::list(in)) {
        if (name.endsWith(QLatin1Char('/')))
            continue;
        const QByteArray bytes = Zip::read(in, name);
        const QFileInfo info(name);
        const QString base = info.completeBaseName().toLower();
        if (name.startsWith(QLatin1String("models/3ds/"), Qt::CaseInsensitive) && info.suffix().compare(QLatin1String("3ds"), Qt::CaseInsensitive) == 0
            && sizes.contains(base)) {
            const Glb::Mesh mesh = Glb::from3ds(bytes, sizes.value(base));
            if (!mesh.isEmpty()) {
                entries.append({QStringLiteral("models/gltf/%1.glb").arg(info.completeBaseName()), Glb::write(mesh, QColor(64, 64, 68), true)});
                changed = true;
                continue;
            }
        }
        if (bytes.isNull())
            return data;
        if (type.axesInColumns && name == QLatin1String("description.xml")) {
            entries.append({name, Gdtf::shuttersOpen(Gdtf::axesInRows(bytes))});
            changed = true;
            continue;
        }
        entries.append({name, bytes});
    }
    if (!changed || !Zip::write(out, entries))
        return data;
    QFile f(out);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : data;
}

// A run of truss as built: its chords, diagonals, rungs and the frames at its
// joints, as the plan draws them; along x about its middle, across y, up from
// its trim, inside its outline (so it reads back as the same run).
QByteArray trussGlb(const TrussModel &model, double length, const QList<double> &parts = {}) {
    MeshOut mesh;
    const float half = float(length / 2);
    for (const TrussModel::Bar &bar : model.bars(length, parts, true))
        mesh.tube(bar.a - QVector3D(half, 0, 0), bar.b - QVector3D(half, 0, 0), bar.diameter,
                  bar.diameter >= model.chord * 0.9 ? 8 : 5);
    mesh.clamp(QVector3D(-half, -float(model.width / 2), 0), QVector3D(half, float(model.width / 2), float(model.height)));
    return meshGlb(mesh, QColor(200, 202, 206));
}

// A 48 mm steel tube along x about its middle, round its axis: inside the
// box a reader takes for a pipe.
QByteArray tubeGlb(double length) {
    MeshOut mesh;
    const float half = float(length / 2);
    mesh.tube(QVector3D(-half, 0, 0), QVector3D(half, 0, 0), 48, 12);
    mesh.clamp(QVector3D(-half, -24, -24), QVector3D(half, 24, 24));
    return meshGlb(mesh, QColor(170, 172, 176));
}

// A box (a stage, a riser): its size, about its middle, up from its underside.
QByteArray boxGlb(double width, double depth, double tall, bool stage) {
    MeshOut mesh;
    mesh.cuboid(QVector3D(-float(width / 2), -float(depth / 2), 0), QVector3D(float(width / 2), float(depth / 2), float(tall)));
    return meshGlb(mesh, stage ? QColor(70, 66, 60) : QColor(120, 116, 110));
}

// A prop at its box's size: about its middle, up from its feet, facing -Y.
QByteArray propGlb(const QString &model, double width, double depth, double tall) {
    const PropShape &shape = Props::shape(model);
    const PropModel *m = PropModel::find(model);
    MeshOut mesh;
    const QVector3D s = shape.size;
    const QVector3D k(s.x() > 0 ? float(width / s.x()) : 1, s.y() > 0 ? float(depth / s.y()) : 1, s.z() > 0 ? float(tall / s.z()) : 1);
    // An imported one with its materials and pictures, look by look.
    if (!shape.surfaces.isEmpty()) {
        Glb::Mesh out;
        for (qsizetype l = 0; l < shape.surfaces.size(); ++l) {
            const PropShape::Mesh &surface = shape.surfaces[l];
            out.materials << Glb::Material{shape.looks[l].color, shape.looks[l].image};
            const quint32 first = quint32(out.points.size());
            for (qsizetype i = 0; i < surface.points.size(); ++i) {
                const QVector3D p = surface.points[i] * k;
                out.points << QVector3D(p.x(), p.z(), -p.y()) / 1000; // MVR (x, y, z) is glTF (x, z, -y)
                out.uvs << surface.uvs.value(i);
            }
            for (const quint32 i : surface.triangles)
                out.triangles << first + i;
            for (qsizetype t = 0; t < surface.triangles.size() / 3; ++t)
                out.materialOf << int(l);
        }
        return Glb::writeMaterials(out);
    }
    for (const PropShape::Mesh &part : shape.parts) {
        const quint32 first = quint32(mesh.points.size());
        for (const QVector3D &p : part.points)
            mesh.points.append(p * k);
        for (const quint32 i : part.triangles)
            mesh.triangles.append(first + i);
    }
    return meshGlb(mesh, m ? m->colors[Props::Body] : QColor(90, 90, 96));
}

// A drape in its folds: across x about its middle, up from its hem.
QByteArray drapeGlb(double width, double tall) {
    MeshOut mesh;
    const int strips = std::max(2, int(std::ceil(width / DrapeGeometry::kFold * 8)));
    const auto at = [&](int i, double z) {
        const double x = width * i / strips;
        return QVector3D(float(x - width / 2), float(DrapeGeometry::swing(x)), float(z));
    };
    for (int i = 0; i < strips; ++i)
        mesh.quad(at(i, 0), at(i + 1, 0), at(i + 1, tall), at(i, tall));
    return meshGlb(mesh, QColor(22, 22, 24));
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
    QList<Tape> tapes;
    QString layer; // the uuid of the layer being read
    QString group; // the innermost GroupObject being read, if any
    QHash<QString, QString> groupParents; // a GroupObject inside another: its group's
    QHash<QString, QString> groupNames;
    // LXPlot writes one GroupObject per layer a group has things in, under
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
    Box objectBox(const QDomElement &object, bool firstOnly = false) {
        Box box;
        const QDomElement geometries = object.firstChildElement(QStringLiteral("Geometries"));
        for (QDomElement g = geometries.firstChildElement(); !g.isNull(); g = firstOnly ? QDomElement() : g.nextSiblingElement()) {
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
            else if (tag == QLatin1String("SceneObject") && readShape(e, here))
                ;
            else if (tag != QLatin1String("GroupObject"))
                ++skipped;
            // What a group holds goes in it; a group inside it stays a group, in it.
            const QString outer = group;
            if (tag == QLatin1String("GroupObject")) {
                group = e.attribute(QStringLiteral("uuid"), QUuid::createUuid().toString(QUuid::WithoutBraces));
                const QString name = e.attribute(QStringLiteral("name"));
                // LXPlot's own: its numbered unnamed groups are unnamed again.
                static const QRegularExpression numbered(QStringLiteral("^\\S+ \\d+$"));
                const bool own = joinGroupsByName && numbered.match(name).hasMatch()
                                 && name.startsWith(Plan::tr("Group %1").arg(QString()));
                if (joinGroupsByName && !name.isEmpty()) {
                    // One per layer, one name: the same group. Inside another, by its path.
                    const QString key = groupNames.value(outer, outer) + QLatin1Char('/') + name;
                    if (groupByName.contains(key))
                        group = groupByName.value(key);
                    else
                        groupByName.insert(key, group);
                }
                if (!name.isEmpty() && !own)
                    groupNames.insert(group, name);
                if (!outer.isEmpty() && outer != group)
                    groupParents.insert(group, outer);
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
        Plan::setAim(f, library ? library->type(f.type) : nullptr,
                     QQuaternion::fromAxes(at.u.normalized(), at.v.normalized(), at.w.normalized()));
        if (f.name.isEmpty() && library)
            if (const GdtfType *t = library->type(f.type))
                f.name = t->shortName.isEmpty() ? t->name : t->shortName;
        f.group = group;
        fixtures.append(f);
    }

    // One of our stages, risers or drapes, by its file's name: "lxplot_box_2000x1000x400_stage.glb",
    // "lxplot_drape_6000x5000.glb". False for anything else.
    bool readShape(const QDomElement &e, const Placement &at) {
        static const QRegularExpression box(QStringLiteral("^(?:lxplot|lxcad|rigplan)_box_(\\d+)x(\\d+)x(\\d+)(_stage)?(_[0-9a-f]+)?\\.glb$"));
        static const QRegularExpression drape(QStringLiteral("^(?:lxplot|lxcad|rigplan)_drape_(\\d+)x(\\d+)(_[0-9a-f]+)?\\.glb$"));
        const QString file = e.firstChildElement(QStringLiteral("Geometries")).firstChildElement(QStringLiteral("Geometry3D"))
                                 .attribute(QStringLiteral("fileName"));
        static const QRegularExpression prop(QStringLiteral("^(?:lxplot|lxcad)_prop_([a-z0-9-]+)_(\\d+)x(\\d+)x(\\d+)(_[0-9a-f]+)?\\.glb$"));
        const QRegularExpressionMatch b = box.match(file), d = drape.match(file), pm = prop.match(file);
        QVector3D dir = at.u;
        dir.setZ(0);
        if ((!b.hasMatch() && !d.hasMatch() && !pm.hasMatch()) || dir.length() < 1e-6f)
            return false;
        dir.normalize();
        Tape t;
        t.uuid = e.attribute(QStringLiteral("uuid"), QUuid::createUuid().toString(QUuid::WithoutBraces));
        t.layer = layer;
        t.group = group;
        t.base = at.o.z();
        const QPointF c(at.o.x(), at.o.y()), along(dir.x(), dir.y()), across(-dir.y(), dir.x());
        if (pm.hasMatch()) {
            // One of our props: as it was, or a plain volume for a model this LXPlot lacks.
            t.kind = QStringLiteral("box");
            t.role = QStringLiteral("prop");
            // An imported one this LXPlot hasn't met: its shape from the scene's own file.
            if (!PropModel::find(pm.captured(1)) && pm.captured(1).startsWith(QLatin1String("imported-"))) {
                const Glb::Mesh mesh = Glb::parse(Zip::read(path, file));
                ModelImport::Model model;
                for (const QVector3D &p : mesh.points)
                    model.points << QVector3D(p.x(), -p.z(), p.y()) * 1000; // glTF (x, z, -y) in m is MVR (x, y, z) in mm
                model.triangles = mesh.triangles;
                model.groups = {0};
                model.materialOf = mesh.materialOf;
                model.materials = mesh.materials;
                if (mesh.uvs.size() == mesh.points.size())
                    for (const quint32 i : mesh.triangles)
                        model.uvs << mesh.uvs[i];
                Props::addImported(pm.captured(1), e.attribute(QStringLiteral("name"), pm.captured(1)), model);
            }
            if (PropModel::find(pm.captured(1)))
                t.propModel = pm.captured(1);
            t.heightHidden = true;
            t.tall = pm.captured(4).toDouble();
            t.rotation = qRadiansToDegrees(std::atan2(dir.y(), dir.x()));
            const QPointF half = along * pm.captured(2).toDouble() / 2 + across * pm.captured(3).toDouble() / 2;
            t.a = c - half;
            t.b = c + half;
        } else if (b.hasMatch()) {
            t.kind = QStringLiteral("box");
            t.stage = !b.captured(4).isEmpty();
            t.tall = b.captured(3).toDouble();
            t.rotation = qRadiansToDegrees(std::atan2(dir.y(), dir.x()));
            const QPointF half = along * b.captured(1).toDouble() / 2 + across * b.captured(2).toDouble() / 2;
            t.a = c - half;
            t.b = c + half;
        } else {
            t.kind = QStringLiteral("drape");
            t.tall = d.captured(2).toDouble();
            const QPointF half = along * d.captured(1).toDouble() / 2;
            t.a = c - half;
            t.b = c + half;
        }
        tapes.append(t);
        return true;
    }

    void readTruss(const QDomElement &e, const Placement &at) {
        // One of our corners: "asd-sz290_corner90x2_hub.glb" at its node.
        {
            static const QRegularExpression hub(QStringLiteral("^(.+)_corner(-?[0-9.]+)x([234])_hub(_[0-9a-f]+)?\\.glb$"));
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
        // Ours carry a stand's base after the run: the run alone says where it goes.
        const QDomElement firstGeometry = e.firstChildElement(QStringLiteral("Geometries")).firstChildElement(QStringLiteral("Geometry3D"));
        const QString first = firstGeometry.attribute(QStringLiteral("fileName"));
        const bool oursByName = TrussModel::find(first.section(QLatin1Char('_'), 0, 0)) != nullptr;
        const Box local = objectBox(e, oursByName);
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
            static const QRegularExpression base(QStringLiteral("^(?:lxplot|lxcad|rigplan)_base_(.+)_[0-9]+mm(_[0-9a-f]+)?\\.glb$"));
            const QRegularExpressionMatch m = base.match(firstGeometry.nextSiblingElement(QStringLiteral("Geometry3D")).attribute(QStringLiteral("fileName")));
            if (m.hasMatch() && StandBase::find(m.captured(1)))
                p.base = m.captured(1);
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
    xml += QStringLiteral("<GeneralSceneDescription verMajor=\"1\" verMinor=\"6\" provider=\"lxplot\" providerVersion=\"%1\">\n")
               .arg(QCoreApplication::applicationVersion().toHtmlEscaped());
    xml += QStringLiteral("  <UserData/>\n  <Scene>\n    <AUXData/>\n    <Layers>\n");

    const auto escape = [](const QString &s) { return s.toHtmlEscaped(); };
    QHash<QString, QString> models;
    // A mesh stored under its name and a mark of what it holds ("asd-sz290_8000mm_1a2b3c4d.glb"):
    // a desk keeps the models of a scene it has read by their file names, so a shape
    // that changes must come under a new one. Returns the file's name.
    const auto store = [&files](const QString &stem, const QByteArray &glb) {
        const QString name = stem + QLatin1Char('_')
                             + QString::fromLatin1(QCryptographicHash::hash(glb, QCryptographicHash::Sha1).toHex().left(8))
                             + QStringLiteral(".glb");
        if (std::none_of(files.cbegin(), files.cend(), [&name](const auto &f) { return f.first == name; }))
            files.append({name, glb});
        return name;
    };
    // Groups are numbered as they first come, and keep their uuid in the
    // first layer they have things in.
    QStringList groupOrder;
    QSet<QString> groupWritten;
    // Each group with the groups it is in, outer first, so they number as lists do.
    auto noteGroup = [&](const QString &g) {
        QStringList chain = plan.groupChain(g);
        std::reverse(chain.begin(), chain.end());
        for (const QString &c : std::as_const(chain))
            if (!groupOrder.contains(c))
                groupOrder.append(c);
    };
    for (const Pipe &p : plan.pipes()) noteGroup(p.group);
    for (const Fixture &f : plan.fixtures()) noteGroup(f.group);
    for (const Tape &t : plan.tapes()) noteGroup(t.group);
    const QHash<QString, QString> groupLabels = plan.groupLabels();
    // Each truss under the name of the position it is part of.
    const QHash<QString, int> heads = plan.structureHeads();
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
                // Its frame at the node: tipped, sloped or rolled as it is, round the middle of its section.
                QVector3D along, across, up;
                p.frame(&along, &across, &up);
                const float half = float(p.halfSection());
                const QVector3D o = p.a3() + QVector3D(0, 0, half) - up * half;
                // Its legs as the plan draws them, each mitred where it meets the next, in one mesh
                // in that frame (a reader need not place parts of an object for it to come out whole).
                MeshOut mesh;
                const QVector3D start = p.a3() + QVector3D(0, 0, half);
                const QList<QVector3D> ends = p.legEnds3d();
                for (int i = 0; i < ends.size(); ++i) {
                    const QVector3D leg = ends[i] - p.a3();
                    const double l = leg.length();
                    if (l <= 0)
                        continue;
                    const QVector3D d = leg / float(l), n = QVector3D::crossProduct(up, d).normalized();
                    double slope = 0, past = 0;
                    const bool mitred = p.mitre(i, n, truss->width / 2, &slope, &past);
                    const QVector3D from = start - d * float(mitred ? past : 0);
                    const double length = l + (mitred ? past : 0);
                    for (const TrussModel::Bar &bar : truss->mitred(length, {length}, false, mitred ? past : 0, mitred ? slope : 0)) {
                        const auto at = [&](const QVector3D &q) { return from + d * q.x() + n * q.y() + up * (q.z() - half); };
                        mesh.tube(at(bar.a), at(bar.b), bar.diameter, bar.diameter >= truss->chord * 0.9 ? 8 : 5);
                    }
                }
                mesh.toLocal(o, along, across, up);
                const QByteArray glb = meshGlb(mesh, QColor(200, 202, 206));
                // Named for what it is, so it reads back as the same corner.
                const QString hub = store(QStringLiteral("%1_corner%2x%3_hub").arg(truss->id).arg(p.corner).arg(p.ways), glb);
                xml += QStringLiteral("          <Truss uuid=\"%1\" name=\"%2\">\n            <Matrix>%3</Matrix>\n            <Geometries>\n")
                           .arg(p.uuid, escape(plan.pipes()[heads.value(p.uuid)].name), formatPlacement(along, across, up, o));
                xml += QStringLiteral("              <Geometry3D fileName=\"%1\"/>\n").arg(hub);
                xml += QStringLiteral("            </Geometries>\n          </Truss>\n");
                continue;
            }
            // A truss by its length and the pieces it is built of ("asd-sz290_8000mm_3000-3000-2000").
            QString key = QStringLiteral("%1_%2mm").arg(truss ? truss->id : QStringLiteral("pipe")).arg(length);
            QList<double> parts;
            if (truss) {
                QStringList lengths;
                for (const TrussModel::Section &piece : truss->pieces(p.trueLength(), p.parts)) {
                    parts.append(piece.length);
                    lengths.append(QString::number(qRound(piece.length)));
                }
                // Laid piece by piece: not always as its length alone would split.
                if (!p.parts.isEmpty() && lengths.size() > 1)
                    key += QLatin1Char('_') + lengths.join(QLatin1Char('-'));
            }
            if (!models.contains(key))
                models.insert(key, store(key, truss ? trussGlb(*truss, p.trueLength(), parts) : tubeGlb(length)));
            // Its whole frame: sloped, stood up or rolled, round the middle of its section.
            QVector3D along, v, w;
            p.frame(&along, &v, &w);
            const float half = float(p.halfSection());
            const QVector3D o = (p.a3() + p.b3()) / 2 + QVector3D(0, 0, half) - w * half;
            // A stand's round base on the floor, part of it: in its frame, under its foot.
            QString base;
            if (const StandBase *b = p.isStand() ? StandBase::find(p.base) : nullptr) {
                MeshOut disc;
                disc.disc(QVector3D(float(p.a.x()), float(p.a.y()), float(p.height - b->thickness)), float(b->diameter / 2),
                          float(b->thickness));
                disc.toLocal(o, along, v, w);
                const QString name = store(QStringLiteral("lxplot_base_%1_%2mm").arg(b->id).arg(length), meshGlb(disc, QColor(60, 60, 64)));
                base = QStringLiteral("              <Geometry3D fileName=\"%1\"/>\n").arg(name);
            }
            xml += QStringLiteral("          <Truss uuid=\"%1\" name=\"%2\">\n            <Matrix>%3</Matrix>\n"
                                  "            <Geometries>\n              <Geometry3D fileName=\"%4\"/>\n%5"
                                  "            </Geometries>\n          </Truss>\n")
                       .arg(p.uuid, escape(plan.pipes()[heads.value(p.uuid)].name), formatPlacement(along, v, w, o), models.value(key), base);
        }
        // Stages, risers and drapes: objects of the scene, each its own shape.
        int boxes = 0, drapes = 0;
        for (const Tape &t : plan.tapes()) {
            if (t.layer != layer.uuid || !t.hasVolume() || t.tall <= 0)
                continue;
            QString &xml = t.group.isEmpty() ? loose : grouped[t.group];
            QString key, name;
            QVector3D u, v, o;
            if (t.isProp()) {
                // A prop: its own shape, at its size, named so LXPlot reads it back as one.
                const QSizeF size = t.size();
                if (size.width() <= 0 || size.height() <= 0)
                    continue;
                key = QStringLiteral("lxplot_prop_%1_%2x%3x%4").arg(t.propModel).arg(qRound(size.width())).arg(qRound(size.height())).arg(qRound(t.tall));
                if (!models.contains(key))
                    models.insert(key, store(key, propGlb(t.propModel, size.width(), size.height(), t.tall)));
                const double r = qDegreesToRadians(t.rotation);
                u = QVector3D(float(std::cos(r)), float(std::sin(r)), 0);
                v = QVector3D(-u.y(), u.x(), 0);
                const QPointF c = t.middle();
                o = QVector3D(float(c.x()), float(c.y()), float(t.base));
                const PropModel *m = PropModel::find(t.propModel);
                name = m ? Props::name(m->id) : Plan::tr("Box %1").arg(++boxes);
            } else if (t.isBox()) {
                const QSizeF size = t.size();
                if (size.width() <= 0 || size.height() <= 0)
                    continue;
                key = QStringLiteral("lxplot_box_%1x%2x%3%4").arg(qRound(size.width())).arg(qRound(size.height())).arg(qRound(t.tall))
                          .arg(t.stage ? QStringLiteral("_stage") : QString());
                if (!models.contains(key))
                    models.insert(key, store(key, boxGlb(qRound(size.width()), qRound(size.height()), qRound(t.tall), t.stage)));
                const double r = qDegreesToRadians(t.rotation);
                u = QVector3D(float(std::cos(r)), float(std::sin(r)), 0);
                v = QVector3D(-u.y(), u.x(), 0);
                const QPointF c = t.middle();
                o = QVector3D(float(c.x()), float(c.y()), float(t.base));
                name = t.stage ? Plan::tr("Stage %1").arg(++boxes) : Plan::tr("Box %1").arg(++boxes);
            } else {
                const double length = t.length();
                if (length <= 0)
                    continue;
                key = QStringLiteral("lxplot_drape_%1x%2").arg(qRound(length)).arg(qRound(t.tall));
                if (!models.contains(key))
                    models.insert(key, store(key, drapeGlb(qRound(length), qRound(t.tall))));
                const QPointF d = (t.b - t.a) / length, c = (t.a + t.b) / 2;
                u = QVector3D(float(d.x()), float(d.y()), 0);
                v = QVector3D(-u.y(), u.x(), 0);
                o = QVector3D(float(c.x()), float(c.y()), float(t.base));
                name = Plan::tr("Drape %1").arg(++drapes);
            }
            xml += QStringLiteral("          <SceneObject uuid=\"%1\" name=\"%2\">\n            <Matrix>%3</Matrix>\n"
                                  "            <Geometries>\n              <Geometry3D fileName=\"%4\"/>\n"
                                  "            </Geometries>\n          </SceneObject>\n")
                       .arg(t.uuid, escape(name), formatPlacement(u, v, {0, 0, 1}, o), models.value(key));
        }
        for (const Fixture &f : plan.fixtures()) {
            if (f.layer != layer.uuid)
                continue;
            QString &xml = f.group.isEmpty() ? loose : grouped[f.group];
            const QQuaternion q = Plan::aimOf(f, library ? library->type(f.type) : nullptr);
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
        // The groups in this layer, each in the group it is in: those with
        // something here, and those they are in.
        QHash<QString, QStringList> children;
        QSet<QString> here;
        for (const QString &g : std::as_const(groupOrder))
            if (grouped.contains(g))
                for (const QString &c : plan.groupChain(g))
                    here.insert(c);
        for (const QString &g : std::as_const(groupOrder))
            if (here.contains(g))
                if (const QStringList chain = plan.groupChain(g); chain.size() > 1)
                    children[chain[1]].append(g);
        std::function<QString(const QString &)> groupXml = [&](const QString &g) {
            // A group in several layers: the same name in each, a uuid of its own in the others.
            const QString uuid = groupWritten.contains(g)
                                     ? QUuid::createUuidV5(QUuid::fromString(g), layer.uuid).toString(QUuid::WithoutBraces)
                                     : g;
            groupWritten.insert(g);
            QString inside = grouped.value(g);
            for (const QString &c : children.value(g))
                inside += groupXml(c);
            // Its members, four spaces further in.
            QString members;
            for (const QString &line : inside.split(QLatin1Char('\n'), Qt::SkipEmptyParts))
                members += QStringLiteral("    ") + line + QLatin1Char('\n');
            return QStringLiteral("          <GroupObject uuid=\"%1\" name=\"%2\">\n            <Matrix>%3</Matrix>\n            <ChildList>\n")
                       .arg(uuid, escape(groupLabels.value(g)), formatPlacement({1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}))
                   + members + QStringLiteral("            </ChildList>\n          </GroupObject>\n");
        };
        for (const QString &g : std::as_const(groupOrder))
            if (here.contains(g) && plan.groupChain(g).size() == 1)
                xml += groupXml(g);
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
        files.append({spec, gdtfForDesks(*t, file.readAll())});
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
    Reader reader{plan, path, {}, {}, {}, {}, {}, {}, {}, {}, {}, false, {}, 0, {}};
    const QString provider = doc.documentElement().attribute(QStringLiteral("provider"));
    reader.joinGroupsByName = provider == QLatin1String("lxplot") || provider == QLatin1String("lxcad")
                              || provider == QLatin1String("rigplan"); // its names before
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
    scratch.m_tapes = reader.tapes;
    scratch.m_groupNames = reader.groupNames;
    scratch.m_groupParents = reader.groupParents;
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
