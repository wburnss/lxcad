// 3D models from other programs: their triangles, each part's apart (for its
// outline on the plan), in the file's own units and axes.
#include "modelimport.h"

#include "glb.h"

#include <QCoreApplication>
#include <QDir>
#include <QDomDocument>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMatrix4x4>
#include <QRegularExpression>
#include <QtEndian>
#include <QtMath>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>

namespace {

struct Texts {
    Q_DECLARE_TR_FUNCTIONS(ModelImport)
};

void startGroup(ModelImport::Model &m) {
    const qsizetype at = m.triangles.size() / 3;
    if (m.groups.isEmpty() || m.groups.last() != at)
        m.groups << at;
}

// A polygon's corners, as a fan of triangles.
void polygon(ModelImport::Model &m, const QList<quint32> &corners) {
    for (qsizetype i = 1; i + 1 < corners.size(); ++i)
        m.triangles << corners[0] << corners[i] << corners[i + 1];
}

// ---- Wavefront .obj ----

void readObj(const QByteArray &data, ModelImport::Model &m) {
    m.yUp = true;
    startGroup(m);
    for (const QByteArray &raw : data.split('\n')) {
        const QByteArray line = raw.trimmed();
        if (line.startsWith("v ")) {
            const QList<QByteArray> f = line.simplified().split(' ');
            if (f.size() >= 4)
                m.points << QVector3D(f[1].toFloat(), f[2].toFloat(), f[3].toFloat());
        } else if (line.startsWith("f ")) {
            const QList<QByteArray> f = line.simplified().split(' ');
            QList<quint32> corners;
            for (qsizetype i = 1; i < f.size(); ++i) {
                // "v", "v/vt", "v//vn", "v/vt/vn"; from 1, or back from the last when negative.
                const int v = f[i].split('/').first().toInt();
                const qsizetype index = v > 0 ? v - 1 : m.points.size() + v;
                if (index >= 0 && index < m.points.size())
                    corners << quint32(index);
            }
            polygon(m, corners);
        } else if (line.startsWith("o ") || line.startsWith("g ")) {
            startGroup(m);
        }
    }
}

// ---- STL, binary or text ----

void readStl(const QByteArray &data, ModelImport::Model &m) {
    startGroup(m);
    if (data.size() >= 84) {
        const quint32 n = qFromLittleEndian<quint32>(data.constData() + 80);
        if (qsizetype(84) + qsizetype(n) * 50 == data.size()) {
            for (quint32 i = 0; i < n; ++i) {
                const char *at = data.constData() + 84 + i * 50 + 12;
                for (int k = 0; k < 3; ++k) {
                    float v[3];
                    std::memcpy(v, at + k * 12, 12);
                    m.triangles << quint32(m.points.size());
                    m.points << QVector3D(qFromLittleEndian(v[0]), qFromLittleEndian(v[1]), qFromLittleEndian(v[2]));
                }
            }
            return;
        }
    }
    QList<QVector3D> corners;
    for (const QByteArray &raw : data.split('\n')) {
        const QList<QByteArray> f = raw.simplified().split(' ');
        if (f.size() >= 4 && f[0] == "vertex") {
            corners << QVector3D(f[1].toFloat(), f[2].toFloat(), f[3].toFloat());
            if (corners.size() == 3) {
                for (const QVector3D &p : corners) {
                    m.triangles << quint32(m.points.size());
                    m.points << p;
                }
                corners.clear();
            }
        }
    }
}

// ---- Collada .dae ----

QList<double> numbers(const QString &text) {
    QList<double> out;
    for (const QStringView s : QStringView(text).split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts))
        out << s.toDouble();
    return out;
}

QDomElement child(const QDomElement &e, const char *tag) { return e.firstChildElement(QLatin1String(tag)); }

QList<QDomElement> children(const QDomElement &e, const char *tag) {
    QList<QDomElement> out;
    for (QDomElement c = e.firstChildElement(QLatin1String(tag)); !c.isNull(); c = c.nextSiblingElement(QLatin1String(tag)))
        out << c;
    return out;
}

QString target(const QString &url) { return url.startsWith(QLatin1Char('#')) ? url.mid(1) : url; }

void readDae(const QByteArray &data, ModelImport::Model &m) {
    QDomDocument doc;
    if (!doc.setContent(data)) {
        m.error = Texts::tr("This Collada file can't be read");
        return;
    }
    const QDomElement root = doc.documentElement();
    const QDomElement asset = child(root, "asset");
    if (const double meter = child(asset, "unit").attribute(QStringLiteral("meter")).toDouble(); meter > 0)
        m.unitMm = meter * 1000;
    m.yUp = child(asset, "up_axis").text().trimmed() == QLatin1String("Y_UP");

    // Every element with an id, to follow the references.
    QHash<QString, QDomElement> byId;
    std::function<void(const QDomElement &)> index = [&](const QDomElement &e) {
        if (e.hasAttribute(QStringLiteral("id")))
            byId.insert(e.attribute(QStringLiteral("id")), e);
        for (QDomElement c = e.firstChildElement(); !c.isNull(); c = c.nextSiblingElement())
            index(c);
    };
    index(root);

    // A geometry's positions and triangles, made once.
    struct Geometry {
        QList<QVector3D> points;
        QList<quint32> triangles;
    };
    QHash<QString, Geometry> geometries;
    const auto geometry = [&](const QString &id) -> const Geometry & {
        auto it = geometries.find(id);
        if (it != geometries.end())
            return *it;
        Geometry g;
        const QDomElement mesh = child(byId.value(id), "mesh");
        // The source of each <vertices>' positions, and a source's points.
        const auto pointsOf = [&](const QString &sourceId) {
            QList<QVector3D> out;
            const QDomElement source = byId.value(sourceId);
            const QList<double> v = numbers(child(source, "float_array").text());
            const int stride = std::max(3, child(child(source, "technique_common"), "accessor").attribute(QStringLiteral("stride"), QStringLiteral("3")).toInt());
            for (qsizetype i = 0; i + 2 < v.size(); i += stride)
                out << QVector3D(float(v[i]), float(v[i + 1]), float(v[i + 2]));
            return out;
        };
        QHash<QString, quint32> firstOf; // a <vertices>' first point in g.points
        const auto positions = [&](const QString &verticesId) -> qint64 {
            if (firstOf.contains(verticesId))
                return firstOf.value(verticesId);
            const QDomElement vertices = byId.value(verticesId);
            for (const QDomElement &input : children(vertices, "input"))
                if (input.attribute(QStringLiteral("semantic")) == QLatin1String("POSITION")) {
                    const quint32 first = quint32(g.points.size());
                    g.points += pointsOf(target(input.attribute(QStringLiteral("source"))));
                    firstOf.insert(verticesId, first);
                    return first;
                }
            return -1;
        };
        for (QDomElement prim = mesh.firstChildElement(); !prim.isNull(); prim = prim.nextSiblingElement()) {
            const QString tag = prim.tagName();
            if (tag != QLatin1String("triangles") && tag != QLatin1String("polylist") && tag != QLatin1String("polygons"))
                continue;
            int stride = 0, offset = -1;
            qint64 first = -1;
            for (const QDomElement &input : children(prim, "input")) {
                const int o = input.attribute(QStringLiteral("offset")).toInt();
                stride = std::max(stride, o + 1);
                if (input.attribute(QStringLiteral("semantic")) == QLatin1String("VERTEX")) {
                    offset = o;
                    first = positions(target(input.attribute(QStringLiteral("source"))));
                }
            }
            if (offset < 0 || first < 0 || stride <= 0)
                continue;
            const quint32 count = quint32(g.points.size());
            const auto corner = [&](const QList<double> &p, qsizetype k) -> qint64 {
                const qsizetype at = k * stride + offset;
                if (at >= p.size())
                    return -1;
                const qint64 i = first + qint64(p[at]);
                return i >= 0 && i < count ? i : -1;
            };
            const auto add = [&](const QList<double> &p, qsizetype from, int n) {
                QList<quint32> corners;
                for (int k = 0; k < n; ++k)
                    if (const qint64 i = corner(p, from + k); i >= 0)
                        corners << quint32(i);
                for (qsizetype i = 1; i + 1 < corners.size(); ++i)
                    g.triangles << corners[0] << corners[i] << corners[i + 1];
            };
            if (tag == QLatin1String("triangles")) {
                const QList<double> p = numbers(child(prim, "p").text());
                for (qsizetype k = 0; (k + 3) * stride <= p.size(); k += 3)
                    add(p, k, 3);
            } else if (tag == QLatin1String("polylist")) {
                const QList<double> p = numbers(child(prim, "p").text());
                qsizetype k = 0;
                for (const double n : numbers(child(prim, "vcount").text())) {
                    add(p, k, int(n));
                    k += qsizetype(n);
                }
            } else {
                for (const QDomElement &each : children(prim, "p")) {
                    const QList<double> p = numbers(each.text());
                    add(p, 0, int(p.size() / stride));
                }
            }
        }
        return *geometries.insert(id, g);
    };

    // The scene's nodes, each with its parents' transforms, each geometry it places a part.
    std::function<void(const QDomElement &, const QMatrix4x4 &, int)> walk = [&](const QDomElement &node, const QMatrix4x4 &parent, int depth) {
        if (depth > 64)
            return;
        QMatrix4x4 local = parent;
        for (QDomElement e = node.firstChildElement(); !e.isNull(); e = e.nextSiblingElement()) {
            const QString tag = e.tagName();
            const QList<double> v = numbers(e.text());
            if (tag == QLatin1String("matrix") && v.size() == 16) {
                float f[16];
                for (int i = 0; i < 16; ++i)
                    f[i] = float(v[i]);
                local *= QMatrix4x4(f); // row by row, as Collada writes it
            } else if (tag == QLatin1String("translate") && v.size() == 3) {
                local.translate(float(v[0]), float(v[1]), float(v[2]));
            } else if (tag == QLatin1String("rotate") && v.size() == 4) {
                local.rotate(float(v[3]), float(v[0]), float(v[1]), float(v[2]));
            } else if (tag == QLatin1String("scale") && v.size() == 3) {
                local.scale(float(v[0]), float(v[1]), float(v[2]));
            }
        }
        for (QDomElement e = node.firstChildElement(); !e.isNull(); e = e.nextSiblingElement()) {
            const QString tag = e.tagName();
            if (tag == QLatin1String("instance_geometry")) {
                const Geometry &g = geometry(target(e.attribute(QStringLiteral("url"))));
                if (g.triangles.isEmpty())
                    continue;
                startGroup(m);
                const quint32 first = quint32(m.points.size());
                for (const QVector3D &p : g.points)
                    m.points << local.map(p);
                for (const quint32 i : g.triangles)
                    m.triangles << first + i;
            } else if (tag == QLatin1String("instance_node")) {
                walk(byId.value(target(e.attribute(QStringLiteral("url")))), local, depth + 1);
            } else if (tag == QLatin1String("node")) {
                walk(e, local, depth + 1);
            }
        }
    };
    QDomElement scene = byId.value(target(child(child(root, "scene"), "instance_visual_scene").attribute(QStringLiteral("url"))));
    if (scene.isNull())
        scene = child(child(root, "library_visual_scenes"), "visual_scene");
    walk(scene, QMatrix4x4(), 0);
}

// ---- glTF: .glb as it is, .gltf made one ----

// A .gltf's JSON and its buffers (in data: URLs or files beside it) as one .glb.
QByteArray gltfAsGlb(const QByteArray &json, const QString &folder) {
    QJsonObject doc = QJsonDocument::fromJson(json).object();
    QJsonArray buffers = doc.value(QStringLiteral("buffers")).toArray();
    QByteArray bin;
    QList<qsizetype> offsets;
    for (const QJsonValue v : buffers) {
        const QString uri = v.toObject().value(QStringLiteral("uri")).toString();
        QByteArray data;
        if (uri.startsWith(QLatin1String("data:"))) {
            data = QByteArray::fromBase64(uri.mid(uri.indexOf(QLatin1Char(',')) + 1).toLatin1());
        } else if (!uri.isEmpty()) {
            QFile f(QDir(folder).filePath(QUrl::fromPercentEncoding(uri.toUtf8())));
            if (f.open(QIODevice::ReadOnly))
                data = f.readAll();
        }
        while (bin.size() % 4)
            bin.append('\0');
        offsets << bin.size();
        bin += data;
    }
    // Every view into the one buffer.
    QJsonArray views = doc.value(QStringLiteral("bufferViews")).toArray();
    for (qsizetype i = 0; i < views.size(); ++i) {
        QJsonObject view = views[i].toObject();
        const int b = view.value(QStringLiteral("buffer")).toInt();
        view.insert(QStringLiteral("byteOffset"), double(view.value(QStringLiteral("byteOffset")).toDouble() + offsets.value(b)));
        view.insert(QStringLiteral("buffer"), 0);
        views[i] = view;
    }
    doc.insert(QStringLiteral("bufferViews"), views);
    doc.insert(QStringLiteral("buffers"), QJsonArray{QJsonObject{{QStringLiteral("byteLength"), double(bin.size())}}});
    QByteArray text = QJsonDocument(doc).toJson(QJsonDocument::Compact);
    while (text.size() % 4)
        text.append(' ');
    while (bin.size() % 4)
        bin.append('\0');
    QByteArray out;
    const auto u32 = [&out](quint32 v) {
        const quint32 le = qToLittleEndian(v);
        out.append(reinterpret_cast<const char *>(&le), 4);
    };
    u32(0x46546C67);
    u32(2);
    u32(quint32(12 + 8 + text.size() + 8 + bin.size()));
    u32(quint32(text.size()));
    u32(0x4E4F534A);
    out += text;
    u32(quint32(bin.size()));
    u32(0x004E4942);
    out += bin;
    return out;
}

} // namespace

namespace ModelImport {

QStringList patterns() {
    QStringList out;
    for (const char *e : {"glb", "gltf", "obj", "stl", "dae", "3ds"})
        out << QStringLiteral("*.") + QLatin1String(e) << QStringLiteral("*.") + QString::fromLatin1(e).toUpper();
    return out;
}

Model read(const QString &path) {
    Model m;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        m.error = Texts::tr("%1 can't be read").arg(QFileInfo(path).fileName());
        return m;
    }
    const QByteArray data = file.readAll();
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QLatin1String("obj")) {
        readObj(data, m);
    } else if (suffix == QLatin1String("stl")) {
        readStl(data, m);
    } else if (suffix == QLatin1String("dae")) {
        readDae(data, m);
    } else if (suffix == QLatin1String("glb") || suffix == QLatin1String("gltf")) {
        const Glb::Mesh mesh = Glb::parse(suffix == QLatin1String("glb") ? data : gltfAsGlb(data, QFileInfo(path).absolutePath()));
        m.points = mesh.points;
        m.triangles = mesh.triangles;
        m.groups = {0};
        m.unitMm = 1000;
        m.yUp = true;
    } else if (suffix == QLatin1String("3ds")) {
        const Glb::Mesh mesh = Glb::parse3ds(data);
        m.points = mesh.points;
        m.triangles = mesh.triangles;
        m.groups = {0};
    } else if (suffix == QLatin1String("skp")) {
        m.error = Texts::tr("SketchUp files can't be read as they are: export the model from SketchUp as Collada (.dae), OBJ or glTF");
        return m;
    } else {
        m.error = Texts::tr("LXCAD reads 3D models as glTF, OBJ, STL, Collada or 3DS");
        return m;
    }
    if (m.error.isEmpty() && m.triangles.isEmpty())
        m.error = Texts::tr("There is nothing to draw in %1").arg(QFileInfo(path).fileName());
    return m;
}

double guessUnit(const Model &model) {
    QVector3D lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
    for (const QVector3D &p : model.points) {
        lo = QVector3D(std::min(lo.x(), p.x()), std::min(lo.y(), p.y()), std::min(lo.z(), p.z()));
        hi = QVector3D(std::max(hi.x(), p.x()), std::max(hi.y(), p.y()), std::max(hi.z(), p.z()));
    }
    const QVector3D e = hi - lo;
    const double most = std::max({e.x(), e.y(), e.z()});
    // A prop is some tens of cm to some metres: 20 units at most is metres, 300 centimetres.
    return most <= 20 ? 1000 : most <= 300 ? 10 : 1;
}

} // namespace ModelImport
