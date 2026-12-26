#include "glb.h"

#include <QFile>
#include <QtEndian>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMatrix4x4>
#include <QMutex>
#include <QQuaternion>
#include <QSet>
#include <QScopeGuard>

#include <cmath>

#include <algorithm>
#include <cstring>
#include <functional>

namespace Glb {

namespace {

quint32 u32(const QByteArray &d, qsizetype at) {
    quint32 v = 0;
    if (at + 4 <= d.size())
        std::memcpy(&v, d.constData() + at, 4);
    return v; // glb is little endian, as is every machine this runs on
}

QMatrix4x4 nodeMatrix(const QJsonObject &node) {
    QMatrix4x4 m;
    const QJsonArray matrix = node.value(QStringLiteral("matrix")).toArray();
    if (matrix.size() == 16) {
        float v[16];
        for (int i = 0; i < 16; ++i)
            v[i] = float(matrix[i].toDouble());
        return QMatrix4x4(v).transposed(); // glTF is column major
    }
    const QJsonArray t = node.value(QStringLiteral("translation")).toArray();
    const QJsonArray r = node.value(QStringLiteral("rotation")).toArray();
    const QJsonArray s = node.value(QStringLiteral("scale")).toArray();
    if (t.size() == 3)
        m.translate(float(t[0].toDouble()), float(t[1].toDouble()), float(t[2].toDouble()));
    if (r.size() == 4)
        m.rotate(QQuaternion(float(r[3].toDouble()), float(r[0].toDouble()), float(r[1].toDouble()), float(r[2].toDouble())));
    if (s.size() == 3)
        m.scale(float(s[0].toDouble()), float(s[1].toDouble()), float(s[2].toDouble()));
    return m;
}

} // namespace

QByteArray write(const Mesh &mesh, const QColor &color, bool flat) {
    QList<QVector3D> points, normals;
    QList<quint32> triangles;
    if (flat) {
        // Each triangle its own corners, with its normal.
        for (qsizetype t = 0; t + 2 < mesh.triangles.size(); t += 3) {
            const QVector3D a = mesh.points.value(qsizetype(mesh.triangles[t])), b = mesh.points.value(qsizetype(mesh.triangles[t + 1])),
                            c = mesh.points.value(qsizetype(mesh.triangles[t + 2]));
            QVector3D n = QVector3D::crossProduct(b - a, c - a);
            if (n.lengthSquared() < 1e-24f)
                continue;
            n.normalize();
            for (const QVector3D &p : {a, b, c}) {
                triangles.append(quint32(points.size()));
                points.append(p);
                normals.append(n);
            }
        }
    } else {
        points = mesh.points;
        triangles = mesh.triangles;
    }
    QByteArray bin;
    QVector3D lo(1e9f, 1e9f, 1e9f), hi(-1e9f, -1e9f, -1e9f);
    for (const QVector3D &g : std::as_const(points)) {
        const float v[3] = {g.x(), g.y(), g.z()};
        bin.append(reinterpret_cast<const char *>(v), sizeof v);
        lo = QVector3D(std::min(lo.x(), g.x()), std::min(lo.y(), g.y()), std::min(lo.z(), g.z()));
        hi = QVector3D(std::max(hi.x(), g.x()), std::max(hi.y(), g.y()), std::max(hi.z(), g.z()));
    }
    const int pointBytes = int(bin.size());
    for (const QVector3D &n : std::as_const(normals)) {
        const float v[3] = {n.x(), n.y(), n.z()};
        bin.append(reinterpret_cast<const char *>(v), sizeof v);
    }
    const int normalBytes = int(bin.size()) - pointBytes;
    for (const quint32 i : std::as_const(triangles)) {
        const quint32 le = qToLittleEndian(i);
        bin.append(reinterpret_cast<const char *>(&le), 4);
    }
    const int indexBytes = int(bin.size()) - pointBytes - normalBytes;
    while (bin.size() % 4)
        bin.append('\0');
    QJsonObject attributes{{QStringLiteral("POSITION"), 0}};
    QJsonArray views{
        QJsonObject{{QStringLiteral("buffer"), 0}, {QStringLiteral("byteOffset"), 0}, {QStringLiteral("byteLength"), pointBytes}, {QStringLiteral("target"), 34962}},
        QJsonObject{{QStringLiteral("buffer"), 0}, {QStringLiteral("byteOffset"), pointBytes + normalBytes}, {QStringLiteral("byteLength"), indexBytes}, {QStringLiteral("target"), 34963}}};
    QJsonArray accessors{
        QJsonObject{{QStringLiteral("bufferView"), 0}, {QStringLiteral("componentType"), 5126}, {QStringLiteral("count"), int(points.size())},
                    {QStringLiteral("type"), QStringLiteral("VEC3")},
                    {QStringLiteral("min"), QJsonArray{lo.x(), lo.y(), lo.z()}}, {QStringLiteral("max"), QJsonArray{hi.x(), hi.y(), hi.z()}}},
        QJsonObject{{QStringLiteral("bufferView"), 1}, {QStringLiteral("componentType"), 5125}, {QStringLiteral("count"), int(triangles.size())},
                    {QStringLiteral("type"), QStringLiteral("SCALAR")}}};
    if (!normals.isEmpty()) {
        views.append(QJsonObject{{QStringLiteral("buffer"), 0}, {QStringLiteral("byteOffset"), pointBytes}, {QStringLiteral("byteLength"), normalBytes}, {QStringLiteral("target"), 34962}});
        accessors.append(QJsonObject{{QStringLiteral("bufferView"), 2}, {QStringLiteral("componentType"), 5126}, {QStringLiteral("count"), int(normals.size())},
                                     {QStringLiteral("type"), QStringLiteral("VEC3")}});
        attributes.insert(QStringLiteral("NORMAL"), 2);
    }
    const QJsonObject gltf{
        {QStringLiteral("asset"), QJsonObject{{QStringLiteral("version"), QStringLiteral("2.0")},
                                              {QStringLiteral("generator"), QStringLiteral("lxplot")}}},
        {QStringLiteral("scene"), 0},
        {QStringLiteral("scenes"), QJsonArray{QJsonObject{{QStringLiteral("nodes"), QJsonArray{0}}}}},
        {QStringLiteral("nodes"), QJsonArray{QJsonObject{{QStringLiteral("mesh"), 0}}}},
        {QStringLiteral("materials"), QJsonArray{QJsonObject{
            {QStringLiteral("doubleSided"), true},
            {QStringLiteral("pbrMetallicRoughness"), QJsonObject{
                {QStringLiteral("baseColorFactor"), QJsonArray{color.redF(), color.greenF(), color.blueF(), 1.0}},
                {QStringLiteral("metallicFactor"), 0.0}, {QStringLiteral("roughnessFactor"), 0.8}}}}}},
        {QStringLiteral("meshes"), QJsonArray{QJsonObject{{QStringLiteral("primitives"), QJsonArray{QJsonObject{
            {QStringLiteral("attributes"), attributes}, {QStringLiteral("indices"), 1}, {QStringLiteral("material"), 0}}}}}}},
        {QStringLiteral("buffers"), QJsonArray{QJsonObject{{QStringLiteral("byteLength"), int(bin.size())}}}},
        {QStringLiteral("bufferViews"), views},
        {QStringLiteral("accessors"), accessors},
    };
    QByteArray json = QJsonDocument(gltf).toJson(QJsonDocument::Compact);
    while (json.size() % 4)
        json.append(' ');
    QByteArray out;
    const auto put = [&out](quint32 v) {
        const quint32 le = qToLittleEndian(v);
        out.append(reinterpret_cast<const char *>(&le), 4);
    };
    put(0x46546C67); // "glTF"
    put(2);
    put(quint32(12 + 8 + json.size() + 8 + bin.size()));
    put(quint32(json.size()));
    put(0x4E4F534A); // "JSON"
    out.append(json);
    put(quint32(bin.size()));
    put(0x004E4942); // "BIN\0"
    out.append(bin);
    return out;
}

QByteArray writeMaterials(const Mesh &mesh) {
    QByteArray bin;
    QJsonArray views, accessors;
    const auto align = [&bin] {
        while (bin.size() % 4)
            bin.append('\0');
    };
    const auto view = [&](const QByteArray &data, int target) {
        align();
        QJsonObject v{{QStringLiteral("buffer"), 0}, {QStringLiteral("byteOffset"), int(bin.size())}, {QStringLiteral("byteLength"), int(data.size())}};
        if (target)
            v.insert(QStringLiteral("target"), target);
        bin.append(data);
        views.append(v);
        return int(views.size() - 1);
    };
    // Points and their places on the pictures, shared by every primitive.
    QByteArray points, uvs;
    QVector3D lo(1e9f, 1e9f, 1e9f), hi(-1e9f, -1e9f, -1e9f);
    for (const QVector3D &g : mesh.points) {
        const float v[3] = {g.x(), g.y(), g.z()};
        points.append(reinterpret_cast<const char *>(v), sizeof v);
        lo = QVector3D(std::min(lo.x(), g.x()), std::min(lo.y(), g.y()), std::min(lo.z(), g.z()));
        hi = QVector3D(std::max(hi.x(), g.x()), std::max(hi.y(), g.y()), std::max(hi.z(), g.z()));
    }
    accessors.append(QJsonObject{{QStringLiteral("bufferView"), view(points, 34962)}, {QStringLiteral("componentType"), 5126},
                                 {QStringLiteral("count"), int(mesh.points.size())}, {QStringLiteral("type"), QStringLiteral("VEC3")},
                                 {QStringLiteral("min"), QJsonArray{lo.x(), lo.y(), lo.z()}}, {QStringLiteral("max"), QJsonArray{hi.x(), hi.y(), hi.z()}}});
    QJsonObject attributes{{QStringLiteral("POSITION"), 0}};
    if (mesh.uvs.size() == mesh.points.size()) {
        for (const QVector2D &t : mesh.uvs) {
            const float v[2] = {t.x(), t.y()};
            uvs.append(reinterpret_cast<const char *>(v), sizeof v);
        }
        accessors.append(QJsonObject{{QStringLiteral("bufferView"), view(uvs, 34962)}, {QStringLiteral("componentType"), 5126},
                                     {QStringLiteral("count"), int(mesh.uvs.size())}, {QStringLiteral("type"), QStringLiteral("VEC2")}});
        attributes.insert(QStringLiteral("TEXCOORD_0"), 1);
    }
    // Each material, its picture if it has one.
    QList<Material> materials = mesh.materials;
    if (materials.isEmpty())
        materials << Material{QColor(140, 143, 150), {}};
    QJsonArray materialList, images, textures, primitives;
    for (qsizetype m = 0; m < materials.size(); ++m) {
        const Material &material = materials[m];
        QJsonObject pbr{{QStringLiteral("baseColorFactor"), QJsonArray{material.color.redF(), material.color.greenF(), material.color.blueF(), 1.0}},
                        {QStringLiteral("metallicFactor"), 0.0}, {QStringLiteral("roughnessFactor"), 0.8}};
        if (!material.image.isEmpty() && attributes.contains(QStringLiteral("TEXCOORD_0"))) {
            const bool png = material.image.startsWith("\x89PNG");
            images.append(QJsonObject{{QStringLiteral("bufferView"), view(material.image, 0)},
                                      {QStringLiteral("mimeType"), png ? QStringLiteral("image/png") : QStringLiteral("image/jpeg")}});
            textures.append(QJsonObject{{QStringLiteral("source"), int(images.size() - 1)}});
            pbr.insert(QStringLiteral("baseColorTexture"), QJsonObject{{QStringLiteral("index"), int(textures.size() - 1)}});
        }
        materialList.append(QJsonObject{{QStringLiteral("doubleSided"), true}, {QStringLiteral("pbrMetallicRoughness"), pbr}});
        // Its triangles.
        QByteArray indices;
        int count = 0;
        for (qsizetype t = 0; t + 2 < mesh.triangles.size(); t += 3) {
            const int of = mesh.materialOf.value(t / 3, 0);
            if ((of < 0 ? 0 : of) != m)
                continue;
            for (int k = 0; k < 3; ++k) {
                const quint32 le = qToLittleEndian(mesh.triangles[t + k]);
                indices.append(reinterpret_cast<const char *>(&le), 4);
            }
            count += 3;
        }
        if (count == 0)
            continue;
        accessors.append(QJsonObject{{QStringLiteral("bufferView"), view(indices, 34963)}, {QStringLiteral("componentType"), 5125},
                                     {QStringLiteral("count"), count}, {QStringLiteral("type"), QStringLiteral("SCALAR")}});
        primitives.append(QJsonObject{{QStringLiteral("attributes"), attributes}, {QStringLiteral("indices"), int(accessors.size() - 1)},
                                      {QStringLiteral("material"), int(m)}});
    }
    align();
    QJsonObject gltf{
        {QStringLiteral("asset"), QJsonObject{{QStringLiteral("version"), QStringLiteral("2.0")}, {QStringLiteral("generator"), QStringLiteral("lxplot")}}},
        {QStringLiteral("scene"), 0},
        {QStringLiteral("scenes"), QJsonArray{QJsonObject{{QStringLiteral("nodes"), QJsonArray{0}}}}},
        {QStringLiteral("nodes"), QJsonArray{QJsonObject{{QStringLiteral("mesh"), 0}}}},
        {QStringLiteral("materials"), materialList},
        {QStringLiteral("meshes"), QJsonArray{QJsonObject{{QStringLiteral("primitives"), primitives}}}},
        {QStringLiteral("buffers"), QJsonArray{QJsonObject{{QStringLiteral("byteLength"), int(bin.size())}}}},
        {QStringLiteral("bufferViews"), views},
        {QStringLiteral("accessors"), accessors},
    };
    if (!images.isEmpty()) {
        gltf.insert(QStringLiteral("images"), images);
        gltf.insert(QStringLiteral("textures"), textures);
    }
    QByteArray json = QJsonDocument(gltf).toJson(QJsonDocument::Compact);
    while (json.size() % 4)
        json.append(' ');
    QByteArray out;
    const auto put = [&out](quint32 v) {
        const quint32 le = qToLittleEndian(v);
        out.append(reinterpret_cast<const char *>(&le), 4);
    };
    put(0x46546C67);
    put(2);
    put(quint32(12 + 8 + json.size() + 8 + bin.size()));
    put(quint32(json.size()));
    put(0x4E4F534A);
    out.append(json);
    put(quint32(bin.size()));
    put(0x004E4942);
    out.append(bin);
    return out;
}

Mesh parse3ds(const QByteArray &data) {
    Mesh out;
    const auto at = [&data](qsizetype pos, auto zero) {
        decltype(zero) v{};
        if (pos >= 0 && pos + qsizetype(sizeof v) <= data.size())
            std::memcpy(&v, data.constData() + pos, sizeof v);
        return qFromLittleEndian(v);
    };
    if (data.size() < 16 || at(0, quint16()) != 0x4D4D)
        return out;
    quint32 base = 0; // the first point of the object being read
    std::function<void(qsizetype, qsizetype, int)> walk = [&](qsizetype from, qsizetype to, int depth) {
        qsizetype pos = from;
        while (pos + 6 <= to && depth < 8) {
            const quint16 id = at(pos, quint16());
            const quint32 length = at(pos + 2, quint32());
            if (length < 6 || pos + qsizetype(length) > to)
                return;
            const qsizetype body = pos + 6, end = pos + length;
            if (id == 0x4D4D || id == 0x3D3D) {
                walk(body, end, depth + 1);
            } else if (id == 0x4000) { // an object: its name, then its parts
                qsizetype p = body;
                while (p < end && data[p] != '\0')
                    ++p;
                walk(p + 1, end, depth + 1);
            } else if (id == 0x4100) { // a mesh: its points come before its faces
                base = quint32(out.points.size());
                walk(body, end, depth + 1);
            } else if (id == 0x4110) {
                const quint16 count = at(body, quint16());
                for (int i = 0; i < count && body + 2 + (i + 1) * 12 <= end; ++i) {
                    const qsizetype v = body + 2 + i * 12;
                    out.points.append(QVector3D(at(v, float()), at(v + 4, float()), at(v + 8, float())));
                }
            } else if (id == 0x4120) {
                const quint16 count = at(body, quint16());
                const quint32 points = quint32(out.points.size()) - base;
                for (int i = 0; i < count && body + 2 + (i + 1) * 8 <= end; ++i) {
                    const qsizetype f = body + 2 + i * 8;
                    const quint16 a = at(f, quint16()), b = at(f + 2, quint16()), c = at(f + 4, quint16());
                    if (a < points && b < points && c < points)
                        out.triangles << base + a << base + b << base + c;
                }
            }
            pos = end;
        }
    };
    walk(0, data.size(), 0);
    return out;
}

Mesh from3ds(const QByteArray &data, const QVector3D &size) {
    Mesh mesh = parse3ds(data);
    if (mesh.isEmpty())
        return mesh;
    QVector3D lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
    for (const QVector3D &p : std::as_const(mesh.points)) {
        lo = QVector3D(std::min(lo.x(), p.x()), std::min(lo.y(), p.y()), std::min(lo.z(), p.z()));
        hi = QVector3D(std::max(hi.x(), p.x()), std::max(hi.y(), p.y()), std::max(hi.z(), p.z()));
    }
    QList<float> ratios;
    for (int k = 0; k < 3; ++k)
        if (hi[k] - lo[k] > 1e-9f && size[k] > 1e-6f)
            ratios.append(size[k] / (hi[k] - lo[k]));
    std::sort(ratios.begin(), ratios.end());
    // Nothing to go by: millimetres, as most are.
    const float scale = ratios.isEmpty() ? 0.001f : ratios[(ratios.size() - 1) / 2];
    for (QVector3D &p : mesh.points)
        p = QVector3D(p.x(), p.z(), -p.y()) * scale;
    return mesh;
}

Mesh parse(const QByteArray &data) {
    Mesh out;
    if (data.size() < 20 || u32(data, 0) != 0x46546C67 /* "glTF" */)
        return out;
    // Chunks: the JSON, then the binary buffer.
    QByteArray json, bin;
    for (qsizetype at = 12; at + 8 <= data.size();) {
        const quint32 length = u32(data, at), type = u32(data, at + 4);
        if (at + 8 + qsizetype(length) > data.size())
            break;
        if (type == 0x4E4F534A)
            json = data.mid(at + 8, length);
        else if (type == 0x004E4942)
            bin = data.mid(at + 8, length);
        at += 8 + qsizetype(length);
    }
    const QJsonObject doc = QJsonDocument::fromJson(json).object();
    const QJsonArray accessors = doc.value(QStringLiteral("accessors")).toArray();
    const QJsonArray views = doc.value(QStringLiteral("bufferViews")).toArray();
    const QJsonArray meshes = doc.value(QStringLiteral("meshes")).toArray();
    const QJsonArray nodes = doc.value(QStringLiteral("nodes")).toArray();

    // Where an accessor's elements start and how far apart they are.
    auto place = [&](int index, qsizetype elementSize, qsizetype *start, qsizetype *stride, int *count) {
        const QJsonObject a = accessors.at(index).toObject();
        const QJsonObject v = views.at(a.value(QStringLiteral("bufferView")).toInt(-1)).toObject();
        if (v.isEmpty() || v.value(QStringLiteral("buffer")).toInt() != 0)
            return false;
        *start = qsizetype(v.value(QStringLiteral("byteOffset")).toDouble()) + qsizetype(a.value(QStringLiteral("byteOffset")).toDouble());
        *stride = v.contains(QStringLiteral("byteStride")) ? qsizetype(v.value(QStringLiteral("byteStride")).toDouble()) : elementSize;
        *count = a.value(QStringLiteral("count")).toInt();
        return *count > 0 && *start + qsizetype(*count - 1) * *stride + elementSize <= bin.size();
    };

    // Its materials: a colour, and a picture from the buffer or a data: URL.
    const QJsonArray textures = doc.value(QStringLiteral("textures")).toArray();
    const QJsonArray images = doc.value(QStringLiteral("images")).toArray();
    for (const QJsonValue mv : doc.value(QStringLiteral("materials")).toArray()) {
        const QJsonObject pbr = mv.toObject().value(QStringLiteral("pbrMetallicRoughness")).toObject();
        Material material;
        const QJsonArray f = pbr.value(QStringLiteral("baseColorFactor")).toArray();
        if (f.size() >= 3)
            material.color = QColor::fromRgbF(float(f[0].toDouble()), float(f[1].toDouble()), float(f[2].toDouble()));
        if (pbr.contains(QStringLiteral("baseColorTexture"))) {
            const int texture = pbr.value(QStringLiteral("baseColorTexture")).toObject().value(QStringLiteral("index")).toInt(-1);
            const QJsonObject image = images.at(textures.at(texture).toObject().value(QStringLiteral("source")).toInt(-1)).toObject();
            const QString uri = image.value(QStringLiteral("uri")).toString();
            if (uri.startsWith(QLatin1String("data:"))) {
                material.image = QByteArray::fromBase64(uri.mid(uri.indexOf(QLatin1Char(',')) + 1).toLatin1());
            } else if (image.contains(QStringLiteral("bufferView"))) {
                const QJsonObject v = views.at(image.value(QStringLiteral("bufferView")).toInt()).toObject();
                const qsizetype at = qsizetype(v.value(QStringLiteral("byteOffset")).toDouble()), length = qsizetype(v.value(QStringLiteral("byteLength")).toDouble());
                if (v.value(QStringLiteral("buffer")).toInt() == 0 && at >= 0 && length > 0 && at + length <= bin.size())
                    material.image = bin.mid(at, length);
            }
        }
        out.materials << material;
    }
    bool anyUv = false;

    auto addMesh = [&](int meshIndex, const QMatrix4x4 &m) {
        for (const QJsonValue pv : meshes.at(meshIndex).toObject().value(QStringLiteral("primitives")).toArray()) {
            const QJsonObject prim = pv.toObject();
            if (prim.value(QStringLiteral("mode")).toInt(4) != 4)
                continue; // triangles only
            const int positions = prim.value(QStringLiteral("attributes")).toObject().value(QStringLiteral("POSITION")).toInt(-1);
            const QJsonObject pa = accessors.at(positions).toObject();
            if (positions < 0 || pa.value(QStringLiteral("componentType")).toInt() != 5126)
                continue;
            qsizetype start = 0, stride = 0;
            int count = 0;
            if (!place(positions, 12, &start, &stride, &count))
                continue;
            const quint32 base = quint32(out.points.size());
            for (int i = 0; i < count; ++i) {
                float v[3];
                std::memcpy(v, bin.constData() + start + i * stride, 12);
                out.points.append(m.map(QVector3D(v[0], v[1], v[2])));
            }
            // Where each point is on its material's picture.
            const int uv = prim.value(QStringLiteral("attributes")).toObject().value(QStringLiteral("TEXCOORD_0")).toInt(-1);
            qsizetype uvStart = 0, uvStride = 0;
            int uvCount = 0;
            const bool hasUv = uv >= 0 && accessors.at(uv).toObject().value(QStringLiteral("componentType")).toInt() == 5126
                               && place(uv, 8, &uvStart, &uvStride, &uvCount) && uvCount == count;
            out.uvs.resize(base);
            for (int i = 0; i < count; ++i) {
                float t[2] = {0, 0};
                if (hasUv)
                    std::memcpy(t, bin.constData() + uvStart + i * uvStride, 8);
                out.uvs.append(QVector2D(t[0], t[1]));
            }
            anyUv = anyUv || hasUv;
            const int material = prim.value(QStringLiteral("material")).toInt(-1);
            const qsizetype before = out.triangles.size();
            const auto tagged = qScopeGuard([&] {
                for (qsizetype t = before; t + 2 < out.triangles.size(); t += 3)
                    out.materialOf << (material < out.materials.size() ? material : -1);
            });
            if (!prim.contains(QStringLiteral("indices"))) {
                for (int i = 0; i + 2 < count; i += 3)
                    out.triangles << base + quint32(i) << base + quint32(i + 1) << base + quint32(i + 2);
                continue;
            }
            const int indices = prim.value(QStringLiteral("indices")).toInt();
            const int type = accessors.at(indices).toObject().value(QStringLiteral("componentType")).toInt();
            const qsizetype size = type == 5125 ? 4 : type == 5123 ? 2 : type == 5121 ? 1 : 0;
            int n = 0;
            if (size == 0 || !place(indices, size, &start, &stride, &n))
                continue;
            for (int i = 0; i + 2 < n; i += 3)
                for (int k = 0; k < 3; ++k) {
                    const char *at = bin.constData() + start + qsizetype(i + k) * stride;
                    quint32 index = 0;
                    if (size == 4) std::memcpy(&index, at, 4);
                    else if (size == 2) { quint16 s; std::memcpy(&s, at, 2); index = s; }
                    else index = quint8(*at);
                    out.triangles << base + std::min(index, quint32(count - 1));
                }
        }
    };

    // The default scene's nodes and their children, each with its parents' transforms.
    std::function<void(int, const QMatrix4x4 &, int)> walk = [&](int index, const QMatrix4x4 &parent, int depth) {
        const QJsonObject node = nodes.at(index).toObject();
        if (node.isEmpty() || depth > 32)
            return;
        const QMatrix4x4 m = parent * nodeMatrix(node);
        if (node.contains(QStringLiteral("mesh")))
            addMesh(node.value(QStringLiteral("mesh")).toInt(), m);
        for (const QJsonValue c : node.value(QStringLiteral("children")).toArray())
            walk(c.toInt(), m, depth + 1);
    };
    const QJsonArray scenes = doc.value(QStringLiteral("scenes")).toArray();
    const QJsonArray roots = scenes.at(doc.value(QStringLiteral("scene")).toInt(0)).toObject().value(QStringLiteral("nodes")).toArray();
    if (!roots.isEmpty()) {
        for (const QJsonValue r : roots)
            walk(r.toInt(), QMatrix4x4(), 0);
    } else {
        for (int i = 0; i < meshes.size(); ++i)
            addMesh(i, QMatrix4x4());
    }
    if (!anyUv)
        out.uvs.clear();
    if (std::all_of(out.materialOf.cbegin(), out.materialOf.cend(), [](int m) { return m < 0; })) {
        out.materialOf.clear();
        out.materials.clear();
    }
    return out;
}

Mesh simplify(const Mesh &mesh, float cell) {
    if (cell <= 0 || mesh.isEmpty())
        return mesh;
    // Each point's cube on the grid, and each cube's points summed.
    auto cube = [cell](const QVector3D &p) {
        const auto axis = [cell](float v) { return quint64(qint64(std::floor(v / cell)) + (1 << 20)) & 0x1fffff; };
        return axis(p.x()) | axis(p.y()) << 21 | axis(p.z()) << 42;
    };
    QHash<quint64, int> ids;
    QList<QVector3D> sums;
    QList<int> counts;
    QList<int> remap(mesh.points.size());
    for (qsizetype i = 0; i < mesh.points.size(); ++i) {
        const quint64 key = cube(mesh.points[i]);
        auto it = ids.find(key);
        if (it == ids.end()) {
            it = ids.insert(key, int(sums.size()));
            sums.append(QVector3D());
            counts.append(0);
        }
        sums[*it] += mesh.points[i];
        ++counts[*it];
        remap[i] = *it;
    }
    Mesh out;
    out.points.reserve(sums.size());
    for (qsizetype i = 0; i < sums.size(); ++i)
        out.points.append(sums[i] / float(counts[i]));
    QSet<QByteArray> seen;
    for (qsizetype t = 0; t + 2 < mesh.triangles.size(); t += 3) {
        const quint32 a = quint32(remap[mesh.triangles[t]]), b = quint32(remap[mesh.triangles[t + 1]]),
                      c = quint32(remap[mesh.triangles[t + 2]]);
        if (a == b || b == c || a == c)
            continue;
        quint32 key[3] = {a, b, c};
        std::sort(key, key + 3);
        if (!seen.contains(QByteArray(reinterpret_cast<const char *>(key), sizeof key))) {
            seen.insert(QByteArray(reinterpret_cast<const char *>(key), sizeof key));
            out.triangles << a << b << c;
        }
    }
    return out;
}

const Mesh &loadSimplified(const QString &path, float cell) {
    static QHash<QString, Mesh> cache;
    static QMutex mutex;
    const Mesh &full = load(path);
    QMutexLocker lock(&mutex);
    const QString key = path + QLatin1Char('|') + QString::number(cell);
    auto it = cache.find(key);
    if (it == cache.end())
        it = cache.insert(key, simplify(full, cell));
    return *it;
}

const Mesh &load(const QString &path) {
    static QHash<QString, Mesh> cache;
    static QMutex mutex;
    QMutexLocker lock(&mutex);
    auto it = cache.find(path);
    if (it == cache.end()) {
        QFile file(path);
        it = cache.insert(path, file.open(QIODevice::ReadOnly) ? parse(file.readAll()) : Mesh());
    }
    return *it;
}

double unitScale(const Mesh &mesh, const QVector3D &size) {
    if (mesh.points.isEmpty())
        return 1;
    QVector3D lo = mesh.points.first(), hi = lo;
    for (const QVector3D &p : mesh.points) {
        lo = QVector3D(std::min(lo.x(), p.x()), std::min(lo.y(), p.y()), std::min(lo.z(), p.z()));
        hi = QVector3D(std::max(hi.x(), p.x()), std::max(hi.y(), p.y()), std::max(hi.z(), p.z()));
    }
    const QVector3D d = hi - lo;
    const double extent = std::max({d.x(), d.y(), d.z()});
    const double target = std::max({size.x(), size.y(), size.z()});
    if (extent <= 0 || target <= 0)
        return 1;
    // The unit that brings it nearest its size; metres unless another is much nearer.
    double best = 1, off = std::abs(std::log(extent / target));
    for (const double unit : {0.001, 0.01, 0.0254}) {
        const double o = std::abs(std::log(extent * unit / target));
        if (o < off) {
            off = o;
            best = unit;
        }
    }
    // Near enough in some unit: that unit. Else stretched to the size said,
    // which GDTF holds to be the part's (some are drawn in no unit at all, or
    // larger than the fixture: a Zonda 9 FX's disc 685 mm for 410).
    const double near = std::log(1.2);
    if (std::abs(std::log(extent / target)) <= near)
        return 1;
    return off <= near ? best : target / extent;
}

} // namespace Glb
