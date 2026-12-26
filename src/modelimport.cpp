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
#include <QBuffer>
#include <QDirIterator>
#include <QImage>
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

// A material's picture as kept: a JPEG (a PNG when it has see-through parts), 1024 px at most.
QByteArray picture(const QByteArray &raw) {
    QImage image = QImage::fromData(raw);
    if (image.isNull())
        return {};
    if (std::max(image.width(), image.height()) > 1024)
        image = image.scaled(1024, 1024, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QByteArray out;
    QBuffer buffer(&out);
    buffer.open(QIODevice::WriteOnly);
    const bool alpha = image.hasAlphaChannel() && !image.convertToFormat(QImage::Format_ARGB32).allGray() && [&image] {
        const QImage a = image.convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < a.height(); y += 4)
            for (int x = 0; x < a.width(); x += 4)
                if (qAlpha(a.pixel(x, y)) < 250)
                    return true;
        return false;
    }();
    image.save(&buffer, alpha ? "PNG" : "JPEG", alpha ? -1 : 88);
    return out;
}

// A picture a model names, beside it: as named, by its name alone, or in a folder near it.
QByteArray pictureFile(const QString &folder, QString name) {
    name = QUrl::fromPercentEncoding(name.trimmed().toUtf8());
    if (name.startsWith(QLatin1String("file://")))
        name = QUrl(name).toLocalFile();
    name.replace(QLatin1Char('\\'), QLatin1Char('/'));
    const QString base = QFileInfo(name).fileName();
    QStringList tries{QDir(folder).filePath(name), QDir(folder).filePath(base), name};
    for (const QString &path : tries)
        if (QFileInfo(path).isFile()) {
            QFile f(path);
            if (f.open(QIODevice::ReadOnly))
                return picture(f.readAll());
        }
    QDirIterator it(folder, {base}, QDir::Files, QDirIterator::Subdirectories);
    for (int n = 0; it.hasNext() && n < 1; ++n) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly))
            return picture(f.readAll());
    }
    return {};
}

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

// An .obj's materials from its .mtl: name -> index in m.materials.
QHash<QString, int> readMtl(const QString &path, ModelImport::Model &m) {
    QHash<QString, int> out;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return out;
    const QString folder = QFileInfo(path).absolutePath();
    int current = -1;
    for (const QByteArray &raw : file.readAll().split('\n')) {
        const QString line = QString::fromUtf8(raw).trimmed();
        const QStringList f = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (f.isEmpty())
            continue;
        if (f[0] == QLatin1String("newmtl") && f.size() >= 2) {
            m.materials << Glb::Material{QColor(200, 200, 200), {}};
            current = int(m.materials.size() - 1);
            out.insert(line.mid(7).trimmed(), current);
        } else if (current >= 0 && f[0] == QLatin1String("Kd") && f.size() >= 4) {
            m.materials[current].color = QColor::fromRgbF(std::clamp(f[1].toFloat(), 0.f, 1.f), std::clamp(f[2].toFloat(), 0.f, 1.f), std::clamp(f[3].toFloat(), 0.f, 1.f));
        } else if (current >= 0 && f[0] == QLatin1String("map_Kd") && f.size() >= 2) {
            // Its options first ("-s 1 1 1"), the file last.
            m.materials[current].image = pictureFile(folder, f.last());
            if (!m.materials[current].image.isEmpty())
                m.materials[current].color = Qt::white;
        }
    }
    return out;
}

void readObj(const QByteArray &data, const QString &folder, ModelImport::Model &m) {
    m.yUp = true;
    startGroup(m);
    QList<QVector2D> places;
    QHash<QString, int> materials;
    int material = -1;
    bool anyUv = false;
    for (const QByteArray &raw : data.split('\n')) {
        const QByteArray line = raw.trimmed();
        if (line.startsWith("v ")) {
            const QList<QByteArray> f = line.simplified().split(' ');
            if (f.size() >= 4)
                m.points << QVector3D(f[1].toFloat(), f[2].toFloat(), f[3].toFloat());
        } else if (line.startsWith("vt ")) {
            const QList<QByteArray> f = line.simplified().split(' ');
            places << QVector2D(f.value(1).toFloat(), 1 - f.value(2).toFloat());
        } else if (line.startsWith("f ")) {
            const QList<QByteArray> f = line.simplified().split(' ');
            QList<quint32> corners;
            QList<QVector2D> at;
            for (qsizetype i = 1; i < f.size(); ++i) {
                // "v", "v/vt", "v//vn", "v/vt/vn"; from 1, or back from the last when negative.
                const QList<QByteArray> k = f[i].split('/');
                const int v = k.first().toInt();
                const qsizetype index = v > 0 ? v - 1 : m.points.size() + v;
                if (index < 0 || index >= m.points.size())
                    continue;
                corners << quint32(index);
                const int t = k.size() > 1 ? k[1].toInt() : 0;
                const qsizetype ti = t > 0 ? t - 1 : t < 0 ? places.size() + t : -1;
                anyUv = anyUv || (ti >= 0 && ti < places.size());
                at << places.value(ti);
            }
            for (qsizetype i = 1; i + 1 < corners.size(); ++i) {
                m.triangles << corners[0] << corners[i] << corners[i + 1];
                m.uvs << at[0] << at[i] << at[i + 1];
                m.materialOf << material;
            }
        } else if (line.startsWith("o ") || line.startsWith("g ")) {
            startGroup(m);
        } else if (line.startsWith("mtllib ")) {
            const auto more = readMtl(QDir(folder).filePath(QString::fromUtf8(line.mid(7)).trimmed()), m);
            for (auto it = more.begin(); it != more.end(); ++it)
                materials.insert(it.key(), it.value());
        } else if (line.startsWith("usemtl ")) {
            material = materials.value(QString::fromUtf8(line.mid(7)).trimmed(), -1);
        }
    }
    if (!anyUv)
        m.uvs.clear();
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

void readDae(const QByteArray &data, const QString &folder, ModelImport::Model &m) {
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
        QList<QVector2D> uvs;   // each corner's
        QStringList symbols;    // each triangle's material, by the name its instances bind
        bool anyUv = false;
    };
    // A material's colour and picture, made once: an index into m.materials.
    QHash<QString, int> materialIndex;
    const auto material = [&](const QString &id) -> int {
        if (id.isEmpty() || !byId.contains(id))
            return -1;
        if (materialIndex.contains(id))
            return materialIndex.value(id);
        Glb::Material out{QColor(200, 200, 200), {}};
        const QDomElement effect = byId.value(target(child(byId.value(id), "instance_effect").attribute(QStringLiteral("url"))));
        const QDomElement profile = child(effect, "profile_COMMON");
        QDomElement shading = child(profile, "technique").firstChildElement();
        // Its diffuse colour or picture; else its emission's or transparent's colour.
        for (const char *what : {"diffuse", "emission", "transparent"}) {
            const QDomElement d = child(shading, what);
            if (d.isNull())
                continue;
            if (const QDomElement c = child(d, "color"); !c.isNull()) {
                const QList<double> v = numbers(c.text());
                if (v.size() >= 3)
                    out.color = QColor::fromRgbF(float(std::clamp(v[0], 0.0, 1.0)), float(std::clamp(v[1], 0.0, 1.0)), float(std::clamp(v[2], 0.0, 1.0)));
                break;
            }
            if (const QDomElement t = child(d, "texture"); !t.isNull()) {
                // The sampler, its surface, the image: by their sid in the profile (1.4), else the image itself.
                QHash<QString, QDomElement> params;
                for (const QDomElement &p : children(profile, "newparam"))
                    params.insert(p.attribute(QStringLiteral("sid")), p);
                QString image = t.attribute(QStringLiteral("texture"));
                const QDomElement sampler = child(params.value(image), "sampler2D");
                if (!sampler.isNull()) {
                    const QString surface = child(sampler, "source").text().trimmed();
                    const QDomElement init = child(child(params.value(surface), "surface"), "init_from");
                    image = init.isNull() ? child(child(sampler, "instance_image"), "url").text() : init.text().trimmed();
                    if (image.isEmpty())
                        image = target(child(sampler, "instance_image").attribute(QStringLiteral("url")));
                }
                const QDomElement img = byId.value(image);
                QDomElement from = child(img, "init_from");
                const QString file = child(from, "ref").isNull() ? from.text() : child(from, "ref").text();
                out.image = pictureFile(folder, file);
                if (!out.image.isEmpty())
                    out.color = Qt::white;
                break;
            }
        }
        m.materials << out;
        const int index = int(m.materials.size() - 1);
        materialIndex.insert(id, index);
        return index;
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
            int stride = 0, offset = -1, uvOffset = -1, uvStride = 2;
            qint64 first = -1;
            QList<double> uvValues;
            for (const QDomElement &input : children(prim, "input")) {
                const int o = input.attribute(QStringLiteral("offset")).toInt();
                stride = std::max(stride, o + 1);
                const QString semantic = input.attribute(QStringLiteral("semantic"));
                if (semantic == QLatin1String("VERTEX")) {
                    offset = o;
                    first = positions(target(input.attribute(QStringLiteral("source"))));
                } else if (semantic == QLatin1String("TEXCOORD") && uvOffset < 0) {
                    uvOffset = o;
                    const QDomElement source = byId.value(target(input.attribute(QStringLiteral("source"))));
                    uvValues = numbers(child(source, "float_array").text());
                    uvStride = std::max(2, child(child(source, "technique_common"), "accessor").attribute(QStringLiteral("stride"), QStringLiteral("2")).toInt());
                }
            }
            const QString symbol = prim.attribute(QStringLiteral("material"));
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
            // A corner's place on the picture, upside down as glTF has it.
            const auto place = [&](const QList<double> &p, qsizetype k) {
                const qsizetype at = k * stride + uvOffset;
                if (uvOffset < 0 || at >= p.size())
                    return QVector2D();
                const qsizetype i = qsizetype(p[at]) * uvStride;
                if (i < 0 || i + 1 >= uvValues.size())
                    return QVector2D();
                g.anyUv = true;
                return QVector2D(float(uvValues[i]), float(1 - uvValues[i + 1]));
            };
            const auto add = [&](const QList<double> &p, qsizetype from, int n) {
                QList<quint32> corners;
                QList<QVector2D> at;
                for (int k = 0; k < n; ++k)
                    if (const qint64 i = corner(p, from + k); i >= 0) {
                        corners << quint32(i);
                        at << place(p, from + k);
                    }
                for (qsizetype i = 1; i + 1 < corners.size(); ++i) {
                    g.triangles << corners[0] << corners[i] << corners[i + 1];
                    g.uvs << at[0] << at[i] << at[i + 1];
                    g.symbols << symbol;
                }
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

    bool placed = false; // some part has places on a picture: every corner gets one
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
                // Its materials as this instance binds them.
                QHash<QString, int> bound;
                for (const QDomElement &im : children(child(child(e, "bind_material"), "technique_common"), "instance_material"))
                    bound.insert(im.attribute(QStringLiteral("symbol")), material(target(im.attribute(QStringLiteral("target")))));
                startGroup(m);
                const quint32 first = quint32(m.points.size());
                for (const QVector3D &p : g.points)
                    m.points << local.map(p);
                // Every corner's place, those of the parts before it too, once one has them.
                if (g.anyUv && !placed) {
                    m.uvs.resize(m.triangles.size());
                    placed = true;
                }
                for (const quint32 i : g.triangles)
                    m.triangles << first + i;
                if (placed)
                    m.uvs += g.uvs;
                for (const QString &symbol : g.symbols)
                    m.materialOf << (bound.contains(symbol) ? bound.value(symbol) : material(symbol));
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
    // Pictures in files beside it, in the file.
    QJsonArray images = doc.value(QStringLiteral("images")).toArray();
    for (qsizetype i = 0; i < images.size(); ++i) {
        QJsonObject image = images[i].toObject();
        const QString uri = image.value(QStringLiteral("uri")).toString();
        if (uri.isEmpty() || uri.startsWith(QLatin1String("data:")))
            continue;
        QFile f(QDir(folder).filePath(QUrl::fromPercentEncoding(uri.toUtf8())));
        if (f.open(QIODevice::ReadOnly))
            image.insert(QStringLiteral("uri"), QStringLiteral("data:image;base64,") + QString::fromLatin1(f.readAll().toBase64()));
        images[i] = image;
    }
    if (!images.isEmpty())
        doc.insert(QStringLiteral("images"), images);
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
        readObj(data, QFileInfo(path).absolutePath(), m);
    } else if (suffix == QLatin1String("stl")) {
        readStl(data, m);
    } else if (suffix == QLatin1String("dae")) {
        readDae(data, QFileInfo(path).absolutePath(), m);
    } else if (suffix == QLatin1String("glb") || suffix == QLatin1String("gltf")) {
        const Glb::Mesh mesh = Glb::parse(suffix == QLatin1String("glb") ? data : gltfAsGlb(data, QFileInfo(path).absolutePath()));
        m.points = mesh.points;
        m.triangles = mesh.triangles;
        m.groups = {0};
        m.unitMm = 1000;
        m.yUp = true;
        m.materialOf = mesh.materialOf;
        for (const Glb::Material &material : mesh.materials)
            m.materials << Glb::Material{material.color, material.image.isEmpty() ? QByteArray() : picture(material.image)};
        if (mesh.uvs.size() == mesh.points.size())
            for (const quint32 i : std::as_const(m.triangles))
                m.uvs << mesh.uvs[i];
    } else if (suffix == QLatin1String("3ds")) {
        const Glb::Mesh mesh = Glb::parse3ds(data);
        m.points = mesh.points;
        m.triangles = mesh.triangles;
        m.groups = {0};
    } else if (suffix == QLatin1String("skp")) {
        m.error = Texts::tr("SketchUp files can't be read as they are: export the model from SketchUp as Collada (.dae), OBJ or glTF");
        return m;
    } else {
        m.error = Texts::tr("LXPlot reads 3D models as glTF, OBJ, STL, Collada or 3DS");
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
