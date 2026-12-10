#include "plan.h"

#include <limits>

#include <QClipboard>
#include <QColor>
#include <QGuiApplication>
#include <QMimeData>

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineF>
#include <QQuaternion>
#include <QVector3D>
#include <QSaveFile>
#include <QSet>
#include <QUuid>
#include <QFile>

#include <algorithm>
#include <cmath>

#include "library.h"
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
    putPoint(o, "labelOffset", p.labelOffset);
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
    if (!t.isTape()) {
        o.insert(QStringLiteral("kind"), t.kind);
        if (t.rotation != 0)
            o.insert(QStringLiteral("rotation"), t.rotation);
        if (t.filled)
            o.insert(QStringLiteral("filled"), true);
        if (t.hasVolume()) {
            o.insert(QStringLiteral("base"), t.base);
            o.insert(QStringLiteral("tall"), t.tall);
        }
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
    t.group = o.value(QStringLiteral("group")).toString();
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
    p.labelOffset = getPoint(o, "labelOffset");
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
    return f;
}
} // namespace

double Pipe::length() const {
    return QLineF(a, b).length();
}

QList<QPointF> Pipe::legEnds() const {
    QList<QPointF> out;
    const QPointF v = b - a;
    for (int i = 0; i < std::max(1, ways); ++i) {
        const double r = qDegreesToRadians(corner * i);
        out.append(a + QPointF(v.x() * std::cos(r) - v.y() * std::sin(r), v.x() * std::sin(r) + v.y() * std::cos(r)));
    }
    return out;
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
    if (!isArea())
        return QPolygonF{a, b};
    const QPointF c = (a + b) / 2;
    const QSizeF s = size();
    QPolygonF out;
    if (kind != QLatin1String("ellipse")) {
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

double Tape::length() const {
    return QLineF(a, b).length();
}

double Tape::angle() const {
    const double d = qRadiansToDegrees(std::atan2(b.y() - a.y(), b.x() - a.x()));
    return std::fmod(d + 360, 360);
}

Plan::Plan(Library *library, QObject *parent) : QObject(parent), m_library(library) {
    ensureLayers();
    m_saved = QJsonDocument(toJson()).toJson(QJsonDocument::Compact);
    updateRows();
    updateSelectionInfo();
    // A type arriving in the library changes footprints and the patch's conflicts.
    if (m_library)
        connect(m_library, &Library::typeAdded, this, [this] {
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

void Plan::setPaper(const QString &paper) {
    const QString p = paper.toUpper() == QLatin1String("A4") ? QStringLiteral("A4") : QStringLiteral("A3");
    if (p == m_paper)
        return;
    checkpoint();
    m_paper = p;
    commit();
}

QSizeF Plan::paperSize() const {
    return m_paper == QLatin1String("A4") ? QSizeF(297, 210) : QSizeF(420, 297);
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
    QList<Fixture *> list;
    for (Fixture &f : m_fixtures)
        if (m_selection.contains(f.uuid))
            list.append(&f);
    return list;
}

QList<Fixture *> Plan::fixturesInScope() {
    QList<Fixture *> list = selectedFixtures();
    if (list.isEmpty())
        for (Fixture &f : m_fixtures)
            list.append(&f);
    return list;
}

QVariantList Plan::boxes(int) const {
    QVariantList out;
    for (const Tape &t : m_tapes) {
        if (!t.hasVolume() || !isVisible(t))
            continue;
        const QPointF c = (t.a + t.b) / 2;
        const QSizeF s = t.isDrape() ? QSizeF(t.length(), 0) : t.size();
        out.append(QVariantMap{{QStringLiteral("uuid"), t.uuid}, {QStringLiteral("kind"), t.kind},
                               {QStringLiteral("x"), c.x()}, {QStringLiteral("y"), c.y()},
                               {QStringLiteral("z"), t.base + t.tall / 2}, {QStringLiteral("width"), s.width()},
                               {QStringLiteral("depth"), s.height()}, {QStringLiteral("height"), t.tall},
                               {QStringLiteral("rotation"), t.isDrape() ? t.angle() : t.rotation},
                               {QStringLiteral("color"), colorOf(t)},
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
        add(t.outline().boundingRect().normalized().adjusted(-400, -400, 400, 400));
    for (const Fixture &f : m_fixtures)
        add(QRectF(f.pos - QPointF(400, 400), QSizeF(800, 800)));
    if (r.isNull())
        r = QRectF(-6000, -2000, 12000, 10000);
    return r;
}

QVariantMap Plan::fixtureAt(int index, int revision) const {
    Q_UNUSED(revision);
    if (index < 0 || index >= m_fixtures.size())
        return {};
    const Fixture &f = m_fixtures[index];
    return {
        {QStringLiteral("uuid"), f.uuid}, {QStringLiteral("type"), f.type},
        {QStringLiteral("x"), f.pos.x()}, {QStringLiteral("y"), f.pos.y()}, {QStringLiteral("z"), f.z},
        {QStringLiteral("rotation"), f.rotation}, {QStringLiteral("fixtureId"), f.fixtureId},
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
        {QStringLiteral("z"), p.height}, {QStringLiteral("length"), p.length()},
        {QStringLiteral("angle"), qRadiansToDegrees(std::atan2(p.b.y() - p.a.y(), p.b.x() - p.a.x()))},
        {QStringLiteral("visible"), isVisible(p)},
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
        {QStringLiteral("legs"), [&] {
             // Each straight run in it, placed from the pipe's middle (scene: x across, y up, z down the plan;
             // units of 10 mm), with its diagonals from its own middle.
             QVariantList out;
             const TrussModel *truss = TrussModel::find(p.truss);
             if (!truss)
                 return out;
             const QPointF mid = p.center();
             auto leg = [&](QPointF from, QPointF to, const QList<double> &parts, bool startPlate) {
                 const double len = QLineF(from, to).length();
                 if (len <= 0)
                     return;
                 QVariantList pieces;
                 for (double l : parts)
                     pieces.append(l);
                 const QPointF c = (from + to) / 2 - mid;
                 out.append(QVariantMap{
                     {QStringLiteral("position"), QVariant::fromValue(QVector3D(float(c.x() / 10), 0, float(-c.y() / 10)))},
                     {QStringLiteral("angle"), qRadiansToDegrees(std::atan2(to.y() - from.y(), to.x() - from.x()))},
                     {QStringLiteral("length"), len},
                     {QStringLiteral("parts"), pieces},
                     {QStringLiteral("startPlate"), startPlate},
                 });
             };
             if (!p.isCorner()) {
                 leg(p.a, p.b, p.parts, true);
                 return out;
             }
             const double off = truss->hubOffset(p.corner, p.ways);
             for (const QPointF &end : p.legEnds()) {
                 const double l = QLineF(p.a, end).length();
                 if (l > off)
                     leg(p.a + (end - p.a) / l * off, end, {l - off}, false);
             }
             return out;
         }()},
        {QStringLiteral("hub"), [&] {
             // A corner's block, a cube of its section at the node.
             const TrussModel *truss = TrussModel::find(p.truss);
             if (!truss || !p.isCorner())
                 return QVariantMap();
             const QPointF c = p.a - p.center();
             return QVariantMap{{QStringLiteral("position"), QVariant::fromValue(QVector3D(float(c.x() / 10), float(truss->height / 20), float(-c.y() / 10)))},
                                {QStringLiteral("size"), QVariant::fromValue(QVector3D(float(truss->width / 1000), float(truss->height / 1000), float(truss->width / 1000)))}};
         }()},
    };
}

QVariantList Plan::trussModels() const {
    QVariantList out;
    for (const TrussModel &t : TrussModel::catalogue()) {
        QString shape;
        switch (t.shape) {
        case TrussModel::Tube: shape = tr("tube ø %1").arg(t.chord); break;
        case TrussModel::Ladder: shape = tr("ladder %1").arg(t.width); break;
        case TrussModel::Triangle: shape = tr("triangle %1").arg(t.width); break;
        case TrussModel::Square: shape = tr("square %1").arg(t.width); break;
        case TrussModel::Rectangle: shape = tr("rectangle %1 × %2").arg(t.width).arg(t.height); break;
        }
        out.append(QVariantMap{{QStringLiteral("id"), t.id}, {QStringLiteral("label"), t.label()},
                               {QStringLiteral("maker"), t.maker}, {QStringLiteral("series"), t.series},
                               {QStringLiteral("detail"), shape}});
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
        if (p.truss != id || !isVisible(p) || len <= 0)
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
        if (p.truss != id || !isVisible(p) || p.length() <= 0)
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
    const Layer *l = layer(p.layer);
    return l ? l->color : QString();
}

QString Plan::colorOf(const Tape &t) const {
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
    m_selection = next;
    emit selectionChanged();
    updateSelectionInfo();
    ++m_revision;
    emit changed();
}

// ---------------------------------------------------------------- undo

void Plan::checkpoint() {
    m_undo.append(QJsonDocument(toJson()).toJson(QJsonDocument::Compact));
    if (m_undo.size() > kUndoLimit)
        m_undo.removeFirst();
    m_redo.clear();
}

void Plan::commit() {
    ++m_revision;
    updateRows();
    updateSelectionInfo();
    emit changed();
}

void Plan::restore(const QByteArray &state) {
    fromJson(QJsonDocument::fromJson(state).object());
    // Keep only the selected items that still exist.
    QStringList kept;
    for (const QString &uuid : std::as_const(m_selection))
        if (pipe(uuid) || fixture(uuid)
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

QList<Plan::Rail> Plan::rails(const Pipe &p) {
    if (p.isCorner())
        return {};
    const TrussModel *truss = TrussModel::find(p.truss);
    if (!truss)
        return {{p.a, p.b, p.height - 24 - kClampDrop}}; // a 48 mm pipe, centred on its trim
    const double len = p.length();
    if (len <= 0)
        return {};
    const QPointF n = QPointF(-(p.b.y() - p.a.y()), p.b.x() - p.a.x()) / len;
    QList<Rail> out;
    // The chords at the bottom: their underside is the trim height.
    for (const auto &[y, z] : truss->chords())
        if (z <= truss->chord / 2 + 1)
            out.append({p.a + n * y, p.b + n * y, p.height - kClampDrop});
    return out;
}

QString Plan::snapToPipe(const QPointF &p, double tolerance, QPointF *onPipe, double *z) const {
    QString best;
    double bestDistance = tolerance;
    for (const Pipe &pipe : m_pipes) {
        // Nothing hangs on a pipe that can't be seen, nor on a corner block.
        if (!isVisible(pipe) || pipe.isCorner())
            continue;
        for (const Rail &rail : rails(pipe)) {
            QPointF c;
            const double d = distanceToSegment(p, rail.a, rail.b, &c);
            if (d <= bestDistance) {
                bestDistance = d;
                best = pipe.uuid;
                if (onPipe)
                    *onPipe = c;
                if (z)
                    *z = rail.z;
            }
        }
    }
    return best;
}

void Plan::rehang(Fixture &f, const Pipe &p) {
    double best = 1e18;
    for (const Rail &rail : rails(p)) {
        QPointF c;
        const double d = distanceToSegment(f.pos, rail.a, rail.b, &c);
        if (d < best) {
            best = d;
            f.pos = c;
            f.z = rail.z;
        }
    }
}

void Plan::attachToPipe(Fixture &f, double tolerance) {
    QPointF on;
    double z = 0;
    const QString uuid = snapToPipe(f.pos, tolerance, &on, &z);
    if (uuid.isEmpty()) {
        f.pipe.clear();
        return;
    }
    f.pipe = uuid;
    f.pos = on;
    f.z = z;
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

QString Plan::addFixture(const QString &type, const QString &mode, double x, double y) {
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
    attachToPipe(f, kSnap);
    if (f.pipe.isEmpty())
        f.z = 0;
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
    // Copies of a group make a group of their own.
    QHash<QString, QString> groups;
    auto regroup = [&groups](const QString &g) {
        if (g.isEmpty())
            return QString();
        if (!groups.contains(g))
            groups.insert(g, newUuid());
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
constexpr auto kClipboardMime = "application/x-rigplan";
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
    const QByteArray data = QJsonDocument(QJsonObject{
        {QStringLiteral("format"), QStringLiteral("rigplan-clipboard")},
        {QStringLiteral("pipes"), pipes},
        {QStringLiteral("fixtures"), fixtures},
        {QStringLiteral("tapes"), tapes},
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
    if (json.value(QStringLiteral("format")).toString() != QLatin1String("rigplan-clipboard"))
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
    auto regroup = [&groups](const QString &g) {
        if (g.isEmpty())
            return QString();
        if (!groups.contains(g))
            groups.insert(g, newUuid());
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

void Plan::rotateSelection(double degrees) {
    if (m_selection.isEmpty())
        return;
    checkpoint();
    applyTurn(degrees);
    commit();
}

void Plan::beginTurn() {
    if (m_selection.isEmpty() || m_turning)
        return;
    checkpoint();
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
    applyTurn(degrees);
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

// Pipes turn about their middle with their fixtures, fixtures where they
// stand, tapes about their 0.
void Plan::applyTurn(double degrees) {
    for (Pipe &p : m_pipes) {
        if (!m_selection.contains(p.uuid))
            continue;
        const QPointF c = p.center();
        p.a = rotated(p.a, c, degrees);
        p.b = rotated(p.b, c, degrees);
        for (Fixture &f : m_fixtures)
            if (f.pipe == p.uuid && !m_selection.contains(f.uuid)) {
                f.pos = rotated(f.pos, c, degrees);
                f.rotation = std::fmod(f.rotation + degrees + 360, 360);
            }
    }
    for (Fixture &f : m_fixtures)
        if (m_selection.contains(f.uuid))
            f.rotation = std::fmod(f.rotation + degrees + 360, 360);
    // A tape turns about its 0, which stays where it was laid.
    for (Tape &t : m_tapes)
        if (m_selection.contains(t.uuid)) {
            const QPointF z = t.zero();
            t.a = rotated(t.a, z, degrees);
            t.b = rotated(t.b, z, degrees);
            if (t.isArea())
                t.rotation = std::fmod(t.rotation + degrees + 360, 360);
        }
}

void Plan::setSelected(const QString &key, const QVariant &value) {
    if (m_selection.isEmpty())
        return;
    checkpoint();
    const QByteArray before = m_undo.last();
    for (Fixture *f : selectedFixtures()) {
        if (key == QLatin1String("name")) f->name = value.toString();
        else if (key == QLatin1String("mode")) f->mode = value.toString();
        else if (key == QLatin1String("fixtureId")) f->fixtureId = std::max(0, value.toInt());
        else if (key == QLatin1String("unit")) f->unit = std::max(0, value.toInt());
        else if (key == QLatin1String("universe")) f->universe = std::clamp(value.toInt(), 1, 63999);
        else if (key == QLatin1String("address")) f->address = std::clamp(value.toInt(), 0, 512);
        else if (key == QLatin1String("z")) f->z = value.toDouble();
        else if (key == QLatin1String("rotation")) f->rotation = std::fmod(value.toDouble() + 360, 360);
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
        if (key == QLatin1String("layer") && layer(value.toString())) {
            t.layer = value.toString();
        } else if (key == QLatin1String("centered") && t.isTape()) {
            t.centered = value.toBool();
        } else if (key == QLatin1String("filled") && t.isArea()) {
            t.filled = value.toBool();
        } else if (key == QLatin1String("base") && t.hasVolume()) {
            t.base = std::max(0.0, value.toDouble());
        } else if (key == QLatin1String("tall") && t.hasVolume() && value.toDouble() > 0) {
            t.tall = value.toDouble();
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
    for (Pipe &p : m_pipes) {
        if (!m_selection.contains(p.uuid))
            continue;
        if (key == QLatin1String("name")) {
            p.name = value.toString();
        } else if (key == QLatin1String("labelHidden")) {
            p.labelHidden = value.toBool();
        } else if (key == QLatin1String("layer")) {
            if (layer(value.toString()))
                p.layer = value.toString();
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
        } else if (key == QLatin1String("length") && value.toDouble() > 0 && !p.isCorner()) {
            // Keeps the pipe's center and direction.
            const QPointF c = p.center();
            const double len = p.length();
            const QPointF dir = len > 0 ? (p.b - p.a) / len : QPointF(1, 0);
            const double half = value.toDouble() / 2;
            p.a = c - dir * half;
            p.b = c + dir * half;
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

void Plan::autoNumber(int first) {
    QList<Fixture *> list = fixturesInScope();
    if (list.isEmpty())
        return;
    checkpoint();
    // Downstage pipes first; along a pipe, from left to right as the plan reads.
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
    std::stable_sort(list.begin(), list.end(), [](Fixture *a, Fixture *b) {
        const int ia = a->fixtureId > 0 ? a->fixtureId : INT_MAX, ib = b->fixtureId > 0 ? b->fixtureId : INT_MAX;
        return ia < ib;
    });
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

void Plan::unpatchSelection() {
    QList<Fixture *> list = selectedFixtures();
    if (list.isEmpty())
        return;
    checkpoint();
    for (Fixture *f : list)
        f->address = 0;
    commit();
}

bool Plan::isFixture(const QString &uuid) const {
    return std::any_of(m_fixtures.cbegin(), m_fixtures.cend(), [&](const Fixture &f) { return f.uuid == uuid; });
}

void Plan::liftSelectionBy(double dz) {
    if (!m_moving)
        return;
    for (Fixture &f : m_fixtures) {
        if (!m_selection.contains(f.uuid) || !m_moveZ.contains(f.uuid))
            continue;
        f.z = std::max(0.0, m_moveZ.value(f.uuid) + dz);
        f.pipe.clear();
    }
    m_lifted = true;
    ++m_revision;
    emit changed();
}

void Plan::beginMove() {
    m_moveStart.clear();
    m_moveZ.clear();
    m_lifted = false;
    for (const Fixture &f : m_fixtures)
        m_moveZ.insert(f.uuid, f.z);
    for (const Pipe &p : m_pipes)
        if (m_selection.contains(p.uuid))
            m_moveStart.insert(p.uuid, {p.a, p.b});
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
        if (it != m_moveStart.constEnd()) {
            t.a = it->first + d;
            t.b = it->second + d;
        }
    }
    ++m_revision;
    emit changed();
}

void Plan::endMove() {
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
        // Raised or lowered by hand: it stays at that height.
        if (m_lifted && m_selection.contains(f.uuid))
            continue;
        const QString before = f.pipe;
        attachToPipe(f, kSnap);
        if (f.pipe.isEmpty() && !before.isEmpty())
            f.z = 0;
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

// ---------------------------------------------------------------- selection

QString Plan::itemAt(double x, double y, double tolerance) const {
    const QPointF p(x, y);
    // Fixtures sit on top of pipes, so they are found first.
    QString best;
    double bestDistance = 1e12;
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
    // Tapes lie over the pipes, so they come before them.
    for (const Tape &t : m_tapes) {
        if (!isVisible(t) || !t.isTape())
            continue;
        const double d = distanceToSegment(p, t.a, t.b, nullptr);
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
        // A truss is picked anywhere across its width.
        const TrussModel *truss = TrussModel::find(pipe.truss);
        if (d <= tolerance + (truss ? truss->width / 2 : 0) && d < bestDistance) {
            bestDistance = d;
            best = pipe.uuid;
        }
    }
    if (!best.isEmpty())
        return best;
    // Shapes lie under everything: picked on their outline, or inside a filled one.
    for (int i = int(m_tapes.size()) - 1; i >= 0; --i) {
        const Tape &t = m_tapes[i];
        if (!isVisible(t) || t.isTape())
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

QString Plan::groupId(const QString &uuid) const {
    for (const Fixture &f : m_fixtures)
        if (f.uuid == uuid) return f.group;
    for (const Pipe &p : m_pipes)
        if (p.uuid == uuid) return p.group;
    for (const Tape &t : m_tapes)
        if (t.uuid == uuid) return t.group;
    return QString();
}

QStringList Plan::groupOf(const QString &uuid) const {
    const QString group = groupId(uuid);
    if (group.isEmpty())
        return {uuid};
    // Only what is shown: a hidden layer's part of the group stays put.
    QStringList out;
    for (const Fixture &f : m_fixtures)
        if (f.group == group && (isVisible(f) || f.uuid == uuid)) out.append(f.uuid);
    for (const Pipe &p : m_pipes)
        if (p.group == group && (isVisible(p) || p.uuid == uuid)) out.append(p.uuid);
    for (const Tape &t : m_tapes)
        if (t.group == group && (isVisible(t) || t.uuid == uuid)) out.append(t.uuid);
    return out;
}

bool Plan::groupSelection() {
    if (m_selection.size() < 2)
        return false;
    checkpoint();
    const QString group = newUuid();
    for (Fixture &f : m_fixtures)
        if (m_selection.contains(f.uuid)) f.group = group;
    for (Pipe &p : m_pipes)
        if (m_selection.contains(p.uuid)) p.group = group;
    for (Tape &t : m_tapes)
        if (m_selection.contains(t.uuid)) t.group = group;
    commit();
    updateSelectionInfo();
    return true;
}

bool Plan::ungroupSelection() {
    if (std::none_of(m_selection.cbegin(), m_selection.cend(), [&](const QString &u) { return !groupId(u).isEmpty(); }))
        return false;
    checkpoint();
    for (Fixture &f : m_fixtures)
        if (m_selection.contains(f.uuid)) f.group.clear();
    for (Pipe &p : m_pipes)
        if (m_selection.contains(p.uuid)) p.group.clear();
    for (Tape &t : m_tapes)
        if (m_selection.contains(t.uuid)) t.group.clear();
    commit();
    updateSelectionInfo();
    return true;
}

void Plan::beginLabelMove(const QString &uuid, const QString &part) {
    m_labelUuid.clear();
    for (const Fixture &f : m_fixtures)
        if (f.uuid == uuid && (part == QLatin1String("id") || part == QLatin1String("patch")))
            m_labelStart = part == QLatin1String("id") ? f.idOffset : f.patchOffset, m_labelUuid = uuid;
    for (const Pipe &p : m_pipes)
        if (p.uuid == uuid && part == QLatin1String("name"))
            m_labelStart = p.labelOffset, m_labelUuid = uuid;
    if (m_labelUuid.isEmpty())
        return;
    m_labelPart = part;
    checkpoint();
}

void Plan::moveLabelBy(double dx, double dy) {
    if (m_labelUuid.isEmpty())
        return;
    const QPointF to = m_labelStart + QPointF(dx, dy);
    for (Fixture &f : m_fixtures)
        if (f.uuid == m_labelUuid)
            (m_labelPart == QLatin1String("id") ? f.idOffset : f.patchOffset) = to;
    for (Pipe &p : m_pipes)
        if (p.uuid == m_labelUuid)
            p.labelOffset = to;
    ++m_revision;
    emit changed();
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
            if (m_selection.contains(f.uuid) && (!f.idOffset.isNull() || !f.patchOffset.isNull())) return true;
        for (const Pipe &p : m_pipes)
            if (m_selection.contains(p.uuid) && !p.labelOffset.isNull()) return true;
        return false;
    };
    if (!moved())
        return;
    checkpoint();
    for (Fixture &f : m_fixtures)
        if (m_selection.contains(f.uuid)) f.idOffset = f.patchOffset = QPointF();
    for (Pipe &p : m_pipes)
        if (m_selection.contains(p.uuid)) p.labelOffset = QPointF();
    commit();
}

void Plan::select(const QString &uuid, bool additive, bool alone) {
    QStringList next = additive ? m_selection : QStringList();
    if (!uuid.isEmpty()) {
        const QStringList picked = alone ? QStringList{uuid} : groupOf(uuid);
        if (additive && next.contains(uuid)) {
            for (const QString &u : picked)
                next.removeAll(u);
        } else {
            for (const QString &u : picked)
                if (!next.contains(u))
                    next.append(u);
        }
    }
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
        if (isVisible(t) && r.contains(t.outline().boundingRect().normalized()) && !next.contains(t.uuid))
            next.append(t.uuid);
    // A group comes in whole with any part of it.
    for (const QString &uuid : QStringList(next))
        for (const QString &u : groupOf(uuid))
            if (!next.contains(u))
                next.append(u);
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
        info.insert(QStringLiteral("canGroup"), m_selection.size() > 1 && (loose || groups.size() > 1));
        bool moved = false;
        for (const Fixture *f : std::as_const(fixtures))
            moved = moved || !f->idOffset.isNull() || !f->patchOffset.isNull();
        for (const Pipe *p : std::as_const(pipes))
            moved = moved || !p->labelOffset.isNull();
        info.insert(QStringLiteral("labelsMoved"), moved);
    }
    if (!pipes.isEmpty()) {
        const bool hidden = pipes.first()->labelHidden;
        if (std::all_of(pipes.cbegin(), pipes.cend(), [&](const Pipe *p) { return p->labelHidden == hidden; }))
            info.insert(QStringLiteral("labelHidden"), hidden);
    }
    // The structure, when the pipes share one.
    if (!pipes.isEmpty()) {
        const QString truss = pipes.first()->truss;
        const bool same = std::all_of(pipes.cbegin(), pipes.cend(), [&](const Pipe *p) { return p->truss == truss; });
        info.insert(QStringLiteral("truss"), same ? QVariant(truss) : QVariant());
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
            const QList<TrussModel::Section> parts = model->pieces(p->length(), p->parts, &built);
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
        info.insert(QStringLiteral("gel"), common([](const Fixture &f) { return QVariant(f.gel); }));
        info.insert(QStringLiteral("color"), common([](const Fixture &f) { return QVariant(f.color); }));
        info.insert(QStringLiteral("purpose"), common([](const Fixture &f) { return QVariant(f.purpose); }));
        info.insert(QStringLiteral("footprint"), common([this](const Fixture &f) { return QVariant(footprint(f)); }));
        const Fixture *f = fixtures.first();
        if (fixtures.size() == 1) {
            info.insert(QStringLiteral("x"), qRound(f->pos.x()));
            info.insert(QStringLiteral("y"), qRound(f->pos.y()));
            const Pipe *p = pipe(f->pipe);
            info.insert(QStringLiteral("pipeName"), p ? p->name : QString());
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
        info.insert(QStringLiteral("name"), p->name);
        info.insert(QStringLiteral("corner"), p->isCorner());
        info.insert(QStringLiteral("height"), qRound(p->height));
        info.insert(QStringLiteral("length"), qRound(p->length()));
        info.insert(QStringLiteral("x"), qRound(p->center().x()));
        info.insert(QStringLiteral("y"), qRound(p->center().y()));
        int count = 0;
        for (const Fixture &f : m_fixtures)
            count += f.pipe == p->uuid;
        info.insert(QStringLiteral("hung"), count);
    }
    if (tapes.size() == 1 && fixtures.isEmpty() && pipes.isEmpty()) {
        const Tape *t = tapes.first();
        info.insert(QStringLiteral("shape"), t->kind);
        if (t->isArea()) {
            info.insert(QStringLiteral("width"), qRound(t->size().width()));
            info.insert(QStringLiteral("height"), qRound(t->size().height()));
            info.insert(QStringLiteral("rotation"), qRound(t->rotation * 10) / 10.0);
            info.insert(QStringLiteral("filled"), t->filled);
            if (t->hasVolume()) {
                info.insert(QStringLiteral("base"), qRound(t->base));
                info.insert(QStringLiteral("tall"), qRound(t->tall));
            }
        } else {
            info.insert(QStringLiteral("length"), qRound(t->length()));
            info.insert(QStringLiteral("angle"), qRound(t->angle() * 10) / 10.0);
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
        {QStringLiteral("format"), QStringLiteral("rigplan")},
        {QStringLiteral("version"), 1},
        {QStringLiteral("title"), m_title},
        {QStringLiteral("venue"), m_venue},
        {QStringLiteral("paper"), m_paper},
        {QStringLiteral("layers"), layers},
        {QStringLiteral("currentLayer"), m_currentLayer},
        {QStringLiteral("pipes"), pipes},
        {QStringLiteral("fixtures"), fixtures},
        {QStringLiteral("tapes"), tapes},
    };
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
    if (json.value(QStringLiteral("format")).toString() != QLatin1String("rigplan")) {
        if (error)
            *error = tr("This is not a Rig Plan file");
        return false;
    }
    m_title = json.value(QStringLiteral("title")).toString();
    m_venue = json.value(QStringLiteral("venue")).toString();
    m_paper = json.value(QStringLiteral("paper")).toString() == QLatin1String("A4") ? QStringLiteral("A4") : QStringLiteral("A3");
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
    ensureLayers();
    return true;
}

void Plan::clear() {
    m_title.clear();
    m_venue.clear();
    m_paper = QStringLiteral("A3");
    m_pipes.clear();
    m_fixtures.clear();
    m_tapes.clear();
    m_layers.clear();
    ensureLayers();
    m_selection.clear();
    m_undo.clear();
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
    QSaveFile file(target);
    file.setDirectWriteFallback(false);
    const QByteArray pretty = QJsonDocument(toJson()).toJson(QJsonDocument::Indented);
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
    m_redo.clear();
    m_filePath = path;
    m_saved = QJsonDocument(toJson()).toJson(QJsonDocument::Compact);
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
