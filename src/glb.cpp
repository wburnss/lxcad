#include "glb.h"

#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMatrix4x4>
#include <QMutex>
#include <QQuaternion>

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
    return out;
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

} // namespace Glb
