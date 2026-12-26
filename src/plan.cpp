#include "plan.h"
#include "props.h"
#include "sheetimage.h"
#include "linearray.h"
#include "subwoofer.h"
#include "structure.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QFontMetricsF>
#include <QPainter>

#include <QRegularExpression>

#include <limits>

#include <QClipboard>
#include <QColor>
#include <QGuiApplication>
#include <QMimeData>

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineF>
#include <QVector3D>
#include <QSaveFile>
#include <QSet>
#include <QUuid>
#include <QFile>

#include <algorithm>
#include <functional>
#include <array>
#include <cmath>

#include "library.h"
#include "cad.h"
#include "mvr.h"
#include "truss.h"

namespace {
constexpr int kUndoLimit = 200;
// How far from a pipe, in millimetres, a fixture still snaps onto it.
constexpr double kSnap = 600;

QString newUuid() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

double distanceToSegment(const QPointF &p, const QPointF &a, const QPointF &b, QPointF *closest) {
    const QPointF ab = b - a;
    const double len2 = QPointF::dotProduct(ab, ab);
    double t = len2 > 0 ? QPointF::dotProduct(p - a, ab) / len2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    const QPointF c = a + ab * t;
    if (closest)
        *closest = c;
    return QLineF(p, c).length();
}

QPointF rotated(const QPointF &p, const QPointF &around, double degrees) {
    const double r = qDegreesToRadians(degrees);
    const QPointF d = p - around;
    return around + QPointF(d.x() * std::cos(r) - d.y() * std::sin(r), d.x() * std::sin(r) + d.y() * std::cos(r));
}

void putOffsets(QJsonObject &o, const QHash<QString, QPointF> &offsets) {
    QJsonObject all;
    for (auto it = offsets.cbegin(); it != offsets.cend(); ++it)
        if (!it.value().isNull())
            all.insert(it.key(), QJsonArray{it.value().x(), it.value().y()});
    if (!all.isEmpty())
        o.insert(QStringLiteral("viewOffsets"), all);
}

QHash<QString, QPointF> getOffsets(const QJsonObject &o) {
    QHash<QString, QPointF> out;
    const QJsonObject all = o.value(QStringLiteral("viewOffsets")).toObject();
    for (auto it = all.begin(); it != all.end(); ++it) {
        const QJsonArray a = it.value().toArray();
        if (a.size() == 2)
            out.insert(it.key(), QPointF(a[0].toDouble(), a[1].toDouble()));
    }
    return out;
}

void putPoint(QJsonObject &o, const char *key, const QPointF &p) {
    if (!p.isNull())
        o.insert(QLatin1String(key), QJsonArray{p.x(), p.y()});
}

QPointF getPoint(const QJsonObject &o, const char *key) {
    const QJsonArray a = o.value(QLatin1String(key)).toArray();
    return a.size() == 2 ? QPointF(a[0].toDouble(), a[1].toDouble()) : QPointF();
}

QJsonObject pipeJson(const Pipe &p);

QJsonObject pipeToJson(const Pipe &p) {
    QJsonObject o = pipeJson(p);
    if (!p.group.isEmpty())
        o.insert(QStringLiteral("group"), p.group);
    if (p.labelHidden)
        o.insert(QStringLiteral("labelHidden"), true);
    if (!p.color.isEmpty())
        o.insert(QStringLiteral("color"), p.color);
    if (p.ownName)
        o.insert(QStringLiteral("ownName"), true);
    putPoint(o, "labelOffset", p.labelOffset);
    putPoint(o, "sheetLabelOffset", p.sheetLabelOffset);
    putOffsets(o, p.viewOffsets);
    if (p.sheetLabelSize != 1)
        o.insert(QLatin1String("sheetLabelSize"), p.sheetLabelSize);
    if (p.roll != 0)
        o.insert(QStringLiteral("roll"), p.roll);
    if (p.rise != 0)
        o.insert(QStringLiteral("rise"), p.rise);
    if (p.isStand())
        o.insert(QStringLiteral("base"), p.base);
    if (p.kgPerMeter > 0 && p.truss.isEmpty())
        o.insert(QStringLiteral("kgPerMeter"), p.kgPerMeter);
    if (p.hangs)
        o.insert(QStringLiteral("hangs"), true);
    return o;
}

QJsonObject pipeJson(const Pipe &p) {
    return QJsonObject{
        {QStringLiteral("uuid"), p.uuid}, {QStringLiteral("name"), p.name},
        {QStringLiteral("x1"), p.a.x()}, {QStringLiteral("y1"), p.a.y()},
        {QStringLiteral("x2"), p.b.x()}, {QStringLiteral("y2"), p.b.y()},
        {QStringLiteral("height"), p.height}, {QStringLiteral("layer"), p.layer},
        {QStringLiteral("truss"), p.truss},
        {QStringLiteral("corner"), p.corner},
        {QStringLiteral("ways"), p.ways},
        {QStringLiteral("parts"), [&] {
             QJsonArray parts;
             for (double l : p.parts)
                 parts.append(l);
             return parts;
         }()},
    };
}

QJsonObject fixtureJson(const Fixture &f);

QJsonObject fixtureToJson(const Fixture &f) {
    QJsonObject o = fixtureJson(f);
    if (!f.group.isEmpty())
        o.insert(QStringLiteral("group"), f.group);
    putPoint(o, "idOffset", f.idOffset);
    putPoint(o, "patchOffset", f.patchOffset);
    putPoint(o, "sheetIdOffset", f.sheetIdOffset);
    putPoint(o, "sheetPatchOffset", f.sheetPatchOffset);
    putOffsets(o, f.viewOffsets);
    if (f.sheetIdSize != 1)
        o.insert(QLatin1String("sheetIdSize"), f.sheetIdSize);
    if (f.sheetPatchSize != 1)
        o.insert(QLatin1String("sheetPatchSize"), f.sheetPatchSize);
    if (f.tilt != 0)
        o.insert(QStringLiteral("tilt"), f.tilt);
    if (f.roll != 0)
        o.insert(QStringLiteral("roll"), f.roll);
    if (f.standing)
        o.insert(QStringLiteral("standing"), true);
    if (f.fixedAim)
        o.insert(QStringLiteral("fixedAim"), true);
    return o;
}

QJsonObject fixtureJson(const Fixture &f) {
    return QJsonObject{
        {QStringLiteral("uuid"), f.uuid}, {QStringLiteral("type"), f.type},
        {QStringLiteral("mode"), f.mode}, {QStringLiteral("name"), f.name},
        {QStringLiteral("pipe"), f.pipe}, {QStringLiteral("layer"), f.layer}, {QStringLiteral("gel"), f.gel},
        {QStringLiteral("purpose"), f.purpose}, {QStringLiteral("color"), f.color},
        {QStringLiteral("x"), f.pos.x()}, {QStringLiteral("y"), f.pos.y()}, {QStringLiteral("z"), f.z},
        {QStringLiteral("rotation"), f.rotation}, {QStringLiteral("fixtureId"), f.fixtureId},
        {QStringLiteral("unit"), f.unit}, {QStringLiteral("universe"), f.universe},
        {QStringLiteral("address"), f.address},
    };
}

QJsonObject tapeToJson(const Tape &t) {
    QJsonObject o{
        {QStringLiteral("uuid"), t.uuid},
        {QStringLiteral("x1"), t.a.x()}, {QStringLiteral("y1"), t.a.y()},
        {QStringLiteral("x2"), t.b.x()}, {QStringLiteral("y2"), t.b.y()},
        {QStringLiteral("layer"), t.layer}, {QStringLiteral("centered"), t.centered},
    };
    if (!t.group.isEmpty())
        o.insert(QStringLiteral("group"), t.group);
    if (!t.color.isEmpty())
        o.insert(QStringLiteral("color"), t.color);
    if (!t.isTape()) {
        o.insert(QStringLiteral("kind"), t.kind);
        if (t.rotation != 0)
            o.insert(QStringLiteral("rotation"), t.rotation);
        if (t.filled)
            o.insert(QStringLiteral("filled"), true);
        if (t.heightHidden)
            o.insert(QStringLiteral("heightHidden"), true);
        if (t.stage)
            o.insert(QStringLiteral("stage"), true);
        if (!t.role.isEmpty())
            o.insert(QStringLiteral("role"), t.role);
        if (t.flip)
            o.insert(QStringLiteral("flip"), true);
        if (t.isDoor())
            o.insert(QStringLiteral("tall"), t.tall);
        if (t.hasVolume()) {
            o.insert(QStringLiteral("base"), t.base);
            o.insert(QStringLiteral("tall"), t.tall);
        }
        if (!t.view.isEmpty())
            o.insert(QStringLiteral("view"), t.view);
        if (t.isAnnotation() && !t.text.isEmpty())
            o.insert(QStringLiteral("text"), t.text);
        if (t.isAnnotation() && t.textSize != 1)
            o.insert(QStringLiteral("textSize"), t.textSize);
        if (t.isDimension() && t.offset != 0)
            o.insert(QStringLiteral("offset"), t.offset);
        if (t.isBox() && t.points.size() >= 3) {
            QJsonArray points;
            for (const QPointF &p : t.points)
                points << p.x() << p.y();
            o.insert(QStringLiteral("points"), points);
        }
        if (t.isLineArray()) {
            QJsonArray splays;
            for (double a : t.arraySplays)
                splays << a;
            QJsonObject array{{QStringLiteral("model"), t.arrayModel}, {QStringLiteral("count"), t.arrayCount},
                              {QStringLiteral("splays"), splays}, {QStringLiteral("site"), t.arraySite},
                              {QStringLiteral("top"), t.arrayTop}};
            if (t.arrayFrameKg >= 0)
                array.insert(QStringLiteral("frameKg"), t.arrayFrameKg);
            if (t.subCardioid && ArrayModel::find(t.arrayModel)->isSub())
                array.insert(QStringLiteral("cardioid"), true);
            o.insert(QStringLiteral("array"), array);
        }
        if (t.isProp())
            o.insert(QStringLiteral("prop"), t.propModel);
        if (t.isSubBlock())
            o.insert(QStringLiteral("subs"), QJsonObject{{QStringLiteral("model"), t.subModel}, {QStringLiteral("count"), t.subCount},
                                                         {QStringLiteral("stack"), t.subStack}, {QStringLiteral("cardioid"), t.subCardioid}});
    }
    return o;
}

Tape tapeFromJson(const QJsonObject &o) {
    Tape t;
    t.uuid = o.value(QStringLiteral("uuid")).toString(newUuid());
    t.a = QPointF(o.value(QStringLiteral("x1")).toDouble(), o.value(QStringLiteral("y1")).toDouble());
    t.b = QPointF(o.value(QStringLiteral("x2")).toDouble(), o.value(QStringLiteral("y2")).toDouble());
    t.layer = o.value(QStringLiteral("layer")).toString();
    t.centered = o.value(QStringLiteral("centered")).toBool();
    const QString kind = o.value(QStringLiteral("kind")).toString();
    if (Tape::knownKind(kind))
        t.kind = kind;
    t.base = o.value(QStringLiteral("base")).toDouble();
    t.tall = o.value(QStringLiteral("tall")).toDouble(1000);
    t.rotation = o.value(QStringLiteral("rotation")).toDouble();
    t.filled = o.value(QStringLiteral("filled")).toBool();
    if (const QColor c(o.value(QStringLiteral("color")).toString()); c.isValid())
        t.color = c.name();
    t.stage = t.isBox() && o.value(QStringLiteral("stage")).toBool();
    if (const QString role = o.value(QStringLiteral("role")).toString(); t.isBox() && Tape::knownRole(role))
        t.role = role;
    t.flip = (t.isDoor() || t.isBarrier()) && o.value(QStringLiteral("flip")).toBool();
    if (t.isDoor())
        t.tall = o.value(QStringLiteral("tall")).toDouble(2100);
    t.heightHidden = o.value(QStringLiteral("heightHidden")).toBool();
    t.group = o.value(QStringLiteral("group")).toString();
    t.text = o.value(QStringLiteral("text")).toString();
    if (const QString view = o.value(QStringLiteral("view")).toString(); Plan::isElevation(view) && !t.hasVolume())
        t.view = view;
    t.textSize = std::clamp(o.value(QStringLiteral("textSize")).toDouble(1), 0.4, 5.0);
    t.offset = o.value(QStringLiteral("offset")).toDouble();
    if (t.isBox()) {
        const QJsonArray points = o.value(QStringLiteral("points")).toArray();
        for (qsizetype i = 0; i + 1 < points.size(); i += 2)
            t.points.append(QPointF(std::clamp(points[i].toDouble(), -0.5, 0.5), std::clamp(points[i + 1].toDouble(), -0.5, 0.5)));
        if (t.points.size() < 3)
            t.points.clear();
    }
    if (const QJsonObject array = o.value(QStringLiteral("array")).toObject(); t.isBox() && t.role == QLatin1String("array")) {
        if (const ArrayModel *m = ArrayModel::find(array.value(QStringLiteral("model")).toString())) {
            t.arrayModel = m->id;
            t.arrayCount = std::clamp(array.value(QStringLiteral("count")).toInt(1), 1, m->most);
            for (const QJsonValue &v : array.value(QStringLiteral("splays")).toArray())
                if (t.arraySplays.size() + 1 < t.arrayCount)
                    t.arraySplays << v.toDouble();
            while (t.arraySplays.size() + 1 < t.arrayCount)
                t.arraySplays << 0;
            t.arraySite = std::clamp(array.value(QStringLiteral("site")).toDouble(), -30.0, 30.0);
            t.arrayTop = array.value(QStringLiteral("top")).toDouble(t.base + t.tall);
            t.arrayFrameKg = array.value(QStringLiteral("frameKg")).toDouble(-1);
            t.subCardioid = array.value(QStringLiteral("cardioid")).toBool();
        }
    }
    if (t.isBox() && t.role == QLatin1String("prop") && PropModel::find(o.value(QStringLiteral("prop")).toString()))
        t.propModel = o.value(QStringLiteral("prop")).toString();
    if (const QJsonObject subs = o.value(QStringLiteral("subs")).toObject(); t.isBox() && t.role == QLatin1String("sub")) {
        if (const SubModel *m = SubModel::find(subs.value(QStringLiteral("model")).toString())) {
            t.subModel = m->id;
            t.subCount = std::clamp(subs.value(QStringLiteral("count")).toInt(1), 1, 64);
            t.subStack = std::clamp(subs.value(QStringLiteral("stack")).toInt(1), 1, 4);
            t.subCardioid = subs.value(QStringLiteral("cardioid")).toBool();
        }
    }
    return t;
}

Pipe pipeFromJson(const QJsonObject &o) {
    Pipe p;
    p.uuid = o.value(QStringLiteral("uuid")).toString(newUuid());
    p.name = o.value(QStringLiteral("name")).toString();
    p.a = QPointF(o.value(QStringLiteral("x1")).toDouble(), o.value(QStringLiteral("y1")).toDouble());
    p.b = QPointF(o.value(QStringLiteral("x2")).toDouble(), o.value(QStringLiteral("y2")).toDouble());
    p.height = o.value(QStringLiteral("height")).toDouble(6000);
    p.layer = o.value(QStringLiteral("layer")).toString();
    p.group = o.value(QStringLiteral("group")).toString();
    p.labelHidden = o.value(QStringLiteral("labelHidden")).toBool();
    if (const QColor c(o.value(QStringLiteral("color")).toString()); c.isValid())
        p.color = c.name();
    p.ownName = o.value(QStringLiteral("ownName")).toBool();
    p.labelOffset = getPoint(o, "labelOffset");
    p.sheetLabelOffset = getPoint(o, "sheetLabelOffset");
    p.viewOffsets = getOffsets(o);
    p.sheetLabelSize = std::clamp(o.value(QLatin1String("sheetLabelSize")).toDouble(1), 0.4, 5.0);
    p.roll = o.value(QStringLiteral("roll")).toDouble();
    p.rise = o.value(QStringLiteral("rise")).toDouble();
    if (StandBase::find(o.value(QStringLiteral("base")).toString()))
        p.base = o.value(QStringLiteral("base")).toString();
    p.kgPerMeter = std::max(0.0, o.value(QStringLiteral("kgPerMeter")).toDouble());
    p.hangs = o.value(QStringLiteral("hangs")).toBool();
    if (TrussModel::find(o.value(QStringLiteral("truss")).toString())) {
        p.truss = o.value(QStringLiteral("truss")).toString();
        for (const QJsonValue &v : o.value(QStringLiteral("parts")).toArray())
            if (v.toDouble() > 0)
                p.parts.append(v.toDouble());
        p.ways = std::clamp(o.value(QStringLiteral("ways")).toInt(), 0, 4);
        p.corner = p.ways > 0 ? o.value(QStringLiteral("corner")).toDouble(90) : 0;
    }
    return p;
}

Fixture fixtureFromJson(const QJsonObject &o) {
    Fixture f;
    f.uuid = o.value(QStringLiteral("uuid")).toString(newUuid());
    f.type = o.value(QStringLiteral("type")).toString();
    f.mode = o.value(QStringLiteral("mode")).toString();
    f.name = o.value(QStringLiteral("name")).toString();
    f.pipe = o.value(QStringLiteral("pipe")).toString();
    f.layer = o.value(QStringLiteral("layer")).toString();
    f.gel = o.value(QStringLiteral("gel")).toString();
    f.purpose = o.value(QStringLiteral("purpose")).toString();
    if (const QColor c(o.value(QStringLiteral("color")).toString()); c.isValid())
        f.color = c.name();
    f.pos = QPointF(o.value(QStringLiteral("x")).toDouble(), o.value(QStringLiteral("y")).toDouble());
    f.z = o.value(QStringLiteral("z")).toDouble();
    f.rotation = o.value(QStringLiteral("rotation")).toDouble();
    f.fixtureId = o.value(QStringLiteral("fixtureId")).toInt();
    f.unit = o.value(QStringLiteral("unit")).toInt();
    f.universe = o.value(QStringLiteral("universe")).toInt(1);
    f.address = o.value(QStringLiteral("address")).toInt();
    f.group = o.value(QStringLiteral("group")).toString();
    f.idOffset = getPoint(o, "idOffset");
    f.patchOffset = getPoint(o, "patchOffset");
    f.sheetIdOffset = getPoint(o, "sheetIdOffset");
    f.sheetPatchOffset = getPoint(o, "sheetPatchOffset");
    f.viewOffsets = getOffsets(o);
    f.sheetIdSize = std::clamp(o.value(QLatin1String("sheetIdSize")).toDouble(1), 0.4, 5.0);
    f.sheetPatchSize = std::clamp(o.value(QLatin1String("sheetPatchSize")).toDouble(1), 0.4, 5.0);
    f.tilt = o.value(QStringLiteral("tilt")).toDouble();
    f.roll = o.value(QStringLiteral("roll")).toDouble();
    f.standing = o.value(QStringLiteral("standing")).toBool();
    f.fixedAim = o.value(QStringLiteral("fixedAim")).toBool();
    return f;
}
} // namespace

namespace {
double tidyAngle(double degrees) {
    return std::round(degrees * 1000) / 1000;
}
// Standing is the hanging fixture turned over about its front-back axis, so
// its front still faces the audience.
const QQuaternion kStand = QQuaternion::fromAxisAndAngle(0, 1, 0, 180);
} // namespace

QQuaternion Fixture::orientation() const {
    QQuaternion q = QQuaternion::fromAxisAndAngle(0, 0, 1, float(rotation)) * QQuaternion::fromAxisAndAngle(1, 0, 0, float(tilt))
                    * QQuaternion::fromAxisAndAngle(0, 1, 0, float(roll));
    return standing ? q * kStand : q;
}

QQuaternion Fixture::orientationUntilted() const {
    const QQuaternion q = QQuaternion::fromAxisAndAngle(0, 0, 1, float(rotation)) * QQuaternion::fromAxisAndAngle(0, 1, 0, float(roll));
    return standing ? q * kStand : q;
}

Plan::FixturePose Plan::poseOf(const Fixture &f, const GdtfType *type) {
    FixturePose pose;
    if (type && type->tiltJoint > 0) {
        pose.frame = f.orientationUntilted();
        pose.body = type->tiltTurn(f.tilt);
        pose.bodyJoint = type->tiltJoint;
    } else {
        pose.frame = f.orientation();
    }
    return pose;
}

QQuaternion Plan::aimOf(const Fixture &f, const GdtfType *type) {
    if (!type || type->tiltJoint <= 0)
        return f.orientation();
    return f.orientationUntilted() * QQuaternion::fromAxisAndAngle(1, 0, 0, float(f.tilt));
}

// A body on its yoke: back to Rz(rotation) Ry(roll) [stand] Rx(tilt).
void Plan::setAim(Fixture &f, const GdtfType *type, const QQuaternion &aim) {
    if (!type || type->tiltJoint <= 0) {
        f.setOrientation(aim);
        return;
    }
    const QMatrix3x3 m = aim.normalized().toRotationMatrix();
    const double b = std::asin(std::clamp(-double(m(2, 0)), -1.0, 1.0));
    double a, c;
    if (std::abs(std::cos(b)) < 1e-5) {
        c = 0;
        a = std::atan2(-double(m(0, 1)), double(m(1, 1)));
    } else {
        a = std::atan2(double(m(1, 0)), double(m(0, 0)));
        c = std::atan2(double(m(2, 1)), double(m(2, 2)));
    }
    // Standing is half a turn about Y, which the other two angles then make up for.
    const double half = f.standing ? 180 : 0;
    f.rotation = tidyAngle(std::fmod(qRadiansToDegrees(a) + half + 360, 360));
    if (f.rotation >= 360)
        f.rotation = 0;
    f.tilt = tidyAngle(std::remainder(qRadiansToDegrees(c) + half, 360));
    f.roll = tidyAngle(f.standing ? -qRadiansToDegrees(b) : qRadiansToDegrees(b));
}

// Back to rotation · tilt · roll: Rz(a) Rx(b) Ry(c).
void Fixture::setOrientation(const QQuaternion &orientation) {
    const QQuaternion q = (standing ? orientation * kStand.inverted() : orientation).normalized();
    const QMatrix3x3 m = q.toRotationMatrix();
    const double sb = std::clamp(double(m(2, 1)), -1.0, 1.0);
    const double b = std::asin(sb);
    double a, c;
    if (std::abs(std::cos(b)) < 1e-5) {
        c = 0;
        a = std::atan2(double(m(1, 0)), double(m(0, 0)));
    } else {
        c = std::atan2(-double(m(2, 0)), double(m(2, 2)));
        a = std::atan2(-double(m(0, 1)), double(m(1, 1)));
    }
    rotation = tidyAngle(std::fmod(qRadiansToDegrees(a) + 360, 360));
    if (rotation >= 360)
        rotation = 0;
    tilt = tidyAngle(qRadiansToDegrees(b));
    roll = tidyAngle(qRadiansToDegrees(c));
}

double Pipe::length() const {
    return QLineF(a, b).length();
}

QList<QVector3D> Pipe::legEnds3d() const {
    QList<QVector3D> out;
    QVector3D along, across, up;
    frame(&along, &across, &up);
    const QVector3D v = b3() - a3();
    // Each leg turned about the corner's own up, in the corner's plane.
    for (int i = 0; i < std::max(1, ways); ++i)
        out.append(a3() + QQuaternion::fromAxisAndAngle(up, float(corner * i)).rotatedVector(v));
    return out;
}

bool Pipe::mitre(int leg, const QVector3D &n, double halfWidth, double *slope, double *past) const {
    const QList<QVector3D> ends = legEnds3d();
    if (ways != 2 || ends.size() != 2)
        return false;
    const QVector3D d = (ends[leg] - a3()).normalized(), e = (ends[1 - leg] - a3()).normalized();
    const QVector3D m = d - e;
    if (m.length() < 1e-4f)
        return false;
    const double dm = QVector3D::dotProduct(d, m);
    if (dm < 1e-4)
        return false;
    *slope = -double(QVector3D::dotProduct(n, m)) / dm;
    // Never beyond the other leg's far side, at a very sharp corner.
    *past = std::min(std::abs(*slope) * halfWidth, halfWidth * 4);
    return true;
}

QList<QPointF> Pipe::legEnds() const {
    QList<QPointF> out;
    if (isLevel() && std::abs(roll) < 1e-6) {
        // Level and flat: exactly, in doubles.
        const QPointF v = b - a;
        for (int i = 0; i < std::max(1, ways); ++i) {
            const double r = qDegreesToRadians(corner * i);
            out.append(a + QPointF(v.x() * std::cos(r) - v.y() * std::sin(r), v.x() * std::sin(r) + v.y() * std::cos(r)));
        }
        return out;
    }
    for (const QVector3D &e : legEnds3d())
        out.append(QPointF(e.x(), e.y()));
    return out;
}

double Pipe::trueLength() const {
    return std::hypot(QLineF(a, b).length(), rise);
}

const QList<StandBase> &StandBase::all() {
    // ASD's heavy round base for its EX 50 and FX 50 tubes (EML 50N: steel,
    // 500 mm across, 23 kg).
    static const QList<StandBase> bases{
        {QStringLiteral("asd-eml50n"), QStringLiteral("ASD EML 50N"), 500, 15, 23},
    };
    return bases;
}

const StandBase *StandBase::find(const QString &id) {
    for (const StandBase &b : all())
        if (b.id == id)
            return &b;
    return nullptr;
}

double Pipe::halfSection() const {
    const TrussModel *truss = TrussModel::find(this->truss);
    return truss ? truss->height / 2 : 0;
}

namespace {
// The unrolled frame for a direction: across level (left of it), up from both.
void baseFrame(const QVector3D &along, QVector3D *across, QVector3D *up) {
    QVector3D n = QVector3D::crossProduct(QVector3D(0, 0, 1), along);
    if (n.length() < 1e-4f)
        n = QVector3D(0, 1, 0); // standing straight up: across is upstage
    n.normalize();
    *across = n;
    *up = QVector3D::crossProduct(along, n).normalized();
}
} // namespace

void Pipe::frame(QVector3D *along, QVector3D *across, QVector3D *up) const {
    QVector3D d = b3() - a3();
    if (d.length() < 1e-6f)
        d = QVector3D(1, 0, 0);
    d.normalize();
    QVector3D n, u;
    baseFrame(d, &n, &u);
    const double r = qDegreesToRadians(roll);
    const float c = float(std::cos(r)), s = float(std::sin(r));
    *along = d;
    *across = n * c + u * s;
    *up = u * c - n * s;
}

void Pipe::setAcross(const QVector3D &across) {
    QVector3D d = (b3() - a3()).normalized();
    QVector3D n, u;
    baseFrame(d, &n, &u);
    roll = tidyAngle(qRadiansToDegrees(std::atan2(double(QVector3D::dotProduct(across, u)), double(QVector3D::dotProduct(across, n)))));
}

double Plan::Rail::zAt(const QPointF &p) const {
    const QPointF ab = b - a;
    const double len2 = QPointF::dotProduct(ab, ab);
    const double t = len2 > 0 ? std::clamp(QPointF::dotProduct(p - a, ab) / len2, 0.0, 1.0) : 0;
    return z + (zb - z) * t;
}

QSizeF Tape::size() const {
    // The diagonal, turned back square.
    const QPointF d = rotated(b - a, QPointF(), -rotation);
    return QSizeF(std::abs(d.x()), std::abs(d.y()));
}

void Tape::setSize(double width, double height) {
    const QPointF c = (a + b) / 2;
    const QPointF d = rotated(b - a, QPointF(), -rotation);
    const QPointF half(std::copysign(width / 2, d.x() == 0 ? 1.0 : d.x()), std::copysign(height / 2, d.y() == 0 ? 1.0 : d.y()));
    a = c - rotated(half, QPointF(), rotation);
    b = c + rotated(half, QPointF(), rotation);
}

QPolygonF Tape::outline() const {
    if (isDimension()) {
        const QLineF l = dimensionLine();
        return QPolygonF{l.p1(), l.p2()};
    }
    if (!isArea())
        return QPolygonF{a, b};
    const QPointF c = (a + b) / 2;
    const QSizeF s = size();
    QPolygonF out;
    if (isBox() && points.size() >= 3) {
        for (const QPointF &k : points)
            out.append(c + rotated(QPointF(k.x() * s.width(), k.y() * s.height()), QPointF(), rotation));
    } else if (kind != QLatin1String("ellipse")) {
        for (const QPointF &k : {QPointF(-1, -1), QPointF(1, -1), QPointF(1, 1), QPointF(-1, 1)})
            out.append(c + rotated(QPointF(k.x() * s.width() / 2, k.y() * s.height() / 2), QPointF(), rotation));
    } else {
        for (int i = 0; i < 72; ++i) {
            const double t = i * 2 * M_PI / 72;
            out.append(c + rotated(QPointF(std::cos(t) * s.width() / 2, std::sin(t) * s.height() / 2), QPointF(), rotation));
        }
    }
    return out;
}

void Tape::setOutline(const QPolygonF &outline) {
    QPolygonF corners = outline;
    if (corners.size() > 1 && corners.first() == corners.last())
        corners.removeLast();
    const QRectF r = corners.boundingRect();
    a = r.topLeft();
    b = r.bottomRight();
    rotation = 0;
    points.clear();
    const double w = std::max(r.width(), 1e-6), h = std::max(r.height(), 1e-6);
    for (const QPointF &p : std::as_const(corners))
        points.append(QPointF((p.x() - r.center().x()) / w, (p.y() - r.center().y()) / h));
}

void Tape::setOutlineTurned(const QPolygonF &outline, double degrees) {
    QPolygonF local;
    for (const QPointF &p : outline)
        local.append(rotated(p, QPointF(), -degrees));
    if (local.size() > 1 && local.first() == local.last())
        local.removeLast();
    const QRectF r = local.boundingRect();
    rotation = degrees;
    a = rotated(r.topLeft(), QPointF(), degrees);
    b = rotated(r.bottomRight(), QPointF(), degrees);
    points.clear();
    const double w = std::max(r.width(), 1e-6), h = std::max(r.height(), 1e-6);
    bool square = local.size() == 4;
    for (const QPointF &p : std::as_const(local)) {
        const QPointF k((p.x() - r.center().x()) / w, (p.y() - r.center().y()) / h);
        square = square && std::abs(std::abs(k.x()) - 0.5) < 1e-6 && std::abs(std::abs(k.y()) - 0.5) < 1e-6;
        points.append(k);
    }
    if (square)
        points.clear();
}

QLineF Tape::dimensionLine() const {
    const double len = length();
    if (len <= 0)
        return QLineF(a, b);
    const QPointF left(-(b.y() - a.y()) / len, (b.x() - a.x()) / len);
    return QLineF(a + left * offset, b + left * offset);
}

double Tape::length() const {
    return QLineF(a, b).length();
}

double Tape::angle() const {
    const double d = qRadiansToDegrees(std::atan2(b.y() - a.y(), b.x() - a.x()));
    return std::fmod(d + 360, 360);
}

Plan::Plan(Library *library, QObject *parent) : QObject(parent), m_library(library) {
    // Fixture types come and go: the 3D drawings are made again.
    if (m_library) {
        auto forget = [this] {
            m_sketchCache.clear();
            m_sketchScenes.clear();
            m_modelOutlines.clear();
            m_loadsFor = -1; // fixtures' weights may have come or gone
        };
        connect(m_library, &QAbstractItemModel::modelReset, this, forget);
        connect(m_library, &Library::countChanged, this, forget);
    }
    ensureLayers();
    m_saved = QJsonDocument(toJson()).toJson(QJsonDocument::Compact);
    updateRows();
    updateSelectionInfo();
    // A type arriving in the library changes footprints and the patch's conflicts.
    if (m_library)
        connect(m_library, &Library::typeAdded, this, [this] {
            m_modelOutlines.clear();
            m_loadsFor = -1;
            updateRows();
            updateSelectionInfo();
            ++m_revision;
            emit changed();
        });
}

void Plan::fail(const QString &message) {
    emit failed(message);
}

QString Plan::displayName() const {
    if (!m_filePath.isEmpty())
        return QFileInfo(m_filePath).completeBaseName();
    return m_title.isEmpty() ? tr("Untitled plan") : m_title;
}

bool Plan::dirty() const {
    return QJsonDocument(toJson()).toJson(QJsonDocument::Compact) != m_saved;
}

void Plan::setTitle(const QString &title) {
    if (title == m_title)
        return;
    checkpoint();
    m_title = title;
    commit();
    emit filePathChanged();
}

void Plan::setVenue(const QString &venue) {
    if (venue == m_venue)
        return;
    checkpoint();
    m_venue = venue;
    commit();
}

namespace {
const char *const kContactKeys[] = {"firstName", "lastName", "role", "company", "phone", "email", "logo"};
QString *contactField(Plan::Contact &c, const QString &key) {
    if (key == QLatin1String("firstName")) return &c.firstName;
    if (key == QLatin1String("lastName")) return &c.lastName;
    if (key == QLatin1String("role")) return &c.role;
    if (key == QLatin1String("company")) return &c.company;
    if (key == QLatin1String("phone")) return &c.phone;
    if (key == QLatin1String("email")) return &c.email;
    if (key == QLatin1String("logo")) return &c.logo;
    return nullptr;
}
} // namespace

QVariantList Plan::contacts() const {
    QVariantList out;
    for (Contact c : m_contacts) {
        QVariantMap m;
        for (const char *key : kContactKeys)
            m.insert(QLatin1String(key), *contactField(c, QLatin1String(key)));
        out.append(m);
    }
    return out;
}

void Plan::setContactsShown(bool shown) {
    if (shown == m_contactsShown)
        return;
    checkpoint();
    m_contactsShown = shown;
    // Shown with none yet: one to fill in.
    if (shown && m_contacts.isEmpty())
        m_contacts.append(Contact());
    commit();
}

void Plan::setDateShown(bool shown) {
    if (shown == m_dateShown)
        return;
    checkpoint();
    m_dateShown = shown;
    commit();
}

int Plan::addContact() {
    checkpoint();
    m_contacts.append(Contact());
    m_contactsShown = true;
    commit();
    return int(m_contacts.size()) - 1;
}

void Plan::removeContact(int index) {
    if (index < 0 || index >= m_contacts.size())
        return;
    checkpoint();
    m_contacts.removeAt(index);
    commit();
}

void Plan::setContact(int index, const QString &key, const QString &value) {
    if (index < 0 || index >= m_contacts.size())
        return;
    Contact c = m_contacts[index];
    QString *field = contactField(c, key);
    if (!field || *field == value.trimmed())
        return;
    *field = value.trimmed();
    checkpoint();
    m_contacts[index] = c;
    commit();
}

void Plan::setPaper(const QString &paper) {
    const QString p = paper.toUpper() == QLatin1String("A4") ? QStringLiteral("A4") : QStringLiteral("A3");
    if (p == m_paper)
        return;
    checkpoint();
    m_paper = p;
    commit();
}

void Plan::setLoadsInFrench(bool on) {
    if (on == m_loadsInFrench)
        return;
    checkpoint();
    m_loadsInFrench = on;
    commit();
}

void Plan::setSnapshots(const QJsonArray &snapshots) {
    if (snapshots == m_snapshots)
        return;
    checkpoint();
    m_snapshots = snapshots;
    commit();
}

void Plan::setSketchMono(bool on) {
    if (on == m_sketchMono)
        return;
    checkpoint();
    m_sketchMono = on;
    commit();
}

void Plan::setSketchDetail(int detail) {
    detail = std::clamp(detail, 0, 3);
    if (detail == m_sketchDetail)
        return;
    checkpoint();
    m_sketchDetail = detail;
    commit();
}

void Plan::setBlockOnPlan(bool on, const QString &view) {
    if (!isDrawingPage(view))
        return;
    if (on == m_blockPlaces.contains(view))
        return;
    checkpoint();
    if (on)
        m_blockPlaces.insert(view, QPointF(1, 1));
    else
        m_blockPlaces.remove(view);
    commit();
}

namespace {
QJsonValue blockJson(const QHash<QString, QPointF> &places, const QString &view) {
    if (!places.contains(view))
        return {};
    const QPointF p = places.value(view);
    return QJsonArray{p.x(), p.y()};
}

QJsonValue sketchJson(const Plan::SketchView &v) {
    return v.look.isNull() ? QJsonValue() : QJsonValue(QJsonArray{v.eye.x(), v.eye.y(), v.eye.z(), v.look.x(), v.look.y(), v.look.z()});
}

QJsonValue rectJson(const QRectF &r) {
    return QJsonArray{r.x(), r.y(), r.width(), r.height()};
}

const QStringList &sheetKinds() {
    static const QStringList kinds{QStringLiteral("top"), QStringLiteral("flat"), QStringLiteral("front"), QStringLiteral("side"), QStringLiteral("3d"),
                                   QStringLiteral("shot"), QStringLiteral("report"), QStringLiteral("positions"),
                                   QStringLiteral("loads")};
    return kinds;
}
} // namespace

const QSet<QString> &defaultSheetLabels() {
    static const QSet<QString> labels{QStringLiteral("top:id"), QStringLiteral("top:patch"), QStringLiteral("front:id"),
                                      QStringLiteral("side:id")};
    return labels;
}

const QStringList &reportKeys() {
    static const QStringList keys{QStringLiteral("id"),     QStringLiteral("type"),    QStringLiteral("mode"),
                                  QStringLiteral("channels"), QStringLiteral("patch"), QStringLiteral("x"),
                                  QStringLiteral("y"),      QStringLiteral("z"),       QStringLiteral("layer"),
                                  QStringLiteral("pipe"),   QStringLiteral("group"),   QStringLiteral("gel"),
                                  QStringLiteral("purpose"),
                                  QStringLiteral("power"),  QStringLiteral("weight")};
    return keys;
}

const QStringList &defaultReportColumns() {
    static const QStringList keys = reportKeys().mid(0, 8);
    return keys;
}

bool Plan::sheetLabelShown(const QString &view, const QString &what) const {
    return m_sheetLabels.contains(view + QLatin1Char(':') + what);
}

void Plan::setSheetLabelShown(const QString &view, const QString &what, bool on) {
    if (sheetLabelShown(view, what) == on)
        return;
    checkpoint();
    const QString key = view + QLatin1Char(':') + what;
    if (on)
        m_sheetLabels.insert(key);
    else
        m_sheetLabels.remove(key);
    commit();
}

void Plan::setReportColumn(const QString &key, bool on) {
    if (!reportKeys().contains(key) || m_reportColumns.contains(key) == on || (!on && m_reportColumns.size() == 1))
        return;
    checkpoint();
    if (!on) {
        m_reportColumns.removeAll(key);
    } else {
        // After the nearest one before it in the list of them all that is shown.
        int at = 0;
        const qsizetype own = reportKeys().indexOf(key);
        for (qsizetype i = own - 1; i >= 0; --i)
            if (const qsizetype j = m_reportColumns.indexOf(reportKeys()[i]); j >= 0) {
                at = int(j) + 1;
                break;
            }
        m_reportColumns.insert(at, key);
    }
    commit();
}

void Plan::moveReportColumn(const QString &key, int slot) {
    const int from = int(m_reportColumns.indexOf(key));
    slot = std::clamp(slot, 0, int(m_reportColumns.size()));
    const int to = slot > from ? slot - 1 : slot;
    if (from < 0 || to == from)
        return;
    checkpoint();
    m_reportColumns.move(from, to);
    commit();
}

void Plan::setSheetPage(const QString &kind, bool on) {
    if (!sheetKinds().contains(kind) || m_sheetPages.contains(kind) == on)
        return;
    // The last kind stays: a PDF has a page.
    if (!on && m_sheetPages.size() == m_sheetPages.count(kind))
        return;
    checkpoint();
    if (on)
        insertSheetKind(kind);
    else
        m_sheetPages.removeAll(kind);
    commit();
}

void Plan::insertSheetKind(const QString &kind) {
    // After the nearest one before it, in the order of them all, that is there.
    int at = 0;
    for (qsizetype i = sheetKinds().indexOf(kind) - 1; i >= 0; --i)
        if (const qsizetype j = m_sheetPages.lastIndexOf(sheetKinds()[i]); j >= 0) {
            at = int(j) + 1;
            break;
        }
    m_sheetPages.insert(at, kind);
    fitSketchPages();
}

void Plan::fitSketchPages() {
    // Each "3d" is one 3D view, in their order: one for each, those missing
    // after the last, when the 3D views are in at all. Any other kind once.
    // A "shot" for each shot, always: the missing ones after the last, or
    // before the reports when none is in yet.
    const int views = int(m_sketchViews.size()), shots = int(m_shots.size());
    int seen = 0, last = -1, seenShots = 0;
    QStringList pages;
    for (const QString &k : std::as_const(m_sheetPages)) {
        const bool sketch = k == QLatin1String("3d"), shot = k == QLatin1String("shot");
        if ((!sheetKinds().contains(k) && !isPageCopy(k)) || (sketch ? seen >= views : shot ? seenShots >= shots : pages.contains(k)))
            continue;
        pages.append(k);
        if (sketch) {
            ++seen;
            last = int(pages.size()) - 1;
        }
        if (shot)
            ++seenShots;
    }
    for (; seen > 0 && seen < views; ++seen)
        pages.insert(++last, QStringLiteral("3d"));
    if (seenShots < shots) {
        int at = int(pages.lastIndexOf(QStringLiteral("shot")));
        if (at < 0) {
            at = int(pages.size()) - 1;
            for (int i = 0; i < pages.size(); ++i)
                if (pages[i] == QLatin1String("report") || pages[i] == QLatin1String("positions") || pages[i] == QLatin1String("loads")) {
                    at = i - 1;
                    break;
                }
        }
        for (; seenShots < shots; ++seenShots)
            pages.insert(++at, QStringLiteral("shot"));
    }
    m_sheetPages = pages;
}

QList<int> Plan::sheetPageUnits() const {
    QList<int> out;
    for (int u = 0; u < m_sheetPages.size(); ++u) {
        const QString &kind = m_sheetPages[u];
        const int n = kind == QLatin1String("report") ? reportPageCount()
                      : kind == QLatin1String("positions") ? positionReportPageCount()
                      : kind == QLatin1String("loads") ? (loadSheetCount() == 0 ? 1 : loadSheetCount() * 2 * (loadsFrenchCopies() ? 2 : 1))
                      // Laid flat: only when something is tilted.
                      : kind == QLatin1String("flat") ? (hasTilted() ? 1 : 0) : 1;
        for (int i = 0; i < n; ++i)
            out.append(u);
    }
    return out;
}

QString Plan::sheetPartOf(const QString &kind) {
    return kind == QLatin1String("flat") || kind == QLatin1String("positions") || kind == QLatin1String("loads")
               ? QStringLiteral("structure")
               : QStringLiteral("lighting");
}

QStringList Plan::sheetPageList(const QString &part) const {
    const QStringList all = sheetPageList();
    if (part.isEmpty())
        return all;
    QStringList out;
    for (const QString &k : all)
        if (sheetPartOf(k) == part)
            out.append(k);
    if (!out.isEmpty())
        return out;
    if (part == QLatin1String("structure")) {
        if (hasTilted())
            out.append(QStringLiteral("flat"));
        for (int i = 0; i < positionReportPageCount(); ++i)
            out.append(QStringLiteral("positions"));
        for (int i = 0; i < loadSheetCount() * 2 * (loadsFrenchCopies() ? 2 : 1); ++i)
            out.append(QStringLiteral("loads"));
    } else {
        out.append(QStringLiteral("top"));
        for (int i = 0; i < reportPageCount(); ++i)
            out.append(QStringLiteral("report"));
    }
    if (out.isEmpty())
        out.append(part == QLatin1String("structure") ? QStringLiteral("loads") : QStringLiteral("top"));
    return out;
}

QStringList Plan::sheetPageList() const {
    QStringList out;
    for (const int u : sheetPageUnits())
        out.append(m_sheetPages[u]);
    // Only the report, and no fixture in it: the plan, so there is a page.
    if (out.isEmpty())
        out.append(QStringLiteral("top"));
    return out;
}

void Plan::moveSheetPage(int from, int onto) {
    const QList<int> units = sheetPageUnits();
    if (from < 0 || from >= units.size() || units.isEmpty())
        return;
    // It takes the place of the page it is dropped on (a report's, the whole
    // report's): after it going on, before it going back; past the last, last.
    const int u = units[from];
    const int target = units[std::clamp(onto, 0, int(units.size()) - 1)];
    if (target == u)
        return;
    const int slot = target > u ? target + 1 : target;
    checkpoint();
    const QString kind = m_sheetPages[u];
    const int was = int(m_sheetPages.mid(0, u).count(kind));
    const int at = slot > u ? slot - 1 : slot;
    m_sheetPages.move(u, at);
    // The 3D views and the shots go in the order of their pages.
    if (kind == QLatin1String("3d"))
        m_sketchViews.move(was, int(m_sheetPages.mid(0, at).count(kind)));
    else if (kind == QLatin1String("shot"))
        m_shots.move(was, int(m_sheetPages.mid(0, at).count(kind)));
    commit();
}

void Plan::removeSheetPage(int page) {
    const QList<int> units = sheetPageUnits();
    if (page < 0 || page >= units.size() || m_sheetPages.size() <= 1)
        return;
    checkpoint();
    const int u = units[page];
    // A 3D view goes with its page, the last one staying for when they are back.
    if (m_sheetPages[u] == QLatin1String("3d") && m_sketchViews.size() > 1)
        m_sketchViews.removeAt(m_sheetPages.mid(0, u).count(QStringLiteral("3d")));
    // A shot goes with its page (its picture stays for undo).
    if (m_sheetPages[u] == QLatin1String("shot"))
        m_shots.removeAt(m_sheetPages.mid(0, u).count(QStringLiteral("shot")));
    // A copy of a drawing goes with all it was set to.
    if (isPageCopy(m_sheetPages[u]))
        forgetPage(m_sheetPages[u]);
    m_sheetPages.removeAt(u);
    commit();
}

void Plan::paintSheetPage(QPainter &painter, const QRectF &page, double dpmm, const QString &kind, int report) const {
    if (kind == QLatin1String("3d"))
        paintSketchPage(painter, page, dpmm, report);
    else if (kind == QLatin1String("shot"))
        paintShotPage(painter, page, dpmm, report);
    else if (kind == QLatin1String("report"))
        paintReport(painter, page, dpmm, report);
    else if (kind == QLatin1String("positions"))
        paintPositionReport(painter, page, dpmm, report);
    else if (kind == QLatin1String("loads"))
        paintLoadSheet(painter, page, dpmm, report);
    else if (kind == QLatin1String("flat"))
        laidFlat().paintSheet(painter, page, dpmm, nullptr, QStringLiteral("top"));
    else
        paintSheet(painter, page, dpmm, nullptr, kind);
    paintPageImages(painter, page, dpmm, kind, report);
}

void Plan::beginBlockMove() {
    checkpoint();
}

void Plan::moveBlock(const QPointF &place, const QString &view) {
    const QPointF p(std::clamp(place.x(), 0.0, 1.0), std::clamp(place.y(), 0.0, 1.0));
    if (!m_blockPlaces.contains(view) || p == m_blockPlaces.value(view))
        return;
    m_blockPlaces.insert(view, p);
    commit();
}

void Plan::resizeBlock(double size, const QString &view) {
    if (!isDrawingPage(view))
        return;
    // Snapped to its usual size near it, and to hundredths.
    size = std::clamp(std::round(size * 100) / 100, kMinBlockSize, kMaxBlockSize);
    if (std::abs(size - 1) < 0.03)
        size = 1;
    if (size == blockSize(view))
        return;
    if (size == 1)
        m_blockSizes.remove(view);
    else
        m_blockSizes.insert(view, size);
    commit();
}

void Plan::resizeBlockWidth(double width, const QString &view) {
    if (!isDrawingPage(view))
        return;
    width = std::clamp(std::round(width * 100) / 100, 0.5, 2.5);
    if (std::abs(width - 1) < 0.03)
        width = 1;
    if (width == blockWidth(view))
        return;
    if (width == 1)
        m_blockWidths.remove(view);
    else
        m_blockWidths.insert(view, width);
    commit();
}

void Plan::resizeBlockHeight(double heightMm, const QString &view) {
    if (!isDrawingPage(view))
        return;
    heightMm = heightMm <= 0 ? 0 : std::max(20.0, std::round(heightMm));
    if (heightMm == blockHeight(view))
        return;
    if (heightMm == 0)
        m_blockHeights.remove(view);
    else
        m_blockHeights.insert(view, heightMm);
    commit();
}

void Plan::resetBlockSize(const QString &view) {
    beginBlockMove();
    resizeBlock(1, view);
    resizeBlockWidth(1, view);
    resizeBlockHeight(0, view);
    endBlockMove();
}

void Plan::setBlockSize(double size, const QString &view) {
    beginBlockMove();
    resizeBlock(size, view);
    endBlockMove();
}

void Plan::endBlockMove() {
    if (!m_undo.isEmpty() && QJsonDocument(toJson()).toJson(QJsonDocument::Compact) == m_undo.last())
        m_undo.removeLast();
    commit();
}

void Plan::setSketchCamera(const QVector3D &eye, const QVector3D &look, int sketch) {
    const QVector3D l = look.length() > 1e-6f ? look.normalized() : QVector3D();
    if (sketch < 0 || sketch >= m_sketchViews.size())
        return;
    const SketchView v{l.isNull() ? QVector3D() : eye, l, m_sketchViews[sketch].portrait};
    if (v.eye == m_sketchViews[sketch].eye && v.look == m_sketchViews[sketch].look)
        return;
    checkpoint();
    m_sketchViews[sketch] = v;
    commit();
}

int Plan::addSketchView(const QVector3D &eye, const QVector3D &look) {
    checkpoint();
    const QVector3D l = look.length() > 1e-6f ? look.normalized() : QVector3D();
    m_sketchViews.append({l.isNull() ? QVector3D() : eye, l});
    // Its page after the other 3D ones; the 3D views in the PDF again if they were not.
    if (m_sheetPages.contains(QStringLiteral("3d")))
        fitSketchPages();
    else
        insertSheetKind(QStringLiteral("3d"));
    commit();
    return int(m_sketchViews.size()) - 1;
}

int Plan::addShot(const QImage &image, const QString &style, double strength, const QVector3D &eye, const QVector3D &look) {
    if (image.isNull())
        return -1;
    // A sketch's flat colors keep best as PNG; a lit view is a photograph.
    const bool sketch = style == QLatin1String("sketch");
    // A4 at 300 dpi at most (a screen scaled up renders it bigger).
    QImage fitted = image.width() > 3508 ? image.scaledToWidth(3508, Qt::SmoothTransformation) : image;
    fitted.setDevicePixelRatio(1); // its pixels are the page's, not a screen's
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    fitted.convertToFormat(QImage::Format_RGB32).save(&buffer, sketch ? "PNG" : "JPG", sketch ? -1 : 90);
    const QString id = QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex().left(16));
    m_shotData.insert(id, data);
    checkpoint();
    m_shots.append({id, sketch ? QStringLiteral("sketch") : QStringLiteral("normal"), std::clamp(strength, 0.5, 4.0), eye, look});
    fitSketchPages();
    commit();
    return int(m_shots.size()) - 1;
}

QImage Plan::shotImage(int shot) const {
    const QString id = m_shots.value(shot).id;
    if (id.isEmpty())
        return {};
    auto it = m_shotImages.find(id);
    if (it == m_shotImages.end())
        it = m_shotImages.insert(id, QImage::fromData(m_shotData.value(id)));
    return *it;
}

void Plan::paintShotPage(QPainter &painter, const QRectF &page, double dpmm, int shot) const {
    painter.save();
    const QImage image = shotImage(shot);
    if (!image.isNull()) {
        // Taken at the page's shape: it fills it, cut to it where the paper differs.
        const QSizeF fit = QSizeF(image.size()).scaled(page.size(), Qt::KeepAspectRatioByExpanding);
        painter.setClipRect(page);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(QRectF(page.center() - QPointF(fit.width() / 2, fit.height() / 2), fit), image);
        painter.setClipping(false);
    }
    painter.setPen(QPen(Qt::black, 0.35 * dpmm));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(page);
    // The title in the bottom right corner, on a white card over the picture.
    QFont font = painter.font();
    font.setPixelSize(int(5 * dpmm));
    font.setBold(true);
    const QString title = m_title.isEmpty() ? displayName() : m_title;
    // The venue under the title, if any: the picture says it is 3D.
    const QString caption = m_venue;
    QFont small = font;
    small.setPixelSize(int(3.2 * dpmm));
    small.setBold(false);
    const double width = std::max(QFontMetricsF(font).horizontalAdvance(title), QFontMetricsF(small).horizontalAdvance(caption));
    const QRectF corner = page.adjusted(5 * dpmm, 5 * dpmm, -5 * dpmm, -5 * dpmm);
    // Round the two lines, 2.5 mm clear of them.
    const double lines = caption.isEmpty() ? 7.5 : 13;
    const QRectF card(corner.right() - width - 2.5 * dpmm, corner.bottom() - lines * dpmm, width + 5 * dpmm, (lines + 2.5) * dpmm);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(255, 255, 255, 235));
    painter.drawRoundedRect(card, 1.5 * dpmm, 1.5 * dpmm);
    painter.setFont(font);
    painter.setPen(Qt::black);
    painter.drawText(corner, Qt::AlignRight | Qt::AlignBottom, title);
    painter.setFont(small);
    painter.setPen(Qt::darkGray);
    painter.drawText(corner.adjusted(0, 0, 0, -6.5 * dpmm), Qt::AlignRight | Qt::AlignBottom, caption);
    painter.restore();
}

QJsonObject Plan::toFile() const {
    QJsonObject json = toJson();
    QJsonObject pictures;
    for (const Shot &s : m_shots)
        if (m_shotData.contains(s.id))
            pictures.insert(s.id, QString::fromLatin1(m_shotData.value(s.id).toBase64()));
    if (!pictures.isEmpty())
        json.insert(QStringLiteral("shotImages"), pictures);
    QJsonObject drawings;
    for (const Underlay &u : m_underlays)
        if (m_underlayData.contains(u.data))
            drawings.insert(u.data, QString::fromLatin1(m_underlayData.value(u.data).toBase64()));
    if (!drawings.isEmpty())
        json.insert(QStringLiteral("underlayData"), drawings);
    // The imported models its props are, each once.
    QJsonObject models;
    for (const Tape &t : m_tapes)
        if (t.isProp() && Props::isImported(t.propModel) && !models.contains(t.propModel))
            models.insert(t.propModel, QJsonObject{{QStringLiteral("name"), Props::name(t.propModel)},
                                                   {QStringLiteral("data"), QString::fromLatin1(Props::importedData(t.propModel).toBase64())}});
    if (!models.isEmpty())
        json.insert(QStringLiteral("propMeshes"), models);
    return json;
}

void Plan::removeSketchView(int sketch) {
    if (m_sketchViews.size() <= 1 || sketch < 0 || sketch >= m_sketchViews.size())
        return;
    checkpoint();
    m_sketchViews.removeAt(sketch);
    // Its page with it.
    int seen = 0;
    for (int i = 0; i < m_sheetPages.size(); ++i)
        if (m_sheetPages[i] == QLatin1String("3d") && seen++ == sketch) {
            m_sheetPages.removeAt(i);
            break;
        }
    commit();
}

void Plan::setSheetArea(double x1, double y1, double x2, double y2, const QString &view) {
    if (!isDrawingPage(view))
        return;
    QRectF area = QRectF(QPointF(x1, y1), QPointF(x2, y2)).normalized();
    // Too small to mean anything: the whole view again.
    if (area.width() < 200 && area.height() < 200)
        area = QRectF();
    if (area == m_sheetAreas.value(view) && !m_sheetOffsets.contains(view))
        return;
    checkpoint();
    m_sheetOffsets.remove(view);
    if (area.isValid())
        m_sheetAreas.insert(view, area);
    else
        m_sheetAreas.remove(view);
    commit();
}

void Plan::moveSheetBy(const QPointF &by, const QString &view) {
    if (!isDrawingPage(view) || by.isNull())
        return;
    const QPointF offset = m_sheetOffsets.value(view) + by;
    if (offset.manhattanLength() < 1e-6)
        m_sheetOffsets.remove(view);
    else
        m_sheetOffsets.insert(view, offset);
    commit();
}

void Plan::setFreeScale(bool on, const QString &view) {
    if (!isDrawingPage(view))
        return;
    if (on == m_freeScales.contains(view))
        return;
    checkpoint();
    if (on)
        m_freeScales.insert(view);
    else
        m_freeScales.remove(view);
    commit();
}

void Plan::setOrigin(double x, double y) {
    const QPointF d(-x, -y);
    if (d.manhattanLength() < 0.5)
        return;
    checkpoint();
    for (Fixture &f : m_fixtures)
        f.pos += d;
    for (Pipe &p : m_pipes) {
        p.a += d;
        p.b += d;
    }
    for (Tape &t : m_tapes) {
        // One drawn in an elevation goes across with what it shows.
        const QPointF by = t.onPlan() ? d : QPointF(project(t.view, QVector3D(float(d.x()), float(d.y()), 0)).x(), 0);
        t.a += by;
        t.b += by;
    }
    for (Underlay &u : m_underlays)
        u.offset += d;
    // The hoists' points in the ceiling stay over them.
    for (Hoist &h : m_hoists)
        h.anchor += QVector3D(float(d.x()), float(d.y()), 0);
    // The areas printed move with it: across on an elevation, up never.
    for (auto it = m_sheetAreas.begin(); it != m_sheetAreas.end(); ++it)
        it.value().translate(pageView(it.key()) == QLatin1String("top") ? d
                             : pageView(it.key()) == QLatin1String("front") ? QPointF(d.x(), 0)
                                                                  : QPointF(d.y(), 0));
    for (SketchView &v : m_sketchViews)
        if (!v.look.isNull())
            v.eye += QVector3D(float(d.x()), float(d.y()), 0);
    commit();
}

QStringList Plan::legendKeys() const {
    QStringList keys;
    for (const Fixture &f : m_fixtures) {
        if (!isVisible(f))
            continue;
        const QString key = f.type + QLatin1Char('\n') + f.mode + QLatin1Char('\n') + colorOf(f);
        if (!keys.contains(key))
            keys.append(key);
    }
    std::sort(keys.begin(), keys.end());
    // Those put in order first, as they were put; the others after, as they come.
    std::stable_sort(keys.begin(), keys.end(), [this](const QString &a, const QString &b) {
        const qsizetype ia = m_legendOrder.indexOf(a), ib = m_legendOrder.indexOf(b);
        return (ia < 0 ? INT_MAX : ia) < (ib < 0 ? INT_MAX : ib);
    });
    return keys;
}

QVariantMap Plan::legendText(const QString &key) const {
    const QStringList parts = key.split(QLatin1Char('\n'));
    const QString type = parts.value(0), mode = parts.value(1);
    QVariantMap out = m_legendTexts.value(type);
    const GdtfType *t = m_library ? m_library->visual(type) : nullptr;
    out.insert(QStringLiteral("ownName"), t ? t->label() : typeLabel(type));
    out.insert(QStringLiteral("ownMode"), mode);
    int footprint = 0;
    for (const Fixture &f : m_fixtures)
        if (f.type == type && f.mode == mode) {
            footprint = this->footprint(f);
            break;
        }
    out.insert(QStringLiteral("ownChannels"), QString::number(footprint));
    out.insert(QStringLiteral("ownBeam"), t ? t->beamText() : QString());
    return out;
}

void Plan::setLegendText(const QString &key, const QVariantMap &fields) {
    const QString type = key.section(QLatin1Char('\n'), 0, 0);
    if (type.isEmpty())
        return;
    QVariantMap now = m_legendTexts.value(type);
    for (const char *field : {"name", "mode", "channels", "beam", "note"}) {
        if (!fields.contains(QLatin1String(field)))
            continue;
        const QString value = fields.value(QLatin1String(field)).toString().trimmed();
        if (value.isEmpty())
            now.remove(QLatin1String(field));
        else
            now.insert(QLatin1String(field), value);
    }
    if (now == m_legendTexts.value(type))
        return;
    checkpoint();
    if (now.isEmpty())
        m_legendTexts.remove(type);
    else
        m_legendTexts.insert(type, now);
    commit();
}

void Plan::resetLegendText(const QString &key) {
    const QString type = key.section(QLatin1Char('\n'), 0, 0);
    if (!m_legendTexts.contains(type))
        return;
    checkpoint();
    m_legendTexts.remove(type);
    commit();
}

void Plan::turnLegendSymbol(const QString &key, double degrees) {
    const QString type = key.section(QLatin1Char('\n'), 0, 0);
    if (type.isEmpty() || degrees == 0)
        return;
    // Kept between 0 and 360, in whole degrees.
    double turned = std::fmod(std::round(legendRotation(key) + degrees), 360.0);
    if (turned < 0)
        turned += 360;
    checkpoint();
    if (turned == 0)
        m_legendRotations.remove(type);
    else
        m_legendRotations.insert(type, turned);
    commit();
}

void Plan::resetLegendRotation(const QString &key) {
    const QString type = key.section(QLatin1Char('\n'), 0, 0);
    if (!m_legendRotations.contains(type))
        return;
    checkpoint();
    m_legendRotations.remove(type);
    commit();
}

QString Plan::addSheetNote(const QString &page, double x, double y, double tipX, double tipY, const QString &text) {
    if (!isDrawingPage(page))
        return {};
    SheetNote n{newUuid(), page, QPointF(x, y), QPointF(tipX, tipY), text.trimmed()};
    checkpoint();
    m_sheetNotes.append(n);
    commit();
    return n.id;
}

QVariantMap Plan::sheetNote(const QString &id) const {
    for (const SheetNote &n : m_sheetNotes)
        if (n.id == id)
            return {{QStringLiteral("id"), n.id}, {QStringLiteral("page"), n.page}, {QStringLiteral("text"), n.text},
                    {QStringLiteral("size"), n.size}, {QStringLiteral("at"), n.at}, {QStringLiteral("tip"), n.tip}};
    return {};
}

void Plan::setSheetNoteText(const QString &id, const QString &text) {
    for (SheetNote &n : m_sheetNotes)
        if (n.id == id && n.text != text.trimmed()) {
            checkpoint();
            n.text = text.trimmed();
            commit();
            return;
        }
}

void Plan::scaleSheetNote(const QString &id, double factor) {
    for (SheetNote &n : m_sheetNotes)
        if (n.id == id) {
            const double size = factor <= 0 ? 1 : std::clamp(n.size * factor, 0.4, 5.0);
            if (size == n.size)
                return;
            checkpoint();
            n.size = size;
            commit();
            return;
        }
}

void Plan::removeSheetNote(const QString &id) {
    for (qsizetype i = 0; i < m_sheetNotes.size(); ++i)
        if (m_sheetNotes[i].id == id) {
            checkpoint();
            m_sheetNotes.removeAt(i);
            commit();
            return;
        }
}

void Plan::moveSheetNote(const QString &id, const QString &part, double x, double y) {
    for (SheetNote &n : m_sheetNotes)
        if (n.id == id) {
            // An arrow pointing at its own text stays so: the note moves whole.
            const bool bare = QLineF(n.at, n.tip).length() < 1e-6;
            QPointF &p = part == QLatin1String("tip") ? n.tip : n.at;
            if (p == QPointF(x, y))
                return;
            p = QPointF(x, y);
            if (bare && part != QLatin1String("tip"))
                n.tip = n.at;
            commit();
            return;
        }
}

QString Plan::addPageImage(const QString &page, int index, const QString &data, double x, double y, double width) {
    const QSizeF own = SheetImage::size(data);
    if (page.isEmpty() || own.isEmpty())
        return {};
    // Its printed area: the paper less its 10 mm margins (as SheetView and the PDF leave them).
    const QSizeF paper = pageSize(page, index) - QSizeF(20, 20);
    if (width <= 0)
        width = std::min(60.0, paper.width() / 3);
    // Not taller than half the page either.
    width = std::min(width, paper.height() / 2 * own.width() / own.height());
    const double height = width * own.height() / own.width();
    PageImage image{newUuid(), page, std::max(0, index), QRectF(x - width / 2, y - height / 2, width, height), data};
    checkpoint();
    m_pageImages.append(image);
    commit();
    return image.id;
}

QVariantMap Plan::pageImage(const QString &id) const {
    for (const PageImage &image : m_pageImages)
        if (image.id == id)
            return {{QStringLiteral("id"), image.id}, {QStringLiteral("page"), image.page}, {QStringLiteral("index"), image.index},
                    {QStringLiteral("rect"), image.rect}};
    return {};
}

void Plan::movePageImage(const QString &id, double x, double y) {
    for (PageImage &image : m_pageImages)
        if (image.id == id) {
            if (image.rect.topLeft() == QPointF(x, y))
                return;
            image.rect.moveTopLeft(QPointF(x, y));
            commit();
            return;
        }
}

void Plan::resizePageImage(const QString &id, double width) {
    for (PageImage &image : m_pageImages)
        if (image.id == id) {
            width = std::clamp(width, 3.0, 1200.0);
            if (width == image.rect.width())
                return;
            image.rect.setSize(QSizeF(width, width * image.rect.height() / image.rect.width()));
            commit();
            return;
        }
}

void Plan::removePageImage(const QString &id) {
    for (qsizetype i = 0; i < m_pageImages.size(); ++i)
        if (m_pageImages[i].id == id) {
            checkpoint();
            m_pageImages.removeAt(i);
            commit();
            return;
        }
}

void Plan::stackPageImage(const QString &id, bool front) {
    for (qsizetype i = 0; i < m_pageImages.size(); ++i)
        if (m_pageImages[i].id == id) {
            checkpoint();
            const PageImage image = m_pageImages.takeAt(i);
            if (front)
                m_pageImages.append(image);
            else
                m_pageImages.prepend(image);
            commit();
            return;
        }
}

void Plan::paintPageImages(QPainter &painter, const QRectF &page, double dpmm, const QString &kind, int index) const {
    for (const PageImage &image : m_pageImages)
        if (image.page == kind && image.index == index)
            SheetImage::paint(painter, image.data,
                              QRectF(page.topLeft() + image.rect.topLeft() * dpmm, image.rect.size() * dpmm));
}

void Plan::moveLegendEntry(const QString &key, int delta) {
    QStringList keys = legendKeys();
    const qsizetype i = keys.indexOf(key), j = i + delta;
    if (i < 0 || j < 0 || j >= keys.size())
        return;
    keys.swapItemsAt(i, j);
    checkpoint();
    m_legendOrder = keys;
    commit();
}

QSizeF Plan::paperSize() const {
    return m_paper == QLatin1String("A4") ? QSizeF(297, 210) : QSizeF(420, 297);
}

bool Plan::pagePortrait(const QString &kind, int index) const {
    if (kind == QLatin1String("3d"))
        return m_sketchViews.value(index).portrait;
    return m_portraitPages.contains(kind);
}

void Plan::setPagePortrait(const QString &kind, int index, bool on) {
    if (kind == QLatin1String("3d")) {
        if (index < 0 || index >= m_sketchViews.size() || m_sketchViews[index].portrait == on)
            return;
        checkpoint();
        m_sketchViews[index].portrait = on;
        commit();
        return;
    }
    if (!isDrawingPage(kind) && kind != QLatin1String("flat"))
        return;
    if (on == m_portraitPages.contains(kind))
        return;
    checkpoint();
    if (on)
        m_portraitPages.insert(kind);
    else
        m_portraitPages.remove(kind);
    commit();
}

QSizeF Plan::pageSize(const QString &kind, int index) const {
    const QSizeF paper = paperSize();
    return pagePortrait(kind, index) ? paper.transposed() : paper;
}

bool Plan::isDrawingPage(const QString &page) {
    const QString view = pageView(page);
    if (view != QLatin1String("top") && view != QLatin1String("front") && view != QLatin1String("side"))
        return false;
    if (!page.contains(QLatin1Char('#')))
        return true;
    bool number = false;
    const int n = page.section(QLatin1Char('#'), 1).toInt(&number);
    return number && n >= 2 && page.count(QLatin1Char('#')) == 1;
}

QString Plan::copySheetPage(const QString &page) {
    const qsizetype at = m_sheetPages.indexOf(page);
    if (!isDrawingPage(page) || at < 0)
        return {};
    const QString view = pageView(page);
    int n = 2;
    while (m_sheetPages.contains(QStringLiteral("%1#%2").arg(view).arg(n)))
        ++n;
    const QString copy = QStringLiteral("%1#%2").arg(view).arg(n);
    checkpoint();
    forgetPage(copy); // nothing left over from one of that name before
    // Everything it is set to, its name apart: the copy is called after its number.
    if (m_sheetAreas.contains(page))
        m_sheetAreas.insert(copy, m_sheetAreas.value(page));
    if (m_freeScales.contains(page))
        m_freeScales.insert(copy);
    if (m_portraitPages.contains(page))
        m_portraitPages.insert(copy);
    for (const QString &label : QSet<QString>(m_sheetLabels))
        if (label.startsWith(page + QLatin1Char(':')))
            m_sheetLabels.insert(copy + label.mid(page.size()));
    if (m_blockPlaces.contains(page))
        m_blockPlaces.insert(copy, m_blockPlaces.value(page));
    if (m_blockSizes.contains(page))
        m_blockSizes.insert(copy, m_blockSizes.value(page));
    if (m_blockWidths.contains(page))
        m_blockWidths.insert(copy, m_blockWidths.value(page));
    if (m_blockHeights.contains(page))
        m_blockHeights.insert(copy, m_blockHeights.value(page));
    if (m_sheetOffsets.contains(page))
        m_sheetOffsets.insert(copy, m_sheetOffsets.value(page));
    PageLook look = m_pageLooks.value(page);
    look.name.clear();
    if (!look.isEmpty())
        m_pageLooks.insert(copy, look);
    for (qsizetype i = 0, count = m_sheetNotes.size(); i < count; ++i)
        if (m_sheetNotes[i].page == page) {
            SheetNote n = m_sheetNotes[i];
            n.id = newUuid();
            n.page = copy;
            m_sheetNotes.append(n);
        }
    for (qsizetype i = 0, count = m_pageImages.size(); i < count; ++i)
        if (m_pageImages[i].page == page) {
            PageImage image = m_pageImages[i];
            image.id = newUuid();
            image.page = copy;
            m_pageImages.append(image);
        }
    m_sheetPages.insert(at + 1, copy);
    commit();
    return copy;
}

void Plan::forgetPage(const QString &page) {
    m_sheetAreas.remove(page);
    m_freeScales.remove(page);
    m_portraitPages.remove(page);
    for (const QString &label : QSet<QString>(m_sheetLabels))
        if (label.startsWith(page + QLatin1Char(':')))
            m_sheetLabels.remove(label);
    m_blockPlaces.remove(page);
    m_blockSizes.remove(page);
    m_blockWidths.remove(page);
    m_blockHeights.remove(page);
    m_sheetOffsets.remove(page);
    m_pageLooks.remove(page);
    m_sheetNotes.removeIf([&](const SheetNote &n) { return n.page == page; });
    m_pageImages.removeIf([&](const PageImage &image) { return image.page == page; });
}

void Plan::setPageName(const QString &page, const QString &name) {
    const QString n = name.simplified();
    if (!isDrawingPage(page) || n == pageName(page))
        return;
    checkpoint();
    PageLook look = m_pageLooks.value(page);
    look.name = n;
    if (look.isEmpty())
        m_pageLooks.remove(page);
    else
        m_pageLooks.insert(page, look);
    commit();
}

double Plan::pageLine(const QString &page, const QString &what) const {
    const PageLook look = m_pageLooks.value(page);
    return what == QLatin1String("fixtures") ? look.fixtureLine : what == QLatin1String("structure") ? look.structureLine : 1;
}

void Plan::setPageLine(const QString &page, const QString &what, double factor) {
    if (!isDrawingPage(page) || (what != QLatin1String("fixtures") && what != QLatin1String("structure")))
        return;
    // In twentieths, and its usual width near it.
    factor = std::clamp(std::round(factor * 20) / 20, kMinPageLine, kMaxPageLine);
    if (std::abs(factor - 1) < 0.026)
        factor = 1;
    if (factor == pageLine(page, what))
        return;
    checkpoint();
    PageLook look = m_pageLooks.value(page);
    (what == QLatin1String("fixtures") ? look.fixtureLine : look.structureLine) = factor;
    if (look.isEmpty())
        m_pageLooks.remove(page);
    else
        m_pageLooks.insert(page, look);
    commit();
}

void Plan::setPageLayerShown(const QString &page, const QString &layer, bool on) {
    if (!isDrawingPage(page) || pageLayerShown(page, layer) == on)
        return;
    checkpoint();
    PageLook look = m_pageLooks.value(page);
    if (on)
        look.layers.remove(layer);
    else
        look.layers.insert(layer);
    if (look.isEmpty())
        m_pageLooks.remove(page);
    else
        m_pageLooks.insert(page, look);
    commit();
}

void Plan::hideOnPage(const QString &page, const QStringList &uuids) {
    if (!isDrawingPage(page))
        return;
    PageLook look = m_pageLooks.value(page);
    const qsizetype was = look.items.size();
    for (const QString &uuid : uuids)
        for (const QString &item : nodeItems(uuid))
            look.items.insert(item);
    if (look.items.size() == was)
        return;
    checkpoint();
    m_pageLooks.insert(page, look);
    commit();
}

void Plan::showAllOnPage(const QString &page) {
    PageLook look = m_pageLooks.value(page);
    if (look.items.isEmpty())
        return;
    checkpoint();
    look.items.clear();
    if (look.isEmpty())
        m_pageLooks.remove(page);
    else
        m_pageLooks.insert(page, look);
    commit();
}

Plan::PageScope::PageScope(const Plan *plan, const QString &page) : m_plan(plan), m_was(plan->m_page) {
    const auto it = plan->m_pageLooks.constFind(page);
    plan->m_page = it == plan->m_pageLooks.cend() ? nullptr : &it.value();
}

Plan::PageScope::~PageScope() {
    m_plan->m_page = m_was;
}

int Plan::footprint(const Fixture &f) const {
    if (!m_library)
        return 1;
    const GdtfType *t = m_library->type(f.type);
    if (!t)
        return 1;
    const int i = t->modeIndex(f.mode);
    return i >= 0 ? std::max(1, t->modes[i].footprint) : 1;
}

const Pipe *Plan::pipe(const QString &uuid) const {
    for (const Pipe &p : m_pipes)
        if (p.uuid == uuid)
            return &p;
    return nullptr;
}

Pipe *Plan::pipeMut(const QString &uuid) {
    for (Pipe &p : m_pipes)
        if (p.uuid == uuid)
            return &p;
    return nullptr;
}

Fixture *Plan::fixture(const QString &uuid) {
    for (Fixture &f : m_fixtures)
        if (f.uuid == uuid)
            return &f;
    return nullptr;
}

QList<Fixture *> Plan::selectedFixtures() {
    // In the order they were picked, not as they happen to be stored.
    QHash<QString, Fixture *> byUuid;
    for (Fixture &f : m_fixtures)
        byUuid.insert(f.uuid, &f);
    QList<Fixture *> list;
    for (const QString &uuid : std::as_const(m_selection))
        if (Fixture *f = byUuid.value(uuid))
            list.append(f);
    return list;
}

QList<Fixture *> Plan::fixturesInScope() {
    QList<Fixture *> list = selectedFixtures();
    if (list.isEmpty())
        for (Fixture &f : m_fixtures)
            list.append(&f);
    return list;
}

WallSpan Plan::wallSpan(const Tape &t) const {
    WallSpan s;
    const QPolygonF outline = t.outline();
    const double r = qDegreesToRadians(t.rotation);
    const QPointF ex(std::cos(r), std::sin(r)), ey(-std::sin(r), std::cos(r));
    auto range = [&](const QPointF &d, double *lo, double *hi) {
        *lo = 1e300;
        *hi = -1e300;
        for (const QPointF &p : outline) {
            *lo = std::min(*lo, QPointF::dotProduct(p, d));
            *hi = std::max(*hi, QPointF::dotProduct(p, d));
        }
    };
    double x0, x1, y0, y1;
    range(ex, &x0, &x1);
    range(ey, &y0, &y1);
    bool alongX = x1 - x0 >= y1 - y0;
    // About as long as thick: along the longest piece of its wall turned as it is.
    if (std::max(x1 - x0, y1 - y0) < 1.5 * std::min(x1 - x0, y1 - y0) && !t.group.isEmpty()) {
        double longest = 0;
        for (const Tape &o : m_tapes) {
            if (&o == &t || !o.isWall() || o.group != t.group)
                continue;
            const QRectF b = QTransform().rotate(-o.rotation).map(o.outline()).boundingRect();
            const double ro = qDegreesToRadians(o.rotation);
            const QPointF along = b.width() >= b.height() ? QPointF(std::cos(ro), std::sin(ro)) : QPointF(-std::sin(ro), std::cos(ro));
            if (std::max(b.width(), b.height()) > longest && std::abs(std::abs(QPointF::dotProduct(along, ex)) - 0.5) > 0.45) {
                longest = std::max(b.width(), b.height());
                alongX = std::abs(QPointF::dotProduct(along, ex)) > 0.5;
            }
        }
    }
    // One way for every piece of a line, whichever way it was turned: x, else y, growing.
    s.along = alongX ? ex : ey;
    if (s.along.x() < -1e-6 || (std::abs(s.along.x()) <= 1e-6 && s.along.y() < 0))
        s.along = -s.along;
    s.across = QPointF(-s.along.y(), s.along.x());
    range(s.along, &s.u0, &s.u1);
    range(s.across, &s.n0, &s.n1);
    s.z0 = t.base;
    s.z1 = t.base + t.tall;
    const double angle = qRadiansToDegrees(std::atan2(s.along.y(), s.along.x()));
    s.plane = QStringLiteral("%1|%2|%3").arg(std::lround(angle * 2)).arg(std::lround((s.n0 + s.n1) / 2 / 20)).arg(std::lround(s.n1 - s.n0));
    return s;
}

QVariantList Plan::boxes(int) const {
    QVariantList out;
    for (const Tape &t : m_tapes) {
        // Line arrays, subs and barriers are drawn in detail (DetailGeometry).
        if (!t.hasVolume() || !isVisible(t) || t.isDetailed())
            continue;
        const QPointF c = (t.a + t.b) / 2;
        const QSizeF s = t.isDrape() ? QSizeF(t.length(), 0) : t.size();
        out.append(QVariantMap{{QStringLiteral("uuid"), t.uuid}, {QStringLiteral("kind"), t.kind},
                               // A wall's piece: drawn as its wall's (DetailGeometry, part "wall").
                               {QStringLiteral("wall"), t.isWall() && t.onPlan() && t.points.isEmpty()},
                               {QStringLiteral("x"), c.x()}, {QStringLiteral("y"), c.y()},
                               {QStringLiteral("z"), t.base + t.tall / 2}, {QStringLiteral("width"), s.width()},
                               {QStringLiteral("depth"), s.height()}, {QStringLiteral("height"), t.tall},
                               {QStringLiteral("rotation"), t.isDrape() ? t.angle() : t.rotation},
                               {QStringLiteral("color"), colorOf(t)},
                               {QStringLiteral("ownColor"), t.color},
                               {QStringLiteral("points"), [&t, &s] {
                                    // An outline's corners about its middle, mm, unturned.
                                    QVariantList points;
                                    if (t.isBox() && t.points.size() >= 3)
                                        for (const QPointF &k : t.points)
                                            points.append(QPointF(k.x() * s.width(), k.y() * s.height()));
                                    return points;
                                }()},
                               {QStringLiteral("selected"), isSelected(t.uuid)}});
    }
    return out;
}

QRectF Plan::extent() const {
    QRectF r;
    auto add = [&r](const QRectF &box) { r = r.isNull() ? box : r.united(box); };
    for (const Pipe &p : m_pipes)
        add(QRectF(p.a, p.b).normalized().adjusted(-200, -200, 200, 200));
    for (const Tape &t : m_tapes)
        if (t.onPlan())
            add(t.outline().boundingRect().normalized().adjusted(-400, -400, 400, 400));
    for (const Fixture &f : m_fixtures)
        add(QRectF(f.pos - QPointF(400, 400), QSizeF(800, 800)));
    // Nothing on it yet but a drawing: the drawing.
    if (r.isNull())
        for (const Underlay &u : m_underlays)
            if (const auto drawing = u.visible && !u.standing ? underlayDrawing(u.data) : nullptr)
                add(u.transform().mapRect(drawing->bounds));
    if (r.isNull())
        r = QRectF(-6000, -2000, 12000, 10000);
    return r;
}

QVariantMap Plan::fixtureAt(int index, int revision) const {
    Q_UNUSED(revision);
    if (index < 0 || index >= m_fixtures.size())
        return {};
    const Fixture &f = m_fixtures[index];
    // Its body tilted on its yoke, or the whole of it.
    const FixturePose pose = poseOf(f, m_library ? m_library->visual(f.type) : nullptr);
    return {
        {QStringLiteral("uuid"), f.uuid}, {QStringLiteral("type"), f.type},
        {QStringLiteral("x"), f.pos.x()}, {QStringLiteral("y"), f.pos.y()}, {QStringLiteral("z"), f.z},
        {QStringLiteral("rotation"), f.rotation}, {QStringLiteral("fixtureId"), f.fixtureId},
        // In the 3D scene's axes: x across, y up, z toward the audience.
        {QStringLiteral("orientation"), [&] {
             const QQuaternion q = pose.frame;
             return QVariant::fromValue(QQuaternion(q.scalar(), q.x(), q.z(), -q.y()));
         }()},
        // The joint of the body tilted on its yoke (-1 for none) and its turn, as
        // the simulator gives a joint's (scene axes, centimetres).
        {QStringLiteral("bodyJoint"), pose.bodyJoint},
        {QStringLiteral("bodyTurn"), [&] {
             const QMatrix4x4 p(1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1);
             const QMatrix4x4 m = p * pose.body * p.transposed();
             return QVariantMap{{QStringLiteral("position"), QVector3D(m(0, 3), m(1, 3), m(2, 3)) * 100},
                                {QStringLiteral("rotation"), QQuaternion::fromRotationMatrix(m.toGenericMatrix<3, 3>())}};
         }()},
        {QStringLiteral("selected"), m_selection.contains(f.uuid)},
        {QStringLiteral("conflict"), m_conflicting.contains(f.uuid)},
        {QStringLiteral("color"), colorOf(f)},
        {QStringLiteral("visible"), isVisible(f)},
    };
}

QVariantMap Plan::pipeAt(int index, int revision) const {
    Q_UNUSED(revision);
    if (index < 0 || index >= m_pipes.size())
        return {};
    const Pipe &p = m_pipes[index];
    const QPointF c = p.center();
    return {
        {QStringLiteral("uuid"), p.uuid}, {QStringLiteral("truss"), p.truss}, {QStringLiteral("x"), c.x()}, {QStringLiteral("y"), c.y()},
        {QStringLiteral("z"), p.height}, {QStringLiteral("length"), p.trueLength()},
        {QStringLiteral("angle"), qRadiansToDegrees(std::atan2(p.b.y() - p.a.y(), p.b.x() - p.a.x()))},
        {QStringLiteral("visible"), isVisible(p)},
        {QStringLiteral("roll"), p.roll},
        {QStringLiteral("sectionHeight"), TrussModel::find(p.truss) ? TrussModel::find(p.truss)->height : 0.0},
        {QStringLiteral("color"), colorOf(p)},
        {QStringLiteral("selected"), m_selection.contains(p.uuid)},
        {QStringLiteral("chords"), [&] {
             // Where the tubes run, across (y) and up from the trim (z), in mm.
             QVariantList out;
             const TrussModel *truss = TrussModel::find(p.truss);
             if (!truss)
                 return out;
             for (const auto &c : truss->chords())
                 out.append(QVariantMap{{QStringLiteral("y"), c.first}, {QStringLiteral("z"), c.second}});
             return out;
         }()},
        {QStringLiteral("chord"), TrussModel::find(p.truss) ? TrussModel::find(p.truss)->chord : 48.0},
        {QStringLiteral("corner"), p.isCorner()},
        // A stand's round base, in the scene (units of 10 mm): where its
        // middle is, how wide and thick.
        {QStringLiteral("base"), [&]() -> QVariant {
             const StandBase *base = p.isStand() ? StandBase::find(p.base) : nullptr;
             if (!base)
                 return QVariant();
             return QVariantMap{
                 {QStringLiteral("position"), QVariant::fromValue(QVector3D(float(p.a.x() / 10), float((p.height - base->thickness / 2) / 10),
                                                                            float(-p.a.y() / 10)))},
                 {QStringLiteral("diameter"), base->diameter / 10},
                 {QStringLiteral("thickness"), base->thickness / 10},
             };
         }()},
        // Placed by its whole frame: the middle of its section half way along,
        // turned so its local x runs along it, y up its section, z across (to the right).
        {QStringLiteral("middle"), [&] {
             const QVector3D m = (p.a3() + p.b3()) / 2 + QVector3D(0, 0, float(p.halfSection()));
             return QVariant::fromValue(QVector3D(m.x() / 10, m.z() / 10, -m.y() / 10));
         }()},
        {QStringLiteral("orientation"), [&] {
             QVector3D along, across, up;
             p.frame(&along, &across, &up);
             const QQuaternion q = QQuaternion::fromAxes(along, across, up);
             return QVariant::fromValue(QQuaternion(q.scalar(), q.x(), q.z(), -q.y()));
         }()},
        {QStringLiteral("legs"), [&] {
             // Each straight run in it, from the pipe's middle in its own frame (units of 10 mm).
             QVariantList out;
             const TrussModel *truss = TrussModel::find(p.truss);
             if (!truss)
                 return out;
             QVector3D along, across, up;
             p.frame(&along, &across, &up);
             const QVector3D mid = (p.a3() + p.b3()) / 2;
             auto local = [&](const QVector3D &v) {
                 return QVector3D(QVector3D::dotProduct(v, along), QVector3D::dotProduct(v, up), -QVector3D::dotProduct(v, across)) / 10;
             };
             auto leg = [&](const QVector3D &from, const QVector3D &to, const QList<double> &parts, bool startPlate,
                            double clipAt = 0, double clipSlope = 0) {
                 const QVector3D v = to - from;
                 const double len = v.length();
                 if (len <= 0)
                     return;
                 QVariantList pieces;
                 for (double l : parts)
                     pieces.append(l);
                 out.append(QVariantMap{
                     {QStringLiteral("position"), QVariant::fromValue(local((from + to) / 2 - mid))},
                     {QStringLiteral("angle"), qRadiansToDegrees(std::atan2(double(QVector3D::dotProduct(v, across)),
                                                                            double(QVector3D::dotProduct(v, along))))},
                     {QStringLiteral("length"), len},
                     {QStringLiteral("parts"), pieces},
                     {QStringLiteral("startPlate"), startPlate},
                     {QStringLiteral("clipAt"), clipAt},
                     {QStringLiteral("clipSlope"), clipSlope},
                 });
             };
             if (!p.isCorner()) {
                 leg(p.a3(), p.b3(), p.parts, true);
                 return out;
             }
             // A two-way corner is a mitred truss: each leg reaches back past the
             // node and its tubes are cut on the plane it shares with the other.
             // A block holds three ways or more.
             const QList<QVector3D> ends = p.legEnds3d();
             for (int i = 0; i < ends.size(); ++i) {
                 const QVector3D v = ends[i] - p.a3();
                 const double l = v.length();
                 if (l <= 0)
                     continue;
                 const QVector3D d = v / float(l);
                 double slope = 0, past = 0;
                 // The mesh's tubes go sideways along d × up.
                 if (p.mitre(i, QVector3D::crossProduct(d, up), truss->width / 2, &slope, &past)) {
                     leg(p.a3() - d * float(past), ends[i], {l + past}, false, past, slope);
                     continue;
                 }
                 const double off = truss->hubOffset(p.corner, p.ways);
                 if (l > off)
                     leg(p.a3() + d * float(off), ends[i], {l - off}, false);
             }
             return out;
         }()},
        {QStringLiteral("hub"), [&] {
             // A corner's block, a cube of its section at the node.
             const TrussModel *truss = TrussModel::find(p.truss);
             if (!truss || !p.isCorner() || p.ways == 2)
                 return QVariantMap();
             QVector3D along, across, up;
             p.frame(&along, &across, &up);
             const QVector3D v = p.a3() - (p.a3() + p.b3()) / 2;
             const QVector3D c(QVector3D::dotProduct(v, along), QVector3D::dotProduct(v, up), -QVector3D::dotProduct(v, across));
             return QVariantMap{{QStringLiteral("position"), QVariant::fromValue(c / 10)},
                                {QStringLiteral("size"), QVariant::fromValue(QVector3D(float(truss->width / 1000), float(truss->height / 1000), float(truss->width / 1000)))}};
         }()},
    };
}

QVariantList Plan::trussModels() const {
    QVariantList out;
    for (const TrussModel &t : TrussModel::catalogue()) {
        QString shape, kind;
        switch (t.shape) {
        case TrussModel::Tube: shape = tr("tube ø %1").arg(t.chord); kind = QStringLiteral("tube"); break;
        case TrussModel::Ladder: shape = tr("ladder %1").arg(t.width); kind = QStringLiteral("ladder"); break;
        case TrussModel::Triangle: shape = tr("triangle %1").arg(t.width); kind = QStringLiteral("triangle"); break;
        case TrussModel::Square: shape = tr("square %1").arg(t.width); kind = QStringLiteral("square"); break;
        case TrussModel::Rectangle:
            shape = tr("rectangle %1 × %2").arg(t.width).arg(t.height);
            kind = QStringLiteral("rectangle");
            break;
        }
        // "ø 50 chords" after the size, so two series of one size tell apart.
        const QString tubes = t.shape == TrussModel::Tube ? QString() : tr("ø %1 chords").arg(t.chord);
        out.append(QVariantMap{{QStringLiteral("id"), t.id}, {QStringLiteral("label"), t.label()},
                               {QStringLiteral("maker"), t.maker}, {QStringLiteral("series"), t.series},
                               {QStringLiteral("shape"), kind}, {QStringLiteral("width"), t.width},
                               {QStringLiteral("detail"), tubes.isEmpty() ? shape : shape + QStringLiteral(" · ") + tubes}});
    }
    return out;
}

QVariantList Plan::trussLengths(const QString &id) const {
    QVariantList out;
    if (const TrussModel *t = TrussModel::find(id))
        for (const TrussModel::Section &s : t->sections)
            out.append(QVariantMap{{QStringLiteral("length"), s.length}, {QStringLiteral("weight"), s.weight}});
    return out;
}

QVariantMap Plan::trussSnap(double x, double y, const QString &id, double length, double angle, double tolerance) const {
    const QPointF at(x, y);
    double best = tolerance;
    QVariantMap out;
    auto result = [](QPointF a, QPointF b, const QString &pipe, const QString &end, double height, bool snapped) {
        return QVariantMap{{QStringLiteral("x1"), a.x()}, {QStringLiteral("y1"), a.y()},
                           {QStringLiteral("x2"), b.x()}, {QStringLiteral("y2"), b.y()},
                           {QStringLiteral("angle"), qRadiansToDegrees(std::atan2(b.y() - a.y(), b.x() - a.x()))},
                           {QStringLiteral("pipe"), pipe}, {QStringLiteral("end"), end},
                           {QStringLiteral("height"), height}, {QStringLiteral("snapped"), snapped}};
    };
    // Onto an end of the same series, carrying on its line: where the pointer
    // is over the place the section would take.
    for (const Pipe &p : m_pipes) {
        const double len = p.length();
        if (p.truss != id || !isVisible(p) || len <= 0 || !p.isLevel() || std::abs(p.roll) > 0.01)
            continue;
        // A run's two ends carry it on; a corner's legs start new runs.
        QList<std::tuple<QPointF, QPointF, QString>> ends;
        if (p.isCorner()) {
            for (const QPointF &e : p.legEnds())
                ends.append({e, (e - p.a) / QLineF(p.a, e).length(), QString()});
        } else {
            const QPointF u = (p.b - p.a) / len;
            ends.append({p.a, -u, QStringLiteral("a")});
            ends.append({p.b, u, QStringLiteral("b")});
        }
        for (const auto &[from, outward, end] : ends) {
            const QPointF to = from + outward * length;
            const double d = distanceToSegment(at, from, to, nullptr);
            if (d <= best) {
                best = d;
                out = result(from, to, end.isEmpty() ? QString() : p.uuid, end, p.height, true);
            }
        }
    }
    if (!out.isEmpty())
        return out;
    const double r = qDegreesToRadians(angle);
    const QPointF half(std::cos(r) * length / 2, std::sin(r) * length / 2);
    return result(at - half, at + half, QString(), QString(), -1, false);
}

QString Plan::addTrussSection(double x1, double y1, double x2, double y2, const QString &id, const QString &pipe,
                              const QString &end, double height) {
    const TrussModel *truss = TrussModel::find(id);
    const QPointF a(x1, y1), b(x2, y2);
    const double length = QLineF(a, b).length();
    if (!truss || length <= 0)
        return {};
    for (Pipe &p : m_pipes) {
        if (p.uuid != pipe || p.truss != id || p.isCorner())
            continue;
        checkpoint();
        // What it was made of so far, then the new piece at its end.
        if (p.parts.isEmpty()) {
            for (const TrussModel::Section &s : truss->pieces(p.length(), {}))
                p.parts.append(s.length);
            if (p.parts.isEmpty())
                p.parts.append(p.length());
        }
        if (end == QLatin1String("a")) {
            p.a = b;
            p.parts.prepend(length);
        } else {
            p.b = b;
            p.parts.append(length);
        }
        m_selection = {p.uuid};
        emit selectionChanged();
        commit();
        return p.uuid;
    }
    checkpoint();
    Pipe p;
    p.uuid = newUuid();
    p.a = a;
    p.b = b;
    p.height = height > 0 ? height : 6000;
    p.name = tr("LX %1").arg(m_pipes.size() + 1);
    p.layer = m_currentLayer;
    p.truss = id;
    p.parts = {length};
    m_pipes.append(p);
    m_selection = {p.uuid};
    emit selectionChanged();
    commit();
    return p.uuid;
}

QString Plan::describeParts(const QMap<int, int> &counts, const QMap<QString, int> &corners) {
    QStringList parts;
    // Longest first.
    for (auto it = counts.constEnd(); it != counts.constBegin();) {
        --it;
        parts.append(tr("%1 × %2 m").arg(it.value()).arg(QLocale().toString(it.key() / 1000.0, 'g', 4)));
    }
    for (auto it = corners.constBegin(); it != corners.constEnd(); ++it)
        parts.append(tr("%1 × %2").arg(it.value()).arg(it.key()));
    return parts.join(QStringLiteral(", "));
}

QHash<QString, int> Plan::trussJoints(const QList<const Pipe *> &pipes) const {
    QHash<QString, int> out;
    struct End {
        QPointF at;
        double z;
        QString truss;
    };
    QList<End> ends;
    for (const Pipe *p : pipes) {
        const TrussModel *model = TrussModel::find(p->truss);
        if (!model || p->isStand())
            continue;
        if (p->isCorner()) {
            for (const QPointF &e : p->legEnds())
                ends.append({e, p->height, p->truss});
            continue;
        }
        out[p->truss] += std::max(0, int(model->pieces(p->trueLength(), p->parts).size()) - 1);
        ends.append({p->a, p->height, p->truss});
        ends.append({p->b, p->height + p->rise, p->truss});
    }
    // Ends that meet, within the 60 mm a structure allows: one joint less than there are ends.
    QList<bool> done(ends.size(), false);
    for (int i = 0; i < ends.size(); ++i) {
        if (done[i])
            continue;
        int together = 1;
        for (int j = i + 1; j < ends.size(); ++j)
            if (!done[j] && QLineF(ends[i].at, ends[j].at).length() < 60 && std::abs(ends[i].z - ends[j].z) < 60) {
                done[j] = true;
                ++together;
            }
        out[ends[i].truss] += together - 1;
    }
    return out;
}

QVariantMap Plan::outsideSize(const QList<const Pipe *> &pipes) const {
    QPointF dir;
    double longest = -1;
    for (const Pipe *p : pipes) {
        const QPointF v = p->isCorner() ? QPointF() : p->b - p->a;
        const double l = std::hypot(v.x(), v.y());
        if (l > longest && l > 0) {
            longest = l;
            dir = v / l;
        }
    }
    if (longest <= 0) {
        for (const Pipe *p : pipes)
            if (p->isCorner() && p->length() > 0) {
                dir = (p->b - p->a) / p->length();
                break;
            }
    }
    if (dir.isNull())
        return {};
    const QPointF across(-dir.y(), dir.x());
    double lo = 1e18, hi = -1e18, lo2 = 1e18, hi2 = -1e18;
    for (const Pipe *p : pipes)
        for (const QPolygonF &poly : pipeOutline(*p, QStringLiteral("top")))
            for (const QPointF &pt : poly) {
                const double u = QPointF::dotProduct(pt, dir), v = QPointF::dotProduct(pt, across);
                lo = std::min(lo, u);
                hi = std::max(hi, u);
                lo2 = std::min(lo2, v);
                hi2 = std::max(hi2, v);
            }
    if (hi < lo)
        return {};
    return {{QStringLiteral("length"), hi - lo}, {QStringLiteral("width"), hi2 - lo2}};
}

QString Plan::cornerLabel(double angle, int ways) {
    if (ways == 3)
        return tr("T");
    if (ways == 4)
        return tr("cross");
    return tr("%1° corner").arg(QLocale().toString(std::abs(angle), 'g', 3));
}

QVariantList Plan::trussCorners(const QString &id) const {
    QVariantList out;
    if (const TrussModel *t = TrussModel::find(id))
        for (const TrussModel::Corner &c : t->corners)
            out.append(QVariantMap{{QStringLiteral("angle"), c.angle}, {QStringLiteral("ways"), c.ways},
                                   {QStringLiteral("leg"), c.leg}, {QStringLiteral("weight"), c.weight},
                                   {QStringLiteral("label"), c.ways == 2 ? QStringLiteral("%1°").arg(c.angle) : cornerLabel(c.angle, c.ways)}});
    return out;
}

QVariantMap Plan::cornerSnap(double x, double y, const QString &id, double cornerAngle, int ways, double angle,
                             double tolerance) const {
    const TrussModel *truss = TrussModel::find(id);
    const TrussModel::Corner *c = truss ? truss->corner(cornerAngle, ways) : nullptr;
    if (!c)
        return {};
    const QPointF at(x, y);
    auto rotate = [](QPointF v, double degrees) {
        const double r = qDegreesToRadians(degrees);
        return QPointF(v.x() * std::cos(r) - v.y() * std::sin(r), v.x() * std::sin(r) + v.y() * std::cos(r));
    };
    auto result = [&](QPointF node, QPointF dir, double turn, double height, bool snapped) {
        const QPointF end = node + dir * c->leg;
        return QVariantMap{{QStringLiteral("x1"), node.x()}, {QStringLiteral("y1"), node.y()},
                           {QStringLiteral("x2"), end.x()}, {QStringLiteral("y2"), end.y()},
                           {QStringLiteral("corner"), turn}, {QStringLiteral("ways"), ways},
                           {QStringLiteral("height"), height}, {QStringLiteral("snapped"), snapped}};
    };
    // On an open end of a run (or of another corner's leg): its first leg goes back
    // onto that end, the others turn the way the pointer is.
    double best = std::max(tolerance, c->leg);
    QVariantMap out;
    for (const Pipe &p : m_pipes) {
        // Sections are laid level: nothing snaps onto a tipped or rolled truss.
        if (p.truss != id || !isVisible(p) || p.length() <= 0 || !p.isLevel() || std::abs(p.roll) > 0.01)
            continue;
        QList<QPair<QPointF, QPointF>> ends; // the end, and outward from it
        if (p.isCorner()) {
            for (const QPointF &e : p.legEnds())
                ends.append({e, (e - p.a) / QLineF(p.a, e).length()});
        } else {
            const QPointF u = (p.b - p.a) / p.length();
            ends.append({p.a, -u});
            ends.append({p.b, u});
        }
        for (const auto &[end, outward] : ends) {
            const QPointF node = end + outward * c->leg;
            const double d = QLineF(at, node).length();
            if (d > best)
                continue;
            best = d;
            const QPointF back = -outward;
            // The way round that sends the second leg nearest the pointer.
            double turn = c->angle;
            if (ways == 2) {
                const QPointF towards = at - node;
                const QPointF left = rotate(back, c->angle), right = rotate(back, -c->angle);
                if (QPointF::dotProduct(right, towards) > QPointF::dotProduct(left, towards))
                    turn = -c->angle;
            }
            out = result(node, back, turn, p.height, true);
        }
    }
    if (!out.isEmpty())
        return out;
    const double r = qDegreesToRadians(angle);
    return result(at, QPointF(std::cos(r), std::sin(r)), c->angle, -1, false);
}

QString Plan::addTrussCorner(double x1, double y1, double x2, double y2, const QString &id, double corner, int ways,
                             double height) {
    const TrussModel *truss = TrussModel::find(id);
    if (!truss || !truss->corner(corner, ways) || QLineF(x1, y1, x2, y2).length() <= 0)
        return {};
    checkpoint();
    Pipe p;
    p.uuid = newUuid();
    p.a = QPointF(x1, y1);
    p.b = QPointF(x2, y2);
    p.height = height > 0 ? height : 6000;
    p.layer = m_currentLayer;
    p.truss = id;
    p.corner = corner;
    p.ways = ways;
    p.name = cornerLabel(corner, ways);
    m_pipes.append(p);
    m_selection = {p.uuid};
    emit selectionChanged();
    commit();
    return p.uuid;
}

// ---------------------------------------------------------------- layers

void Plan::ensureLayers() {
    if (m_layers.isEmpty())
        m_layers.append({newUuid(), tr("Lighting"), true});
    QSet<QString> known;
    for (const Layer &l : std::as_const(m_layers))
        known.insert(l.uuid);
    for (Fixture &f : m_fixtures)
        if (!known.contains(f.layer))
            f.layer = m_layers.first().uuid;
    for (Pipe &p : m_pipes)
        if (!known.contains(p.layer))
            p.layer = m_layers.first().uuid;
    for (Tape &t : m_tapes)
        if (!known.contains(t.layer))
            t.layer = m_layers.first().uuid;
    if (!known.contains(m_currentLayer))
        m_currentLayer = m_layers.first().uuid;
}

const Layer *Plan::layer(const QString &uuid) const {
    for (const Layer &l : m_layers)
        if (l.uuid == uuid)
            return &l;
    return nullptr;
}

QString Plan::colorOf(const Fixture &f) const {
    if (!f.color.isEmpty())
        return f.color;
    const Layer *l = layer(f.layer);
    return l ? l->color : QString();
}

QString Plan::colorOf(const Pipe &p) const {
    if (!p.color.isEmpty())
        return p.color;
    const Layer *l = layer(p.layer);
    return l ? l->color : QString();
}

QString Plan::colorOf(const Tape &t) const {
    if (!t.color.isEmpty())
        return t.color;
    const Layer *l = layer(t.layer);
    return l ? l->color : QString();
}

int Plan::layerTapeCount(const QString &uuid) const {
    return int(std::count_if(m_tapes.cbegin(), m_tapes.cend(), [&](const Tape &t) { return t.layer == uuid; }));
}

int Plan::layerCount(const QString &uuid) const {
    return int(std::count_if(m_fixtures.cbegin(), m_fixtures.cend(), [&](const Fixture &f) { return f.layer == uuid; }));
}

void Plan::setLayerColor(const QString &uuid, const QString &color) {
    const QColor c(color);
    const QString name = c.isValid() ? c.name() : QString();
    for (Layer &l : m_layers)
        if (l.uuid == uuid && l.color != name) {
            checkpoint();
            l.color = name;
            commit();
            return;
        }
}

bool Plan::layerVisible(const QString &uuid) const {
    const Layer *l = layer(uuid);
    return !l || l->visible;
}

int Plan::layerPipeCount(const QString &uuid) const {
    return int(std::count_if(m_pipes.cbegin(), m_pipes.cend(), [&](const Pipe &p) { return p.layer == uuid; }));
}

QVariantList Plan::layers() const {
    QVariantList list;
    for (const Layer &l : m_layers) {
        list.append(QVariantMap{
            {QStringLiteral("uuid"), l.uuid}, {QStringLiteral("name"), l.name},
            {QStringLiteral("visible"), l.visible}, {QStringLiteral("count"), layerCount(l.uuid)},
            {QStringLiteral("pipes"), layerPipeCount(l.uuid)},
            {QStringLiteral("tapes"), layerTapeCount(l.uuid)},
            {QStringLiteral("color"), l.color},
            {QStringLiteral("current"), l.uuid == m_currentLayer},
        });
    }
    return list;
}

void Plan::setCurrentLayer(const QString &uuid) {
    if (uuid == m_currentLayer)
        return;
    for (Layer &l : m_layers)
        if (l.uuid == uuid) {
            m_currentLayer = uuid;
            // Hanging fixtures in a hidden layer would make them vanish.
            if (!l.visible) {
                checkpoint();
                l.visible = true;
            }
            commit();
            return;
        }
}

QString Plan::addLayer(const QString &name) {
    checkpoint();
    QString n = name.trimmed();
    for (int i = int(m_layers.size()) + 1; n.isEmpty(); ++i) {
        const QString candidate = tr("Layer %1").arg(i);
        if (std::none_of(m_layers.cbegin(), m_layers.cend(), [&](const Layer &l) { return l.name == candidate; }))
            n = candidate;
    }
    const Layer l{newUuid(), n, true};
    m_layers.append(l);
    m_currentLayer = l.uuid;
    commit();
    return l.uuid;
}

void Plan::renameLayer(const QString &uuid, const QString &name) {
    for (Layer &l : m_layers)
        if (l.uuid == uuid && !name.trimmed().isEmpty() && l.name != name.trimmed()) {
            checkpoint();
            l.name = name.trimmed();
            commit();
            return;
        }
}

void Plan::dropHiddenFromSelection() {
    QStringList kept;
    for (const QString &uuid : std::as_const(m_selection)) {
        const Fixture *f = nullptr;
        for (const Fixture &x : std::as_const(m_fixtures))
            if (x.uuid == uuid)
                f = &x;
        const Pipe *p = pipe(uuid);
        const auto t = std::find_if(m_tapes.cbegin(), m_tapes.cend(), [&](const Tape &x) { return x.uuid == uuid; });
        if ((!f || isVisible(*f)) && (!p || isVisible(*p)) && (t == m_tapes.cend() || isVisible(*t)))
            kept.append(uuid);
    }
    if (kept != m_selection) {
        m_selection = kept;
        emit selectionChanged();
    }
}

void Plan::setLayerVisible(const QString &uuid, bool visible) {
    for (Layer &l : m_layers)
        if (l.uuid == uuid && l.visible != visible) {
            checkpoint();
            l.visible = visible;
            dropHiddenFromSelection();
            commit();
            return;
        }
}

void Plan::soloLayer(const QString &uuid) {
    const bool alreadySolo = std::all_of(m_layers.cbegin(), m_layers.cend(),
                                         [&](const Layer &l) { return l.visible == (l.uuid == uuid); });
    checkpoint();
    for (Layer &l : m_layers)
        l.visible = alreadySolo || l.uuid == uuid;
    dropHiddenFromSelection();
    commit();
}

void Plan::deleteLayer(const QString &uuid) {
    if (m_layers.size() < 2)
        return;
    const auto it = std::find_if(m_layers.begin(), m_layers.end(), [&](const Layer &l) { return l.uuid == uuid; });
    if (it == m_layers.end())
        return;
    checkpoint();
    const qsizetype i = it - m_layers.begin();
    const QString heir = m_layers.at(i > 0 ? i - 1 : 1).uuid;
    for (Fixture &f : m_fixtures)
        if (f.layer == uuid)
            f.layer = heir;
    for (Pipe &p : m_pipes)
        if (p.layer == uuid)
            p.layer = heir;
    for (Tape &t : m_tapes)
        if (t.layer == uuid)
            t.layer = heir;
    m_layers.removeAt(i);
    if (m_currentLayer == uuid)
        m_currentLayer = heir;
    commit();
}

void Plan::moveLayer(const QString &uuid, int by) {
    for (qsizetype i = 0; i < m_layers.size(); ++i)
        if (m_layers[i].uuid == uuid) {
            const qsizetype to = std::clamp<qsizetype>(i + by, 0, m_layers.size() - 1);
            if (to == i)
                return;
            checkpoint();
            m_layers.move(i, to);
            commit();
            return;
        }
}

void Plan::selectLayer(const QString &uuid) {
    QStringList next;
    for (const Fixture &f : std::as_const(m_fixtures))
        if (f.layer == uuid && isVisible(f))
            next.append(f.uuid);
    for (const Pipe &p : std::as_const(m_pipes))
        if (p.layer == uuid && isVisible(p))
            next.append(p.uuid);
    for (const Tape &t : std::as_const(m_tapes))
        if (t.layer == uuid && isVisible(t))
            next.append(t.uuid);
    next = byFixtureId(next);
    m_selection = next;
    emit selectionChanged();
    updateSelectionInfo();
    ++m_revision;
    emit changed();
}

// ---------------------------------------------------------------- undo

bool Plan::reachOf(const QList<const Pipe *> &pipes, double *low, double *high) const {
    double lo = 1e18, hi = -1e18;
    for (const Pipe *p : pipes)
        for (const QPolygonF &poly : p->isStand() ? QList<QPolygonF>() : pipeOutline(*p, QStringLiteral("front")))
            for (const QPointF &pt : poly) {
                lo = std::min(lo, pt.y());
                hi = std::max(hi, pt.y());
            }
    if (hi < lo)
        return false;
    *low = lo;
    *high = hi;
    return true;
}

double Plan::stageTopFor(const QList<const Pipe *> &pipes) const {
    // The stage under them, else the highest one: a truss over the house is
    // still measured from the stage.
    double stage = 0;
    for (const Pipe *p : pipes)
        if (!p->isStand())
            stage = std::max(stage, floorAt(p->center()));
    if (stage <= 0)
        for (const Tape &t : m_tapes)
            if (t.stage && t.isBox() && isVisible(t))
                stage = std::max(stage, t.base + t.tall);
    return stage;
}

double Plan::floorAt(const QPointF &p) const {
    double top = 0;
    for (const Tape &t : m_tapes)
        if (t.stage && t.isBox() && isVisible(t) && t.outline().containsPoint(p, Qt::OddEvenFill))
            top = std::max(top, t.base + t.tall);
    return top;
}

void Plan::ground() {
    m_grounded = {};
    m_grounded.valid = true;
    for (const Fixture &f : std::as_const(m_fixtures))
        if (f.standing && f.pipe.isEmpty() && std::abs(f.z - floorAt(f.pos)) < 1)
            m_grounded.fixtures.insert(f.uuid, f.z);
    for (const Pipe &p : std::as_const(m_pipes))
        if (const StandBase *base = p.isStand() ? StandBase::find(p.base) : nullptr)
            if (std::abs(p.height - base->thickness - floorAt(p.a)) < 1)
                m_grounded.stands.insert(p.uuid, p.height);
}

void Plan::settle() {
    // What was on the floor and was not lifted off it (still at the floor
    // height it had, or put down at 0) goes onto the floor under it now;
    // what is new and on the floor too.
    for (Fixture &f : m_fixtures) {
        if (!f.standing || !f.pipe.isEmpty())
            continue;
        const auto was = m_grounded.fixtures.constFind(f.uuid);
        const bool grounded = std::abs(f.z) < 1 || (was != m_grounded.fixtures.cend() && std::abs(f.z - *was) < 1);
        if (grounded)
            f.z = floorAt(f.pos);
    }
    for (Pipe &p : m_pipes) {
        const StandBase *base = p.isStand() ? StandBase::find(p.base) : nullptr;
        if (!base)
            continue;
        const auto was = m_grounded.stands.constFind(p.uuid);
        if (std::abs(p.height - base->thickness) >= 1 && (was == m_grounded.stands.cend() || std::abs(p.height - *was) >= 1))
            continue;
        const double height = floorAt(p.a) + base->thickness;
        if (std::abs(height - p.height) < 0.5)
            continue;
        p.height = height;
        for (Fixture &f : m_fixtures)
            if (f.pipe == p.uuid)
                rehang(f, p);
    }
}

void Plan::checkpoint() {
    ground();
    // In a batch, the state before its first change is the one undo goes back to.
    if (m_batch > 0) {
        if (m_batchSaved)
            return;
        m_batchSaved = true;
    }
    m_undo.append(QJsonDocument(toJson()).toJson(QJsonDocument::Compact));
    if (m_undo.size() > kUndoLimit)
        m_undo.removeFirst();
    m_redo.clear();
}

void Plan::commit() {
    if (m_grounded.valid)
        settle();
    ++m_revision;
    ++m_content;
    // Those kept hanging still: there again, whatever moved.
    if (std::any_of(m_pipes.cbegin(), m_pipes.cend(), [](const Pipe &p) { return p.hangs; })) {
        const QHash<QString, int> heads = structureHeads();
        QSet<int> hanging;
        for (const Pipe &p : std::as_const(m_pipes))
            if (p.hangs)
                hanging.insert(heads.value(p.uuid, -1));
        hanging.remove(-1);
        if (!hanging.isEmpty())
            moveToHangStill(&hanging);
    }
    updateRows();
    updateSelectionInfo();
    emit changed();
}

void Plan::restore(const QByteArray &state) {
    m_grounded = {};
    fromJson(QJsonDocument::fromJson(state).object());
    // Keep only the selected items that still exist.
    QStringList kept;
    for (const QString &uuid : std::as_const(m_selection))
        if (pipe(uuid) || fixture(uuid) || hoist(uuid)
            || std::any_of(m_tapes.cbegin(), m_tapes.cend(), [&](const Tape &t) { return t.uuid == uuid; }))
            kept.append(uuid);
    if (kept != m_selection) {
        m_selection = kept;
        emit selectionChanged();
    }
    commit();
}

void Plan::undo() {
    if (m_undo.isEmpty())
        return;
    m_redo.append(QJsonDocument(toJson()).toJson(QJsonDocument::Compact));
    restore(m_undo.takeLast());
}

void Plan::redo() {
    if (m_redo.isEmpty())
        return;
    m_undo.append(QJsonDocument(toJson()).toJson(QJsonDocument::Compact));
    restore(m_redo.takeLast());
}

// ---------------------------------------------------------------- editing

QList<Plan::Rail> Plan::rails(const Pipe &p, bool every) {
    if (p.isCorner())
        return {};
    const TrussModel *truss = TrussModel::find(p.truss);
    if (!truss) // a 48 mm pipe, centred on its trim
        return {{p.a, p.b, p.height - 24 - kClampDrop, p.height + p.rise - 24 - kClampDrop}};
    if (p.trueLength() <= 0)
        return {};
    // The chords lowest down, with the truss turned and sloped as it is:
    // each tube's centre, from the middle of the section.
    QVector3D along, across, up;
    p.frame(&along, &across, &up);
    const double mid = truss->height / 2;
    struct Tube {
        QVector3D off; // from the middle line
        double z;      // its height there
        double side;   // across its own section, toward the sky: its top chords highest
    };
    QList<Tube> tubes;
    double lowest = 1e18, lowestSide = 1e18;
    // A truss rolled over has its top toward the floor; on its side, none.
    const double sky = std::abs(up.z()) < 0.02 ? 0 : (up.z() > 0 ? 1 : -1);
    for (const auto &[y, z] : truss->chords()) {
        const QVector3D off = across * float(y) + up * float(z - mid);
        tubes.append({off, off.z(), sky * (z - mid)});
        lowest = std::min(lowest, double(off.z()));
        lowestSide = std::min(lowestSide, sky * (z - mid));
    }
    // The lowest first: seen from above, a chord over another gives way to it.
    std::stable_sort(tubes.begin(), tubes.end(), [](const Tube &x, const Tube &y) { return x.z < y.z; });
    QList<Rail> out;
    for (const Tube &t : std::as_const(tubes))
        if (every || t.z <= lowest + truss->chord / 2 + 1) {
            const QVector3D from = p.a3() + QVector3D(0, 0, float(mid)) + t.off, to = p.b3() + QVector3D(0, 0, float(mid)) + t.off;
            // Upper by its own section, not by height: a tilted truss's back chord
            // may be higher than its front one, and is still a lower chord.
            const bool upper = sky != 0 && t.side > lowestSide + truss->chord / 2 + 1;
            out.append({QPointF(from.x(), from.y()), QPointF(to.x(), to.y()), from.z() - truss->chord / 2 - kClampDrop,
                        to.z() - truss->chord / 2 - kClampDrop, upper, truss->chord + kClampDrop});
        }
    return out;
}

QString Plan::snapToChord(const QPointF &p, double tolerance, QPointF *onPipe, double *z, bool high, bool *upper, double *standZ) const {
    QString best;
    double bestDistance = tolerance;
    for (const Pipe &pipe : m_pipes) {
        if (!isVisible(pipe) || pipe.isCorner() || pipe.isStand())
            continue;
        for (const Rail &rail : rails(pipe, true)) {
            if (QLineF(rail.a, rail.b).length() < 1)
                continue;
            QPointF c;
            const double d = distanceToSegment(p, rail.a, rail.b, &c);
            // The rails come lowest first: as near, the lower one stays, or the higher replaces it.
            if (high ? d < bestDistance + 0.5 : d < bestDistance - 0.5) {
                bestDistance = d;
                best = pipe.uuid;
                if (onPipe)
                    *onPipe = c;
                if (z)
                    *z = rail.zAt(c);
                if (upper)
                    *upper = rail.upper;
                if (standZ)
                    *standZ = rail.zAt(c) + rail.top;
            }
        }
    }
    return best;
}

QString Plan::snapToPipe(const QPointF &p, double tolerance, QPointF *onPipe, double *z) const {
    QString best;
    double bestDistance = tolerance;
    for (const Pipe &pipe : m_pipes) {
        // Nothing hangs on a pipe that can't be seen, nor on a corner block.
        if (!isVisible(pipe) || pipe.isCorner())
            continue;
        for (const Rail &rail : rails(pipe)) {
            // A tower is not hung on from above.
            if (QLineF(rail.a, rail.b).length() < 1)
                continue;
            QPointF c;
            const double d = distanceToSegment(p, rail.a, rail.b, &c);
            if (d <= bestDistance) {
                bestDistance = d;
                best = pipe.uuid;
                if (onPipe)
                    *onPipe = c;
                if (z)
                    *z = rail.zAt(c);
            }
        }
    }
    return best;
}

void Plan::rehang(Fixture &f, const Pipe &p) {
    if (p.isStand()) {
        f.pos = p.a;
        f.z = p.standTop();
        f.standing = true;
        return;
    }
    double best = 1e18;
    // The nearest from where it was, not from where the last one tried put it.
    const QPointF was = f.pos;
    // Standing on its top: on the upper chord nearest, still standing.
    if (f.standing) {
        for (const Rail &rail : rails(p, true)) {
            QPointF c;
            const double d = distanceToSegment(was, rail.a, rail.b, &c);
            if (rail.upper && d < best) {
                best = d;
                f.pos = c;
                f.z = rail.zAt(c) + rail.top;
            }
        }
        if (best < 1e18)
            return;
        f.standing = false; // no upper chord: hung
    }
    for (const Rail &rail : rails(p)) {
        QPointF c;
        const double d = distanceToSegment(was, rail.a, rail.b, &c);
        if (d < best) {
            best = d;
            f.pos = c;
            // Up a tower it keeps its height on it; elsewhere it hangs where the rail is.
            f.z = QLineF(rail.a, rail.b).length() < 1 ? std::clamp(f.z, std::min(rail.z, rail.zb), std::max(rail.z, rail.zb))
                                                       : rail.zAt(c);
        }
    }
}

const Pipe *Plan::standAt(const QPointF &p, double tolerance) const {
    const Pipe *best = nullptr;
    double bestDistance = 1e18;
    for (const Pipe &pipe : m_pipes) {
        if (!pipe.isStand() || !isVisible(pipe))
            continue;
        const StandBase *base = StandBase::find(pipe.base);
        const double d = QLineF(p, pipe.a).length();
        if (d <= std::max(tolerance, base ? base->diameter / 2 : 0.0) && d < bestDistance) {
            bestDistance = d;
            best = &pipe;
        }
    }
    return best;
}

void Plan::attachToPipe(Fixture &f, double tolerance, bool anyChord) {
    // On a stand: standing on its top, as on the floor. One standing stays
    // off pipes; one hung is hung on a pipe first, put on a stand if none.
    auto onStand = [&] {
        const Pipe *stand = standAt(f.pos, tolerance);
        if (!stand)
            return false;
        f.pipe = stand->uuid;
        f.pos = stand->a;
        f.z = stand->standTop();
        f.standing = true;
        return true;
    };
    // Standing on a truss's top is not standing on the floor: it goes on as hung does.
    const Pipe *was = pipe(f.pipe);
    if (f.standing && !(was && !was->isStand())) {
        if (!onStand())
            f.pipe.clear();
        return;
    }
    QPointF on;
    double z = 0, standZ = 0;
    bool upper = false;
    // Alt: any chord, the top one of a pair one over the other; on an upper
    // chord it stands on top, as on the floor.
    const QString uuid = anyChord ? snapToChord(f.pos, tolerance, &on, &z, true, &upper, &standZ) : snapToPipe(f.pos, tolerance, &on, &z);
    if (uuid.isEmpty()) {
        if (!onStand())
            f.pipe.clear();
        return;
    }
    f.pipe = uuid;
    f.pos = on;
    f.standing = upper;
    f.z = upper ? standZ : z;
}

void Plan::setStandTop(Pipe &p, double top) {
    // Its tube made longer or shorter, its top 1.25 to 2.5 m above what its
    // base stands on: what is on it goes up or down.
    const double floor = p.height - StandBase::find(p.base)->thickness;
    p.rise = floor + std::clamp(top - floor, Pipe::kStandLowest, Pipe::kStandHighest) - p.height - p.halfSection();
    p.parts.clear();
    for (Fixture &f : m_fixtures)
        if (f.pipe == p.uuid)
            rehang(f, p);
}

QString Plan::addStand(double x, double y, double top) {
    checkpoint();
    Pipe p;
    p.uuid = newUuid();
    p.a = p.b = QPointF(x, y);
    p.truss = QStringLiteral("asd-ex50");
    p.base = QStringLiteral("asd-eml50n");
    p.height = StandBase::find(p.base)->thickness;
    p.rise = std::clamp(top, Pipe::kStandLowest, Pipe::kStandHighest) - p.height - p.halfSection();
    int stands = 0;
    for (const Pipe &other : std::as_const(m_pipes))
        stands += other.isStand();
    p.name = tr("Stand %1").arg(stands + 1);
    p.layer = m_currentLayer;
    m_pipes.append(p);
    m_selection = {p.uuid};
    emit selectionChanged();
    commit();
    return p.uuid;
}

QString Plan::addPipe(double x1, double y1, double x2, double y2, double height, const QString &name) {
    checkpoint();
    Pipe p;
    p.uuid = newUuid();
    p.a = QPointF(x1, y1);
    p.b = QPointF(x2, y2);
    p.height = height > 0 ? height : 6000;
    p.name = name.isEmpty() ? tr("LX %1").arg(m_pipes.size() + 1) : name;
    p.layer = m_currentLayer;
    m_pipes.append(p);
    m_selection = {p.uuid};
    emit selectionChanged();
    commit();
    return p.uuid;
}

QString Plan::addShape(const QString &kind, double x1, double y1, double x2, double y2) {
    if (!Tape::knownKind(kind))
        return QString();
    checkpoint();
    Tape t;
    t.uuid = newUuid();
    t.kind = kind;
    t.a = QPointF(x1, y1);
    t.b = QPointF(x2, y2);
    t.layer = m_currentLayer;
    if (t.isNote()) {
        // Written where it was put last: the first click is what it points at.
        std::swap(t.a, t.b);
        t.text = tr("Note");
    }
    if (t.isDrape()) {
        // From the pipe or truss under its middle, else a 6 m drop.
        t.tall = 6000;
        const QPointF mid = (t.a + t.b) / 2;
        for (const Pipe &p : std::as_const(m_pipes)) {
            const TrussModel *truss = TrussModel::find(p.truss);
            if (distanceToSegment(mid, p.a, p.b, nullptr) <= (truss ? truss->width / 2 : 0) + 150)
                t.tall = p.height;
        }
    }
    m_tapes.append(t);
    m_selection = {t.uuid};
    emit selectionChanged();
    commit();
    return t.uuid;
}

QString Plan::addTape(double x1, double y1, double x2, double y2) {
    checkpoint();
    Tape t;
    t.uuid = newUuid();
    t.a = QPointF(x1, y1);
    t.b = QPointF(x2, y2);
    t.layer = m_currentLayer;
    m_tapes.append(t);
    m_selection = {t.uuid};
    emit selectionChanged();
    commit();
    return t.uuid;
}

QString Plan::addFixture(const QString &type, const QString &mode, double x, double y, bool anyChord) {
    const GdtfType *t = m_library ? m_library->type(type) : nullptr;
    if (!t) {
        fail(tr("%1 is not in the library").arg(type));
        return {};
    }
    checkpoint();
    Fixture f;
    f.uuid = newUuid();
    f.type = t->fileName;
    f.mode = t->modeIndex(mode) >= 0 ? mode : (t->modes.isEmpty() ? QString() : t->modes.first().name);
    f.name = t->shortName.isEmpty() ? t->name : t->shortName;
    f.pos = QPointF(x, y);
    f.layer = m_currentLayer;
    attachToPipe(f, kSnap, anyChord);
    if (f.pipe.isEmpty()) {
        f.z = 0;
        f.standing = true;
    }
    m_fixtures.append(f);
    m_selection = {f.uuid};
    emit selectionChanged();
    commit();
    return f.uuid;
}

void Plan::deleteSelection() {
    if (m_selection.isEmpty())
        return;
    checkpoint();
    const QSet<QString> gone(m_selection.cbegin(), m_selection.cend());
    m_pipes.removeIf([&](const Pipe &p) { return gone.contains(p.uuid); });
    m_tapes.removeIf([&](const Tape &t) { return gone.contains(t.uuid); });
    m_fixtures.removeIf([&](const Fixture &f) { return gone.contains(f.uuid); });
    // Hoists go with their pipe.
    m_hoists.removeIf([&](const Hoist &h) { return gone.contains(h.uuid) || gone.contains(h.pipe); });
    // Fixtures left on a deleted pipe stay where they were, unattached.
    for (Fixture &f : m_fixtures)
        if (gone.contains(f.pipe))
            f.pipe.clear();
    m_selection.clear();
    emit selectionChanged();
    commit();
}

void Plan::duplicateSelection() {
    if (m_selection.isEmpty())
        return;
    checkpoint();
    const QPointF offset(500, -500);
    QStringList copies;
    QHash<QString, QString> pipeCopies;
    // Copies of a group make a group of their own, in copies of the groups it is in.
    QHash<QString, QString> groups;
    std::function<QString(const QString &)> regroup = [&](const QString &g) {
        if (g.isEmpty())
            return QString();
        if (!groups.contains(g)) {
            groups.insert(g, newUuid());
            // The copy keeps its name, told apart from the original.
            if (const QString name = m_groupNames.value(g); !name.isEmpty())
                m_groupNames.insert(groups.value(g), name + QStringLiteral(" ") + tr("copy"));
            if (const QString parent = m_groupParents.value(g); !parent.isEmpty())
                m_groupParents.insert(groups.value(g), regroup(parent));
        }
        return groups.value(g);
    };
    for (const Pipe &p : QList<Pipe>(m_pipes)) {
        if (!m_selection.contains(p.uuid))
            continue;
        Pipe c = p;
        c.uuid = newUuid();
        c.a += offset;
        c.b += offset;
        c.name = p.name + QStringLiteral(" ") + tr("copy");
        c.group = regroup(p.group);
        pipeCopies.insert(p.uuid, c.uuid);
        m_pipes.append(c);
        copies.append(c.uuid);
    }
    for (const Fixture &f : QList<Fixture>(m_fixtures)) {
        const bool onCopiedPipe = pipeCopies.contains(f.pipe);
        if (!m_selection.contains(f.uuid) && !onCopiedPipe)
            continue;
        Fixture c = f;
        c.uuid = newUuid();
        c.pos += offset;
        c.address = 0;
        c.fixtureId = 0;
        c.pipe = pipeCopies.value(f.pipe);
        c.group = regroup(f.group);
        if (c.pipe.isEmpty())
            attachToPipe(c, kSnap);
        m_fixtures.append(c);
        copies.append(c.uuid);
    }
    for (const Tape &t : QList<Tape>(m_tapes)) {
        if (!m_selection.contains(t.uuid))
            continue;
        Tape c = t;
        c.uuid = newUuid();
        c.a += offset;
        c.b += offset;
        c.group = regroup(t.group);
        m_tapes.append(c);
        copies.append(c.uuid);
    }
    m_selection = copies;
    emit selectionChanged();
    commit();
}

namespace {
constexpr auto kClipboardMime = "application/x-lxplot";
}

bool Plan::copySelection() {
    QJsonArray pipes, fixtures;
    QSet<QString> pipeIds;
    for (const Pipe &p : std::as_const(m_pipes))
        if (m_selection.contains(p.uuid)) {
            pipes.append(pipeToJson(p));
            pipeIds.insert(p.uuid);
        }
    for (const Fixture &f : std::as_const(m_fixtures))
        if (m_selection.contains(f.uuid) || pipeIds.contains(f.pipe))
            fixtures.append(fixtureToJson(f));
    QJsonArray tapes;
    for (const Tape &t : std::as_const(m_tapes))
        if (m_selection.contains(t.uuid))
            tapes.append(tapeToJson(t));
    if (pipes.isEmpty() && fixtures.isEmpty() && tapes.isEmpty())
        return false;
    QJsonObject names, parents;
    for (const QJsonArray &list : {pipes, fixtures, tapes})
        for (const QJsonValue &v : list)
            for (const QString &g : groupChain(v.toObject().value(QStringLiteral("group")).toString())) {
                if (m_groupNames.contains(g))
                    names.insert(g, m_groupNames.value(g));
                if (m_groupParents.contains(g))
                    parents.insert(g, m_groupParents.value(g));
            }
    const QByteArray data = QJsonDocument(QJsonObject{
        {QStringLiteral("format"), QStringLiteral("lxplot-clipboard")},
        {QStringLiteral("pipes"), pipes},
        {QStringLiteral("fixtures"), fixtures},
        {QStringLiteral("tapes"), tapes},
        {QStringLiteral("groupNames"), names.isEmpty() ? QJsonValue() : QJsonValue(names)},
        {QStringLiteral("groupParents"), parents.isEmpty() ? QJsonValue() : QJsonValue(parents)},
    }).toJson(QJsonDocument::Compact);
    auto *mime = new QMimeData;
    mime->setData(QString::fromLatin1(kClipboardMime), data);
    mime->setText(QString::fromUtf8(data));
    QGuiApplication::clipboard()->setMimeData(mime);
    m_pastes = 0;
    return true;
}

bool Plan::cutSelection() {
    if (!copySelection())
        return false;
    deleteSelection();
    // Pasting a cut puts it back where it was.
    m_pastes = -1;
    return true;
}

bool Plan::paste(const QVariant &at) {
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    if (!mime)
        return false;
    const QByteArray data = mime->hasFormat(QString::fromLatin1(kClipboardMime))
        ? mime->data(QString::fromLatin1(kClipboardMime)) : mime->text().toUtf8();
    const QJsonObject json = QJsonDocument::fromJson(data).object();
    if (json.value(QStringLiteral("format")).toString() != QLatin1String("lxplot-clipboard"))
        return false;

    QList<Pipe> pipes;
    QList<Fixture> fixtures;
    for (const QJsonValue &v : json.value(QStringLiteral("pipes")).toArray())
        pipes.append(pipeFromJson(v.toObject()));
    QList<Tape> tapes;
    for (const QJsonValue &v : json.value(QStringLiteral("tapes")).toArray())
        tapes.append(tapeFromJson(v.toObject()));
    QStringList missing;
    for (const QJsonValue &v : json.value(QStringLiteral("fixtures")).toArray()) {
        Fixture f = fixtureFromJson(v.toObject());
        if (m_library && !m_library->type(f.type)) {
            if (!missing.contains(f.type))
                missing.append(f.type);
            continue;
        }
        fixtures.append(f);
    }
    if (pipes.isEmpty() && fixtures.isEmpty() && tapes.isEmpty()) {
        if (!missing.isEmpty())
            fail(tr("%1 is not in the library").arg(missing.join(QStringLiteral(", "))));
        return false;
    }

    // Where it goes: centered on the point, or a step further for each paste.
    QPointF offset;
    if (at.isValid() && at.canConvert<QPointF>()) {
        double x1 = 1e12, y1 = 1e12, x2 = -1e12, y2 = -1e12;
        auto add = [&](const QPointF &p) {
            x1 = std::min(x1, p.x()); y1 = std::min(y1, p.y());
            x2 = std::max(x2, p.x()); y2 = std::max(y2, p.y());
        };
        for (const Pipe &p : std::as_const(pipes)) { add(p.a); add(p.b); }
        for (const Tape &t : std::as_const(tapes)) { add(t.a); add(t.b); }
        for (const Fixture &f : std::as_const(fixtures))
            add(f.pos);
        offset = at.toPointF() - QPointF((x1 + x2) / 2, (y1 + y2) / 2);
    } else {
        ++m_pastes;
        offset = QPointF(500, -500) * m_pastes;
    }

    checkpoint();
    QHash<QString, QString> pipeCopies;
    QHash<QString, QString> groups;
    // Names the copied groups had, kept with them.
    const QJsonObject names = json.value(QStringLiteral("groupNames")).toObject();
    const QJsonObject parents = json.value(QStringLiteral("groupParents")).toObject();
    std::function<QString(const QString &)> regroup = [&](const QString &g) {
        if (g.isEmpty())
            return QString();
        if (!groups.contains(g)) {
            groups.insert(g, newUuid());
            if (const QString parent = parents.value(g).toString(); !parent.isEmpty() && parent != g)
                m_groupParents.insert(groups.value(g), regroup(parent));
            QString name = names.value(g).toString();
            if (!name.isEmpty()) {
                const QList<QString> taken = m_groupNames.values();
                if (taken.contains(name))
                    name += QStringLiteral(" ") + tr("copy");
                m_groupNames.insert(groups.value(g), name);
            }
        }
        return groups.value(g);
    };
    QStringList copies;
    for (Pipe p : std::as_const(pipes)) {
        const QString old = p.uuid;
        p.uuid = newUuid();
        p.a += offset;
        p.b += offset;
        p.layer = m_currentLayer;
        p.group = regroup(p.group);
        // A copy beside its original is told apart by its name.
        if (std::any_of(m_pipes.cbegin(), m_pipes.cend(), [&](const Pipe &x) { return x.name == p.name; }))
            p.name += QStringLiteral(" ") + tr("copy");
        pipeCopies.insert(old, p.uuid);
        m_pipes.append(p);
        copies.append(p.uuid);
    }
    for (Fixture f : std::as_const(fixtures)) {
        f.uuid = newUuid();
        f.pos += offset;
        f.layer = m_currentLayer;
        f.fixtureId = 0;
        f.address = 0;
        f.pipe = pipeCopies.value(f.pipe);
        f.group = regroup(f.group);
        if (f.pipe.isEmpty())
            attachToPipe(f, kSnap);
        m_fixtures.append(f);
        copies.append(f.uuid);
    }
    for (Tape t : std::as_const(tapes)) {
        t.uuid = newUuid();
        t.a += offset;
        t.b += offset;
        t.layer = m_currentLayer;
        t.group = regroup(t.group);
        m_tapes.append(t);
        copies.append(t.uuid);
    }
    m_selection = copies;
    emit selectionChanged();
    commit();
    if (!missing.isEmpty())
        emit notice(tr("Left out, not in the library: %1").arg(missing.join(QStringLiteral(", "))));
    return true;
}

void Plan::rotateSelection(double degrees, const QString &view) {
    if (m_selection.isEmpty())
        return;
    checkpoint();
    applyTurn(degrees, view);
    commit();
}

namespace {
// A pipe's run as `view` shows it, (u, v) in mm.
QPointF runInView(const Pipe &p, const QString &view) {
    return Plan::project(view, p.b3()) - Plan::project(view, p.a3());
}
// Its slope there, -90 to 90°: a truss has no way along it.
double slopeOf(const QPointF &d) {
    double a = qRadiansToDegrees(std::atan2(d.y(), d.x()));
    if (a > 90)
        a -= 180;
    else if (a <= -90)
        a += 180;
    return a;
}
} // namespace

const Pipe *Plan::axisPipe(const QString &view) const {
    const Pipe *best = nullptr;
    double longest = 0;
    for (const QString &uuid : m_selection) {
        const Pipe *p = pipe(uuid);
        if (!p || p->isCorner() || p->isStand())
            continue;
        const QPointF d = runInView(*p, view);
        const double l = std::hypot(d.x(), d.y());
        if (l < 1)
            continue;
        if (p->uuid == m_axisPipe)
            return p;
        if (l > longest + 0.5) {
            longest = l;
            best = p;
        }
    }
    return best;
}

QVariant Plan::axisAngle(const QString &view) const {
    const Pipe *p = axisPipe(view);
    return p ? QVariant(qRound(slopeOf(runInView(*p, view)) * 10) / 10.0) : QVariant();
}

void Plan::setAxisPipe(const QString &uuid) {
    m_axisPipe = uuid;
    updateSelectionInfo();
}

void Plan::setAxisAngle(double degrees, const QString &view) {
    const Pipe *p = axisPipe(view);
    if (!p)
        return;
    const double turn = std::remainder(degrees - slopeOf(runInView(*p, view)), 180.0);
    if (std::abs(turn) < 1e-6)
        return;
    const QString uuid = p->uuid;
    checkpoint();
    applyTurn(turn, view);
    // The view's turn may run the other way round its angles.
    if (const Pipe *q = pipe(uuid); q && std::abs(std::remainder(degrees - slopeOf(runInView(*q, view)), 180.0)) > 0.01)
        applyTurn(-2 * turn, view);
    commit();
}

void Plan::beginTurn(const QString &view) {
    if (m_selection.isEmpty() || m_turning)
        return;
    checkpoint();
    m_turnView = view;
    m_turnPipes = m_pipes;
    m_turnFixtures = m_fixtures;
    m_turnTapes = m_tapes;
    m_turning = true;
}

void Plan::turnBy(double degrees) {
    if (!m_turning)
        return;
    m_pipes = m_turnPipes;
    m_fixtures = m_turnFixtures;
    m_tapes = m_turnTapes;
    applyTurn(degrees, m_turnView);
    ++m_revision;
    emit changed();
}

void Plan::endTurn() {
    if (!m_turning)
        return;
    m_turning = false;
    m_turnPipes.clear();
    m_turnFixtures.clear();
    m_turnTapes.clear();
    // Turned all the way back: nothing to undo.
    if (QJsonDocument(toJson()).toJson(QJsonDocument::Compact) == m_undo.last()) {
        m_undo.removeLast();
        return;
    }
    commit();
}

QVector3D Plan::selectionPivot() const {
    double lo[3] = {1e18, 1e18, 1e18}, hi[3] = {-1e18, -1e18, -1e18};
    auto add = [&](double x, double y, double z) {
        const double v[3] = {x, y, z};
        for (int i = 0; i < 3; ++i) {
            lo[i] = std::min(lo[i], v[i]);
            hi[i] = std::max(hi[i], v[i]);
        }
    };
    QSet<QString> pipes;
    for (const Pipe &p : m_pipes)
        if (m_selection.contains(p.uuid)) {
            pipes.insert(p.uuid);
            const double mid = p.halfSection();
            for (const QVector3D &e : p.isCorner() ? p.legEnds3d() << p.a3() : QList<QVector3D>{p.a3(), p.b3()})
                add(e.x(), e.y(), e.z() + mid);
        }
    // What hangs on a selected truss turns about the truss, so it doesn't count.
    for (const Fixture &f : m_fixtures)
        if (m_selection.contains(f.uuid) && !pipes.contains(f.pipe))
            add(f.pos.x(), f.pos.y(), f.z);
    for (const Tape &t : m_tapes) {
        if (!m_selection.contains(t.uuid))
            continue;
        // One drawn in an elevation: where it is in the room, on the view's middle plane.
        const ViewAxes axes = viewAxes(t.view);
        for (const QPointF &q : t.outline()) {
            if (t.onPlan()) {
                add(q.x(), q.y(), t.hasVolume() ? t.base + t.tall / 2 : 0);
            } else {
                const QVector3D w = axes.right * float(q.x()) + axes.up * float(q.y());
                add(w.x(), w.y(), w.z());
            }
        }
    }
    if (lo[0] > hi[0])
        return {};
    return QVector3D(float((lo[0] + hi[0]) / 2), float((lo[1] + hi[1]) / 2), float((lo[2] + hi[2]) / 2));
}

// Turns about the view's axis: "top" the vertical, "front" the line the
// audience looks along, "side" the line across the stage; counter-clockwise
// as the view shows it. In doubles, so a quarter turn lands exactly.
void Plan::applyTurn(double degrees, const QString &view) {
    const bool top = !isElevation(view);
    // The world axis: the one pointing at the viewer.
    const QVector3D axis = viewAxes(view).toward;
    const QQuaternion turn = QQuaternion::fromAxisAndAngle(axis, float(degrees));

    bool eachInPlace = true;
    for (const QString &uuid : m_selection)
        if (!isFixture(uuid) || !groupId(uuid).isEmpty())
            eachInPlace = false;
    const bool loneTape = m_selection.size() == 1 && std::any_of(m_tapes.cbegin(), m_tapes.cend(), [&](const Tape &t) {
        return t.uuid == m_selection.first() && t.isTape();
    });
    const QVector3D c = selectionPivot();
    const QPointF pivot(c.x(), c.y());
    // A point turned about the pivot, as (x, y, z).
    auto turnPoint = [&](double x, double y, double z) {
        if (top) {
            const QPointF p = rotated(QPointF(x, y), pivot, degrees);
            return std::array<double, 3>{p.x(), p.y(), z};
        }
        // In the view's plane, counter-clockwise as it shows it; its depth kept.
        const ViewAxes v = viewAxes(view);
        auto dot = [](const QVector3D &axis, double px, double py, double pz) {
            return axis.x() * px + axis.y() * py + axis.z() * pz;
        };
        const double dx = x - c.x(), dy = y - c.y(), dz = z - c.z();
        const QPointF uv = rotated(QPointF(dot(v.right, dx, dy, dz), dot(v.up, dx, dy, dz)), QPointF(), degrees);
        const double depth = dot(v.toward, dx, dy, dz);
        auto back = [&](int k) {
            return c[k] + v.right[k] * uv.x() + v.up[k] * uv.y() + v.toward[k] * depth;
        };
        return std::array<double, 3>{back(0), back(1), back(2)};
    };
    auto aim = [&](Fixture &f) {
        if (top)
            f.rotation = std::fmod(f.rotation + degrees + 360, 360);
        else
            f.setOrientation(turn * f.orientation());
    };

    if (eachInPlace) {
        for (Fixture &f : m_fixtures)
            if (m_selection.contains(f.uuid))
                aim(f);
        return;
    }

    // Pipes turn whole, about the same middle: in the plan's plane they keep
    // their slope and roll; otherwise they tip, slope, stand up or roll, as the
    // turn takes them, so a frame of trusses stays a frame.
    QSet<QString> turnedPipes;
    for (Pipe &p : m_pipes) {
        if (!m_selection.contains(p.uuid))
            continue;
        turnedPipes.insert(p.uuid);
        if (top) {
            p.a = rotated(p.a, pivot, degrees);
            p.b = rotated(p.b, pivot, degrees);
            continue;
        }
        QVector3D along, across, up;
        p.frame(&along, &across, &up);
        const double mid = p.halfSection();
        const auto from = turnPoint(p.a.x(), p.a.y(), p.height + mid);
        const auto to = turnPoint(p.b.x(), p.b.y(), p.height + p.rise + mid);
        p.a = QPointF(from[0], from[1]);
        p.b = QPointF(to[0], to[1]);
        p.height = from[2] - mid;
        p.rise = to[2] - from[2];
        // Crumbs of the arithmetic are not a slope.
        if (std::abs(p.rise) < 1e-6)
            p.rise = 0;
        p.setAcross(turn.rotatedVector(across));
    }
    for (Fixture &f : m_fixtures) {
        // What hangs on a turning pipe goes round with it, those keeping their aim still pointing as they did.
        if (!f.pipe.isEmpty() && turnedPipes.contains(f.pipe)) {
            const auto to = turnPoint(f.pos.x(), f.pos.y(), f.z);
            f.pos = QPointF(to[0], to[1]);
            f.z = to[2];
            if (!f.fixedAim)
                aim(f);
            continue;
        }
        if (!m_selection.contains(f.uuid))
            continue;
        const auto to = turnPoint(f.pos.x(), f.pos.y(), f.z);
        if (QLineF(QPointF(to[0], to[1]), f.pos).length() > 0.5 || std::abs(to[2] - f.z) > 0.5)
            f.pipe.clear();
        f.pos = QPointF(to[0], to[1]);
        f.z = std::max(0.0, to[2]);
        aim(f);
    }
    for (Tape &t : m_tapes) {
        if (!m_selection.contains(t.uuid))
            continue;
        if (!t.onPlan()) {
            // Drawn in an elevation: turned in it when it is the one turning.
            if (t.view != view)
                continue;
            const QPointF about = project(view, c);
            t.a = rotated(t.a, about, degrees);
            t.b = rotated(t.b, about, degrees);
            if (t.isArea())
                t.rotation = std::fmod(t.rotation + degrees + 360, 360);
            continue;
        }
        if (top) {
            // A measuring tape alone turns about its 0, which stays where it was laid.
            const QPointF about = loneTape ? t.zero() : pivot;
            t.a = rotated(t.a, about, degrees);
            t.b = rotated(t.b, about, degrees);
            if (t.isArea())
                t.rotation = std::fmod(t.rotation + degrees + 360, 360);
        } else if (t.hasVolume()) {
            // Boxes and drapes keep level: their middle goes round.
            const QPointF m = t.zero();
            const auto to = turnPoint(m.x(), m.y(), t.base + t.tall / 2);
            const QPointF shift = QPointF(to[0], to[1]) - m;
            t.a += shift;
            t.b += shift;
            t.base = std::max(0.0, to[2] - t.tall / 2);
        }
    }
}

QVariantMap Plan::readPatch(const QString &text, int universe) {
    const QString t = text.trimmed();
    if (t.isEmpty() || t == QLatin1String("0") || t == QLatin1String("-") || t == QStringLiteral("—"))
        return {{QStringLiteral("universe"), std::max(1, universe)}, {QStringLiteral("address"), 0}};
    static const QRegularExpression split(QStringLiteral("^(\\d+)\\s*[./:]\\s*(\\d+)$"));
    static const QRegularExpression whole(QStringLiteral("^\\d+$"));
    int u = 0, a = 0;
    if (const QRegularExpressionMatch m = split.match(t); m.hasMatch()) {
        u = m.captured(1).toInt();
        a = m.captured(2).toInt();
    } else if (whole.match(t).hasMatch()) {
        const int n = t.toInt();
        if (n <= 512) {
            u = std::max(1, universe);
            a = n;
        } else {
            u = (n - 1) / 512 + 1;
            a = (n - 1) % 512 + 1;
        }
    }
    if (u < 1 || u > 63999 || a < 1 || a > 512)
        return {};
    return {{QStringLiteral("universe"), u}, {QStringLiteral("address"), a}};
}

bool Plan::setFixtureValue(const QString &uuid, const QString &key, const QString &text) {
    Fixture *f = fixture(uuid);
    if (!f)
        return false;
    checkpoint();
    const QByteArray before = m_undo.last();
    bool ok = true;
    if (key == QLatin1String("patch")) {
        const QVariantMap p = readPatch(text, f->universe);
        ok = !p.isEmpty();
        if (ok) {
            f->universe = p.value(QStringLiteral("universe")).toInt();
            f->address = p.value(QStringLiteral("address")).toInt();
        }
    } else if (key == QLatin1String("fixtureId") || key == QLatin1String("unit")) {
        const int n = text.trimmed().isEmpty() ? 0 : text.trimmed().toInt(&ok);
        ok = ok && n >= 0;
        if (ok)
            (key == QLatin1String("unit") ? f->unit : f->fixtureId) = n;
    } else if (key == QLatin1String("name")) {
        f->name = text.trimmed();
    } else if (key == QLatin1String("gel")) {
        f->gel = text.trimmed();
    } else {
        ok = false;
    }
    if (!ok || QJsonDocument(toJson()).toJson(QJsonDocument::Compact) == before) {
        m_undo.removeLast();
        return ok;
    }
    commit();
    return true;
}

void Plan::setSelected(const QString &key, const QVariant &value) {
    if (m_selection.isEmpty())
        return;
    checkpoint();
    const QByteArray before = m_undo.last();
    for (Hoist &h : m_hoists) {
        if (!m_selection.contains(h.uuid))
            continue;
        if (key == QLatin1String("name")) h.name = value.toString();
        else if (key == QLatin1String("capacity") && value.toDouble() > 0) {
            // Its weight still the estimate: the new limit's.
            if (std::abs(h.weight - Hoist::estimatedWeight(h.capacity)) < 0.01)
                h.weight = Hoist::estimatedWeight(value.toDouble());
            if (std::abs(h.chainKgPerM - Hoist::chainKgPerMeter(h.capacity)) < 0.001)
                h.chainKgPerM = Hoist::chainKgPerMeter(value.toDouble());
            h.capacity = value.toDouble();
        }
        else if (key == QLatin1String("at")) {
            const Pipe *on = pipe(h.pipe);
            h.at = std::clamp(value.toDouble(), 0.0, on ? on->trueLength() : 0.0);
            h.anchor = plumbAnchor(h, h.anchor.z()); // moved along: hung straight over it again
        }
        else if (key == QLatin1String("anchorHeight") && value.toDouble() > hoistPoint(h).z())
            h.anchor.setZ(float(value.toDouble()));
        else if (key == QLatin1String("anchorX")) h.anchor.setX(float(value.toDouble()));
        else if (key == QLatin1String("anchorY")) h.anchor.setY(float(value.toDouble()));
        else if (key == QLatin1String("plumb")) h.anchor = plumbAnchor(h, h.anchor.z());
        else if (key == QLatin1String("climbing")) h.climbing = value.toBool();
        else if (key == QLatin1String("weight") && value.toDouble() >= 0) h.weight = value.toDouble();
        else if (key == QLatin1String("chainKgPerMeter") && value.toDouble() >= 0) h.chainKgPerM = value.toDouble();
        else if (key == QLatin1String("chainKg") && value.toDouble() >= 0) {
            // Its chain in all: a metre's, over the chain's length from its anchor.
            const double metres = (h.anchor - hoistPoint(h)).length() / 1000;
            if (metres > 0.01)
                h.chainKgPerM = value.toDouble() / metres;
        }
    }
    for (Fixture *f : selectedFixtures()) {
        if (key == QLatin1String("name")) f->name = value.toString();
        else if (key == QLatin1String("mode")) f->mode = value.toString();
        else if (key == QLatin1String("fixtureId")) f->fixtureId = std::max(0, value.toInt());
        else if (key == QLatin1String("unit")) f->unit = std::max(0, value.toInt());
        else if (key == QLatin1String("universe")) f->universe = std::clamp(value.toInt(), 1, 63999);
        else if (key == QLatin1String("address")) f->address = std::clamp(value.toInt(), 0, 512);
        else if (key == QLatin1String("z")) {
            // On a stand: its top goes there, and the fixture with it.
            const auto stand = std::find_if(m_pipes.begin(), m_pipes.end(), [&](const Pipe &p) { return p.uuid == f->pipe; });
            if (stand != m_pipes.end() && stand->isStand())
                setStandTop(*stand, value.toDouble());
            else
                f->z = value.toDouble();
        }
        else if (key == QLatin1String("rotation")) f->rotation = std::fmod(value.toDouble() + 360, 360);
        else if (key == QLatin1String("tilt")) f->tilt = std::remainder(value.toDouble(), 360.0);
        else if (key == QLatin1String("roll")) f->roll = std::remainder(value.toDouble(), 360.0);
        else if (key == QLatin1String("fixedAim")) f->fixedAim = value.toBool();
        else if (key == QLatin1String("standing")) {
            // Put down on the floor, or hung back up on the pipe above, if any.
            if (value.toBool() && !f->standing) {
                f->standing = true;
                f->pipe.clear();
                f->z = 0;
            } else if (!value.toBool() && f->standing) {
                f->standing = false;
                attachToPipe(*f, kSnap);
            }
        }
        else if (key == QLatin1String("gel")) f->gel = value.toString();
        else if (key == QLatin1String("layer")) {
            if (std::any_of(m_layers.cbegin(), m_layers.cend(), [&](const Layer &l) { return l.uuid == value.toString(); }))
                f->layer = value.toString();
        }
        else if (key == QLatin1String("color")) {
            const QColor c(value.toString());
            f->color = c.isValid() ? c.name() : QString();
        }
        else if (key == QLatin1String("purpose")) f->purpose = value.toString();
        else if (key == QLatin1String("x") && m_selection.size() == 1) { f->pos.setX(value.toDouble()); f->pipe.clear(); }
        else if (key == QLatin1String("y") && m_selection.size() == 1) { f->pos.setY(value.toDouble()); f->pipe.clear(); }
        else if (key == QLatin1String("type")) {
            const GdtfType *t = m_library ? m_library->type(value.toString()) : nullptr;
            if (t) {
                f->type = t->fileName;
                if (t->modeIndex(f->mode) < 0)
                    f->mode = t->modes.isEmpty() ? QString() : t->modes.first().name;
            }
        }
    }
    for (Tape &t : m_tapes) {
        if (!m_selection.contains(t.uuid))
            continue;
        if (key == QLatin1String("color")) {
            const QColor c(value.toString());
            t.color = c.isValid() ? c.name() : QString();
        } else if (key == QLatin1String("layer") && layer(value.toString())) {
            t.layer = value.toString();
        } else if (key == QLatin1String("text") && t.isAnnotation()) {
            t.text = value.toString();
        } else if (key == QLatin1String("textSize") && t.isAnnotation() && value.toDouble() > 0) {
            t.textSize = std::clamp(value.toDouble(), 0.4, 5.0);
        } else if (key == QLatin1String("offset") && t.isDimension()) {
            t.offset = value.toDouble();
        } else if (key == QLatin1String("arrow") && t.isNote()) {
            // An arrow out to its lower right, or none.
            t.b = value.toBool() ? t.a + QPointF(1000, -1000) : t.a;
        } else if (key == QLatin1String("centered") && t.isTape()) {
            t.centered = value.toBool();
        } else if (key == QLatin1String("filled") && t.isArea()) {
            t.filled = value.toBool();
        } else if (key == QLatin1String("stage") && t.isBox()) {
            t.stage = value.toBool();
        } else if (key == QLatin1String("heightHidden") && t.isBox()) {
            t.heightHidden = value.toBool();
        } else if (key == QLatin1String("base") && t.hasVolume()) {
            t.base = std::max(0.0, value.toDouble());
        } else if (key == QLatin1String("tall") && (t.hasVolume() || t.isDoor()) && value.toDouble() > 0) {
            t.tall = value.toDouble();
        } else if (key == QLatin1String("role") && t.isBox() && (value.toString().isEmpty() || Tape::knownRole(value.toString()))) {
            t.role = value.toString();
            // No longer a line array: a plain volume where it was.
            if (t.role != QLatin1String("array")) {
                t.arrayModel.clear();
                t.arraySplays.clear();
                t.arrayCount = 0;
            }
            if (t.role != QLatin1String("sub"))
                t.subModel.clear();
            if (t.role != QLatin1String("prop"))
                t.propModel.clear();
        } else if (key == QLatin1String("flip") && (t.isDoor() || t.isBarrier())) {
            t.flip = value.toBool();
        } else if ((key == QLatin1String("x") || key == QLatin1String("y")) && m_selection.size() == 1) {
            // Its middle put there; it keeps its size and turn.
            const QPointF c = t.middle();
            const QPointF d = key == QLatin1String("x") ? QPointF(value.toDouble() - c.x(), 0) : QPointF(0, value.toDouble() - c.y());
            t.a += d;
            t.b += d;
        } else if ((key == QLatin1String("width") || key == QLatin1String("height")) && t.isArea() && value.toDouble() > 0) {
            const QSizeF s = t.size();
            if (key == QLatin1String("width"))
                t.setSize(value.toDouble(), s.height());
            else
                t.setSize(s.width(), value.toDouble());
        } else if (key == QLatin1String("rotation") && t.isArea()) {
            const double turn = std::remainder(value.toDouble() - t.rotation, 360.0);
            const QPointF z = t.zero();
            t.a = rotated(t.a, z, turn);
            t.b = rotated(t.b, z, turn);
            t.rotation = std::fmod(value.toDouble() + 360, 360);
        } else if (key == QLatin1String("angle") && !t.isArea()) {
            const double turn = std::remainder(value.toDouble() - t.angle(), 360.0);
            const QPointF z = t.zero();
            t.a = rotated(t.a, z, turn);
            t.b = rotated(t.b, z, turn);
        } else if (key == QLatin1String("length") && value.toDouble() > 0 && !t.isArea()) {
            // Keeps where its zero is and the way it runs.
            const double len = t.length();
            const QPointF dir = len > 0 ? (t.b - t.a) / len : QPointF(1, 0);
            if (t.centered) {
                const QPointF c = (t.a + t.b) / 2;
                t.a = c - dir * value.toDouble() / 2;
                t.b = c + dir * value.toDouble() / 2;
            } else {
                t.b = t.a + dir * value.toDouble();
            }
        }
    }
    // A pipe of a structure renames the structure (its head), unless named on its own.
    // "position" renames the pipes' positions only, whatever else is picked with them.
    const bool renaming = key == QLatin1String("name") || key == QLatin1String("position");
    const QHash<QString, int> heads = renaming || key == QLatin1String("ownName") ? structureHeads() : QHash<QString, int>();
    // Plain pipes' weight given in all: over all their lengths together.
    double plainLength = 0;
    for (const Pipe &p : std::as_const(m_pipes))
        if (m_selection.contains(p.uuid) && p.truss.isEmpty() && !p.isStand())
            plainLength += p.trueLength();
    for (Pipe &p : m_pipes) {
        if (!m_selection.contains(p.uuid))
            continue;
        if (renaming || (key == QLatin1String("ownName") && value.toBool() && !p.ownName)) {
            // Every piece of the structure keeps its name, so whichever names it next has it.
            const int head = heads.value(p.uuid, int(&p - m_pipes.data()));
            const QString name = renaming ? value.toString() : m_pipes[head].name;
            if (p.ownName)
                p.name = name;
            else
                for (Pipe &other : m_pipes)
                    if (!other.ownName && heads.value(other.uuid) == head)
                        other.name = name;
            if (key == QLatin1String("ownName"))
                p.ownName = true;
        } else if (key == QLatin1String("ownName")) {
            p.ownName = value.toBool();
        } else if (key == QLatin1String("labelHidden")) {
            p.labelHidden = value.toBool();
        } else if (key == QLatin1String("color")) {
            const QColor c(value.toString());
            p.color = c.isValid() ? c.name() : QString();
        } else if (key == QLatin1String("roll") && !p.isCorner()) {
            // Its fixtures go round with it, about the middle of its section; those keeping their aim still point as they did.
            QVector3D along, across, up;
            p.frame(&along, &across, &up);
            const double turnBy = std::remainder(value.toDouble(), 360.0) - p.roll;
            p.roll = std::remainder(value.toDouble(), 360.0);
            const QQuaternion turn = QQuaternion::fromAxisAndAngle(along, float(turnBy));
            // In doubles (Rodrigues), so turning back lands where it was.
            const double len = std::max(1e-9, p.trueLength());
            const double k[3] = {(p.b.x() - p.a.x()) / len, (p.b.y() - p.a.y()) / len, p.rise / len};
            const double o[3] = {p.a.x(), p.a.y(), p.height + p.halfSection()};
            const double ct = std::cos(qDegreesToRadians(turnBy)), st = std::sin(qDegreesToRadians(turnBy));
            for (Fixture &f : m_fixtures) {
                if (f.pipe != p.uuid)
                    continue;
                const double v[3] = {f.pos.x() - o[0], f.pos.y() - o[1], f.z - o[2]};
                const double kv = k[0] * v[0] + k[1] * v[1] + k[2] * v[2];
                const double kx[3] = {k[1] * v[2] - k[2] * v[1], k[2] * v[0] - k[0] * v[2], k[0] * v[1] - k[1] * v[0]};
                double r[3];
                for (int i = 0; i < 3; ++i)
                    r[i] = v[i] * ct + kx[i] * st + k[i] * kv * (1 - ct);
                f.pos = QPointF(o[0] + r[0], o[1] + r[1]);
                f.z = o[2] + r[2];
                if (!f.fixedAim)
                    f.setOrientation(turn * f.orientation());
            }
        } else if (key == QLatin1String("layer")) {
            if (layer(value.toString()))
                p.layer = value.toString();
        } else if (key == QLatin1String("pipeKgPerMeter") && value.toDouble() >= 0) {
            if (p.truss.isEmpty() && !p.isStand())
                p.kgPerMeter = value.toDouble();
        } else if (key == QLatin1String("pipeKg") && value.toDouble() >= 0) {
            // In all over its length: so much a metre.
            if (p.truss.isEmpty() && !p.isStand() && plainLength > 10)
                p.kgPerMeter = value.toDouble() / (plainLength / 1000);
        } else if (key == QLatin1String("truss")) {
            const TrussModel *model = TrussModel::find(value.toString());
            if (p.isCorner()) {
                // Only to a series with the same corner, on its legs.
                const TrussModel::Corner *c = model ? model->corner(p.corner, p.ways) : nullptr;
                if (c && p.length() > 0) {
                    p.truss = value.toString();
                    p.b = p.a + (p.b - p.a) / p.length() * c->leg;
                }
                continue;
            }
            p.truss = model ? value.toString() : QString();
            p.parts.clear();
            // Onto the chords of the new section, or back onto the pipe.
            for (Fixture &f : m_fixtures)
                if (f.pipe == p.uuid)
                    rehang(f, p);
        } else if (key == QLatin1String("height")) {
            p.height = value.toDouble();
            for (Fixture &f : m_fixtures)
                if (f.pipe == p.uuid)
                    rehang(f, p);
        } else if (key == QLatin1String("standTop") && p.isStand()) {
            setStandTop(p, value.toDouble());
        } else if (key == QLatin1String("length") && value.toDouble() > 0 && !p.isCorner()) {
            // Keeps the pipe's center and direction, slope and all.
            const double len = p.trueLength();
            const double scale = len > 0 ? value.toDouble() / len : 1;
            const QPointF c = p.center();
            const double midZ = p.height + p.rise / 2;
            if (len > 0) {
                p.a = c + (p.a - c) * scale;
                p.b = c + (p.b - c) * scale;
                p.rise *= scale;
                p.height = midZ - p.rise / 2;
            } else {
                p.a = c - QPointF(value.toDouble() / 2, 0);
                p.b = c + QPointF(value.toDouble() / 2, 0);
            }
            p.parts.clear();
        } else if ((key == QLatin1String("x") || key == QLatin1String("y")) && m_selection.size() == 1) {
            const QPointF c = p.center();
            const QPointF d = key == QLatin1String("x") ? QPointF(value.toDouble() - c.x(), 0) : QPointF(0, value.toDouble() - c.y());
            p.a += d;
            p.b += d;
            for (Fixture &f : m_fixtures)
                if (f.pipe == p.uuid)
                    f.pos += d;
        }
    }
    // Nothing changed (a field committed its own value): no undo step.
    if (QJsonDocument(toJson()).toJson(QJsonDocument::Compact) == before) {
        m_undo.removeLast();
        return;
    }
    commit();
}

void Plan::distributeSelection() {
    QList<Fixture *> list = selectedFixtures();
    if (list.size() < 2)
        return;
    const Pipe *p = pipe(list.first()->pipe);
    if (!p)
        return;
    for (Fixture *f : list)
        if (f->pipe != p->uuid)
            return;
    checkpoint();
    const QPointF dir = p->b - p->a;
    const double len2 = QPointF::dotProduct(dir, dir);
    std::sort(list.begin(), list.end(), [&](Fixture *x, Fixture *y) {
        return QPointF::dotProduct(x->pos - p->a, dir) < QPointF::dotProduct(y->pos - p->a, dir);
    });
    // Equal gaps, with half a gap at each end of the pipe, each on the chord it was on.
    const int n = int(list.size());
    const QPointF normal = len2 > 0 ? QPointF(-dir.y(), dir.x()) / std::sqrt(len2) : QPointF();
    for (int i = 0; i < n; ++i) {
        const double across = QPointF::dotProduct(list[i]->pos - p->a, normal);
        list[i]->pos = p->a + dir * ((i + 0.5) / n) + normal * across;
        rehang(*list[i], *p);
    }
    Q_UNUSED(len2);
    commit();
}

void Plan::spreadSelection(double u1, double v1, double u2, double v2, const QString &view) {
    QList<Fixture *> list = selectedFixtures();
    if (list.size() < 2)
        return;
    const bool top = !isElevation(view);
    const QVector3D right = viewAxes(view).right;
    auto inView = [&](const Fixture *f) {
        return top ? f->pos : Plan::project(view, QVector3D(float(f->pos.x()), float(f->pos.y()), float(f->z)));
    };
    const QPointF a(u1, v1), b(u2, v2), dir = b - a;
    if (QPointF::dotProduct(dir, dir) < 1)
        return;
    checkpoint();
    // In the order they come along the line; level, by their numbers.
    std::stable_sort(list.begin(), list.end(), [&](const Fixture *x, const Fixture *y) {
        const double dx = QPointF::dotProduct(inView(x) - a, dir), dy = QPointF::dotProduct(inView(y) - a, dir);
        return std::abs(dx - dy) > 1e-6 ? dx < dy : x->fixtureId < y->fixtureId;
    });
    const int n = int(list.size());
    for (int i = 0; i < n; ++i) {
        Fixture &f = *list[i];
        // Weighted, so the first and last land on the clicks exactly.
        const double t = double(i) / (n - 1);
        const QPointF at = a * (1 - t) + b * t;
        if (top) {
            f.pos = at;
            // Onto a pipe under it, as a drop there would; one on the floor
            // stays there, or onto a stand.
            {
                const QString before = f.pipe;
                attachToPipe(f, kSnap);
                if (f.pipe.isEmpty() && !before.isEmpty()) {
                    f.z = 0;
                    f.standing = true;
                }
            }
        } else {
            // Across the view to there, its depth kept.
            const double now = inView(&f).x();
            f.pos += QPointF(right.x(), right.y()) * (at.x() - now);
            f.z = std::max(0.0, at.y());
            f.pipe.clear();
        }
    }
    commit();
}

void Plan::alignSelection(const QString &axis) {
    const int k = axis == QLatin1String("y") ? 1 : axis == QLatin1String("z") ? 2 : 0;
    // Where each thing is on that axis: a fixture's position, a pipe's or a shape's middle.
    QList<double> values;
    for (const Fixture *f : selectedFixtures())
        values.append(k == 0 ? f->pos.x() : k == 1 ? f->pos.y() : f->z);
    for (const Pipe &p : m_pipes)
        if (m_selection.contains(p.uuid))
            values.append(k == 0 ? p.center().x() : k == 1 ? p.center().y() : p.height + p.rise / 2);
    for (const Tape &t : m_tapes)
        if (m_selection.contains(t.uuid) && (k < 2 || t.hasVolume()))
            values.append(k == 0 ? t.zero().x() : k == 1 ? t.zero().y() : t.base);
    if (values.size() < 2)
        return;
    double lo = values.first(), hi = lo;
    for (double v : values) {
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }
    const double target = (lo + hi) / 2;
    checkpoint();
    QSet<QString> movedPipes;
    for (Pipe &p : m_pipes) {
        if (!m_selection.contains(p.uuid))
            continue;
        movedPipes.insert(p.uuid);
        const double d = target - (k == 0 ? p.center().x() : k == 1 ? p.center().y() : p.height + p.rise / 2);
        const QPointF shift = k == 0 ? QPointF(d, 0) : k == 1 ? QPointF(0, d) : QPointF();
        p.a += shift;
        p.b += shift;
        if (k == 2)
            p.height += d;
        // What hangs on it goes with it.
        for (Fixture &f : m_fixtures)
            if (f.pipe == p.uuid) {
                f.pos += shift;
                if (k == 2)
                    f.z += d;
            }
    }
    for (Fixture *f : selectedFixtures()) {
        if (!f->pipe.isEmpty() && movedPipes.contains(f->pipe))
            continue;
        if (k == 2) {
            f->z = std::max(0.0, target);
            f->pipe.clear();
            continue;
        }
        if (k == 0)
            f->pos.setX(target);
        else
            f->pos.setY(target);
        // Still on its pipe if it can be, else onto one under it (one standing: a stand).
        {
            const QString before = f->pipe;
            attachToPipe(*f, kSnap);
            if (f->pipe.isEmpty() && !before.isEmpty()) {
                f->z = 0;
                f->standing = true;
            }
        }
    }
    for (Tape &t : m_tapes) {
        if (!m_selection.contains(t.uuid) || !t.onPlan())
            continue;
        if (k == 2) {
            if (t.hasVolume())
                t.base = std::max(0.0, target);
            continue;
        }
        const double d = target - (k == 0 ? t.zero().x() : t.zero().y());
        const QPointF shift = k == 0 ? QPointF(d, 0) : QPointF(0, d);
        t.a += shift;
        t.b += shift;
    }
    if (QJsonDocument(toJson()).toJson(QJsonDocument::Compact) == m_undo.last()) {
        m_undo.removeLast();
        return;
    }
    commit();
}

void Plan::autoNumber(int first) {
    QList<Fixture *> list = fixturesInScope();
    if (list.isEmpty())
        return;
    checkpoint();
    // In the order they were clicked; else downstage pipes first, and along a
    // pipe from left to right as the plan reads.
    const QList<Fixture *> clicked = clickedFixtures();
    auto pipeY = [this](const Fixture *f) {
        const Pipe *p = pipe(f->pipe);
        return p ? p->center().y() : f->pos.y();
    };
    std::stable_sort(list.begin(), list.end(), [&](Fixture *a, Fixture *b) {
        const bool pa = !a->pipe.isEmpty(), pb = !b->pipe.isEmpty();
        if (pa != pb)
            return pa;
        if (a->pipe != b->pipe) {
            if (std::abs(pipeY(a) - pipeY(b)) > 1)
                return pipeY(a) < pipeY(b);
            return a->pipe < b->pipe;
        }
        if (std::abs(a->pos.x() - b->pos.x()) > 1)
            return a->pos.x() < b->pos.x();
        return a->pos.y() < b->pos.y();
    });
    if (!clicked.isEmpty())
        list = clicked;
    QHash<QString, int> units;
    int id = std::max(1, first);
    for (Fixture *f : list) {
        f->fixtureId = id++;
        f->unit = ++units[f->pipe];
    }
    commit();
}

void Plan::autoPatch(int universe, int address) {
    QList<Fixture *> list = fixturesInScope();
    if (list.isEmpty())
        return;
    checkpoint();
    QSet<Fixture *> patching(list.cbegin(), list.cend());
    // In the order they were clicked; else by Fixture ID.
    std::stable_sort(list.begin(), list.end(), [](Fixture *a, Fixture *b) {
        const int ia = a->fixtureId > 0 ? a->fixtureId : INT_MAX, ib = b->fixtureId > 0 ? b->fixtureId : INT_MAX;
        return ia < ib;
    });
    if (const QList<Fixture *> clicked = clickedFixtures(); !clicked.isEmpty())
        list = clicked;
    // Addresses held by fixtures that keep their patch.
    auto taken = [&](int u, int from, int to) {
        for (const Fixture &f : m_fixtures) {
            if (patching.contains(const_cast<Fixture *>(&f)) || f.address <= 0 || f.universe != u)
                continue;
            const int end = f.address + footprint(f) - 1;
            if (from <= end && f.address <= to)
                return end;
        }
        return 0;
    };
    int u = std::max(1, universe), a = std::clamp(address, 1, 512);
    for (Fixture *f : list) {
        const int size = footprint(*f);
        for (int guard = 0; guard < 100000; ++guard) {
            if (a + size - 1 > 512) {
                ++u;
                a = 1;
                continue;
            }
            const int blockedUntil = taken(u, a, a + size - 1);
            if (blockedUntil == 0)
                break;
            a = blockedUntil + 1;
        }
        f->universe = u;
        f->address = a;
        a += size;
    }
    commit();
}

int Plan::nextFreeAddress(int universe) const {
    QSet<QString> moving(m_selection.cbegin(), m_selection.cend());
    int total = 0, first = 0;
    for (const Fixture &f : m_fixtures)
        if (moving.isEmpty() || moving.contains(f.uuid)) {
            total += footprint(f);
            if (first == 0)
                first = footprint(f);
        }
    if (total == 0)
        return 0;
    QList<bool> used(513, false);
    for (const Fixture &f : m_fixtures) {
        if (f.address <= 0 || f.universe != universe || (moving.isEmpty() ? false : moving.contains(f.uuid)))
            continue;
        if (moving.isEmpty())
            continue; // every fixture repatched: the universe is all free
        for (int a = f.address; a < f.address + footprint(f) && a <= 512; ++a)
            used[a] = true;
    }
    const auto fits = [&](int size) {
        for (int a = 1; a + size - 1 <= 512; ++a) {
            bool free = true;
            for (int b = a; b < a + size && free; ++b)
                free = !used[b];
            if (free)
                return a;
        }
        return 0;
    };
    if (const int a = fits(total))
        return a;
    return fits(first);
}

void Plan::unpatchSelection() {
    QList<Fixture *> list = selectedFixtures();
    if (list.isEmpty())
        return;
    checkpoint();
    for (Fixture *f : list)
        f->address = 0;
    commit();
}

int Plan::unpatchNode(const QString &node) {
    if (node.isEmpty())
        return 0;
    const bool group = liveGroups().contains(node);
    QList<Fixture *> list;
    for (Fixture &f : m_fixtures)
        if (f.address > 0 && (group ? groupChain(f.group).contains(node) : f.uuid == node))
            list.append(&f);
    if (list.isEmpty())
        return 0;
    checkpoint();
    for (Fixture *f : std::as_const(list))
        f->address = 0;
    commit();
    return int(list.size());
}

QVariantList Plan::unpatchChoices(const QString &uuid) const {
    QVariantList out;
    QString in;
    const Fixture *fixture = nullptr;
    for (const Fixture &f : m_fixtures)
        if (f.uuid == uuid) { fixture = &f; in = f.group; }
    for (const Pipe &p : m_pipes)
        if (p.uuid == uuid) in = p.group;
    for (const Tape &t : m_tapes)
        if (t.uuid == uuid) in = t.group;
    if (fixture) {
        const GdtfType *t = m_library ? m_library->visual(fixture->type) : nullptr;
        QString name = !fixture->name.isEmpty() ? fixture->name : t ? t->name : tr("Fixture");
        if (fixture->fixtureId > 0)
            name += QStringLiteral(" · %1").arg(fixture->fixtureId);
        out.append(QVariantMap{{QStringLiteral("node"), uuid}, {QStringLiteral("label"), tr("This fixture (%1)").arg(name)},
                               {QStringLiteral("fixtures"), 1}, {QStringLiteral("patched"), fixture->address > 0 ? 1 : 0}});
    }
    const QHash<QString, QString> labels = groupLabels();
    for (const QString &g : groupChain(in)) {
        int fixtures = 0, patched = 0;
        for (const Fixture &f : m_fixtures)
            if (groupChain(f.group).contains(g)) {
                ++fixtures;
                patched += f.address > 0;
            }
        if (fixtures == 0)
            continue;
        const QString label = m_groupParents.contains(g) ? tr("Sub-group “%1”").arg(labels.value(g)) : tr("Group “%1”").arg(labels.value(g));
        out.append(QVariantMap{{QStringLiteral("node"), g}, {QStringLiteral("label"), label},
                               {QStringLiteral("fixtures"), fixtures}, {QStringLiteral("patched"), patched}});
    }
    return out;
}

bool Plan::isFixture(const QString &uuid) const {
    return std::any_of(m_fixtures.cbegin(), m_fixtures.cend(), [&](const Fixture &f) { return f.uuid == uuid; });
}

void Plan::liftSelectionBy(double dz) {
    if (!m_moving)
        return;
    for (Pipe &p : m_pipes)
        if (m_movePipeZ.contains(p.uuid))
            p.height = std::max(0.0, m_movePipeZ.value(p.uuid) + dz);
    for (Fixture &f : m_fixtures) {
        if (!m_moveZ.contains(f.uuid))
            continue;
        // On a pipe that moves: with it, still on it.
        if (!f.pipe.isEmpty() && m_movePipeZ.contains(f.pipe)) {
            f.z = m_moveZ.value(f.uuid) + std::max(-m_movePipeZ.value(f.pipe), dz);
            continue;
        }
        if (!m_selection.contains(f.uuid))
            continue;
        f.z = std::max(0.0, m_moveZ.value(f.uuid) + dz);
        if (std::abs(dz) > 0.5) {
            f.pipe.clear();
            m_lifted = true;
        } else {
            f.z = m_moveZ.value(f.uuid);
        }
    }
    for (Tape &t : m_tapes)
        if (m_moveBase.contains(t.uuid))
            t.base = std::max(0.0, m_moveBase.value(t.uuid) + dz);
    ++m_revision;
    emit changed();
}

void Plan::moveSelection3d(double dx, double dy, double dz) {
    moveSelectionBy(dx, dy);
    liftSelectionBy(dz);
}

void Plan::beginMove() {
    m_moveStart.clear();
    m_movePipe.clear();
    m_hungFlat.clear();
    for (const Fixture &f : std::as_const(m_fixtures))
        m_movePipe.insert(f.uuid, f.pipe);
    m_moveZ.clear();
    m_movePipeZ.clear();
    m_moveBase.clear();
    m_lifted = false;
    for (const Fixture &f : m_fixtures)
        m_moveZ.insert(f.uuid, f.z);
    for (const Pipe &p : m_pipes)
        if (m_selection.contains(p.uuid)) {
            m_moveStart.insert(p.uuid, {p.a, p.b});
            m_movePipeZ.insert(p.uuid, p.height);
        }
    for (const Tape &t : m_tapes)
        if (m_selection.contains(t.uuid) && t.hasVolume())
            m_moveBase.insert(t.uuid, t.base);
    for (const Fixture &f : m_fixtures)
        if (m_selection.contains(f.uuid) || m_moveStart.contains(f.pipe))
            m_moveStart.insert(f.uuid, {f.pos, QPointF()});
    for (const Tape &t : m_tapes)
        if (m_selection.contains(t.uuid))
            m_moveStart.insert(t.uuid, {t.a, t.b});
    if (m_moveStart.isEmpty())
        return;
    checkpoint();
    m_moving = true;
}

void Plan::moveSelectionBy(double dx, double dy) {
    if (!m_moving)
        return;
    const QPointF d(dx, dy);
    for (Pipe &p : m_pipes) {
        const auto it = m_moveStart.constFind(p.uuid);
        if (it != m_moveStart.constEnd()) {
            p.a = it->first + d;
            p.b = it->second + d;
        }
    }
    for (Fixture &f : m_fixtures) {
        const auto it = m_moveStart.constFind(f.uuid);
        if (it != m_moveStart.constEnd())
            f.pos = it->first + d;
    }
    for (Tape &t : m_tapes) {
        const auto it = m_moveStart.constFind(t.uuid);
        if (it == m_moveStart.constEnd())
            continue;
        // One drawn in an elevation moves only with a move in that view.
        const QPointF by = t.onPlan() ? d : t.view == m_moveView ? m_moveViewDelta : QPointF();
        t.a = it->first + by;
        t.b = it->second + by;
    }
    ++m_revision;
    emit changed();
}

void Plan::endMove(bool anyChord) {
    if (!m_moving)
        return;
    m_moving = false;
    // A fixture dropped near a pipe hangs on it; one dragged off is free.
    // Fixtures that moved with their pipe stay on it.
    for (Fixture &f : m_fixtures) {
        if (!m_moveStart.contains(f.uuid))
            continue;
        if (!f.pipe.isEmpty() && m_moveStart.contains(f.pipe))
            continue;
        // Hung on a chord already, from the laid-flat view.
        if (m_hungFlat.contains(f.uuid))
            continue;
        // Raised or lowered by hand: it stays at that height.
        if (m_lifted && m_selection.contains(f.uuid))
            continue;
        // One on the floor stays there, whatever it is dragged under, unless
        // onto a stand.
        const QString before = f.pipe;
        attachToPipe(f, kSnap, anyChord);
        if (f.pipe.isEmpty() && !before.isEmpty()) {
            f.z = 0;
            f.standing = true;
        }
    }
    m_moveStart.clear();
    if (QJsonDocument(toJson()).toJson(QJsonDocument::Compact) == m_undo.last()) {
        m_undo.removeLast();
        return;
    }
    commit();
}

void Plan::nudgeSelection(double dx, double dy) {
    beginMove();
    moveSelectionBy(dx, dy);
    endMove();
}

void Plan::moveSelectionInView(const QString &view, double du, double dv) {
    const ViewAxes axes = viewAxes(view);
    const QVector3D d = axes.right * float(du) + axes.up * float(dv);
    m_moveView = view;
    m_moveViewDelta = QPointF(du, dv);
    moveSelection3d(d.x(), d.y(), d.z());
    m_moveView.clear();
    m_moveViewDelta = QPointF();
}

void Plan::nudgeSelectionInView(const QString &view, double du, double dv) {
    beginMove();
    moveSelectionInView(view, du, dv);
    endMove();
}

void Plan::nudgeSelection3d(double dx, double dy, double dz) {
    beginMove();
    moveSelection3d(dx, dy, dz);
    endMove();
}

// ---------------------------------------------------------------- selection

namespace {

// The points something can be held on: a fixture's middle, a pipe's ends, legs
// and middle, a shape's corners, ends and middle, a note's arrow tip.
QList<QPointF> keyPoints(const Tape &t) {
    if (t.isNote())
        return {t.b};
    if (!t.isArea())
        return {t.a, t.b, (t.a + t.b) / 2};
    const QPolygonF o = t.outline();
    QList<QPointF> out;
    if (t.kind == QLatin1String("ellipse")) {
        for (int i = 0; i < o.size(); i += 18) // its four ends
            out.append(o[i]);
    } else {
        out = QList<QPointF>(o.cbegin(), o.cend());
    }
    out.append(t.middle());
    return out;
}

QList<QPointF> keyPoints(const Pipe &p) {
    QList<QPointF> out{p.a, p.b, p.center()};
    out.append(p.legEnds());
    return out;
}

// Where a point near `p` is held, among what is visible and not `moving`:
// a point of something, else the nearest along a pipe.
bool snapAmong(const Plan &plan, const QPointF &p, double tolerance, const QSet<QString> &moving, QPointF *to,
               double *distance) {
    double bestDistance = tolerance;
    bool found = false;
    auto consider = [&](const QPointF &q) {
        const double d = QLineF(p, q).length();
        if (d <= bestDistance) {
            bestDistance = d;
            *to = q;
            found = true;
        }
    };
    for (const Fixture &f : plan.fixtures())
        if (plan.isVisible(f) && !moving.contains(f.uuid))
            consider(f.pos);
    for (const Pipe &pipe : plan.pipes())
        if (plan.isVisible(pipe) && !moving.contains(pipe.uuid))
            for (const QPointF &q : keyPoints(pipe))
                consider(q);
    for (const Tape &t : plan.tapes())
        if (plan.isVisible(t) && t.onPlan() && !moving.contains(t.uuid))
            for (const QPointF &q : keyPoints(t))
                consider(q);
    // The drawing under the plan: the ends and corners of its lines.
    if (!found)
        found = plan.underlaySnap(p, bestDistance, to, &bestDistance);
    if (!found) {
        for (const Pipe &pipe : plan.pipes()) {
            if (!plan.isVisible(pipe) || moving.contains(pipe.uuid))
                continue;
            QPointF on;
            const double d = distanceToSegment(p, pipe.a, pipe.b, &on);
            if (d <= bestDistance) {
                bestDistance = d;
                *to = on;
                found = true;
            }
        }
    }
    if (distance)
        *distance = bestDistance;
    return found;
}

} // namespace

QVariantMap Plan::objectSnap(double x, double y, double tolerance, bool skipSelected) const {
    QPointF to;
    const QSet<QString> skipped = skipSelected ? QSet<QString>(m_selection.cbegin(), m_selection.cend()) : QSet<QString>();
    if (!snapAmong(*this, QPointF(x, y), tolerance, skipped, &to, nullptr))
        return {};
    return {{QStringLiteral("x"), to.x()}, {QStringLiteral("y"), to.y()}};
}

QVariantMap Plan::moveSnap(double dx, double dy, double tolerance) const {
    const QPointF d(dx, dy);
    const QVariantMap unchanged{{QStringLiteral("dx"), dx}, {QStringLiteral("dy"), dy}};
    if (!m_moving)
        return unchanged;
    // What moves (fixtures on a moved pipe with it) holds on nothing of its own.
    const QStringList keys = m_moveStart.keys();
    const QSet<QString> moving(keys.cbegin(), keys.cend());
    // The points of what moves, where the move puts them.
    QList<QPointF> points;
    for (const Fixture &f : m_fixtures)
        if (m_selection.contains(f.uuid) && m_moveStart.contains(f.uuid))
            points.append(m_moveStart.value(f.uuid).first + d);
    for (Pipe p : m_pipes)
        if (m_moveStart.contains(p.uuid)) {
            p.a = m_moveStart.value(p.uuid).first + d;
            p.b = m_moveStart.value(p.uuid).second + d;
            points.append(keyPoints(p));
        }
    for (Tape t : m_tapes)
        if (m_moveStart.contains(t.uuid)) {
            t.a = m_moveStart.value(t.uuid).first + d;
            t.b = m_moveStart.value(t.uuid).second + d;
            points.append(keyPoints(t));
        }
    double best = tolerance;
    QPointF from, to;
    bool found = false;
    for (const QPointF &p : std::as_const(points)) {
        QPointF q;
        double distance = 0;
        if (snapAmong(*this, p, best, moving, &q, &distance)) {
            best = distance;
            from = p;
            to = q;
            found = true;
        }
    }
    if (!found)
        return unchanged;
    const QPointF snapped = d + (to - from);
    return {{QStringLiteral("dx"), snapped.x()}, {QStringLiteral("dy"), snapped.y()},
            {QStringLiteral("x"), to.x()}, {QStringLiteral("y"), to.y()}};
}

QString Plan::itemAt(double x, double y, double tolerance) const {
    const QPointF p(x, y);
    // Hoists hang over everything: found first.
    QString best;
    double bestDistance = 1e12;
    for (const Hoist &h : m_hoists) {
        const Pipe *on = pipe(h.pipe);
        if (!on || !isVisible(*on))
            continue;
        const QVector3D at = hoistPoint(h);
        const double d = QLineF(p, QPointF(at.x(), at.y())).length();
        if (d <= 180 + tolerance && d < bestDistance) {
            bestDistance = d;
            best = h.uuid;
        }
    }
    if (!best.isEmpty())
        return best;
    // Fixtures sit on top of pipes, so they are found first.
    for (const Fixture &f : m_fixtures) {
        if (!isVisible(f))
            continue;
        const GdtfType *t = m_library ? m_library->visual(f.type) : nullptr;
        const QRectF b = t ? t->bounds() : QRectF(-0.15, -0.15, 0.3, 0.3);
        const double radius = std::max(b.width(), b.height()) * 500 + tolerance;
        const double d = QLineF(p, f.pos).length();
        if (d <= radius && d < bestDistance) {
            bestDistance = d;
            best = f.uuid;
        }
    }
    if (!best.isEmpty())
        return best;
    // A model is picked anywhere on it: its box is not drawn, only its shape.
    // Over the pipes it stands under; the highest first where they overlap.
    double bestTop = -1e12;
    for (const Tape &t : m_tapes) {
        if (!isVisible(t) || !t.isProp() || !t.onPlan())
            continue;
        const QPolygonF o = t.outline();
        double d = o.containsPoint(p, Qt::OddEvenFill) ? 0 : std::numeric_limits<double>::max();
        for (qsizetype k = 0; k < o.size() && d > 0; ++k)
            d = std::min(d, distanceToSegment(p, o[k], o[(k + 1) % o.size()], nullptr));
        if (d <= tolerance && t.base + t.tall > bestTop) {
            bestTop = t.base + t.tall;
            best = t.uuid;
        }
    }
    if (!best.isEmpty())
        return best;
    // Tapes lie over the pipes, so they come before them.
    for (const Tape &t : m_tapes) {
        if (!isVisible(t) || !t.isTape() || !t.onPlan())
            continue;
        double d = distanceToSegment(p, t.a, t.b, nullptr);
        // Or on its ticks and numbers, which stand on its left (upstage of one drawn left to right).
        const double len = QLineF(t.a, t.b).length();
        if (d > tolerance && len > 0) {
            const QPointF dir = (t.b - t.a) / len, left(-dir.y(), dir.x());
            const QPointF v = p - t.a;
            const double along = v.x() * dir.x() + v.y() * dir.y(), side = v.x() * left.x() + v.y() * left.y();
            if (along >= -tolerance && along <= len + tolerance && side >= 0 && side <= tolerance * 4)
                d = tolerance;
        }
        if (d <= tolerance && d < bestDistance) {
            bestDistance = d;
            best = t.uuid;
        }
    }
    if (!best.isEmpty())
        return best;
    for (const Pipe &pipe : m_pipes) {
        if (!isVisible(pipe))
            continue;
        double d = distanceToSegment(p, pipe.a, pipe.b, nullptr);
        for (const QPointF &end : pipe.legEnds())
            d = std::min(d, distanceToSegment(p, pipe.a, end, nullptr));
        // A truss is picked anywhere across its width, a stand on its base.
        const TrussModel *truss = TrussModel::find(pipe.truss);
        const StandBase *base = pipe.isStand() ? StandBase::find(pipe.base) : nullptr;
        const double reach = base ? base->diameter / 2 : truss ? truss->width / 2 : 0;
        if (d <= tolerance + reach && d < bestDistance) {
            bestDistance = d;
            best = pipe.uuid;
        }
    }
    if (!best.isEmpty())
        return best;
    // Shapes lie under everything: picked on their outline, or inside a filled one.
    for (int i = int(m_tapes.size()) - 1; i >= 0; --i) {
        const Tape &t = m_tapes[i];
        if (!isVisible(t) || t.isTape() || !t.onPlan())
            continue;
        const QPolygonF o = t.outline();
        double d = std::numeric_limits<double>::max();
        const int edges = t.isArea() ? int(o.size()) : 1;
        for (int k = 0; k < edges; ++k)
            d = std::min(d, distanceToSegment(p, o[k], o[(k + 1) % o.size()], nullptr));
        if (t.filled && t.isArea() && o.containsPoint(p, Qt::OddEvenFill))
            d = 0;
        if (d <= tolerance && d < bestDistance) {
            bestDistance = d;
            best = t.uuid;
        }
    }
    return best;
}

QString Plan::outerGroup(const QString &group) const {
    const QStringList chain = groupChain(group);
    return chain.isEmpty() ? QString() : chain.last();
}

QStringList Plan::groupChain(const QString &group) const {
    QStringList out;
    for (QString g = group; !g.isEmpty() && !out.contains(g); g = m_groupParents.value(g))
        out.append(g);
    return out;
}

QString Plan::groupPath(const QString &group, const QHash<QString, QString> &labels) const {
    QStringList chain = groupChain(group);
    std::reverse(chain.begin(), chain.end());
    QStringList names;
    for (const QString &g : std::as_const(chain))
        names.append(labels.value(g));
    return names.join(QStringLiteral(" › "));
}

QSet<QString> Plan::liveGroups() const {
    QSet<QString> out;
    const auto add = [&](const QString &g) {
        for (const QString &c : groupChain(g))
            out.insert(c);
    };
    for (const Fixture &f : m_fixtures) add(f.group);
    for (const Pipe &p : m_pipes) add(p.group);
    for (const Tape &t : m_tapes) add(t.group);
    return out;
}

QStringList Plan::groupMembers(const QString &group) const {
    QStringList out;
    if (group.isEmpty())
        return out;
    // In the order things come: the member of `group` each is under.
    const auto add = [&](const QString &uuid, const QString &g) {
        const QStringList chain = groupChain(g);
        const qsizetype at = chain.indexOf(group);
        if (at < 0)
            return;
        const QString member = at == 0 ? uuid : chain[at - 1];
        if (!out.contains(member))
            out.append(member);
    };
    for (const Pipe &p : m_pipes) add(p.uuid, p.group);
    for (const Fixture &f : m_fixtures) add(f.uuid, f.group);
    for (const Tape &t : m_tapes) add(t.uuid, t.group);
    return byFixtureId(out);
}

QStringList Plan::nodeItems(const QString &node) const {
    QStringList out;
    const bool group = liveGroups().contains(node);
    const auto take = [&](const QString &uuid, const QString &g, bool shown) {
        if (group ? shown && groupChain(g).contains(node) : uuid == node)
            out.append(uuid);
    };
    for (const Pipe &p : m_pipes) take(p.uuid, p.group, isVisible(p));
    for (const Fixture &f : m_fixtures) take(f.uuid, f.group, isVisible(f));
    for (const Tape &t : m_tapes) take(t.uuid, t.group, isVisible(t));
    return byFixtureId(out);
}

QString Plan::groupNode() const {
    if (m_selection.isEmpty())
        return QString();
    const QSet<QString> picked(m_selection.cbegin(), m_selection.cend());
    const auto same = [&](const QString &node) {
        const QStringList items = nodeItems(node);
        return !items.isEmpty() && QSet<QString>(items.cbegin(), items.cend()) == picked;
    };
    if (!m_groupCursor.isEmpty() && same(m_groupCursor))
        return m_groupCursor;
    if (m_selection.size() == 1)
        return m_selection.first();
    // The outermost group that is exactly the selection.
    QString best;
    for (const QString &g : liveGroups())
        if (same(g) && (best.isEmpty() || groupChain(g).size() < groupChain(best).size()))
            best = g;
    return best;
}

QString Plan::memberHolding(const QString &group, const QString &uuid) const {
    QString in;
    bool found = false;
    for (const Pipe &p : m_pipes) if (!found && p.uuid == uuid) { in = p.group; found = true; }
    for (const Fixture &f : m_fixtures) if (!found && f.uuid == uuid) { in = f.group; found = true; }
    for (const Tape &t : m_tapes) if (!found && t.uuid == uuid) { in = t.group; found = true; }
    if (!found || group.isEmpty())
        return QString();
    if (in == group)
        return uuid;
    const QStringList chain = groupChain(in);
    const qsizetype at = chain.indexOf(group);
    return at > 0 ? chain[at - 1] : QString();
}

QString Plan::groupFocus() const {
    if (m_groupFocus.isEmpty() || m_selection.isEmpty() || !liveGroups().contains(m_groupFocus))
        return QString();
    for (const QString &u : m_selection)
        if (memberHolding(m_groupFocus, u).isEmpty())
            return QString();
    return m_groupFocus;
}

void Plan::selectGroupNode(const QString &node, bool additive) {
    const QStringList items = nodeItems(node);
    if (items.isEmpty())
        return;
    // Looked through from the group it is in (a group as a whole: itself, to see what is in it).
    const QString parent = liveGroups().contains(node) ? m_groupParents.value(node) : [&] {
        for (const Pipe &p : m_pipes) if (p.uuid == node) return p.group;
        for (const Fixture &f : m_fixtures) if (f.uuid == node) return f.group;
        for (const Tape &t : m_tapes) if (t.uuid == node) return t.group;
        return QString();
    }();
    if (additive) {
        // Beside what is picked in the same group: in it, or out of it when it all was.
        const QString focus = !parent.isEmpty() && groupFocus() == parent ? parent : QString();
        QStringList next = focus.isEmpty() ? QStringList() : m_selection;
        const bool all = !next.isEmpty() && std::all_of(items.cbegin(), items.cend(), [&](const QString &u) { return next.contains(u); });
        for (const QString &u : items) {
            next.removeAll(u);
            if (!all)
                next.append(u);
        }
        if (next.isEmpty())
            return; // the last one stays
        m_groupFocus = parent;
        m_groupCursor = next == items ? node : QString();
        m_selection = byFixtureId(next);
        m_clicked = m_selection;
        emit selectionChanged();
        updateSelectionInfo();
        ++m_revision;
        emit changed();
        return;
    }
    // Looked through from the group it is in, so Ctrl adds what is beside it;
    // an outermost group from itself.
    m_groupFocus = parent.isEmpty() && liveGroups().contains(node) ? node : parent;
    m_groupCursor = node;
    m_selection = items;
    emit selectionChanged();
    updateSelectionInfo();
    ++m_revision;
    emit changed();
}

void Plan::stepGroup(bool up) {
    const QString node = groupNode();
    if (node.isEmpty())
        return;
    const bool isGroup = liveGroups().contains(node);
    const QString inGroup = isGroup ? m_groupParents.value(node) : [&] {
        for (const Pipe &p : m_pipes) if (p.uuid == node) return p.group;
        for (const Fixture &f : m_fixtures) if (f.uuid == node) return f.group;
        for (const Tape &t : m_tapes) if (t.uuid == node) return t.group;
        return QString();
    }();
    if (up) {
        if (!inGroup.isEmpty())
            selectGroupNode(inGroup);
        return;
    }
    // Depth first round the outermost group: itself, then each member and what is in it.
    const QString root = outerGroup(isGroup ? node : inGroup);
    if (root.isEmpty())
        return;
    QStringList order;
    std::function<void(const QString &)> walk = [&](const QString &n) {
        if (nodeItems(n).isEmpty())
            return; // all of it hidden
        order.append(n);
        for (const QString &m : groupMembers(n))
            walk(m);
    };
    walk(root);
    const qsizetype at = order.indexOf(node);
    if (order.size() > 1)
        selectGroupNode(order[(at + 1) % order.size()]);
}

QString Plan::groupId(const QString &uuid) const {
    for (const Fixture &f : m_fixtures)
        if (f.uuid == uuid) return outerGroup(f.group);
    for (const Pipe &p : m_pipes)
        if (p.uuid == uuid) return outerGroup(p.group);
    for (const Tape &t : m_tapes)
        if (t.uuid == uuid) return outerGroup(t.group);
    return QString();
}

QStringList Plan::byFixtureId(QStringList uuids) const {
    QHash<QString, int> ids;
    for (const Fixture &f : m_fixtures)
        ids.insert(f.uuid, f.fixtureId > 0 ? f.fixtureId : std::numeric_limits<int>::max());
    QList<int> places;
    QStringList fixtures;
    for (int i = 0; i < uuids.size(); ++i)
        if (ids.contains(uuids[i])) {
            places.append(i);
            fixtures.append(uuids[i]);
        }
    std::stable_sort(fixtures.begin(), fixtures.end(), [&](const QString &a, const QString &b) { return ids.value(a) < ids.value(b); });
    for (int k = 0; k < places.size(); ++k)
        uuids[places[k]] = fixtures[k];
    return uuids;
}

QStringList Plan::groupOf(const QString &uuid) const {
    const QString group = groupId(uuid);
    if (group.isEmpty())
        return {uuid};
    // Only what is shown: a hidden layer's part of the group stays put.
    QStringList out;
    for (const Fixture &f : m_fixtures)
        if (!f.group.isEmpty() && outerGroup(f.group) == group && (isVisible(f) || f.uuid == uuid)) out.append(f.uuid);
    for (const Pipe &p : m_pipes)
        if (!p.group.isEmpty() && outerGroup(p.group) == group && (isVisible(p) || p.uuid == uuid)) out.append(p.uuid);
    for (const Tape &t : m_tapes)
        if (!t.group.isEmpty() && outerGroup(t.group) == group && (isVisible(t) || t.uuid == uuid)) out.append(t.uuid);
    return byFixtureId(out);
}

bool Plan::groupSelection() {
    if (m_selection.size() < 2)
        return false;
    // What it gathers: the groups picked (each whole, as it is, inside the
    // new one) and the things in none.
    QSet<QString> groups;
    int loose = 0;
    for (const QString &uuid : std::as_const(m_selection)) {
        const QString g = groupId(uuid);
        if (g.isEmpty())
            ++loose;
        else
            groups.insert(g);
    }
    if (groups.size() + loose < 2)
        return false; // one group already
    checkpoint();
    const QString group = newUuid();
    for (const QString &g : std::as_const(groups))
        m_groupParents.insert(g, group);
    for (Fixture &f : m_fixtures)
        if (m_selection.contains(f.uuid) && f.group.isEmpty()) f.group = group;
    for (Pipe &p : m_pipes)
        if (m_selection.contains(p.uuid) && p.group.isEmpty()) p.group = group;
    for (Tape &t : m_tapes)
        if (m_selection.contains(t.uuid) && t.group.isEmpty()) t.group = group;
    commit();
    updateSelectionInfo();
    return true;
}

bool Plan::setGroupName(const QString &name) {
    QSet<QString> groups;
    // A group stepped to (Alt+G, the inspector) is the one named.
    if (const QString node = groupNode(); liveGroups().contains(node))
        groups.insert(node);
    else
        for (const QString &uuid : std::as_const(m_selection))
            if (const QString g = groupId(uuid); !g.isEmpty())
                groups.insert(g);
    if (groups.size() != 1)
        return false;
    const QString group = *groups.cbegin(), trimmed = name.trimmed();
    if (m_groupNames.value(group) == trimmed)
        return true;
    checkpoint();
    if (trimmed.isEmpty())
        m_groupNames.remove(group);
    else
        m_groupNames.insert(group, trimmed);
    commit();
    return true;
}

QHash<QString, QString> Plan::groupLabels() const {
    QHash<QString, QString> out;
    int unnamed = 0;
    auto add = [&](const QString &g) {
        QStringList chain = groupChain(g);
        std::reverse(chain.begin(), chain.end()); // the outer ones numbered first
        for (const QString &c : std::as_const(chain)) {
            if (out.contains(c))
                continue;
            const QString name = m_groupNames.value(c);
            out.insert(c, name.isEmpty() ? tr("Group %1").arg(++unnamed) : name);
        }
    };
    for (const Fixture &f : m_fixtures) add(f.group);
    for (const Pipe &p : m_pipes) add(p.group);
    for (const Tape &t : m_tapes) add(t.group);
    return out;
}

int Plan::fixturesOfType(const QString &fileName) const {
    const QString now = m_library ? m_library->current(fileName) : fileName;
    return int(std::count_if(m_fixtures.cbegin(), m_fixtures.cend(), [&](const Fixture &f) {
        return f.type == fileName || (m_library && m_library->current(f.type) == now);
    }));
}

bool Plan::ungroupSelection() {
    // A group stepped into (Alt+G, the inspector) inside another: it alone
    // goes, what is in it joining the group it was in.
    if (const QString node = groupNode(); liveGroups().contains(node) && m_groupParents.contains(node)) {
        checkpoint();
        const QString parent = m_groupParents.value(node);
        for (auto it = m_groupParents.begin(); it != m_groupParents.end(); ++it)
            if (it.value() == node)
                it.value() = parent;
        m_groupParents.remove(node);
        for (Fixture &f : m_fixtures)
            if (f.group == node) f.group = parent;
        for (Pipe &p : m_pipes)
            if (p.group == node) p.group = parent;
        for (Tape &t : m_tapes)
            if (t.group == node) t.group = parent;
        m_groupNames.remove(node);
        m_groupCursor = parent;
        commit();
        updateSelectionInfo();
        return true;
    }
    if (std::none_of(m_selection.cbegin(), m_selection.cend(), [&](const QString &u) { return !groupId(u).isEmpty(); }))
        return false;
    checkpoint();
    // One level off: the outermost groups picked go; the groups in them stand
    // on their own, the things straight in them are in none.
    QSet<QString> outer;
    for (const QString &uuid : std::as_const(m_selection))
        if (const QString g = groupId(uuid); !g.isEmpty())
            outer.insert(g);
    for (auto it = m_groupParents.begin(); it != m_groupParents.end();)
        it = outer.contains(it.value()) ? m_groupParents.erase(it) : std::next(it);
    for (Fixture &f : m_fixtures)
        if (outer.contains(f.group)) f.group.clear();
    for (Pipe &p : m_pipes)
        if (outer.contains(p.group)) p.group.clear();
    for (Tape &t : m_tapes)
        if (outer.contains(t.group)) t.group.clear();
    for (const QString &g : std::as_const(outer))
        m_groupNames.remove(g);
    commit();
    updateSelectionInfo();
    return true;
}

void Plan::beginLabelMove(const QString &uuid, const QString &part, bool sheet, const QString &view) {
    m_labelUuid.clear();
    m_labelSheet = sheet;
    // A copy of a view keeps its labels where the view has them.
    m_labelView = sheet && (pageView(view) == QLatin1String("front") || pageView(view) == QLatin1String("side")) ? pageView(view) : QString();
    if (!m_labelView.isEmpty()) {
        // On an elevation of the sheet: that view's own place for it.
        const QString key = m_labelView + QLatin1Char(':') + part;
        for (const Fixture &f : m_fixtures)
            if (f.uuid == uuid && (part == QLatin1String("id") || part == QLatin1String("patch")))
                m_labelStart = f.viewOffsets.value(key), m_labelUuid = uuid;
        for (const Pipe &p : m_pipes)
            if (p.uuid == uuid && part == QLatin1String("name"))
                m_labelStart = p.viewOffsets.value(key), m_labelUuid = uuid;
        if (m_labelUuid.isEmpty())
            return;
        m_labelPart = part;
        checkpoint();
        return;
    }
    for (const Fixture &f : m_fixtures)
        if (f.uuid == uuid && (part == QLatin1String("id") || part == QLatin1String("patch")))
            m_labelStart = part == QLatin1String("id") ? (sheet ? f.sheetIdOffset : f.idOffset)
                                                       : (sheet ? f.sheetPatchOffset : f.patchOffset),
            m_labelUuid = uuid;
    for (const Pipe &p : m_pipes)
        if (p.uuid == uuid && part == QLatin1String("name"))
            m_labelStart = sheet ? p.sheetLabelOffset : p.labelOffset, m_labelUuid = uuid;
    // A note's text goes where it is dragged, its arrow still pointing where it did;
    // a dimension's distance pulls its line aside. On the plan only: the sheet's are paper millimetres.
    for (const Tape &t : m_tapes)
        if (!sheet && t.uuid == uuid && ((t.isNote() && part == QLatin1String("note")) || (t.isDimension() && part == QLatin1String("dimension"))))
            m_labelStart = t.isNote() ? t.a : QPointF(t.offset, 0), m_labelUuid = uuid;
    if (m_labelUuid.isEmpty())
        return;
    m_labelPart = part;
    checkpoint();
}

void Plan::moveLabelBy(double dx, double dy) {
    if (m_labelUuid.isEmpty())
        return;
    const QPointF to = m_labelStart + QPointF(dx, dy);
    if (!m_labelView.isEmpty()) {
        const QString key = m_labelView + QLatin1Char(':') + m_labelPart;
        for (Fixture &f : m_fixtures)
            if (f.uuid == m_labelUuid)
                f.viewOffsets.insert(key, to);
        for (Pipe &p : m_pipes)
            if (p.uuid == m_labelUuid)
                p.viewOffsets.insert(key, to);
        ++m_revision;
        emit changed();
        return;
    }
    for (Fixture &f : m_fixtures)
        if (f.uuid == m_labelUuid)
            (m_labelPart == QLatin1String("id") ? (m_labelSheet ? f.sheetIdOffset : f.idOffset)
                                                : (m_labelSheet ? f.sheetPatchOffset : f.patchOffset)) = to;
    for (Pipe &p : m_pipes)
        if (p.uuid == m_labelUuid)
            (m_labelSheet ? p.sheetLabelOffset : p.labelOffset) = to;
    for (Tape &t : m_tapes) {
        if (t.uuid != m_labelUuid)
            continue;
        if (t.isNote()) {
            // An arrowless note moves whole.
            const bool alone = t.a == t.b;
            t.a = to;
            if (alone)
                t.b = to;
        } else if (t.isDimension() && t.length() > 0) {
            const QPointF left(-(t.b.y() - t.a.y()) / t.length(), (t.b.x() - t.a.x()) / t.length());
            t.offset = std::round(m_labelStart.x() + dx * left.x() + dy * left.y());
        }
    }
    ++m_revision;
    emit changed();
}

void Plan::scaleLabel(const QString &uuid, const QString &part, double factor) {
    QStringList which = m_selection.contains(uuid) ? m_selection : QStringList{uuid};
    auto apply = [&](double &size) {
        const double next = factor <= 0 ? 1.0 : std::clamp(size * factor, 0.4, 5.0);
        const bool changed = std::abs(next - size) > 1e-9;
        size = next;
        return changed;
    };
    checkpoint();
    bool changed = false;
    for (Fixture &f : m_fixtures)
        if (which.contains(f.uuid)) {
            if (part == QLatin1String("id")) changed |= apply(f.sheetIdSize);
            else if (part == QLatin1String("patch")) changed |= apply(f.sheetPatchSize);
        }
    for (Pipe &p : m_pipes)
        if (which.contains(p.uuid) && part == QLatin1String("name"))
            changed |= apply(p.sheetLabelSize);
    for (Tape &t : m_tapes)
        if (which.contains(t.uuid) && ((t.isNote() && part == QLatin1String("note")) || (t.isDimension() && part == QLatin1String("dimension"))))
            changed |= apply(t.textSize);
    if (!changed) {
        m_undo.removeLast();
        return;
    }
    commit();
}

void Plan::endLabelMove() {
    if (m_labelUuid.isEmpty())
        return;
    m_labelUuid.clear();
    if (QJsonDocument(toJson()).toJson(QJsonDocument::Compact) == m_undo.last()) {
        m_undo.removeLast();
        return;
    }
    commit();
}

void Plan::resetLabels() {
    const auto moved = [&] {
        for (const Fixture &f : m_fixtures)
            if (m_selection.contains(f.uuid) && (!f.idOffset.isNull() || !f.patchOffset.isNull()
                                                 || !f.sheetIdOffset.isNull() || !f.sheetPatchOffset.isNull()
                                                 || !f.viewOffsets.isEmpty())) return true;
        for (const Pipe &p : m_pipes)
            if (m_selection.contains(p.uuid) && (!p.labelOffset.isNull() || !p.sheetLabelOffset.isNull() || !p.viewOffsets.isEmpty()))
                return true;
        return false;
    };
    if (!moved())
        return;
    checkpoint();
    for (Fixture &f : m_fixtures)
        if (m_selection.contains(f.uuid)) {
            f.idOffset = f.patchOffset = f.sheetIdOffset = f.sheetPatchOffset = QPointF();
            f.viewOffsets.clear();
        }
    for (Pipe &p : m_pipes)
        if (m_selection.contains(p.uuid)) {
            p.labelOffset = p.sheetLabelOffset = QPointF();
            p.viewOffsets.clear();
        }
    commit();
}

void Plan::select(const QString &uuid, bool additive, bool alone) {
    QStringList next = additive ? m_selection : QStringList();
    // Looking through a group: Ctrl+click on what is in it takes what is
    // straight in it (a thing, or a group in it), not the whole group.
    const QString focus = additive && !alone && !uuid.isEmpty() ? groupFocus() : QString();
    const QString member = focus.isEmpty() ? QString() : memberHolding(focus, uuid);
    if (!additive) {
        // Alt+click: one thing picked out of its group, the group then looked through.
        QString in;
        if (alone)
            for (const Fixture &f : m_fixtures) if (f.uuid == uuid) in = f.group;
        if (alone && in.isEmpty())
            for (const Pipe &p : m_pipes) if (p.uuid == uuid) in = p.group;
        if (alone && in.isEmpty())
            for (const Tape &t : m_tapes) if (t.uuid == uuid) in = t.group;
        m_groupFocus = in;
    }
    if (!uuid.isEmpty()) {
        const QStringList picked = !member.isEmpty() ? nodeItems(member) : alone ? QStringList{uuid} : groupOf(uuid);
        if (additive && next.contains(uuid)) {
            for (const QString &u : picked)
                next.removeAll(u);
        } else {
            for (const QString &u : picked)
                if (!next.contains(u))
                    next.append(u);
        }
    }
    // Clicks carry on a selection clicks made; anything else starts again.
    m_clicked = next;
    if (next == m_selection)
        return;
    m_selection = next;
    emit selectionChanged();
    updateSelectionInfo();
    ++m_revision;
    emit changed();
}

QList<Fixture *> Plan::clickedFixtures() {
    QList<Fixture *> list;
    if (m_selection != m_clicked)
        return list;
    for (const QString &uuid : std::as_const(m_selection))
        for (Fixture &f : m_fixtures)
            if (f.uuid == uuid)
                list.append(&f);
    return list.size() > 1 ? list : QList<Fixture *>();
}

void Plan::selectFixturesIn(double x1, double y1, double x2, double y2, bool additive) {
    const QRectF r = QRectF(QPointF(x1, y1), QPointF(x2, y2)).normalized();
    QStringList inside;
    for (const Fixture &f : m_fixtures)
        if (isVisible(f) && r.contains(f.pos))
            inside.append(f.uuid);
    selectFixtures(byFixtureId(inside), additive);
}

void Plan::selectFixtures(const QStringList &uuids, bool additive) {
    QStringList next = additive ? m_selection : QStringList();
    for (const QString &uuid : uuids)
        if (!next.contains(uuid) && std::any_of(m_fixtures.cbegin(), m_fixtures.cend(), [&](const Fixture &f) { return f.uuid == uuid; }))
            next.append(uuid);
    if (next == m_selection)
        return;
    m_selection = next;
    emit selectionChanged();
    updateSelectionInfo();
    ++m_revision;
    emit changed();
}

void Plan::selectIn(double x1, double y1, double x2, double y2, bool additive) {
    const QRectF r = QRectF(QPointF(x1, y1), QPointF(x2, y2)).normalized();
    QStringList next = additive ? m_selection : QStringList();
    for (const Fixture &f : m_fixtures)
        if (isVisible(f) && r.contains(f.pos) && !next.contains(f.uuid))
            next.append(f.uuid);
    for (const Pipe &p : m_pipes)
        if (isVisible(p) && r.contains(p.a) && r.contains(p.b) && !next.contains(p.uuid))
            next.append(p.uuid);
    for (const Tape &t : m_tapes)
        if (isVisible(t) && t.onPlan() && r.contains(t.outline().boundingRect().normalized()) && !next.contains(t.uuid))
            next.append(t.uuid);
    // A group comes in whole with any part of it; what was picked before
    // first, then the fixtures in their IDs' order.
    for (const QString &uuid : QStringList(next))
        for (const QString &u : groupOf(uuid))
            if (!next.contains(u))
                next.append(u);
    if (additive) {
        const qsizetype kept = m_selection.size();
        next = next.mid(0, kept) + byFixtureId(next.mid(kept));
    } else {
        next = byFixtureId(next);
    }
    if (next == m_selection)
        return;
    m_selection = next;
    emit selectionChanged();
    updateSelectionInfo();
    ++m_revision;
    emit changed();
}

void Plan::selectAll() {
    QStringList next;
    for (const Fixture &f : m_fixtures)
        if (isVisible(f))
            next.append(f.uuid);
    for (const Pipe &p : m_pipes)
        if (isVisible(p))
            next.append(p.uuid);
    for (const Tape &t : m_tapes)
        if (isVisible(t))
            next.append(t.uuid);
    for (const Hoist &h : m_hoists)
        if (const Pipe *p = pipe(h.pipe); p && isVisible(*p))
            next.append(h.uuid);
    next = byFixtureId(next);
    m_selection = next;
    emit selectionChanged();
    updateSelectionInfo();
    ++m_revision;
    emit changed();
}

void Plan::clearSelection() {
    select(QString(), false);
}

void Plan::selectSameType() {
    QSet<QString> types;
    for (const Fixture *f : selectedFixtures())
        types.insert(f->type);
    if (types.isEmpty())
        return;
    QStringList next;
    for (const Fixture &f : m_fixtures)
        if (types.contains(f.type) && isVisible(f))
            next.append(f.uuid);
    next = byFixtureId(next);
    m_selection = next;
    emit selectionChanged();
    updateSelectionInfo();
    ++m_revision;
    emit changed();
}

void Plan::updateSelectionInfo() {
    QVariantMap info;
    QList<const Fixture *> fixtures;
    QList<const Pipe *> pipes;
    for (const Fixture &f : m_fixtures)
        if (m_selection.contains(f.uuid))
            fixtures.append(&f);
    for (const Pipe &p : m_pipes)
        if (m_selection.contains(p.uuid))
            pipes.append(&p);
    QList<const Tape *> tapes;
    for (const Tape &t : m_tapes)
        if (m_selection.contains(t.uuid))
            tapes.append(&t);
    info.insert(QStringLiteral("fixtures"), int(fixtures.size()));
    info.insert(QStringLiteral("pipes"), int(pipes.size()));
    info.insert(QStringLiteral("tapes"), int(tapes.size()));
    QList<const Hoist *> hoists;
    for (const Hoist &h : m_hoists)
        if (m_selection.contains(h.uuid))
            hoists.append(&h);
    info.insert(QStringLiteral("hoists"), int(hoists.size()));
    // A hoist: what it is, where it picks its pipe up, what it holds.
    if (hoists.size() == 1 && fixtures.isEmpty() && pipes.isEmpty() && tapes.isEmpty()) {
        const Hoist &h = *hoists.first();
        info.insert(QStringLiteral("kind"), QStringLiteral("hoist"));
        info.insert(QStringLiteral("name"), h.name);
        info.insert(QStringLiteral("capacity"), h.capacity);
        info.insert(QStringLiteral("at"), h.at);
        info.insert(QStringLiteral("climbing"), h.climbing);
        info.insert(QStringLiteral("weight"), h.weight);
        info.insert(QStringLiteral("chainKgPerMeter"), h.chainKgPerM);
        {
            const double chain = (h.anchor - hoistPoint(h)).length();
            info.insert(QStringLiteral("chainLength"), chain);
            info.insert(QStringLiteral("chainKg"), chain / 1000 * h.chainKgPerM);
        }
        {
            const QVector3D point = hoistPoint(h), off = h.anchor - point;
            info.insert(QStringLiteral("anchorX"), h.anchor.x());
            info.insert(QStringLiteral("anchorY"), h.anchor.y());
            info.insert(QStringLiteral("anchorHeight"), h.anchor.z());
            info.insert(QStringLiteral("anchorOff"), std::hypot(off.x(), off.y()));
            info.insert(QStringLiteral("chainAngle"), qRadiansToDegrees(std::atan2(std::hypot(off.x(), off.y()), std::max(1.0f, off.z()))));
        }
        if (const Pipe *on = pipe(h.pipe)) {
            info.insert(QStringLiteral("hoistPipe"), on->name);
            info.insert(QStringLiteral("hoistCorner"), on->isCorner());
            info.insert(QStringLiteral("hoistLength"), on->trueLength());
        }
        for (const StructureLoad &s : structureLoads())
            for (const HoistLoad &l : s.hoists)
                if (l.uuid == h.uuid) {
                    info.insert(QStringLiteral("structureOk"), s.ok);
                    info.insert(QStringLiteral("structureError"), s.error);
                    if (s.ok) {
                        info.insert(QStringLiteral("load"), l.kg);
                        info.insert(QStringLiteral("slack"), l.slack);
                        info.insert(QStringLiteral("sideKg"), l.sideKg);
                        info.insert(QStringLiteral("anchorKg"), l.anchorKg);
                        info.insert(QStringLiteral("anchorDownKg"), l.anchorDownKg);
                        info.insert(QStringLiteral("anchorSideKg"), l.anchorSideKg);
                    }
                }
        for (const QVariant &v : loadsInfo()) {
            const QVariantMap s = v.toMap();
            for (const QVariant &hv : s.value(QStringLiteral("hoists")).toList())
                if (hv.toMap().value(QStringLiteral("uuid")).toString() == h.uuid)
                    info.insert(QStringLiteral("structureLoad"), s);
        }
        if (info != m_selectionInfo) {
            m_selectionInfo = info;
            emit selectionInfoChanged();
        }
        return;
    }
    const bool onlyTapes = std::all_of(tapes.cbegin(), tapes.cend(), [](const Tape *t) { return t->isTape(); });
    info.insert(QStringLiteral("kind"), fixtures.isEmpty() && pipes.isEmpty() ? (tapes.isEmpty() ? QStringLiteral("none")
                                                                                 : onlyTapes ? QStringLiteral("tape")
                                                                                             : QStringLiteral("shape"))
                                         : pipes.isEmpty() ? QStringLiteral("fixture")
                                         : fixtures.isEmpty() ? QStringLiteral("pipe")
                                                              : QStringLiteral("mixed"));

    // The layer, shared by fixtures and pipes alike.
    {
        QStringList layers;
        for (const Fixture *f : std::as_const(fixtures))
            if (!layers.contains(f->layer))
                layers.append(f->layer);
        for (const Pipe *p : std::as_const(pipes))
            if (!layers.contains(p->layer))
                layers.append(p->layer);
        for (const Tape *t : std::as_const(tapes))
            if (!layers.contains(t->layer))
                layers.append(t->layer);
        if (layers.size() == 1)
            info.insert(QStringLiteral("layer"), layers.first());
    }
    // Groups: whether it is all one, and whether any of it is in one.
    {
        QSet<QString> groups;
        bool loose = false;
        for (const QString &uuid : std::as_const(m_selection)) {
            const QString g = groupId(uuid);
            if (g.isEmpty()) loose = true;
            else groups.insert(g);
        }
        info.insert(QStringLiteral("grouped"), !loose && groups.size() == 1 && m_selection.size() > 1);
        info.insert(QStringLiteral("inGroup"), !groups.isEmpty());
        // One group (all of it or part of it): its name can be given.
        // A group stepped into (Alt+G, the inspector): that one.
        const QString node = groupNode();
        const bool nodeIsGroup = liveGroups().contains(node);
        info.insert(QStringLiteral("oneGroup"), groups.size() == 1 || nodeIsGroup);
        info.insert(QStringLiteral("groupName"), nodeIsGroup ? m_groupNames.value(node)
                                                 : groups.size() == 1 ? m_groupNames.value(*groups.cbegin()) : QString());
        // Where it is among groups, outer first, and what is in it: each to pick.
        // Several picked in a group looked through: that group, each picked shown so.
        const QString focus = groupFocus();
        const QSet<QString> pickedSet(m_selection.cbegin(), m_selection.cend());
        if ((!node.isEmpty() && (nodeIsGroup || !groups.isEmpty())) || !focus.isEmpty()) {
            const QHash<QString, QString> labels = groupLabels();
            const auto labelOf = [&](const QString &n) -> QVariantMap {
                if (labels.contains(n))
                    return {{QStringLiteral("id"), n}, {QStringLiteral("label"), labels.value(n)}, {QStringLiteral("group"), true},
                            {QStringLiteral("count"), int(nodeItems(n).size())}};
                QString label;
                for (const Fixture &f : m_fixtures)
                    if (f.uuid == n) {
                        const GdtfType *t = m_library ? m_library->visual(f.type) : nullptr;
                        label = !f.name.isEmpty() ? f.name : t ? t->name : tr("Fixture");
                        if (f.fixtureId > 0)
                            label += QStringLiteral(" · %1").arg(f.fixtureId);
                    }
                for (const Pipe &p : m_pipes)
                    if (p.uuid == n) label = p.name;
                for (const Tape &t : m_tapes)
                    if (t.uuid == n) label = t.kind.isEmpty() ? tr("Tape") : tr("Shape");
                return {{QStringLiteral("id"), n}, {QStringLiteral("label"), label}, {QStringLiteral("group"), false}};
            };
            QString in = node.isEmpty() ? focus : nodeIsGroup ? node : groups.isEmpty() ? QString() : [&] {
                for (const Pipe &p : m_pipes) if (p.uuid == node) return p.group;
                for (const Fixture &f : m_fixtures) if (f.uuid == node) return f.group;
                for (const Tape &t : m_tapes) if (t.uuid == node) return t.group;
                return QString();
            }();
            QStringList chain = groupChain(in);
            std::reverse(chain.begin(), chain.end());
            QVariantList crumbs, members;
            for (const QString &g : std::as_const(chain))
                crumbs.append(labelOf(g));
            if (!nodeIsGroup && !node.isEmpty())
                crumbs.append(labelOf(node));
            for (const QString &m : groupMembers(nodeIsGroup ? node : in)) {
                const QStringList items = nodeItems(m);
                if (items.isEmpty())
                    continue;
                QVariantMap entry = labelOf(m);
                entry.insert(QStringLiteral("picked"), node.isEmpty() && std::all_of(items.cbegin(), items.cend(), [&](const QString &u) {
                                                           return pickedSet.contains(u);
                                                       }));
                members.append(entry);
            }
            info.insert(QStringLiteral("groupNode"), node);
            info.insert(QStringLiteral("groupCrumbs"), crumbs);
            info.insert(QStringLiteral("groupMembers"), members);
        }
        info.insert(QStringLiteral("canGroup"), m_selection.size() > 1 && (loose || groups.size() > 1));
        bool moved = false;
        for (const Fixture *f : std::as_const(fixtures))
            moved = moved || !f->idOffset.isNull() || !f->patchOffset.isNull() || !f->sheetIdOffset.isNull()
                    || !f->sheetPatchOffset.isNull() || !f->viewOffsets.isEmpty();
        for (const Pipe *p : std::as_const(pipes))
            moved = moved || !p->labelOffset.isNull() || !p->sheetLabelOffset.isNull() || !p->viewOffsets.isEmpty();
        info.insert(QStringLiteral("labelsMoved"), moved);
    }
    if (!pipes.isEmpty()) {
        const bool hidden = pipes.first()->labelHidden;
        if (std::all_of(pipes.cbegin(), pipes.cend(), [&](const Pipe *p) { return p->labelHidden == hidden; }))
            info.insert(QStringLiteral("labelHidden"), hidden);
    }
    // The position the pipes picked are, when they are all one (a group, a truss).
    if (!pipes.isEmpty()) {
        const QHash<QString, int> heads = structureHeads();
        const auto nameOf = [&](const Pipe *p) { return m_pipes[heads.value(p->uuid)].name; };
        const QString first = nameOf(pipes.first());
        if (std::all_of(pipes.cbegin(), pipes.cend(), [&](const Pipe *p) { return nameOf(p) == first; }))
            info.insert(QStringLiteral("position"), first);
    }
    // Off where it hangs still on its chains: how far, to let it hang there;
    // and whether it is kept there.
    {
        const QHash<QString, int> heads = structureHeads();
        QSet<int> picked;
        for (const Pipe *p : std::as_const(pipes))
            picked.insert(heads.value(p->uuid, -1));
        for (const Hoist &h : std::as_const(m_hoists))
            if (m_selection.contains(h.uuid))
                picked.insert(heads.value(h.pipe, -1));
        double settle = 0;
        for (const StructureLoad &s : structureLoads())
            if (!s.pipes.isEmpty() && picked.contains(heads.value(s.pipes.first(), -1)))
                settle = std::max(settle, s.settle);
        if (settle > 0)
            info.insert(QStringLiteral("hangSettle"), qRound(settle));
        bool hung = false, hangs = true;
        for (const StructureLoad &s : structureLoads())
            if (!s.pipes.isEmpty() && picked.contains(heads.value(s.pipes.first(), -1))) {
                hung = true;
                for (const QString &u : s.pipes)
                    if (const Pipe *p = pipe(u); p && !p->hangs)
                        hangs = false;
            }
        if (hung) {
            info.insert(QStringLiteral("canHang"), true);
            info.insert(QStringLiteral("hangs"), hangs);
        }
    }
    // How low and how high they reach, their outside (a truss's chords, its
    // slope and roll included), as the front view shows them.
    if (!pipes.isEmpty()) {
        double lo = 0, hi = 0;
        if (reachOf(pipes, &lo, &hi)) {
            info.insert(QStringLiteral("low"), qRound(lo));
            info.insert(QStringLiteral("high"), qRound(hi));
            if (const double stage = stageTopFor(pipes); stage > 0)
                info.insert(QStringLiteral("stageTop"), qRound(stage));
        }
    }
    // The structure, when the pipes share one.
    if (!pipes.isEmpty()) {
        const QString truss = pipes.first()->truss;
        const bool same = std::all_of(pipes.cbegin(), pipes.cend(), [&](const Pipe *p) { return p->truss == truss; });
        info.insert(QStringLiteral("truss"), same ? QVariant(truss) : QVariant());
        // Plain pipes: their weight a metre (as given, or ø 48.3 × 4 aluminium's) and in all.
        if (same && truss.isEmpty() && std::none_of(pipes.cbegin(), pipes.cend(), [](const Pipe *p) { return p->isStand(); })) {
            const double kgm = pipes.first()->kgPerMeter;
            const bool sameKg = std::all_of(pipes.cbegin(), pipes.cend(), [&](const Pipe *p) { return p->kgPerMeter == kgm; });
            double length = 0;
            for (const Pipe *p : std::as_const(pipes))
                length += p->trueLength();
            const double shown = kgm > 0 ? kgm : Structure::sectionOf(nullptr).kgPerMeter;
            info.insert(QStringLiteral("pipeLength"), length);
            if (sameKg) {
                info.insert(QStringLiteral("pipeKgPerMeter"), shown);
                info.insert(QStringLiteral("pipeKg"), shown * length / 1000);
                info.insert(QStringLiteral("pipeKgGiven"), kgm > 0);
            }
        }
        // What it takes to build them, from the maker's straight lengths.
        QMap<int, int> counts;
        QMap<QString, int> corners;
        double weight = 0, missing = 0;
        bool any = false;
        for (const Pipe *p : std::as_const(pipes)) {
            const TrussModel *model = TrussModel::find(p->truss);
            if (!model)
                continue;
            any = true;
            if (p->isCorner()) {
                ++corners[cornerLabel(p->corner, p->ways)];
                if (const TrussModel::Corner *c = model->corner(p->corner, p->ways))
                    weight += c->weight;
                continue;
            }
            double built = 0;
            const QList<TrussModel::Section> parts = model->pieces(p->trueLength(), p->parts, &built);
            if (parts.isEmpty())
                missing += p->length() - built;
            for (const TrussModel::Section &s : parts) {
                ++counts[int(std::lround(s.length))];
                weight += s.weight;
            }
        }
        if (any && same) {
            info.insert(QStringLiteral("trussParts"), describeParts(counts, corners));
            info.insert(QStringLiteral("trussWeight"), weight);
            info.insert(QStringLiteral("trussMissing"), qRound(missing));
            // What joins them, and their size outside to outside.
            QList<const Pipe *> list;
            for (const Pipe *p : std::as_const(pipes))
                list.append(p);
            const int joints = trussJoints(list).value(truss);
            const TrussModel *model = TrussModel::find(truss);
            info.insert(QStringLiteral("trussJoints"), joints);
            info.insert(QStringLiteral("trussKit"), model ? model->kitText([](const char *t) { return QCoreApplication::translate("Plan", t); }) : QString());
            info.insert(QStringLiteral("trussKitWeight"), model ? joints * model->coupling.weight : 0.0);
            const QVariantMap size = outsideSize(list);
            info.insert(QStringLiteral("outsideLength"), size.value(QStringLiteral("length")));
            info.insert(QStringLiteral("outsideWidth"), size.value(QStringLiteral("width")));
        }
    }

    // A value shown for several items is the common one, or empty when they differ.
    auto common = [&](auto get) -> QVariant {
        if (fixtures.isEmpty())
            return {};
        const QVariant first = get(*fixtures.first());
        for (const Fixture *f : fixtures)
            if (get(*f) != first)
                return {};
        return first;
    };
    // Its own color, when everything picked has the same (none: its layer's).
    if (!fixtures.isEmpty() || !pipes.isEmpty() || !tapes.isEmpty()) {
        QStringList colors;
        for (const Fixture *f : std::as_const(fixtures)) colors.append(f->color);
        for (const Pipe *p : std::as_const(pipes)) colors.append(p->color);
        for (const Tape *t : std::as_const(tapes)) colors.append(t->color);
        if (std::all_of(colors.cbegin(), colors.cend(), [&](const QString &c) { return c == colors.first(); }))
            info.insert(QStringLiteral("color"), colors.first());
        else
            info.insert(QStringLiteral("color"), QVariant());
    }
    if (!fixtures.isEmpty()) {
        info.insert(QStringLiteral("type"), common([](const Fixture &f) { return QVariant(f.type); }));
        info.insert(QStringLiteral("mode"), common([](const Fixture &f) { return QVariant(f.mode); }));
        info.insert(QStringLiteral("name"), common([](const Fixture &f) { return QVariant(f.name); }));
        info.insert(QStringLiteral("fixtureId"), common([](const Fixture &f) { return QVariant(f.fixtureId); }));
        info.insert(QStringLiteral("unit"), common([](const Fixture &f) { return QVariant(f.unit); }));
        info.insert(QStringLiteral("universe"), common([](const Fixture &f) { return QVariant(f.universe); }));
        info.insert(QStringLiteral("address"), common([](const Fixture &f) { return QVariant(f.address); }));
        info.insert(QStringLiteral("z"), common([](const Fixture &f) { return QVariant(qRound(f.z)); }));
        info.insert(QStringLiteral("rotation"), common([](const Fixture &f) { return QVariant(qRound(f.rotation)); }));
        info.insert(QStringLiteral("tilt"), common([](const Fixture &f) { return QVariant(qRound(f.tilt)); }));
        info.insert(QStringLiteral("roll"), common([](const Fixture &f) { return QVariant(qRound(f.roll)); }));
        info.insert(QStringLiteral("standing"), common([](const Fixture &f) { return QVariant(f.standing); }));
        info.insert(QStringLiteral("fixedAim"), common([](const Fixture &f) { return QVariant(f.fixedAim); }));
        info.insert(QStringLiteral("onPipe"), std::any_of(fixtures.cbegin(), fixtures.cend(), [](const Fixture *f) { return !f->pipe.isEmpty(); }));
        info.insert(QStringLiteral("gel"), common([](const Fixture &f) { return QVariant(f.gel); }));
        info.insert(QStringLiteral("purpose"), common([](const Fixture &f) { return QVariant(f.purpose); }));
        info.insert(QStringLiteral("footprint"), common([this](const Fixture &f) { return QVariant(footprint(f)); }));
        const Fixture *f = fixtures.first();
        if (fixtures.size() == 1) {
            info.insert(QStringLiteral("x"), qRound(f->pos.x()));
            info.insert(QStringLiteral("y"), qRound(f->pos.y()));
            const Pipe *p = pipe(f->pipe);
            info.insert(QStringLiteral("pipeName"), p ? positionName(*p) : QString());
            info.insert(QStringLiteral("onStand"), p && p->isStand());
        }
        const QString type = info.value(QStringLiteral("type")).toString();
        if (!type.isEmpty() && m_library) {
            info.insert(QStringLiteral("typeInfo"), m_library->info(type));
            const GdtfType *t = m_library->type(type);
            info.insert(QStringLiteral("missing"), t == nullptr);
        }
        // The same pipe for all of them, so they can be spread along it.
        info.insert(QStringLiteral("samePipe"), !common([](const Fixture &f) { return QVariant(f.pipe); }).toString().isEmpty());
    }
    if (pipes.size() == 1 && fixtures.isEmpty()) {
        const Pipe *p = pipes.first();
        info.insert(QStringLiteral("name"), positionName(*p));
        // Part of a structure, named with it or on its own.
        info.insert(QStringLiteral("ownName"), p->ownName);
        {
            const QHash<QString, int> heads = structureHeads();
            int members = 0;
            for (const Pipe &other : m_pipes)
                members += other.uuid != p->uuid && !other.ownName && heads.value(other.uuid) == heads.value(p->uuid);
            // Named on its own: the structure it would go back to.
            if (p->ownName) {
                const QHash<QString, int> joined = structureHeads(p->uuid);
                members = 0;
                for (const Pipe &other : m_pipes)
                    members += other.uuid != p->uuid && !other.ownName && joined.value(other.uuid) == joined.value(p->uuid);
                const int head = joined.value(p->uuid);
                info.insert(QStringLiteral("structureName"), members > 0 && m_pipes[head].uuid != p->uuid ? m_pipes[head].name : QString());
            } else {
                info.insert(QStringLiteral("structureName"), positionName(*p));
            }
            info.insert(QStringLiteral("structureSize"), members + 1);
        }
        info.insert(QStringLiteral("corner"), p->isCorner());
        info.insert(QStringLiteral("height"), qRound(p->height));
        info.insert(QStringLiteral("roll"), qRound(p->roll));
        info.insert(QStringLiteral("length"), qRound(p->trueLength()));
        info.insert(QStringLiteral("rise"), qRound(p->rise));
        info.insert(QStringLiteral("stand"), p->isStand());
        if (p->isStand()) {
            info.insert(QStringLiteral("standTop"), qRound(p->standTop()));
            const StandBase *base = StandBase::find(p->base);
            info.insert(QStringLiteral("baseName"), base ? base->name : QString());
        }
        info.insert(QStringLiteral("x"), qRound(p->center().x()));
        info.insert(QStringLiteral("y"), qRound(p->center().y()));
        int count = 0;
        for (const Fixture &f : m_fixtures)
            count += f.pipe == p->uuid;
        info.insert(QStringLiteral("hung"), count);
    }
    // Several walls (or barriers) together: what they are, to join them.
    if (tapes.size() > 1 && fixtures.isEmpty() && pipes.isEmpty()
        && std::all_of(tapes.cbegin(), tapes.cend(), [&](const Tape *t) { return t->isBox() && t->role == tapes.first()->role; })
        && (tapes.first()->role == QLatin1String("wall") || tapes.first()->role == QLatin1String("barrier")))
        info.insert(QStringLiteral("role"), tapes.first()->role);
    if (tapes.size() == 1 && fixtures.isEmpty() && pipes.isEmpty()) {
        const Tape *t = tapes.first();
        info.insert(QStringLiteral("shape"), t->kind);
        if (!t->onPlan())
            info.insert(QStringLiteral("view"), t->view);
        info.insert(QStringLiteral("x"), qRound(t->middle().x()));
        info.insert(QStringLiteral("y"), qRound(t->middle().y()));
        if (t->isArea()) {
            info.insert(QStringLiteral("width"), qRound(t->size().width()));
            info.insert(QStringLiteral("height"), qRound(t->size().height()));
            info.insert(QStringLiteral("rotation"), qRound(t->rotation * 10) / 10.0);
            info.insert(QStringLiteral("filled"), t->filled);
            if (t->hasVolume()) {
                info.insert(QStringLiteral("heightHidden"), t->heightHidden);
                info.insert(QStringLiteral("stage"), t->stage);
                info.insert(QStringLiteral("role"), t->role);
                info.insert(QStringLiteral("lineArray"), t->isLineArray());
                info.insert(QStringLiteral("subBlock"), t->isSubBlock());
                info.insert(QStringLiteral("propModel"), t->propModel);
                if (t->isBarrier())
                    info.insert(QStringLiteral("flip"), t->flip);
                info.insert(QStringLiteral("base"), qRound(t->base));
                info.insert(QStringLiteral("tall"), qRound(t->tall));
            }
        } else {
            info.insert(QStringLiteral("length"), qRound(t->length()));
            info.insert(QStringLiteral("angle"), qRound(t->angle() * 10) / 10.0);
            if (t->isDoor()) {
                info.insert(QStringLiteral("tall"), qRound(t->tall));
                info.insert(QStringLiteral("flip"), t->flip);
            }
            if (t->isAnnotation()) {
                info.insert(QStringLiteral("text"), t->text);
                info.insert(QStringLiteral("textSize"), t->textSize);
            }
            if (t->isNote()) {
                info.insert(QStringLiteral("arrow"), t->a != t->b);
            }
            if (t->isDimension())
                info.insert(QStringLiteral("offset"), qRound(t->offset));
            if (t->isDrape()) {
                info.insert(QStringLiteral("base"), qRound(t->base));
                info.insert(QStringLiteral("tall"), qRound(t->tall));
            }
        }
    }
    if (!tapes.isEmpty() && fixtures.isEmpty() && pipes.isEmpty()) {
        const bool centered = tapes.first()->centered;
        if (std::all_of(tapes.cbegin(), tapes.cend(), [&](const Tape *t) { return t->centered == centered; }))
            info.insert(QStringLiteral("centered"), centered);
    }
    // Its slope in each view, read on the axis of one of its straight pipes.
    {
        QVariantList choices;
        for (const QString &uuid : std::as_const(m_selection))
            if (const Pipe *p = pipe(uuid); p && !p->isCorner() && !p->isStand() && p->trueLength() >= 1)
                choices.append(QVariantMap{{QStringLiteral("uuid"), p->uuid},
                                           {QStringLiteral("label"), tr("%1, %2 m").arg(p->name.isEmpty() ? positionName(*p) : p->name,
                                                                                    QLocale().toString(p->trueLength() / 1000, 'f', 2))}});
        if (!choices.isEmpty()) {
            QVariantMap angles, axes;
            for (const QString &view : {QStringLiteral("top"), QStringLiteral("front"), QStringLiteral("back"),
                                        QStringLiteral("side"), QStringLiteral("sideLeft")}) {
                angles.insert(view, axisAngle(view));
                const Pipe *p = axisPipe(view);
                axes.insert(view, p ? p->uuid : QString());
            }
            info.insert(QStringLiteral("axisAngles"), angles);
            info.insert(QStringLiteral("axisPipes"), axes);
            info.insert(QStringLiteral("axisChoices"), choices);
        }
    }
    // The structure they are part of, on its hoists.
    if (!pipes.isEmpty())
        for (const QVariant &v : loadsInfo()) {
            const QVariantMap s = v.toMap();
            if (s.value(QStringLiteral("pipes")).toStringList().contains(pipes.first()->uuid)) {
                info.insert(QStringLiteral("structureLoad"), s);
                break;
            }
        }
    if (info != m_selectionInfo) {
        m_selectionInfo = info;
        emit selectionInfoChanged();
    }
}

void Plan::updateRows() {
    // Conflicts: two fixtures sharing an address, or a Fixture ID.
    m_conflicting.clear();
    QHash<int, QList<const Fixture *>> byUniverse;
    QHash<int, QList<const Fixture *>> byId;
    for (const Fixture &f : m_fixtures) {
        if (f.address > 0)
            byUniverse[f.universe].append(&f);
        if (f.fixtureId > 0)
            byId[f.fixtureId].append(&f);
        if (f.address > 0 && f.address + footprint(f) - 1 > 512)
            m_conflicting.insert(f.uuid);
    }
    for (auto &list : byUniverse) {
        std::sort(list.begin(), list.end(), [](const Fixture *a, const Fixture *b) { return a->address < b->address; });
        int reach = 0;
        const Fixture *reacher = nullptr;
        for (const Fixture *f : list) {
            if (f->address <= reach) {
                m_conflicting.insert(f->uuid);
                m_conflicting.insert(reacher->uuid);
            }
            const int end = f->address + footprint(*f) - 1;
            if (end > reach) {
                reach = end;
                reacher = f;
            }
        }
    }
    for (const auto &list : std::as_const(byId))
        if (list.size() > 1)
            for (const Fixture *f : list)
                m_conflicting.insert(f->uuid);
    m_conflicts = int(m_conflicting.size());

    QList<const Fixture *> sorted;
    for (const Fixture &f : m_fixtures)
        sorted.append(&f);
    std::stable_sort(sorted.begin(), sorted.end(), [](const Fixture *a, const Fixture *b) {
        const int ia = a->fixtureId > 0 ? a->fixtureId : INT_MAX, ib = b->fixtureId > 0 ? b->fixtureId : INT_MAX;
        if (ia != ib)
            return ia < ib;
        if (a->universe != b->universe)
            return a->universe < b->universe;
        return a->address < b->address;
    });
    m_rows.clear();
    const QHash<QString, QString> groups = groupLabels();
    for (const Fixture *f : sorted) {
        const GdtfType *t = m_library ? m_library->type(f->type) : nullptr;
        const Pipe *p = pipe(f->pipe);
        const Layer *l = layer(f->layer);
        const int size = footprint(*f);
        m_rows.append(QVariantMap{
            {QStringLiteral("uuid"), f->uuid},
            {QStringLiteral("fixtureId"), f->fixtureId},
            {QStringLiteral("unit"), f->unit},
            {QStringLiteral("name"), f->name},
            {QStringLiteral("type"), t ? t->label() : f->type},
            {QStringLiteral("mode"), f->mode},
            {QStringLiteral("footprint"), size},
            {QStringLiteral("universe"), f->universe},
            {QStringLiteral("address"), f->address},
            {QStringLiteral("end"), f->address > 0 ? f->address + size - 1 : 0},
            {QStringLiteral("pipe"), p ? p->name : QString()},
            {QStringLiteral("group"), groupPath(f->group, groups)},
            {QStringLiteral("gel"), f->gel},
            {QStringLiteral("layer"), l ? l->name : QString()},
            {QStringLiteral("layerColor"), l ? l->color : QString()},
            {QStringLiteral("conflict"), m_conflicting.contains(f->uuid)},
            {QStringLiteral("selected"), m_selection.contains(f->uuid)},
        });
    }
}

// ---------------------------------------------------------------- files

QJsonObject Plan::toJson() const {
    QJsonArray pipes, fixtures;
    for (const Pipe &p : m_pipes)
        pipes.append(pipeToJson(p));
    for (const Fixture &f : m_fixtures)
        fixtures.append(fixtureToJson(f));
    QJsonArray tapes;
    for (const Tape &t : m_tapes)
        tapes.append(tapeToJson(t));
    QJsonArray layers;
    for (const Layer &l : m_layers)
        layers.append(QJsonObject{
            {QStringLiteral("uuid"), l.uuid}, {QStringLiteral("name"), l.name},
            {QStringLiteral("visible"), l.visible}, {QStringLiteral("color"), l.color},
        });
    return {
        {QStringLiteral("format"), QStringLiteral("lxplot")},
        {QStringLiteral("version"), 1},
        {QStringLiteral("title"), m_title},
        {QStringLiteral("venue"), m_venue},
        {QStringLiteral("contacts"), m_contacts.isEmpty() && !m_contactsShown ? QJsonValue() : [this] {
             QJsonArray list;
             for (Contact c : m_contacts) {
                 QJsonObject o;
                 for (const char *key : kContactKeys)
                     if (const QString v = *contactField(c, QLatin1String(key)); !v.isEmpty())
                         o.insert(QLatin1String(key), v);
                 list.append(o);
             }
             return QJsonValue(QJsonObject{{QStringLiteral("shown"), m_contactsShown}, {QStringLiteral("list"), list}});
         }()},
        {QStringLiteral("dateShown"), m_dateShown},
        {QStringLiteral("paper"), m_paper},
        // The 3D views' by their place: "3d:0", "3d:1"…
        {QStringLiteral("portraitPages"), [this] {
             QStringList l(m_portraitPages.cbegin(), m_portraitPages.cend());
             for (qsizetype i = 0; i < m_sketchViews.size(); ++i)
                 if (m_sketchViews[i].portrait)
                     l.append(QStringLiteral("3d:%1").arg(i));
             l.sort();
             return l.isEmpty() ? QJsonValue() : QJsonValue(QJsonArray::fromStringList(l));
         }()},
        {QStringLiteral("loadsInFrench"), m_loadsInFrench},
        {QStringLiteral("sketchDetail"), m_sketchDetail ? QJsonValue(m_sketchDetail) : QJsonValue()},
        {QStringLiteral("sketchMono"), m_sketchMono ? QJsonValue(true) : QJsonValue()},
        {QStringLiteral("snapshots"), m_snapshots.isEmpty() ? QJsonValue() : QJsonValue(m_snapshots)},
        {QStringLiteral("groupNames"), [this] {
             // Only the groups that are still there.
             const QSet<QString> live = liveGroups();
             QJsonObject o;
             for (auto it = m_groupNames.cbegin(); it != m_groupNames.cend(); ++it)
                 if (live.contains(it.key()))
                     o.insert(it.key(), it.value());
             return o.isEmpty() ? QJsonValue() : QJsonValue(o);
         }()},
        {QStringLiteral("groupParents"), [this] {
             const QSet<QString> live = liveGroups();
             QJsonObject o;
             for (auto it = m_groupParents.cbegin(); it != m_groupParents.cend(); ++it)
                 if (live.contains(it.key()))
                     o.insert(it.key(), it.value());
             return o.isEmpty() ? QJsonValue() : QJsonValue(o);
         }()},
        {QStringLiteral("sheetPages"), QJsonArray::fromStringList(m_sheetPages)},
        {QStringLiteral("sheetLabelUnits"), QStringLiteral("paper")},
        {QStringLiteral("freeScale"), m_freeScales.isEmpty() ? QJsonValue() : QJsonValue(QJsonArray::fromStringList([this] {
             QStringList l(m_freeScales.cbegin(), m_freeScales.cend());
             l.sort();
             return l;
         }()))},
        {QStringLiteral("sheetLabels"), QJsonArray::fromStringList([this] {
             QStringList l(m_sheetLabels.cbegin(), m_sheetLabels.cend());
             l.sort();
             return l;
         }())},
        {QStringLiteral("reportColumns"), QJsonArray::fromStringList(m_reportColumns)},
        // The first 3D view, then the others (null: from the house).
        {QStringLiteral("sketchCamera"), sketchJson(m_sketchViews.first())},
        {QStringLiteral("sketchViews"), m_sketchViews.size() < 2 ? QJsonValue() : [this] {
             QJsonArray more;
             for (qsizetype i = 1; i < m_sketchViews.size(); ++i)
                 more.append(sketchJson(m_sketchViews[i]));
             return QJsonValue(more);
         }()},
        {QStringLiteral("shots"), m_shots.isEmpty() ? QJsonValue() : [this] {
             QJsonArray list;
             for (const Shot &s : m_shots)
                 list.append(QJsonObject{{QStringLiteral("id"), s.id},
                                         {QStringLiteral("style"), s.style},
                                         {QStringLiteral("strength"), s.strength},
                                         {QStringLiteral("camera"), QJsonArray{s.eye.x(), s.eye.y(), s.eye.z(), s.look.x(), s.look.y(), s.look.z()}}});
             return QJsonValue(list);
         }()},
        {QStringLiteral("sheetArea"), !m_sheetAreas.contains(QStringLiteral("top")) ? QJsonValue() : rectJson(m_sheetAreas.value(QStringLiteral("top")))},
        {QStringLiteral("sheetAreaFront"), !m_sheetAreas.contains(QStringLiteral("front")) ? QJsonValue() : rectJson(m_sheetAreas.value(QStringLiteral("front")))},
        {QStringLiteral("sheetAreaSide"), !m_sheetAreas.contains(QStringLiteral("side")) ? QJsonValue() : rectJson(m_sheetAreas.value(QStringLiteral("side")))},
        {QStringLiteral("blockOnPlan"), blockJson(m_blockPlaces, QStringLiteral("top"))},
        {QStringLiteral("blockOnFront"), blockJson(m_blockPlaces, QStringLiteral("front"))},
        {QStringLiteral("blockOnSide"), blockJson(m_blockPlaces, QStringLiteral("side"))},
        {QStringLiteral("sheetOffset"), m_sheetOffsets.isEmpty() ? QJsonValue() : [this] {
             QJsonObject offsets;
             for (auto it = m_sheetOffsets.cbegin(); it != m_sheetOffsets.cend(); ++it)
                 offsets.insert(it.key(), QJsonArray{std::round(it.value().x()), std::round(it.value().y())});
             return QJsonValue(offsets);
         }()},
        {QStringLiteral("blockSize"), m_blockSizes.isEmpty() ? QJsonValue() : [this] {
             QJsonObject sizes;
             for (auto it = m_blockSizes.cbegin(); it != m_blockSizes.cend(); ++it)
                 sizes.insert(it.key(), it.value());
             return QJsonValue(sizes);
         }()},
        {QStringLiteral("blockWidth"), m_blockWidths.isEmpty() ? QJsonValue() : [this] {
             QJsonObject o;
             for (auto it = m_blockWidths.cbegin(); it != m_blockWidths.cend(); ++it)
                 o.insert(it.key(), it.value());
             return QJsonValue(o);
         }()},
        {QStringLiteral("blockHeight"), m_blockHeights.isEmpty() ? QJsonValue() : [this] {
             QJsonObject o;
             for (auto it = m_blockHeights.cbegin(); it != m_blockHeights.cend(); ++it)
                 o.insert(it.key(), it.value());
             return QJsonValue(o);
         }()},
        // The copies of the drawings: their areas and title blocks (the rest
        // is keyed by page as for the originals).
        {QStringLiteral("copyAreas"), [this] {
             QJsonObject o;
             for (auto it = m_sheetAreas.cbegin(); it != m_sheetAreas.cend(); ++it)
                 if (isPageCopy(it.key()))
                     o.insert(it.key(), rectJson(it.value()));
             return o.isEmpty() ? QJsonValue() : QJsonValue(o);
         }()},
        {QStringLiteral("copyBlocks"), [this] {
             QJsonObject o;
             for (auto it = m_blockPlaces.cbegin(); it != m_blockPlaces.cend(); ++it)
                 if (isPageCopy(it.key()))
                     o.insert(it.key(), blockJson(m_blockPlaces, it.key()));
             return o.isEmpty() ? QJsonValue() : QJsonValue(o);
         }()},
        // Each drawing page's name, line weights and what it leaves out.
        {QStringLiteral("pageLooks"), [this] {
             QJsonObject o;
             for (auto it = m_pageLooks.cbegin(); it != m_pageLooks.cend(); ++it) {
                 const PageLook &l = it.value();
                 QJsonObject look;
                 if (!l.name.isEmpty())
                     look.insert(QStringLiteral("name"), l.name);
                 if (l.fixtureLine != 1)
                     look.insert(QStringLiteral("fixtureLine"), l.fixtureLine);
                 if (l.structureLine != 1)
                     look.insert(QStringLiteral("structureLine"), l.structureLine);
                 const auto sorted = [](const QSet<QString> &set) {
                     QStringList list(set.cbegin(), set.cend());
                     list.sort();
                     return QJsonArray::fromStringList(list);
                 };
                 if (!l.items.isEmpty())
                     look.insert(QStringLiteral("hidden"), sorted(l.items));
                 if (!l.layers.isEmpty())
                     look.insert(QStringLiteral("hiddenLayers"), sorted(l.layers));
                 o.insert(it.key(), look);
             }
             return o.isEmpty() ? QJsonValue() : QJsonValue(o);
         }()},
        {QStringLiteral("legendRotations"), m_legendRotations.isEmpty() ? QJsonValue() : [this] {
             QJsonObject o;
             for (auto it = m_legendRotations.cbegin(); it != m_legendRotations.cend(); ++it)
                 o.insert(it.key(), it.value());
             return QJsonValue(o);
         }()},
        {QStringLiteral("sheetNotes"), m_sheetNotes.isEmpty() ? QJsonValue() : [this] {
             QJsonArray list;
             for (const SheetNote &n : m_sheetNotes) {
                 QJsonObject o{{QStringLiteral("id"), n.id}, {QStringLiteral("page"), n.page}, {QStringLiteral("text"), n.text},
                               {QStringLiteral("at"), QJsonArray{std::round(n.at.x()), std::round(n.at.y())}},
                               {QStringLiteral("tip"), QJsonArray{std::round(n.tip.x()), std::round(n.tip.y())}}};
                 if (n.size != 1)
                     o.insert(QStringLiteral("size"), n.size);
                 list.append(o);
             }
             return QJsonValue(list);
         }()},
        {QStringLiteral("pageImages"), m_pageImages.isEmpty() ? QJsonValue() : [this] {
             QJsonArray list;
             for (const PageImage &image : m_pageImages) {
                 QJsonObject o{{QStringLiteral("id"), image.id}, {QStringLiteral("page"), image.page},
                               {QStringLiteral("rect"), QJsonArray{std::round(image.rect.x() * 10) / 10, std::round(image.rect.y() * 10) / 10,
                                                                  std::round(image.rect.width() * 10) / 10, std::round(image.rect.height() * 10) / 10}},
                               {QStringLiteral("data"), image.data}};
                 if (image.index != 0)
                     o.insert(QStringLiteral("index"), image.index);
                 list.append(o);
             }
             return QJsonValue(list);
         }()},
        {QStringLiteral("legendOrder"), m_legendOrder.isEmpty() ? QJsonValue() : QJsonValue(QJsonArray::fromStringList(m_legendOrder))},
        {QStringLiteral("legendTexts"), m_legendTexts.isEmpty() ? QJsonValue() : [this] {
             QJsonObject o;
             for (auto it = m_legendTexts.cbegin(); it != m_legendTexts.cend(); ++it)
                 o.insert(it.key(), QJsonObject::fromVariantMap(it.value()));
             return QJsonValue(o);
         }()},
        {QStringLiteral("layers"), layers},
        {QStringLiteral("underlays"), m_underlays.isEmpty() ? QJsonValue() : [this] {
             QJsonArray list;
             for (const Underlay &u : m_underlays) {
                 QJsonObject o{{QStringLiteral("uuid"), u.uuid}, {QStringLiteral("name"), u.name}, {QStringLiteral("data"), u.data},
                               {QStringLiteral("x"), u.offset.x()}, {QStringLiteral("y"), u.offset.y()},
                               {QStringLiteral("unitMm"), u.unitMm}};
                 if (u.rotation != 0)
                     o.insert(QStringLiteral("rotation"), u.rotation);
                 if (!u.visible)
                     o.insert(QStringLiteral("visible"), false);
                 if (u.ownColors)
                     o.insert(QStringLiteral("ownColors"), true);
                 if (!u.hiddenLayers.isEmpty())
                     o.insert(QStringLiteral("hiddenLayers"), QJsonArray::fromStringList(u.hiddenLayers));
                 if (u.standing)
                     o.insert(QStringLiteral("standing"), QJsonArray{u.base.x(), u.base.y()});
                 list.append(o);
             }
             return QJsonValue(list);
         }()},
        {QStringLiteral("currentLayer"), m_currentLayer},
        {QStringLiteral("pipes"), pipes},
        {QStringLiteral("fixtures"), fixtures},
        {QStringLiteral("tapes"), tapes},
        {QStringLiteral("hoists"), [this] {
             QJsonArray list;
             for (const Hoist &h : m_hoists) {
                 QJsonObject o{{QStringLiteral("uuid"), h.uuid},
                               {QStringLiteral("name"), h.name},
                               {QStringLiteral("pipe"), h.pipe},
                               {QStringLiteral("at"), h.at},
                               {QStringLiteral("capacity"), h.capacity},
                               {QStringLiteral("weight"), h.weight},
                               {QStringLiteral("chainKgPerMeter"), h.chainKgPerM},
                               {QStringLiteral("anchor"), QJsonArray{h.anchor.x(), h.anchor.y(), h.anchor.z()}}};
                 if (h.climbing)
                     o.insert(QStringLiteral("climbing"), true);
                 list.append(o);
             }
             return list;
         }()},
    };
}

int Plan::replaceSelectedType(const QString &type, const QString &mode) {
    const GdtfType *t = m_library ? m_library->type(type) : nullptr;
    if (!t)
        return 0;
    const QString newMode = t->modeIndex(mode) >= 0 ? mode : (t->modes.isEmpty() ? QString() : t->modes.first().name);
    const QString newName = t->shortName.isEmpty() ? t->name : t->shortName;
    QList<Fixture *> picked;
    for (Fixture *f : selectedFixtures())
        if (f->type != t->fileName || f->mode != newMode)
            picked.append(f);
    if (picked.isEmpty())
        return 0;
    checkpoint();
    for (Fixture *f : std::as_const(picked)) {
        const GdtfType *was = m_library->type(f->type);
        const bool ownName = !f->name.isEmpty() && (!was || (f->name != was->shortName && f->name != was->name));
        f->type = t->fileName;
        f->mode = newMode;
        if (!ownName)
            f->name = newName;
    }
    commit();
    return int(picked.size());
}

int Plan::relinkTypes() {
    if (!m_library)
        return 0;
    int changed = 0;
    for (const Fixture &f : std::as_const(m_fixtures))
        changed += m_library->current(f.type) != f.type;
    if (changed == 0)
        return 0;
    checkpoint();
    for (Fixture &f : m_fixtures)
        f.type = m_library->current(f.type);
    commit();
    return changed;
}

bool Plan::fromJson(const QJsonObject &json, QString *error) {
    // Plans saved under the app's names before say "lxcad", or "rigplan" (Rig Plan).
    const QString format = json.value(QStringLiteral("format")).toString();
    if (format != QLatin1String("lxplot") && format != QLatin1String("lxcad") && format != QLatin1String("rigplan")) {
        if (error)
            *error = tr("This is not an LXPlot file");
        return false;
    }
    // Its imported models, known before the props that are them are read.
    const QJsonObject propMeshes = json.value(QStringLiteral("propMeshes")).toObject();
    for (auto it = propMeshes.begin(); it != propMeshes.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        if (it.key().startsWith(QLatin1String("imported-")))
            Props::addImportedData(it.key(), o.value(QStringLiteral("name")).toString(),
                                   QByteArray::fromBase64(o.value(QStringLiteral("data")).toString().toLatin1()));
    }
    if (!propMeshes.isEmpty())
        emit propModelsChanged();
    m_title = json.value(QStringLiteral("title")).toString();
    m_venue = json.value(QStringLiteral("venue")).toString();
    m_dateShown = json.value(QStringLiteral("dateShown")).toBool(true); // plans from before show it
    m_contacts.clear();
    m_contactsShown = false;
    {
        const auto read = [&](const QJsonObject &o) {
            Contact c;
            for (const char *key : kContactKeys)
                *contactField(c, QLatin1String(key)) = o.value(QLatin1String(key)).toString();
            return c;
        };
        const QJsonObject all = json.value(QStringLiteral("contacts")).toObject();
        m_contactsShown = all.value(QStringLiteral("shown")).toBool();
        for (const QJsonValue &v : all.value(QStringLiteral("list")).toArray())
            m_contacts.append(read(v.toObject()));
        // The one contact of before.
        const QJsonObject one = json.value(QStringLiteral("contact")).toObject();
        if (!one.isEmpty() && m_contacts.isEmpty()) {
            m_contactsShown = one.value(QStringLiteral("shown")).toBool();
            if (const Contact c = read(one); !c.isEmpty())
                m_contacts.append(c);
        }
    }
    m_paper = json.value(QStringLiteral("paper")).toString() == QLatin1String("A4") ? QStringLiteral("A4") : QStringLiteral("A3");
    m_loadsInFrench = json.value(QStringLiteral("loadsInFrench")).toBool();
    m_sketchDetail = std::clamp(json.value(QStringLiteral("sketchDetail")).toInt(0), 0, 3);
    m_sketchMono = json.value(QStringLiteral("sketchMono")).toBool();
    m_snapshots = json.value(QStringLiteral("snapshots")).toArray();
    m_groupNames.clear();
    {
        const QJsonObject names = json.value(QStringLiteral("groupNames")).toObject();
        for (auto it = names.constBegin(); it != names.constEnd(); ++it)
            m_groupNames.insert(it.key(), it.value().toString());
    }
    m_groupParents.clear();
    {
        const QJsonObject parents = json.value(QStringLiteral("groupParents")).toObject();
        for (auto it = parents.constBegin(); it != parents.constEnd(); ++it)
            if (it.key() != it.value().toString())
                m_groupParents.insert(it.key(), it.value().toString());
    }
    {
        const auto view = [](const QJsonValue &value) {
            const QJsonArray c = value.toArray();
            return c.size() == 6 ? SketchView{QVector3D(float(c[0].toDouble()), float(c[1].toDouble()), float(c[2].toDouble())),
                                              QVector3D(float(c[3].toDouble()), float(c[4].toDouble()), float(c[5].toDouble()))}
                                 : SketchView{};
        };
        m_sketchViews = {view(json.value(QStringLiteral("sketchCamera")))};
        for (const QJsonValue &v : json.value(QStringLiteral("sketchViews")).toArray())
            m_sketchViews.append(view(v));
        m_portraitPages.clear();
        for (const QJsonValue &v : json.value(QStringLiteral("portraitPages")).toArray()) {
            const QString k = v.toString();
            if (k.startsWith(QLatin1String("3d:"))) {
                const int i = k.mid(3).toInt();
                if (i >= 0 && i < m_sketchViews.size())
                    m_sketchViews[i].portrait = true;
            } else if (isDrawingPage(k) || k == QLatin1String("flat")) {
                m_portraitPages.insert(k);
            }
        }
        // The shots, their pictures from the file (or kept from before, undoing).
        const QJsonObject pictures = json.value(QStringLiteral("shotImages")).toObject();
        for (auto it = pictures.begin(); it != pictures.end(); ++it)
            m_shotData.insert(it.key(), QByteArray::fromBase64(it.value().toString().toLatin1()));
        m_shots.clear();
        for (const QJsonValue &v : json.value(QStringLiteral("shots")).toArray()) {
            const QJsonObject o = v.toObject();
            const QJsonArray c = o.value(QStringLiteral("camera")).toArray();
            Shot s{o.value(QStringLiteral("id")).toString(), o.value(QStringLiteral("style")).toString(),
                   std::clamp(o.value(QStringLiteral("strength")).toDouble(2), 0.5, 4.0)};
            if (c.size() == 6) {
                s.eye = QVector3D(float(c[0].toDouble()), float(c[1].toDouble()), float(c[2].toDouble()));
                s.look = QVector3D(float(c[3].toDouble()), float(c[4].toDouble()), float(c[5].toDouble()));
            }
            if (m_shotData.contains(s.id))
                m_shots.append(s);
        }
        m_legendOrder.clear();
        for (const QJsonValue &k : json.value(QStringLiteral("legendOrder")).toArray())
            m_legendOrder.append(k.toString());
        m_legendRotations.clear();
        const QJsonObject rotations = json.value(QStringLiteral("legendRotations")).toObject();
        for (auto it = rotations.begin(); it != rotations.end(); ++it)
            if (const double r = std::fmod(it.value().toDouble(), 360.0); r != 0)
                m_legendRotations.insert(it.key(), r < 0 ? r + 360 : r);
        m_sheetNotes.clear();
        for (const QJsonValue &v : json.value(QStringLiteral("sheetNotes")).toArray()) {
            const QJsonObject o = v.toObject();
            const QJsonArray at = o.value(QStringLiteral("at")).toArray(), tip = o.value(QStringLiteral("tip")).toArray();
            SheetNote n{o.value(QStringLiteral("id")).toString(newUuid()), o.value(QStringLiteral("page")).toString(),
                        QPointF(at.at(0).toDouble(), at.at(1).toDouble()), QPointF(tip.at(0).toDouble(), tip.at(1).toDouble()),
                        o.value(QStringLiteral("text")).toString(), std::clamp(o.value(QStringLiteral("size")).toDouble(1), 0.4, 5.0)};
            if (isDrawingPage(n.page) && at.size() == 2 && tip.size() == 2)
                m_sheetNotes.append(n);
        }
        m_pageImages.clear();
        for (const QJsonValue &v : json.value(QStringLiteral("pageImages")).toArray()) {
            const QJsonObject o = v.toObject();
            const QJsonArray r = o.value(QStringLiteral("rect")).toArray();
            PageImage image{o.value(QStringLiteral("id")).toString(newUuid()), o.value(QStringLiteral("page")).toString(),
                            std::max(0, o.value(QStringLiteral("index")).toInt()),
                            QRectF(r.at(0).toDouble(), r.at(1).toDouble(), r.at(2).toDouble(), r.at(3).toDouble()),
                            o.value(QStringLiteral("data")).toString()};
            if (!image.page.isEmpty() && r.size() == 4 && image.rect.width() > 0 && image.rect.height() > 0 && !image.data.isEmpty())
                m_pageImages.append(image);
        }
        m_legendTexts.clear();
        const QJsonObject texts = json.value(QStringLiteral("legendTexts")).toObject();
        for (auto it = texts.begin(); it != texts.end(); ++it) {
            QVariantMap fields;
            const QJsonObject t = it.value().toObject();
            for (const char *field : {"name", "mode", "channels", "beam", "note"})
                if (const QString v = t.value(QLatin1String(field)).toString(); !v.isEmpty())
                    fields.insert(QLatin1String(field), v);
            if (!fields.isEmpty())
                m_legendTexts.insert(it.key(), fields);
        }
        m_sheetAreas.clear();
        m_freeScales.clear();
        for (const QJsonValue &v : json.value(QStringLiteral("freeScale")).toArray())
            if (isDrawingPage(v.toString()))
                m_freeScales.insert(v.toString());
        for (const auto &[key, view] : {std::pair{"sheetArea", "top"}, {"sheetAreaFront", "front"}, {"sheetAreaSide", "side"}}) {
            const QJsonArray a = json.value(QLatin1String(key)).toArray();
            const QRectF r = a.size() == 4 ? QRectF(a[0].toDouble(), a[1].toDouble(), a[2].toDouble(), a[3].toDouble()) : QRectF();
            if (r.isValid())
                m_sheetAreas.insert(QLatin1String(view), r);
        }
        const QJsonObject copyAreas = json.value(QStringLiteral("copyAreas")).toObject();
        for (auto it = copyAreas.begin(); it != copyAreas.end(); ++it) {
            const QJsonArray a = it.value().toArray();
            const QRectF r = a.size() == 4 ? QRectF(a[0].toDouble(), a[1].toDouble(), a[2].toDouble(), a[3].toDouble()) : QRectF();
            if (r.isValid() && isPageCopy(it.key()))
                m_sheetAreas.insert(it.key(), r);
        }
        m_pageLooks.clear();
        const QJsonObject looks = json.value(QStringLiteral("pageLooks")).toObject();
        for (auto it = looks.begin(); it != looks.end(); ++it) {
            if (!isDrawingPage(it.key()))
                continue;
            const QJsonObject o = it.value().toObject();
            PageLook l;
            l.name = o.value(QStringLiteral("name")).toString().simplified();
            l.fixtureLine = std::clamp(o.value(QStringLiteral("fixtureLine")).toDouble(1), kMinPageLine, kMaxPageLine);
            l.structureLine = std::clamp(o.value(QStringLiteral("structureLine")).toDouble(1), kMinPageLine, kMaxPageLine);
            for (const QJsonValue &v : o.value(QStringLiteral("hidden")).toArray())
                l.items.insert(v.toString());
            for (const QJsonValue &v : o.value(QStringLiteral("hiddenLayers")).toArray())
                l.layers.insert(v.toString());
            if (!l.isEmpty())
                m_pageLooks.insert(it.key(), l);
        }
        // The pages kept, in their order (a "3d" for each 3D view); the plan and report when none are
        // (3D pages are taken from the 3D view).
        m_sheetPages.clear();
        for (const QJsonValue &v : json.value(QStringLiteral("sheetPages")).toArray())
            m_sheetPages.append(v.toString());
        fitSketchPages();
        if (m_sheetPages.isEmpty()) {
            m_sheetPages = {QStringLiteral("top"), QStringLiteral("report")};
            fitSketchPages();
        }
        // The labels shown, and the report's columns; as they always were when not saved.
        if (json.contains(QStringLiteral("sheetLabels"))) {
            m_sheetLabels.clear();
            for (const QJsonValue &v : json.value(QStringLiteral("sheetLabels")).toArray())
                m_sheetLabels.insert(v.toString());
        } else {
            m_sheetLabels = defaultSheetLabels();
        }
        QStringList columns;
        const QJsonArray wanted = json.value(QStringLiteral("reportColumns")).toArray();
        for (const QJsonValue &v : wanted)
            if (reportKeys().contains(v.toString()) && !columns.contains(v.toString()))
                columns.append(v.toString());
        m_reportColumns = columns.isEmpty() ? defaultReportColumns() : columns;
        m_blockPlaces.clear();
        for (const auto &[key, view] : {std::pair{"blockOnPlan", "top"}, {"blockOnFront", "front"}, {"blockOnSide", "side"}}) {
            const QJsonArray block = json.value(QLatin1String(key)).toArray();
            if (block.size() == 2)
                m_blockPlaces.insert(QLatin1String(view), QPointF(std::clamp(block[0].toDouble(), 0.0, 1.0),
                                                                  std::clamp(block[1].toDouble(), 0.0, 1.0)));
        }
        const QJsonObject copyBlocks = json.value(QStringLiteral("copyBlocks")).toObject();
        for (auto it = copyBlocks.begin(); it != copyBlocks.end(); ++it) {
            const QJsonArray block = it.value().toArray();
            if (block.size() == 2 && isPageCopy(it.key()))
                m_blockPlaces.insert(it.key(), QPointF(std::clamp(block[0].toDouble(), 0.0, 1.0), std::clamp(block[1].toDouble(), 0.0, 1.0)));
        }
        m_sheetOffsets.clear();
        const QJsonObject offsets = json.value(QStringLiteral("sheetOffset")).toObject();
        for (const QString &view : offsets.keys()) {
            const QJsonArray o = offsets.value(view).toArray();
            if (isDrawingPage(view) && o.size() == 2 && (o[0].toDouble() != 0 || o[1].toDouble() != 0))
                m_sheetOffsets.insert(view, QPointF(o[0].toDouble(), o[1].toDouble()));
        }
        m_blockSizes.clear();
        const QJsonObject sizes = json.value(QStringLiteral("blockSize")).toObject();
        for (const QString &view : sizes.keys()) {
            const double size = sizes.value(view).toDouble(1);
            if (isDrawingPage(view) && size != 1)
                m_blockSizes.insert(view, std::clamp(size, kMinBlockSize, kMaxBlockSize));
        }
        m_blockWidths.clear();
        m_blockHeights.clear();
        const QJsonObject widths = json.value(QStringLiteral("blockWidth")).toObject();
        const QJsonObject heights = json.value(QStringLiteral("blockHeight")).toObject();
        for (const QString &view : widths.keys())
            if (const double w = widths.value(view).toDouble(1); isDrawingPage(view) && w != 1)
                m_blockWidths.insert(view, std::clamp(w, 0.5, 2.5));
        for (const QString &view : heights.keys())
            if (const double h = heights.value(view).toDouble(0); isDrawingPage(view) && h > 0)
                m_blockHeights.insert(view, std::max(20.0, h));
    }
    m_pipes.clear();
    m_fixtures.clear();
    m_layers.clear();
    for (const QJsonValue &v : json.value(QStringLiteral("layers")).toArray()) {
        const QJsonObject o = v.toObject();
        Layer l;
        l.uuid = o.value(QStringLiteral("uuid")).toString(newUuid());
        l.name = o.value(QStringLiteral("name")).toString();
        l.visible = o.value(QStringLiteral("visible")).toBool(true);
        if (const QColor c(o.value(QStringLiteral("color")).toString()); c.isValid())
            l.color = c.name();
        m_layers.append(l);
    }
    m_currentLayer = json.value(QStringLiteral("currentLayer")).toString();
    for (const QJsonValue &v : json.value(QStringLiteral("pipes")).toArray())
        m_pipes.append(pipeFromJson(v.toObject()));
    for (const QJsonValue &v : json.value(QStringLiteral("fixtures")).toArray())
        m_fixtures.append(fixtureFromJson(v.toObject()));
    // Types since replaced by a newer revision go by their new name.
    if (m_library)
        for (Fixture &f : m_fixtures)
            f.type = m_library->current(f.type);
    m_tapes.clear();
    for (const QJsonValue &v : json.value(QStringLiteral("tapes")).toArray())
        m_tapes.append(tapeFromJson(v.toObject()));
    // The drawings under the plan, their contents from the file (or kept from before, undoing).
    const QJsonObject drawingData = json.value(QStringLiteral("underlayData")).toObject();
    for (auto it = drawingData.begin(); it != drawingData.end(); ++it)
        m_underlayData.insert(it.key(), QByteArray::fromBase64(it.value().toString().toLatin1()));
    m_underlays.clear();
    for (const QJsonValue &v : json.value(QStringLiteral("underlays")).toArray()) {
        const QJsonObject o = v.toObject();
        Underlay u;
        u.uuid = o.value(QStringLiteral("uuid")).toString(newUuid());
        u.name = o.value(QStringLiteral("name")).toString();
        u.data = o.value(QStringLiteral("data")).toString();
        u.offset = QPointF(o.value(QStringLiteral("x")).toDouble(), o.value(QStringLiteral("y")).toDouble());
        u.rotation = o.value(QStringLiteral("rotation")).toDouble();
        u.unitMm = o.value(QStringLiteral("unitMm")).toDouble(1);
        if (!(u.unitMm > 0))
            u.unitMm = 1;
        u.visible = o.value(QStringLiteral("visible")).toBool(true);
        u.ownColors = o.value(QStringLiteral("ownColors")).toBool();
        for (const QJsonValue &l : o.value(QStringLiteral("hiddenLayers")).toArray())
            u.hiddenLayers.append(l.toString());
        if (const QJsonArray stand = o.value(QStringLiteral("standing")).toArray(); stand.size() == 2) {
            u.standing = true;
            u.base = QPointF(stand[0].toDouble(), stand[1].toDouble());
        }
        if (m_underlayData.contains(u.data))
            m_underlays.append(u);
    }
    m_hoists.clear();
    for (const QJsonValue &v : json.value(QStringLiteral("hoists")).toArray()) {
        const QJsonObject o = v.toObject();
        Hoist h;
        h.uuid = o.value(QStringLiteral("uuid")).toString(newUuid());
        h.name = o.value(QStringLiteral("name")).toString();
        h.pipe = o.value(QStringLiteral("pipe")).toString();
        h.at = o.value(QStringLiteral("at")).toDouble();
        h.capacity = o.value(QStringLiteral("capacity")).toDouble(500);
        h.climbing = o.value(QStringLiteral("climbing")).toBool(false);
        h.weight = o.value(QStringLiteral("weight")).toDouble(Hoist::estimatedWeight(h.capacity));
        h.chainKgPerM = o.value(QStringLiteral("chainKgPerMeter")).toDouble(Hoist::chainKgPerMeter(h.capacity));
        const QJsonArray anchor = o.value(QStringLiteral("anchor")).toArray();
        if (anchor.size() == 3)
            h.anchor = QVector3D(float(anchor[0].toDouble()), float(anchor[1].toDouble()), float(anchor[2].toDouble()));
        else
            h.anchor = plumbAnchor(h, kAnchorHeight);
        m_hoists.append(h);
    }
    ++m_content;
    ensureLayers();
    // Labels moved on the sheet were once kept in the plan's millimetres, at
    // the sheet's scale then: now in the paper's, so a zoom keeps them by their fixture.
    if (json.value(QStringLiteral("sheetLabelUnits")).toString() != QLatin1String("paper")) {
        const QSizeF paper = paperSize();
        int scale = 100;
        sheetTransform(QRectF(0, 0, paper.width() - 20, paper.height() - 20), 1, &scale);
        for (Fixture &f : m_fixtures) {
            f.sheetIdOffset /= scale;
            f.sheetPatchOffset /= scale;
        }
        for (Pipe &p : m_pipes)
            p.sheetLabelOffset /= scale;
    }
    return true;
}

void Plan::clear() {
    m_title.clear();
    m_venue.clear();
    m_contacts.clear();
    m_contactsShown = false;
    m_dateShown = true;
    m_paper = QStringLiteral("A3");
    m_loadsInFrench = false;
    // The 3D pages are pictures taken from the 3D view: none until one is.
    m_sheetPages = {QStringLiteral("top"), QStringLiteral("report"), QStringLiteral("positions")};
    m_shots.clear();
    fitSketchPages();
    m_sheetLabels = defaultSheetLabels();
    m_reportColumns = defaultReportColumns();
    m_blockPlaces.clear();
    m_blockSizes.clear();
    m_blockWidths.clear();
    m_blockHeights.clear();
    m_sheetOffsets.clear();
    m_portraitPages.clear();
    m_pageLooks.clear();
    m_legendRotations.clear();
    m_sheetNotes.clear();
    m_pageImages.clear();
    for (SketchView &v : m_sketchViews)
        v.portrait = false;
    m_groupNames.clear();
    m_groupParents.clear();
    m_pipes.clear();
    m_fixtures.clear();
    m_tapes.clear();
    m_underlays.clear();
    m_hoists.clear();
    ++m_content;
    m_layers.clear();
    ensureLayers();
    m_selection.clear();
    m_undo.clear();
    m_grounded = {};
    m_redo.clear();
    m_filePath.clear();
    m_saved = QJsonDocument(toJson()).toJson(QJsonDocument::Compact);
    emit filePathChanged();
    emit selectionChanged();
    commit();
}

bool Plan::save(const QString &path) {
    const QString target = path.isEmpty() ? m_filePath : path;
    if (target.isEmpty()) {
        fail(tr("Choose where to save the plan"));
        return false;
    }
    const QByteArray state = QJsonDocument(toJson()).toJson(QJsonDocument::Compact);
    const QJsonDocument doc(toFile());
    QSaveFile file(target);
    file.setDirectWriteFallback(false);
    const QByteArray pretty = doc.toJson(QJsonDocument::Indented);
    if (!file.open(QIODevice::WriteOnly) || file.write(pretty) != pretty.size() || !file.commit()) {
        fail(tr("Could not save %1: %2").arg(QFileInfo(target).fileName(), file.errorString()));
        return false;
    }
    m_saved = state;
    if (m_filePath != target) {
        m_filePath = target;
        emit filePathChanged();
    }
    emit changed();
    return true;
}

bool Plan::load(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        fail(tr("Could not open %1: %2").arg(QFileInfo(path).fileName(), file.errorString()));
        return false;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    QString error;
    if (doc.isNull() || !fromJson(doc.object(), &error)) {
        fail(tr("Could not open %1: %2").arg(QFileInfo(path).fileName(),
                                              error.isEmpty() ? parseError.errorString() : error));
        return false;
    }
    m_selection.clear();
    m_undo.clear();
    m_grounded = {};
    m_redo.clear();
    m_filePath = path;
    m_saved = QJsonDocument(toJson()).toJson(QJsonDocument::Compact);
    emit filePathChanged();
    emit selectionChanged();
    commit();
    return true;
}

bool Plan::recover(const QJsonObject &json, const QString &path) {
    QString error;
    if (!fromJson(json, &error)) {
        fail(tr("Could not recover the plan: %1").arg(error));
        return false;
    }
    m_selection.clear();
    m_undo.clear();
    m_grounded = {};
    m_redo.clear();
    m_filePath = path;
    // Never saved as it is now: asks to be saved before it is closed.
    m_saved.clear();
    emit filePathChanged();
    emit selectionChanged();
    commit();
    return true;
}

bool Plan::exportCsv(const QString &path) {
    auto field = [](QString s) {
        if (s.contains(QLatin1Char(',')) || s.contains(QLatin1Char('"')) || s.contains(QLatin1Char('\n')))
            s = QLatin1Char('"') + s.replace(QStringLiteral("\""), QStringLiteral("\"\"")) + QLatin1Char('"');
        return s;
    };
    QByteArray out = "Fixture ID,Unit,Name,Type,Mode,Channels,Universe,Address,Position,Layer,Gel,Purpose,X (mm),Y (mm),Z (mm)\n";
    for (const QVariant &v : std::as_const(m_rows)) {
        const QVariantMap r = v.toMap();
        const Fixture *f = nullptr;
        for (const Fixture &x : m_fixtures)
            if (x.uuid == r.value(QStringLiteral("uuid")).toString())
                f = &x;
        if (!f)
            continue;
        QStringList cells = {
            f->fixtureId > 0 ? QString::number(f->fixtureId) : QString(),
            f->unit > 0 ? QString::number(f->unit) : QString(),
            field(f->name), field(r.value(QStringLiteral("type")).toString()), field(f->mode),
            QString::number(footprint(*f)),
            f->address > 0 ? QString::number(f->universe) : QString(),
            f->address > 0 ? QString::number(f->address) : QString(),
            field(r.value(QStringLiteral("pipe")).toString()), field(r.value(QStringLiteral("layer")).toString()), field(f->gel), field(f->purpose),
            QString::number(qRound(f->pos.x())), QString::number(qRound(f->pos.y())), QString::number(qRound(f->z)),
        };
        out += cells.join(QLatin1Char(',')).toUtf8() + '\n';
    }
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(out) != out.size() || !file.commit()) {
        fail(tr("Could not write %1: %2").arg(QFileInfo(path).fileName(), file.errorString()));
        return false;
    }
    return true;
}

bool Plan::exportMvr(const QString &path) {
    QString error;
    if (!Mvr::write(*this, path, &error)) {
        fail(tr("Could not export %1: %2").arg(QFileInfo(path).fileName(), error));
        return false;
    }
    return true;
}

bool Plan::importMvr(const QString &path) {
    QString error, summary;
    if (!Mvr::read(*this, path, &error, &summary)) {
        fail(tr("Could not read %1: %2").arg(QFileInfo(path).fileName(), error));
        return false;
    }
    emit notice(tr("Read %1").arg(summary));
    return true;
}

// ---------------------------------------------------------------- elevations

QRectF ElevationItem::bounds() const {
    QRectF r;
    for (const QPolygonF &p : shapes)
        r = r.isNull() ? p.boundingRect() : r.united(p.boundingRect());
    return r;
}

namespace {
QPolygonF convexHull(QList<QPointF> points) {
    std::sort(points.begin(), points.end(), [](const QPointF &a, const QPointF &b) {
        return a.x() < b.x() || (a.x() == b.x() && a.y() < b.y());
    });
    if (points.size() < 3)
        return QPolygonF(points);
    auto cross = [](const QPointF &o, const QPointF &a, const QPointF &b) {
        return (a.x() - o.x()) * (b.y() - o.y()) - (a.y() - o.y()) * (b.x() - o.x());
    };
    QList<QPointF> hull(points.size() * 2);
    qsizetype k = 0;
    for (qsizetype i = 0; i < points.size(); ++i) {
        while (k >= 2 && cross(hull[k - 2], hull[k - 1], points[i]) <= 0)
            --k;
        hull[k++] = points[i];
    }
    for (qsizetype i = points.size() - 2, t = k + 1; i >= 0; --i) {
        while (k >= t && cross(hull[k - 2], hull[k - 1], points[i]) <= 0)
            --k;
        hull[k++] = points[i];
    }
    hull.resize(std::max<qsizetype>(0, k - 1));
    return QPolygonF(hull);
}

double distanceToPolygon(const QPointF &p, const QPolygonF &poly) {
    if (poly.containsPoint(p, Qt::OddEvenFill))
        return 0;
    double best = 1e18;
    for (qsizetype i = 0; i < poly.size(); ++i) {
        const QPointF a = poly[i], b = poly[(i + 1) % poly.size()];
        const QPointF ab = b - a;
        const double len2 = QPointF::dotProduct(ab, ab);
        const double t = len2 > 0 ? std::clamp(QPointF::dotProduct(p - a, ab) / len2, 0.0, 1.0) : 0;
        best = std::min(best, QLineF(p, a + ab * t).length());
    }
    return best;
}
} // namespace

QList<ElevationItem> Plan::elevation(const QString &view) const {
    const ViewAxes axes = viewAxes(view);
    auto project = [&view](const QVector3D &p) { return Plan::project(view, p); };
    // Far is big: away from the viewer.
    auto depthOf = [&axes](const QVector3D &p) { return -double(QVector3D::dotProduct(p, axes.toward)); };
    QList<ElevationItem> out;
    // A wall's pieces in one plane, by its group, its turn and where its plane lies: its item.
    QHash<QString, int> wallPlanes;

    const QHash<QString, int> heads = structureHeads();
    for (const Pipe &p : m_pipes) {
        if (!isVisible(p) || p.trueLength() <= 0)
            continue;
        ElevationItem item;
        item.uuid = p.uuid;
        item.kind = QStringLiteral("pipe");
        // A structure named once, by its head.
        item.label = p.labelHidden || heads.value(p.uuid, -1) != int(&p - m_pipes.data()) ? QString() : p.name;
        item.idOffset = p.viewOffsets.value(view + QStringLiteral(":name"));
        item.idSize = p.sheetLabelSize;
        item.color = colorOf(p);
        item.selected = m_selection.contains(p.uuid);
        QList<TubeLine> tubes;
        item.shapes = pipeOutline(p, view, &item.lines, &item.depth, TrussModel::find(p.truss) ? &tubes : nullptr);
        for (const TubeLine &tube : std::as_const(tubes))
            item.tubes.append({tube.line, tube.diameter, tube.height});
        // Its head: how low and how high the whole structure reaches, from the stage.
        if (heads.value(p.uuid, -1) == int(&p - m_pipes.data()) && !p.isStand()) {
            QList<const Pipe *> structure;
            for (const Pipe &q : m_pipes)
                if (heads.value(q.uuid, -1) == heads.value(p.uuid, -1) && isVisible(q))
                    structure.append(&q);
            double lo = 0, hi = 0;
            if (reachOf(structure, &lo, &hi)) {
                const double stage = stageTopFor(structure);
                item.heights = tr("↓%1 ↑%2 m").arg(QLocale().toString((lo - stage) / 1000, 'f', 2), QLocale().toString((hi - stage) / 1000, 'f', 2));
            }
        }
        std::stable_sort(item.tubes.begin(), item.tubes.end(), [](const auto &x, const auto &y) { return x.depth < y.depth; });
        out.append(item);
    }

    for (const Tape &t : m_tapes) {
        if (!isVisible(t) || !t.hasVolume())
            continue;
        ElevationItem item;
        item.uuid = t.uuid;
        item.kind = t.isDrape() ? QStringLiteral("drape") : QStringLiteral("box");
        item.color = colorOf(t);
        item.selected = m_selection.contains(t.uuid);
        // A line array: its frame and each cabinet, as they hang; subs: each cabinet.
        if (t.isSpeaker()) {
            QList<ArrayShape::Box> boxes;
            if (t.isLineArray()) {
                const ArrayShape s = LineArray::shape(t);
                boxes = QList<ArrayShape::Box>{s.frame} + s.cabinets;
            } else {
                for (const SubShape::Cabinet &c : Subwoofer::shape(t).cabinets)
                    boxes << c.box;
            }
            double depth = 0;
            int n = 0;
            for (const ArrayShape::Box &b : boxes) {
                QList<QPointF> points;
                for (const QVector3D &c : b) {
                    points.append(project(c));
                    depth += depthOf(QVector3D(c.x(), c.y(), 0));
                    ++n;
                }
                item.shapes.append(convexHull(points));
            }
            item.depth = depth / std::max(1, n);
            out.append(item);
            continue;
        }
        const QPolygonF outline = t.outline();
        const QList<QPointF> corners = t.isDrape() ? QList<QPointF>{t.a, t.b} : QList<QPointF>(outline.cbegin(), outline.cend());
        QList<QPointF> points;
        double depth = 0;
        for (const QPointF &c : corners) {
            for (double z : {t.base, t.base + t.tall})
                points.append(project(QVector3D(float(c.x()), float(c.y()), float(z))));
            depth += depthOf(QVector3D(float(c.x()), float(c.y()), 0));
        }
        item.depth = depth / std::max<qsizetype>(1, corners.size());
        item.shapes.append(convexHull(points));
        // The pieces a door cut a wall into, and walls laid in line, in one
        // plane: one wall with its openings, not an outline round each piece.
        if (t.isWall()) {
            const QString key = wallSpan(t).plane;
            if (const auto at = wallPlanes.constFind(key); at != wallPlanes.cend()) {
                ElevationItem &whole = out[*at];
                QPainterPath path;
                for (const QPolygonF &shape : std::as_const(whole.shapes))
                    path.addPolygon(shape);
                path.closeSubpath();
                QPainterPath piece;
                piece.addPolygon(item.shapes.first());
                piece.closeSubpath();
                // A hair wider either way: pieces a millimetre apart are one wall, not a slit.
                path = path.united(piece).united(piece.translated(2.5, 0)).united(piece.translated(-2.5, 0)).simplified();
                whole.shapes = path.toFillPolygons();
                whole.selected = whole.selected || item.selected;
                continue;
            }
            wallPlanes.insert(key, int(out.size()));
        }
        out.append(item);
    }

    for (const Fixture &f : m_fixtures) {
        if (!isVisible(f))
            continue;
        ElevationItem item;
        item.uuid = f.uuid;
        item.kind = QStringLiteral("fixture");
        item.color = colorOf(f);
        item.selected = m_selection.contains(f.uuid);
        item.conflict = m_conflicting.contains(f.uuid);
        if (f.fixtureId > 0)
            item.label = QString::number(f.fixtureId);
        if (f.address > 0)
            item.patch = QStringLiteral("%1.%2").arg(f.universe).arg(f.address, 3, 10, QLatin1Char('0'));
        item.idOffset = f.viewOffsets.value(view + QStringLiteral(":id"));
        item.idSize = f.sheetIdSize;
        item.patchSize = f.sheetPatchSize;
        item.patchOffset = f.viewOffsets.value(view + QStringLiteral(":patch"));
        const QVector3D origin(float(f.pos.x()), float(f.pos.y()), float(f.z));
        item.shapes = fixtureOutline(f, view, &item.beam, &item.beamSpread, &item.outline);
        item.depth = depthOf(origin);
        out.append(item);
    }
    // Far first, so the near ones are drawn over them; at one depth, pipes then boxes then fixtures.
    std::stable_sort(out.begin(), out.end(), [](const ElevationItem &a, const ElevationItem &b) { return a.depth > b.depth + 1; });
    return out;
}

Plan::ViewAxes Plan::viewAxes(const QString &view) {
    if (view == QLatin1String("front"))
        return {{1, 0, 0}, {0, 0, 1}, {0, -1, 0}};
    if (view == QLatin1String("back"))
        return {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}};
    if (view == QLatin1String("side"))
        return {{0, 1, 0}, {0, 0, 1}, {1, 0, 0}};
    if (view == QLatin1String("sideLeft"))
        return {{0, -1, 0}, {0, 0, 1}, {-1, 0, 0}};
    return {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
}

bool Plan::isElevation(const QString &view) {
    return view == QLatin1String("front") || view == QLatin1String("back") || view == QLatin1String("side")
           || view == QLatin1String("sideLeft");
}

QPointF Plan::project(const QString &view, const QVector3D &p) {
    const ViewAxes a = viewAxes(view);
    return QPointF(QVector3D::dotProduct(p, a.right), QVector3D::dotProduct(p, a.up));
}

QString Plan::itemInView(const QString &view, double u, double v, double tolerance) const {
    const QList<ElevationItem> items = elevation(view);
    const QPointF p(u, v);
    // What was drawn in the view lies over the rest: picked on its outline, a
    // note by its text or its arrow.
    for (qsizetype i = m_tapes.size() - 1; i >= 0; --i) {
        const Tape &t = m_tapes[i];
        if (t.view != view || !isVisible(t))
            continue;
        const QPolygonF o = t.outline();
        double d = std::numeric_limits<double>::max();
        const int edges = t.isArea() ? int(o.size()) : 1;
        for (int k = 0; k < edges; ++k)
            d = std::min(d, distanceToSegment(p, o[k], o[(k + 1) % o.size()], nullptr));
        if (t.filled && t.isArea() && o.containsPoint(p, Qt::OddEvenFill))
            d = 0;
        if (t.isNote())
            d = std::min(d, QLineF(p, t.a).length() - tolerance * 3);
        if (d <= tolerance)
            return t.uuid;
    }
    // Nearest the viewer first, fixtures before what they hang on.
    for (const bool fixtures : {true, false})
        for (qsizetype i = items.size() - 1; i >= 0; --i) {
            const ElevationItem &item = items[i];
            if ((item.kind == QLatin1String("fixture")) != fixtures)
                continue;
            for (const QPolygonF &poly : item.shapes)
                if (distanceToPolygon(p, poly) <= tolerance)
                    return item.uuid;
            // Or its Fixture ID's bubble, just above it (some 10 px round, as the view draws it).
            if (fixtures && !item.label.isEmpty()) {
                const double px = tolerance / 8, r = 10.2 * px;
                const QRectF b = item.bounds();
                if (std::abs(u - b.center().x()) <= r + px && v >= b.bottom() && v <= b.bottom() + 2 * r + 4 * px)
                    return item.uuid;
            }
        }
    return {};
}

void Plan::selectInView(const QString &view, double u1, double v1, double u2, double v2, bool additive) {
    const QRectF r = QRectF(QPointF(u1, v1), QPointF(u2, v2)).normalized();
    QStringList next = additive ? m_selection : QStringList();
    for (const ElevationItem &item : elevation(view)) {
        const QRectF b = item.bounds();
        const bool in = item.kind == QLatin1String("fixture") ? r.contains(b.center()) : r.contains(b);
        if (in && !next.contains(item.uuid))
            next.append(item.uuid);
    }
    for (const Tape &t : m_tapes)
        if (t.view == view && isVisible(t) && r.contains(t.outline().boundingRect().normalized()) && !next.contains(t.uuid))
            next.append(t.uuid);
    for (const QString &uuid : QStringList(next))
        for (const QString &u : groupOf(uuid))
            if (!next.contains(u))
                next.append(u);
    {
        const qsizetype kept = additive ? m_selection.size() : 0;
        next = next.mid(0, kept) + byFixtureId(next.mid(kept));
    }
    if (next == m_selection)
        return;
    m_selection = next;
    emit selectionChanged();
    updateSelectionInfo();
    ++m_revision;
    emit changed();
}

QString Plan::addPipeInView(const QString &view, double u1, double v1, double u2, double v2, const QString &truss) {
    if (!isElevation(view))
        return {};
    const ViewAxes axes = viewAxes(view);
    const QPointF across(axes.right.x(), axes.right.y());
    checkpoint();
    Pipe p;
    p.uuid = newUuid();
    p.a = across * u1;
    p.b = across * u2;
    p.height = std::max(0.0, v1);
    p.rise = std::max(0.0, v2) - p.height;
    if (TrussModel::find(truss))
        p.truss = truss;
    p.name = tr("LX %1").arg(m_pipes.size() + 1);
    p.layer = m_currentLayer;
    m_pipes.append(p);
    m_selection = {p.uuid};
    emit selectionChanged();
    commit();
    return p.uuid;
}

QString Plan::addShapeInView(const QString &view, const QString &kind, double u1, double v1, double u2, double v2) {
    if (!isElevation(view))
        return {};
    const ViewAxes axes = viewAxes(view);
    // Across the view, and away from the viewer, on the floor.
    const QPointF across(axes.right.x(), axes.right.y()), away(-axes.toward.x(), -axes.toward.y());
    if (kind == QLatin1String("stand"))
        return addStand(across.x() * u1, across.y() * u1, v1 > 300 ? v1 : 2000);
    if (!Tape::knownKind(kind))
        return {};
    checkpoint();
    Tape t;
    t.uuid = newUuid();
    t.kind = kind;
    t.layer = m_currentLayer;
    const double lo = std::max(0.0, std::min(v1, v2)), hi = std::max(v1, v2);
    if (t.isBox()) {
        // As wide and high as drawn, a metre deep about the view's middle line.
        t.a = across * std::min(u1, u2) - away * 500;
        t.b = across * std::max(u1, u2) + away * 500;
        t.base = lo;
        t.tall = std::max(10.0, hi - lo);
    } else if (t.isDrape()) {
        // Along the view, from its top to its hem as drawn.
        t.a = across * u1;
        t.b = across * u2;
        t.base = lo;
        t.tall = std::max(100.0, hi - lo);
    } else {
        t.view = view;
        t.a = QPointF(u1, v1);
        t.b = QPointF(u2, v2);
        if (t.isNote()) {
            std::swap(t.a, t.b);
            t.text = tr("Note");
        }
    }
    m_tapes.append(t);
    m_selection = {t.uuid};
    emit selectionChanged();
    commit();
    return t.uuid;
}

QVariantMap Plan::objectSnapInView(const QString &view, double u, double v, double tolerance) const {
    const QPointF p(u, v);
    QPointF best;
    double bestDistance = tolerance;
    bool found = false;
    auto consider = [&](const QPointF &q) {
        const double d = QLineF(p, q).length();
        if (d <= bestDistance) {
            bestDistance = d;
            best = q;
            found = true;
        }
    };
    const QList<ElevationItem> items = elevation(view);
    // Corners: of a truss, a box, a fixture; the ends of what was drawn in the view.
    for (const ElevationItem &item : items)
        for (const QPolygonF &poly : item.shapes)
            for (const QPointF &q : poly)
                consider(q);
    for (const Tape &t : m_tapes)
        if (t.view == view && isVisible(t))
            for (const QPointF &q : keyPoints(t))
                consider(q);
    // Else a corner or a line's end of a section standing in the room.
    if (!found)
        found = sectionSnap(view, p, bestDistance, &best, &bestDistance);
    // Else on an outline, then the floor.
    if (!found)
        for (const ElevationItem &item : items)
            for (const QPolygonF &poly : item.shapes)
                for (int k = 0; k < poly.size(); ++k) {
                    QPointF on;
                    const double d = distanceToSegment(p, poly[k], poly[(k + 1) % poly.size()], &on);
                    if (d <= bestDistance) {
                        bestDistance = d;
                        best = on;
                        found = true;
                    }
                }
    if (!found && std::abs(v) <= tolerance) {
        best = QPointF(u, 0);
        found = true;
    }
    if (!found)
        return {};
    return {{QStringLiteral("x"), best.x()}, {QStringLiteral("y"), best.y()}};
}

QRectF Plan::extentInView(const QString &view) const {
    QRectF r;
    for (const ElevationItem &item : elevation(view))
        r = r.isNull() ? item.bounds() : r.united(item.bounds());
    for (const Tape &t : m_tapes)
        if (t.view == view) {
            const QRectF b = t.outline().boundingRect().normalized().adjusted(-200, -200, 200, 200);
            r = r.isNull() ? b : r.united(b);
        }
    // Nothing yet but a section standing: the section.
    if (r.isNull())
        for (const Underlay &u : m_underlays) {
            QTransform m;
            if (const auto drawing = u.visible && u.standing ? underlayDrawing(u.data) : nullptr; drawing && u.viewTransform(view, &m))
                r = r.isNull() ? m.mapRect(drawing->bounds) : r.united(m.mapRect(drawing->bounds));
        }
    // The floor, and a stage's worth when there is nothing yet.
    if (r.isNull())
        r = QRectF(-5000, 0, 10000, 6000);
    r = r.united(QRectF(r.left(), 0, r.width(), 1));
    return r;
}

QList<double> Plan::railsOf(const QString &uuid) const {
    QList<double> out;
    for (const Pipe &p : m_pipes)
        if (p.uuid == uuid)
            for (const Rail &r : rails(p))
                out.append(r.z);
    return out;
}

QList<QPolygonF> Plan::pipeOutline(const Pipe &p, const QString &view, QList<QLineF> *lines, double *depth,
                                    QList<TubeLine> *tubes) {
    const bool top = !isElevation(view);
    auto project = [&](const QVector3D &v) { return Plan::project(view, v); };
    const QVector3D toward = viewAxes(view).toward;
    const TrussModel *truss = TrussModel::find(p.truss);
    const double w = truss ? truss->width : 48, h = truss ? truss->height : 48;
    QVector3D along, across, up;
    p.frame(&along, &across, &up);
    // The middle of its section at a (a plain pipe is centred on its trim; a truss sits on it).
    const QVector3D start = p.a3() + QVector3D(0, 0, float(p.halfSection()));
    QList<QPolygonF> out;
    double far = 0;
    int counted = 0;
    // A run from `from` along d; a mitred leg starts on the slant s = clipAt + clipSlope · y.
    auto run = [&](const QVector3D &from, const QVector3D &d, const QVector3D &n, const QVector3D &u, double len,
                   double clipAt = 0, double clipSlope = 0, const QList<double> &parts = {}, bool plate = false) {
        if (len <= 0)
            return;
        auto at = [&](double s, double y, double z) { return from + d * float(s) + n * float(y) + u * float(z); };
        auto first = [&](double y) { return std::clamp(clipAt + clipSlope * y, 0.0, len); };
        // Its section, round each chord (a plain pipe is its one tube), at both
        // ends: a triangle truss seen end on is a triangle.
        QList<QPair<double, double>> section;
        double radius = w / 2;
        if (truss && truss->shape != TrussModel::Tube) {
            radius = truss->chord / 2;
            for (const auto &[cy, cz] : truss->chords())
                section.append({cy, cz - h / 2});
        } else {
            section.append({0, 0});
        }
        QList<QPointF> points;
        for (bool far : {false, true})
            for (const auto &[cy, cz] : std::as_const(section))
                for (int k = 0; k < 12; ++k) {
                    const double y = cy + radius * std::cos(k * M_PI / 6), z = cz + radius * std::sin(k * M_PI / 6);
                    points.append(project(at(far ? len : first(y), y, z)));
                }
        out.append(convexHull(points));
        far += -double(QVector3D::dotProduct(at(len / 2, 0, 0), toward));
        ++counted;
        // Every tube of it, as the 3D view builds it (bottom chords at z 0 there), cut by its mitre.
        if (!truss || (!lines && !tubes) || truss->shape == TrussModel::Tube)
            return;
        for (const TrussModel::Bar &bar : truss->mitred(len, parts.isEmpty() ? QList<double>{len} : parts, plate, clipAt, clipSlope)) {
            const QVector3D a3 = at(bar.a.x(), bar.a.y(), bar.a.z() - h / 2), b3 = at(bar.b.x(), bar.b.y(), bar.b.z() - h / 2);
            const QLineF line(project(a3), project(b3));
            if (line.length() > 1 && lines)
                lines->append(line);
            if (tubes)
                tubes->append({line, bar.diameter, double(QVector3D::dotProduct((a3 + b3) / 2, toward))});
        }
    };
    if (p.isCorner()) {
        const QList<QVector3D> ends = p.legEnds3d();
        for (const QVector3D &end : ends) {
            const QVector3D v = end - p.a3();
            const double len = v.length();
            if (len <= 0)
                continue;
            const QVector3D d = v / float(len);
            // A two-way corner is mitred: each leg reaches back past the node,
            // cut on the plane it shares with the other.
            const QVector3D n = QVector3D::crossProduct(up, d).normalized();
            double slope = 0, past = 0;
            if (p.mitre(int(&end - &ends[0]), n, w / 2, &slope, &past))
                run(start - d * float(past), d, n, up, len + past, past, slope);
            else
                run(start, d, n, up, len);
        }
    } else {
        run(start, along, across, up, p.trueLength(), 0, 0, p.parts, true);
    }
    // A stand's round base: a disc on the floor.
    if (const StandBase *base = p.isStand() ? StandBase::find(p.base) : nullptr) {
        const double r = base->diameter / 2;
        QPolygonF disc;
        if (top) {
            for (int k = 0; k < 48; ++k)
                disc.append(p.a + QPointF(r * std::cos(k * M_PI / 24), r * std::sin(k * M_PI / 24)));
        } else {
            const double c = Plan::project(view, QVector3D(float(p.a.x()), float(p.a.y()), 0)).x();
            disc = QPolygonF(QRectF(c - r, p.height - base->thickness, 2 * r, base->thickness));
        }
        out.prepend(disc);
    }
    if (depth)
        *depth = counted ? far / counted : 0;
    return out;
}

bool Plan::isTipped(const Fixture &f) {
    return std::abs(f.orientation().rotatedVector(QVector3D(0, 0, 1)).z()) < 0.999f;
}

QList<QPolygonF> Plan::fixtureOutline(const Fixture &f, const QString &view, QLineF *beam, double *beamSpread, QPainterPath *outline) const {
    auto project = [&](const QVector3D &v) { return Plan::project(view, v); };
    const QVector3D toward = viewAxes(view).toward;
    const GdtfType *type = m_library ? m_library->visual(f.type) : nullptr;
    // Its body tilted on its yoke, or the whole of it.
    const FixturePose pose = poseOf(f, type);
    const QQuaternion q = pose.frame;
    const QVector3D origin(float(f.pos.x()), float(f.pos.y()), float(f.z));
    auto world = [&](const QVector3D &local) { return origin + q.rotatedVector(local * 1000); };
    QList<QPair<double, QPolygonF>> parts;
    // Parts with a 3D model: their shape as the view sees it, traced once for
    // this type, view and orientation, then moved to where the fixture is.
    if (type && std::any_of(type->parts.cbegin(), type->parts.cend(), [](const GdtfPart &p) { return !p.mesh.isEmpty(); })) {
        const QString key = QStringLiteral("%1|%2|%3,%4,%5,%6|%7").arg(type->path, view).arg(q.scalar(), 0, 'f', 4)
                                .arg(q.x(), 0, 'f', 4).arg(q.y(), 0, 'f', 4).arg(q.z(), 0, 'f', 4)
                                .arg(pose.bodyJoint > 0 ? f.tilt : 0.0, 0, 'f', 3);
        auto it = m_modelOutlines.constFind(key);
        if (it == m_modelOutlines.constEnd()) {
            ModelOutline traced;
            for (const GdtfPart &part : type->parts) {
                if (part.size.isNull())
                    continue;
                const QMatrix4x4 placed = pose.of(part.joint) * part.world;
                const double depth = QVector3D::dotProduct(q.rotatedVector(placed.map(QVector3D())), toward);
                QList<QPolygonF> polys;
                if (!part.mesh.isEmpty()) {
                    QList<QPointF> flat;
                    flat.reserve(part.mesh.size());
                    for (const QVector3D &v : part.mesh)
                        flat.append(Plan::project(view, q.rotatedVector(placed.map(v)))); // meters
                    QTransform mm;
                    mm.scale(1000, 1000);
                    for (const QPolygonF &poly : Gdtf::outlineOf(flat).toFillPolygons())
                        polys.append(mm.map(poly));
                }
                if (polys.isEmpty()) {
                    QList<QPointF> points;
                    const QVector3D s = part.size / 2;
                    for (int i = 0; i < 8; ++i)
                        points.append(Plan::project(view, q.rotatedVector(placed.map(QVector3D(
                                                              i & 1 ? s.x() : -s.x(), i & 2 ? s.y() : -s.y(), i & 4 ? s.z() : -s.z())) * 1000)));
                    polys.append(convexHull(points));
                }
                traced.parts.append({depth, polys});
            }
            QPainterPath all;
            all.setFillRule(Qt::WindingFill);
            for (const auto &[depth, polys] : std::as_const(traced.parts))
                for (const QPolygonF &poly : polys) {
                    all.addPolygon(poly);
                    all.closeSubpath();
                }
            traced.outline = all.simplified();
            it = m_modelOutlines.insert(key, traced);
        }
        const QPointF at = project(origin);
        for (const auto &[depth, polys] : it->parts)
            for (const QPolygonF &poly : polys)
                parts.append({depth, poly.translated(at)});
        if (outline)
            *outline = it->outline.translated(at);
    } else if (type)
        for (const GdtfPart &part : type->parts) {
            if (part.size.isNull())
                continue;
            const QMatrix4x4 placed = pose.of(part.joint) * part.world;
            QList<QPointF> points;
            const QVector3D s = part.size / 2;
            for (int i = 0; i < 8; ++i)
                points.append(project(world(placed.map(QVector3D(i & 1 ? s.x() : -s.x(), i & 2 ? s.y() : -s.y(),
                                                                  i & 4 ? s.z() : -s.z())))));
            parts.append({double(QVector3D::dotProduct(world(placed.map(QVector3D())), toward)), convexHull(points)});
        }
    if (parts.isEmpty()) {
        // No parts: a 30 cm box under its clamp.
        QList<QPointF> points;
        for (int i = 0; i < 8; ++i)
            points.append(project(world(QVector3D(i & 1 ? 0.15f : -0.15f, i & 2 ? 0.15f : -0.15f, i & 4 ? 0 : -0.3f))));
        parts.append({0, convexHull(points)});
    }
    // The farthest from the viewer first, so the near parts are drawn over them.
    std::stable_sort(parts.begin(), parts.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    QList<QPolygonF> out;
    for (const auto &[depth, poly] : parts)
        out.append(poly);
    // The beam, from the middle of its lenses along the first one's axis.
    if (type && !type->beams.isEmpty() && beam) {
        QVector3D from;
        for (const GdtfBeam &b : type->beams)
            from += (pose.of(b.joint) * b.world).map(QVector3D());
        from /= float(type->beams.size());
        const QVector3D dir = q.rotatedVector(
            (pose.of(type->beams.first().joint) * type->beams.first().world).mapVector(QVector3D(0, 0, -1)).normalized());
        const double length = 1500;
        const QVector3D a = world(from);
        *beam = QLineF(project(a), project(a + dir * float(length)));
        const double angle = type->beamAngle > 0 ? type->beamAngle : type->beams.first().angle;
        if (beamSpread)
            *beamSpread = std::tan(qDegreesToRadians(std::clamp(angle, 1.0, 120.0) / 2)) * length;
    }
    return out;
}

QString Plan::typeLabel(const QString &file) {
    QString base = file;
    if (base.endsWith(QLatin1String(".gdtf"), Qt::CaseInsensitive))
        base.chop(5);
    QStringList parts = base.split(QLatin1Char('@'));
    if (parts.size() > 2)
        parts = parts.mid(0, 2);
    return parts.join(QLatin1Char(' ')).replace(QLatin1Char('_'), QLatin1Char(' ')).simplified();
}
