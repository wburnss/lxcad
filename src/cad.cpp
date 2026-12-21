#include "cad.h"

#include <QByteArrayView>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QIODevice>
#include <QMap>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTransform>
#include <QVector3D>

#include <algorithm>
#include <cstring>
#include <cmath>
#include <functional>

namespace {

constexpr double kPi = 3.14159265358979323846;

// ---------------------------------------------------------------- groups

// One group of a DXF file: its code and its value (a view into the file).
struct Group {
    int code = -1;
    QByteArrayView value;
};

// The groups of an ASCII DXF, one after another, two lines each.
class Reader {
public:
    explicit Reader(const QByteArray &data) : m_data(data) {}
    bool next(Group *g) {
        if (m_pushed) {
            *g = m_last;
            m_pushed = false;
            return true;
        }
        QByteArrayView code, value;
        if (!line(&code) || !line(&value))
            return false;
        bool ok = false;
        const int c = code.trimmed().toInt(&ok);
        if (!ok)
            return false;
        m_last = {c, value};
        *g = m_last;
        return true;
    }
    // The group just read is read again next.
    void pushBack() { m_pushed = true; }

private:
    bool line(QByteArrayView *out) {
        if (m_at >= m_data.size())
            return false;
        qsizetype end = m_data.indexOf('\n', m_at);
        if (end < 0)
            end = m_data.size();
        qsizetype stop = end;
        if (stop > m_at && m_data.at(stop - 1) == '\r')
            --stop;
        *out = QByteArrayView(m_data.constData() + m_at, stop - m_at);
        m_at = end + 1;
        return true;
    }

    const QByteArray &m_data;
    qsizetype m_at = 0;
    Group m_last;
    bool m_pushed = false;
};

// An entity, a table entry or a block's head: its type and its groups.
struct Entity {
    QByteArray type;
    QList<Group> groups;

    QByteArrayView value(int code, int nth = 0) const {
        for (const Group &g : groups)
            if (g.code == code && nth-- == 0)
                return g.value;
        return {};
    }
    bool has(int code) const {
        return std::any_of(groups.cbegin(), groups.cend(), [code](const Group &g) { return g.code == code; });
    }
    double number(int code, double fallback = 0) const {
        for (const Group &g : groups)
            if (g.code == code) {
                bool ok = false;
                const double v = g.value.trimmed().toDouble(&ok);
                return ok ? v : fallback;
            }
        return fallback;
    }
    int integer(int code, int fallback = 0) const {
        for (const Group &g : groups)
            if (g.code == code) {
                bool ok = false;
                const int v = int(g.value.trimmed().toLong(&ok));
                return ok ? v : fallback;
            }
        return fallback;
    }
    QPointF point(int code) const { return QPointF(number(code), number(code + 10)); }
    QVector3D extrusion() const {
        return has(230) ? QVector3D(float(number(210)), float(number(220)), float(number(230, 1))) : QVector3D(0, 0, 1);
    }
};

// Reads the groups after a "0" group up to the next one.
Entity readEntity(Reader &reader, QByteArrayView type) {
    Entity e;
    e.type = type.trimmed().toByteArray();
    Group g;
    while (reader.next(&g)) {
        if (g.code == 0) {
            reader.pushBack();
            break;
        }
        e.groups.append(g);
    }
    return e;
}

double toNumber(QByteArrayView v) { return v.trimmed().toDouble(); }

// ---------------------------------------------------------------- text

// The file's own text encoding: UTF-8 from AutoCAD 2007 on, its code page before.
struct Decoder {
    bool utf8 = true;
    QString operator()(QByteArrayView v) const {
        QString s = utf8 ? QString::fromUtf8(v) : QString::fromLatin1(v);
        // \U+00E9 escapes.
        for (qsizetype i = s.indexOf(QLatin1String("\\U+")); i >= 0; i = s.indexOf(QLatin1String("\\U+"), i + 1)) {
            bool ok = false;
            const ushort unit = s.mid(i + 3, 4).toUShort(&ok, 16);
            if (ok)
                s.replace(i, 7, QChar(unit));
        }
        return s;
    }
};

// AutoCAD's %% codes in a TEXT: the diameter, degree and plus-minus signs; underline and overline dropped.
QString plainText(QString s) {
    s.replace(QLatin1String("%%c"), QStringLiteral("Ø"), Qt::CaseInsensitive);
    s.replace(QLatin1String("%%d"), QStringLiteral("°"), Qt::CaseInsensitive);
    s.replace(QLatin1String("%%p"), QStringLiteral("±"), Qt::CaseInsensitive);
    s.replace(QLatin1String("%%u"), QString(), Qt::CaseInsensitive);
    s.replace(QLatin1String("%%o"), QString(), Qt::CaseInsensitive);
    s.replace(QLatin1String("%%%"), QStringLiteral("%"));
    return s;
}

// An MTEXT's words without its formatting codes, its paragraphs on lines of their own.
QString mtextPlain(const QString &s) {
    QString out;
    for (qsizetype i = 0; i < s.size(); ++i) {
        const QChar c = s[i];
        if (c == QLatin1Char('{') || c == QLatin1Char('}'))
            continue;
        if (c != QLatin1Char('\\') || i + 1 >= s.size()) {
            out += c;
            continue;
        }
        const QChar k = s[++i];
        switch (k.unicode()) {
        case 'P':
            out += QLatin1Char('\n');
            break;
        case '~':
            out += QLatin1Char(' ');
            break;
        case '\\':
        case '{':
        case '}':
            out += k;
            break;
        case 'L': case 'l': case 'O': case 'o': case 'K': case 'k':
            break;
        case 'S': {
            // A stacked fraction "1^2;" or "1/2;": written across.
            const qsizetype end = s.indexOf(QLatin1Char(';'), i);
            QString f = s.mid(i + 1, end < 0 ? -1 : end - i - 1);
            f.replace(QLatin1Char('^'), QLatin1Char('/'));
            f.replace(QLatin1Char('#'), QLatin1Char('/'));
            out += f;
            i = end < 0 ? s.size() : end;
            break;
        }
        default: {
            // \A1; \C3; \fArial|b0|i0; \H2.5x; \Q15; \T1.1; \W0.8; \pxi... : up to their ';'.
            const qsizetype end = s.indexOf(QLatin1Char(';'), i);
            i = end < 0 ? s.size() : end;
        }
        }
    }
    return out.trimmed();
}

// ---------------------------------------------------------------- geometry

// The arbitrary axis algorithm: an entity's own axes (OCS) for its extrusion
// direction, as a transform onto the plan (its points' z dropped, at `elevation`).
QTransform ocs(const QVector3D &normal, double elevation = 0) {
    const QVector3D n = normal.normalized();
    if (n.isNull() || (std::abs(n.x()) < 1e-9 && std::abs(n.y()) < 1e-9 && n.z() > 0))
        return {};
    const QVector3D ax = (std::abs(n.x()) < 1.0 / 64 && std::abs(n.y()) < 1.0 / 64 ? QVector3D::crossProduct(QVector3D(0, 1, 0), n)
                                                                                   : QVector3D::crossProduct(QVector3D(0, 0, 1), n))
                             .normalized();
    const QVector3D ay = QVector3D::crossProduct(n, ax).normalized();
    return QTransform(ax.x(), ax.y(), ay.x(), ay.y(), n.x() * elevation, n.y() * elevation);
}

// Segments enough for an arc of `sweep` radians to look round.
int arcSegments(double sweep) { return std::max(2, int(std::ceil(std::abs(sweep) / (2 * kPi / 96)))); }

void appendArc(QPolygonF *out, const QPointF &c, double r, double a0, double sweep, bool skipFirst) {
    const int n = arcSegments(sweep);
    for (int i = skipFirst ? 1 : 0; i <= n; ++i) {
        const double a = a0 + sweep * i / n;
        out->append(c + QPointF(r * std::cos(a), r * std::sin(a)));
    }
}

// A polyline's vertices with their bulges: the arcs between them drawn out.
QPolygonF bulged(const QList<QPointF> &points, const QList<double> &bulges, bool closed) {
    QPolygonF out;
    const qsizetype n = points.size();
    if (n == 0)
        return out;
    out.append(points[0]);
    const qsizetype segments = closed ? n : n - 1;
    for (qsizetype i = 0; i < segments; ++i) {
        const QPointF p = points[i], q = points[(i + 1) % n];
        const double b = bulges.value(i);
        if (std::abs(b) < 1e-9 || p == q) {
            out.append(q);
            continue;
        }
        const double theta = 4 * std::atan(b); // the arc's sweep, signed: anticlockwise when positive
        const double chord = QLineF(p, q).length();
        const double r = chord * (1 + b * b) / (4 * std::abs(b));
        // Its centre: from the chord's middle, to its left (to its right past a half turn).
        const QPointF mid = (p + q) / 2, dir = (q - p) / chord;
        const QPointF left(-dir.y(), dir.x());
        const QPointF c = mid + left * (chord / 2 * (1 - b * b) / (2 * b));
        const double a0 = std::atan2(p.y() - c.y(), p.x() - c.x());
        appendArc(&out, c, r, a0, theta, true);
    }
    // Closed: back on its first point, which it has already.
    if (closed && out.size() > 2 && QLineF(out.first(), out.last()).length() < 1e-9)
        out.removeLast();
    return out;
}

// A B-spline (rational when weighted) sampled along its knots, by de Boor.
QPolygonF spline(int degree, const QList<double> &knots, const QList<QPointF> &control, QList<double> weights) {
    const int n = int(control.size());
    const int p = degree;
    if (p < 1 || n <= p || knots.size() != n + p + 1)
        return QPolygonF(control);
    if (weights.size() != n)
        weights = QList<double>(n, 1.0);
    const double t0 = knots[p], t1 = knots[n];
    if (!(t1 > t0))
        return QPolygonF(control);
    const int samples = std::clamp(n * 8, 16, 2000);
    QPolygonF out;
    QList<double> wx(p + 1), wy(p + 1), ww(p + 1);
    for (int s = 0; s <= samples; ++s) {
        const double t = t0 + (t1 - t0) * s / samples;
        int k = p;
        while (k < n - 1 && knots[k + 1] <= t)
            ++k;
        for (int j = 0; j <= p; ++j) {
            const int i = j + k - p;
            ww[j] = weights[i];
            wx[j] = control[i].x() * weights[i];
            wy[j] = control[i].y() * weights[i];
        }
        for (int r = 1; r <= p; ++r)
            for (int j = p; j >= r; --j) {
                const int i = j + k - p;
                const double d = knots[i + p - r + 1] - knots[i];
                const double a = d > 0 ? (t - knots[i]) / d : 0;
                wx[j] = (1 - a) * wx[j - 1] + a * wx[j];
                wy[j] = (1 - a) * wy[j - 1] + a * wy[j];
                ww[j] = (1 - a) * ww[j - 1] + a * ww[j];
            }
        if (ww[p] != 0)
            out.append(QPointF(wx[p] / ww[p], wy[p] / ww[p]));
    }
    return out;
}

// ---------------------------------------------------------------- the drawing

struct SourceBlock {
    QPointF base;
    QList<Entity> entities;
    int compiled = -1;    // its index in the drawing's blocks once read
    bool reading = false; // being read: an insert of itself is left out
};

class Builder {
public:
    explicit Builder(CadDrawing *out) : m_out(out) {}

    Decoder decode;
    QHash<QString, int> layerIndex;
    QHash<QString, QString> layerLinetype; // layer name (upper) -> linetype
    QSet<QString> dashedTypes;             // linetypes with dashes, upper case
    QHash<QString, SourceBlock> blocks;    // by name, upper case
    QMap<QString, int> skipped;

    // Layer "0" is the insert's: -1.
    int layerOf(const Entity &e) {
        const QString name = decode(e.value(8)).trimmed();
        if (name.isEmpty() || name == QLatin1String("0"))
            return -1;
        return layer(name);
    }
    int layer(const QString &name) {
        const QString key = name.toUpper();
        auto it = layerIndex.constFind(key);
        if (it != layerIndex.cend())
            return *it;
        CadDrawing::Layer l;
        l.name = name;
        l.color = Cad::aciColor(7);
        m_out->layers.append(l);
        const int i = int(m_out->layers.size()) - 1;
        layerIndex.insert(key, i);
        return i;
    }
    QRgb colorOf(const Entity &e) const {
        if (e.has(420))
            return QRgb(0xff000000u | (uint(e.integer(420)) & 0xffffffu));
        const int aci = e.integer(62, 256);
        if (aci == 0)
            return CadDrawing::kByBlock;
        if (aci == 256 || aci < 0)
            return 0;
        return Cad::aciColor(aci);
    }
    quint8 linetypeOf(const Entity &e) const {
        const QString type = decode(e.value(6)).trimmed().toUpper();
        if (type.isEmpty() || type == QLatin1String("BYLAYER"))
            return CadDrawing::ByLayer;
        if (type == QLatin1String("BYBLOCK"))
            return CadDrawing::ByBlock;
        return dashedTypes.contains(type) ? CadDrawing::Dashed : CadDrawing::Continuous;
    }

    void addPath(const Entity &e, const QTransform &m, const QPolygonF &points, bool closed) {
        if (points.size() < 2)
            return;
        CadDrawing::Path p;
        p.points = m.map(points);
        p.closed = closed;
        p.layer = layerOf(e);
        p.color = colorOf(e);
        p.linetype = linetypeOf(e);
        m_target->paths.append(p);
    }

    void addText(const Entity &e, const QTransform &m, const QPointF &at, double height, double rotation, const QString &text,
                 int halign, int valign) {
        if (text.trimmed().isEmpty() || height <= 0)
            return;
        CadDrawing::Text t;
        t.at = at;
        t.height = height;
        t.rotation = rotation;
        placeText(&t, m);
        if (t.halign < 0) // mirrored
            halign = 2 - halign;
        t.text = text;
        t.layer = layerOf(e);
        t.color = colorOf(e);
        t.halign = halign;
        t.valign = valign;
        m_target->texts.append(t);
    }

    // The block called `name` read into the drawing's blocks (once); its index, or -1.
    int compile(const QString &name) {
        auto it = blocks.find(name);
        if (it == blocks.end() || it->reading)
            return -1;
        if (it->compiled >= 0)
            return it->compiled;
        it->reading = true;
        const int index = int(m_out->blocks.size());
        m_out->blocks.append(CadDrawing::Block());
        // Its entities about its base point.
        const QList<Entity> entities = it->entities;
        const QPointF base = it->base;
        CadDrawing::Block content;
        CadDrawing::Block *outer = m_target;
        m_target = &content;
        QTransform shift;
        shift.translate(-base.x(), -base.y());
        m_shift = shift;
        entities_(entities);
        m_shift = QTransform();
        m_target = outer;
        m_out->blocks[index] = content;
        it = blocks.find(name);
        it->compiled = index;
        it->reading = false;
        return index;
    }

    void model(const QList<Entity> &list) {
        // Blocks compiled from here on come after the model space.
        m_out->blocks.clear();
        m_out->blocks.append(CadDrawing::Block());
        CadDrawing::Block content;
        m_target = &content;
        entities_(list);
        m_out->blocks[0] = content;
        m_target = nullptr;
    }

private:
    // The entities of a list (the model space, or a block), POLYLINEs with their VERTEXes.
    void entities_(const QList<Entity> &list) {
        for (qsizetype i = 0; i < list.size(); ++i) {
            const Entity &e = list[i];
            if (e.integer(67) == 1 || e.integer(60) == 1) // paper space, or made invisible
                continue;
            if (e.type == "POLYLINE") {
                qsizetype j = i + 1;
                QList<Entity> vertices;
                for (; j < list.size() && list[j].type == "VERTEX"; ++j)
                    vertices.append(list[j]);
                if (j < list.size() && list[j].type == "SEQEND")
                    ++j;
                polyline(e, vertices);
                i = j - 1;
                continue;
            }
            if (e.type == "INSERT") {
                // Its attributes follow it, each a text.
                qsizetype j = i + 1;
                for (; j < list.size() && list[j].type == "ATTRIB"; ++j)
                    if (!(list[j].integer(70) & 1))
                        text(list[j]);
                if (j < list.size() && list[j].type == "SEQEND" && j > i + 1)
                    ++j;
                insert(e);
                i = j - 1;
                continue;
            }
            entity(e);
        }
    }

    void insert(const Entity &e) {
        const QString name = decode(e.value(2)).trimmed().toUpper();
        const QTransform shift = m_shift; // compiling may change it
        const int block = compile(name);
        m_shift = shift;
        if (block < 0)
            return;
        const double sx = e.number(41, 1), sy = e.number(42, 1);
        const double rotation = e.number(50);
        const int columns = std::clamp(e.integer(70, 1), 1, 1000), rows = std::clamp(e.integer(71, 1), 1, 1000);
        const double dc = e.number(44), dr = e.number(45);
        const QTransform toOcs = ocs(e.extrusion());
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < columns; ++c) {
                QTransform s;
                s.scale(sx, sy);
                QTransform turn;
                turn.rotate(rotation);
                // The array's step, in the insert's turned axes.
                QTransform at;
                const QPointF step = turn.map(QPointF(c * dc, r * dr));
                at.translate(e.number(10) + step.x(), e.number(20) + step.y());
                CadDrawing::Insert in;
                in.block = block;
                in.m = s * turn * at * toOcs * m_shift;
                in.layer = layerOf(e);
                in.color = colorOf(e);
                in.linetype = linetypeOf(e);
                m_target->inserts.append(in);
            }
    }

    void polyline(const Entity &e, const QList<Entity> &vertices) {
        const int flags = e.integer(70);
        const bool closed = flags & 1;
        if (flags & 64) {
            // A polyface mesh: its faces' edges, seen from above.
            QList<QPointF> points;
            for (const Entity &v : vertices)
                if ((v.integer(70) & 192) == 192 || ((v.integer(70) & 64) && !(v.integer(70) & 128)))
                    points.append(v.point(10));
            for (const Entity &v : vertices) {
                if ((v.integer(70) & 192) != 128)
                    continue;
                QPolygonF face;
                for (int code : {71, 72, 73, 74}) {
                    const int index = std::abs(v.integer(code));
                    if (index > 0 && index <= points.size())
                        face.append(points[index - 1]);
                }
                addPath(e, m_shift, face, true);
            }
            return;
        }
        QList<QPointF> points;
        QList<double> bulges;
        for (const Entity &v : vertices) {
            if (v.integer(70) & 16) // a spline's frame point
                continue;
            points.append(v.point(10));
            bulges.append(v.number(42));
        }
        // A 3D polyline or a mesh is in the drawing's axes; a 2D one in its own.
        const QTransform m = flags & (8 | 16) ? m_shift : ocs(e.extrusion(), e.number(30)) * m_shift;
        addPath(e, m, bulged(points, bulges, closed), closed);
    }

    void text(const Entity &e) {
        const QString words = plainText(decode(e.value(1)));
        const int h = e.integer(72), v = e.integer(73);
        // Aligned somewhere else than its start: at its second point.
        const bool aligned = (h != 0 || v != 0) && e.has(11);
        const QPointF at = aligned ? e.point(11) : e.point(10);
        const int halign = h == 1 || h == 4 ? 1 : h == 2 ? 2 : 0;
        const int valign = h == 4 ? 2 : std::clamp(v, 0, 3);
        addText(e, ocs(e.extrusion()) * m_shift, at, e.number(40), e.number(50), words, halign, valign);
    }

    void entity(const Entity &e) {
        const QByteArray &type = e.type;
        if (type == "LINE") {
            addPath(e, m_shift, QPolygonF{e.point(10), e.point(11)}, false);
        } else if (type == "LWPOLYLINE") {
            QList<QPointF> points;
            QList<double> bulges;
            for (const Group &g : e.groups) {
                if (g.code == 10) {
                    points.append(QPointF(toNumber(g.value), 0));
                    bulges.append(0);
                } else if (g.code == 20 && !points.isEmpty()) {
                    points.last().setY(toNumber(g.value));
                } else if (g.code == 42 && !bulges.isEmpty()) {
                    bulges.last() = toNumber(g.value);
                }
            }
            const bool closed = e.integer(70) & 1;
            addPath(e, ocs(e.extrusion(), e.number(38)) * m_shift, bulged(points, bulges, closed), closed);
        } else if (type == "CIRCLE" || type == "ARC") {
            const double r = e.number(40);
            if (r <= 0)
                return;
            const bool circle = type == "CIRCLE";
            const double a0 = circle ? 0 : qDegreesToRadians(e.number(50));
            double a1 = circle ? 2 * kPi : qDegreesToRadians(e.number(51));
            while (a1 <= a0)
                a1 += 2 * kPi;
            QPolygonF points;
            appendArc(&points, e.point(10), r, a0, a1 - a0, false);
            if (circle)
                points.removeLast(); // the first again: closed
            addPath(e, ocs(e.extrusion()) * m_shift, points, circle);
        } else if (type == "ELLIPSE") {
            const QPointF c = e.point(10), major = e.point(11);
            const double ratio = e.number(40, 1);
            const QPointF minor = (e.extrusion().z() < 0 ? QPointF(major.y(), -major.x()) : QPointF(-major.y(), major.x())) * ratio;
            const double t0 = e.number(41, 0);
            double t1 = e.number(42, 2 * kPi);
            while (t1 <= t0)
                t1 += 2 * kPi;
            const int n = arcSegments(t1 - t0);
            const bool whole = std::abs(t1 - t0 - 2 * kPi) < 1e-6;
            QPolygonF points;
            for (int i = 0; i < (whole ? n : n + 1); ++i) {
                const double t = t0 + (t1 - t0) * i / n;
                points.append(c + major * std::cos(t) + minor * std::sin(t));
            }
            addPath(e, m_shift, points, whole);
        } else if (type == "SPLINE") {
            QList<double> knots, weights;
            QList<QPointF> control, fit;
            for (const Group &g : e.groups) {
                if (g.code == 40)
                    knots.append(toNumber(g.value));
                else if (g.code == 41)
                    weights.append(toNumber(g.value));
                else if (g.code == 10)
                    control.append(QPointF(toNumber(g.value), 0));
                else if (g.code == 20 && !control.isEmpty())
                    control.last().setY(toNumber(g.value));
                else if (g.code == 11)
                    fit.append(QPointF(toNumber(g.value), 0));
                else if (g.code == 21 && !fit.isEmpty())
                    fit.last().setY(toNumber(g.value));
            }
            const bool closed = e.integer(70) & 1;
            const QPolygonF points = control.size() >= 2 ? spline(e.integer(71, 3), knots, control, weights) : QPolygonF(fit);
            addPath(e, m_shift, points, closed);
        } else if (type == "SOLID" || type == "TRACE" || type == "3DFACE") {
            // Its corners go 1, 2, 4, 3 in a solid; round in a face.
            const bool face = type == "3DFACE";
            QPolygonF points{e.point(10), e.point(11)};
            if (face)
                points << e.point(12) << e.point(13);
            else
                points << e.point(13) << e.point(12);
            if (points[2] == points[3])
                points.removeLast();
            addPath(e, face ? m_shift : ocs(e.extrusion()) * m_shift, points, true);
        } else if (type == "TEXT" || type == "ATTRIB") {
            if (type == "ATTRIB" && (e.integer(70) & 1))
                return;
            text(e);
        } else if (type == "MTEXT") {
            QString words;
            for (const Group &g : e.groups)
                if (g.code == 3)
                    words += decode(g.value);
            words += decode(e.value(1));
            words = mtextPlain(words);
            double rotation = e.number(50);
            if (e.has(11))
                rotation = qRadiansToDegrees(std::atan2(e.number(21), e.number(11)));
            const int attach = std::clamp(e.integer(71, 1), 1, 9);
            const int halign = (attach - 1) % 3;
            const int valign = attach <= 3 ? 3 : attach <= 6 ? 2 : 1;
            // Its direction (11) is in the drawing's axes; its point too.
            addText(e, m_shift, e.point(10), e.number(40), rotation, words, halign, valign);
        } else if (type == "DIMENSION") {
            // Drawn by its own block, in the drawing's axes.
            const QString name = decode(e.value(2)).trimmed().toUpper();
            const QTransform shift = m_shift;
            const int block = compile(name);
            m_shift = shift;
            if (block >= 0) {
                CadDrawing::Insert in;
                in.block = block;
                // Its block's base is the drawing's 0, whatever it says.
                QTransform back;
                const auto it = blocks.constFind(name);
                if (it != blocks.cend())
                    back.translate(it->base.x(), it->base.y());
                in.m = back * m_shift;
                in.layer = layerOf(e);
                in.color = colorOf(e);
                in.linetype = linetypeOf(e);
                m_target->inserts.append(in);
            }
        } else if (type == "LEADER") {
            QPolygonF points;
            for (const Group &g : e.groups) {
                if (g.code == 10)
                    points.append(QPointF(toNumber(g.value), 0));
                else if (g.code == 20 && !points.isEmpty())
                    points.last().setY(toNumber(g.value));
            }
            addPath(e, m_shift, points, false);
        } else if (type == "POINT" || type == "VIEWPORT" || type == "SEQEND" || type == "VERTEX" || type == "ATTDEF") {
            // Nothing seen on the plan.
        } else {
            ++skipped[QString::fromLatin1(type)];
        }
    }

public:
    // A text moved by `m`: where it stands, its height and its turn; its
    // halign set to -1 when `m` mirrors it.
    static void placeText(CadDrawing::Text *t, const QTransform &m) {
        const double a = qDegreesToRadians(t->rotation);
        const QPointF dx(std::cos(a), std::sin(a)), dy(-std::sin(a), std::cos(a));
        const QPointF p = m.map(t->at);
        const QPointF ux = m.map(t->at + dx) - p, uy = m.map(t->at + dy * t->height) - p;
        t->at = p;
        t->height = std::hypot(uy.x(), uy.y());
        t->rotation = qRadiansToDegrees(std::atan2(ux.y(), ux.x()));
        t->halign = ux.x() * uy.y() - ux.y() * uy.x() < 0 ? -1 : 0;
    }

private:
    CadDrawing *m_out;
    CadDrawing::Block *m_target = nullptr;
    QTransform m_shift; // a block's base point taken off
};

// The section's entities, read to its ENDSEC; a block section's into blocks.
void readTables(Reader &reader, Builder &b, QList<Entity> *layers) {
    Group g;
    while (reader.next(&g)) {
        if (g.code != 0)
            continue;
        if (g.value.trimmed() == "ENDSEC")
            return;
        const Entity e = readEntity(reader, g.value);
        if (e.type == "LAYER") {
            layers->append(e);
        } else if (e.type == "LTYPE") {
            // A pattern with a gap (a negative length) is dashed.
            bool dashed = false;
            for (const Group &x : e.groups)
                if (x.code == 49 && toNumber(x.value) < 0)
                    dashed = true;
            if (dashed)
                b.dashedTypes.insert(b.decode(e.value(2)).trimmed().toUpper());
        }
    }
}

} // namespace

// ---------------------------------------------------------------- CadDrawing

double CadDrawing::guessedUnitMm() const {
    const double size = std::max(bounds.width(), bounds.height());
    if (size <= 0)
        return 1;
    // A venue drawn in metres is a few hundred units across at most; in
    // centimetres, a few thousand; in millimetres more.
    if (size < 500)
        return 1000;
    if (size < 8000)
        return 10;
    return 1;
}

void CadDrawing::flatten() {
    paths.clear();
    texts.clear();
    if (blocks.isEmpty())
        return;
    // Layer "0", for what is on it outside any block.
    int zero = -1;
    for (qsizetype i = 0; i < layers.size(); ++i)
        if (layers[i].name == QLatin1String("0"))
            zero = int(i);
    // Left out once nothing was found on it: what would be on it goes on the first.
    if (zero < 0 && !layers.isEmpty())
        zero = 0;
    if (zero < 0) {
        Layer l;
        l.name = QStringLiteral("0");
        l.color = Cad::aciColor(7);
        layers.append(l);
        zero = int(layers.size()) - 1;
    }
    qsizetype budget = 40'000'000; // points, so a runaway array can't eat the memory
    std::function<void(int, const QTransform &, int, QRgb, bool, int)> lay = [&](int index, const QTransform &m, int layer, QRgb color,
                                                                                  bool dashed, int depth) {
        if (index < 0 || index >= blocks.size() || depth > 32 || budget <= 0)
            return;
        const Block &b = blocks[index];
        for (const Path &source : b.paths) {
            Path p;
            p.points = m.map(source.points);
            p.closed = source.closed;
            p.layer = source.layer < 0 ? layer : source.layer;
            p.color = source.color == kByBlock ? color : source.color;
            p.dashed = source.linetype == ByBlock ? dashed : source.linetype == ByLayer ? layers.value(p.layer).dashed
                                                                                        : source.linetype == Dashed;
            p.bounds = p.points.boundingRect();
            budget -= p.points.size();
            paths.append(std::move(p));
        }
        for (const Text &source : b.texts) {
            Text t = source;
            Builder::placeText(&t, m);
            if (t.halign < 0)
                t.halign = 2 - source.halign;
            else
                t.halign = source.halign;
            t.layer = source.layer < 0 ? layer : source.layer;
            t.color = source.color == kByBlock ? color : source.color;
            texts.append(t);
        }
        for (const Insert &in : b.inserts) {
            const int l = in.layer < 0 ? layer : in.layer;
            QRgb c = in.color == kByBlock ? color : in.color;
            if (!c)
                c = layers.value(l).color;
            const bool d = in.linetype == ByBlock ? dashed : in.linetype == ByLayer ? layers.value(l).dashed : in.linetype == Dashed;
            lay(in.block, in.m * m, l, c, d, depth + 1);
        }
    };
    lay(0, QTransform(), zero, layers.value(zero).color, layers.value(zero).dashed, 0);
    bounds = QRectF();
    for (const Path &p : std::as_const(paths))
        bounds = bounds.isNull() ? p.bounds : bounds.united(p.bounds);
    for (const Text &t : std::as_const(texts)) {
        const QRectF r(t.at - QPointF(t.height, t.height), QSizeF(2 * t.height, 2 * t.height));
        bounds = bounds.isNull() ? r : bounds.united(r);
    }
}

namespace {
quint32 floatBits(float f) {
    quint32 u;
    std::memcpy(&u, &f, sizeof u);
    return u;
}
float bitsFloat(quint32 u) {
    float f;
    std::memcpy(&f, &u, sizeof f);
    return f;
}
// A block's points: relative to the one before, in floats (their place stays exact in doubles).
void writeBlock(QDataStream &out, const CadDrawing::Block &b) {
    out << qint32(b.paths.size());
    for (const CadDrawing::Path &p : b.paths) {
        out << qint32(p.layer) << quint32(p.color) << quint8((p.closed ? 1 : 0) | (p.linetype << 1)) << qint32(p.points.size());
        QPointF last;
        for (qsizetype i = 0; i < p.points.size(); ++i) {
            if (i == 0)
                out << p.points[i].x() << p.points[i].y();
            else
                out << floatBits(float(p.points[i].x() - last.x())) << floatBits(float(p.points[i].y() - last.y()));
            last = i == 0 ? p.points[i] : QPointF(last.x() + double(float(p.points[i].x() - last.x())),
                                                  last.y() + double(float(p.points[i].y() - last.y())));
        }
    }
    out << qint32(b.texts.size());
    for (const CadDrawing::Text &t : b.texts)
        out << t.at.x() << t.at.y() << t.height << t.rotation << t.text << qint32(t.layer) << quint32(t.color) << qint8(t.halign)
            << qint8(t.valign);
    out << qint32(b.inserts.size());
    for (const CadDrawing::Insert &in : b.inserts)
        out << qint32(in.block) << in.m.m11() << in.m.m12() << in.m.m21() << in.m.m22() << in.m.dx() << in.m.dy() << qint32(in.layer)
            << quint32(in.color) << in.linetype;
}

bool readBlock(QDataStream &in, CadDrawing::Block *b) {
    qint32 count = 0;
    in >> count;
    for (qint32 i = 0; i < count && in.status() == QDataStream::Ok; ++i) {
        CadDrawing::Path p;
        qint32 layer = 0, points = 0;
        quint32 color = 0;
        quint8 flags = 0;
        in >> layer >> color >> flags >> points;
        p.layer = layer;
        p.color = color;
        p.closed = flags & 1;
        p.linetype = (flags >> 1) & 3;
        p.points.reserve(std::clamp(points, 0, 1 << 20));
        QPointF last;
        for (qint32 k = 0; k < points && in.status() == QDataStream::Ok; ++k) {
            if (k == 0) {
                double x = 0, y = 0;
                in >> x >> y;
                last = QPointF(x, y);
            } else {
                quint32 dx = 0, dy = 0;
                in >> dx >> dy;
                last += QPointF(bitsFloat(dx), bitsFloat(dy));
            }
            p.points.append(last);
        }
        b->paths.append(p);
    }
    in >> count;
    for (qint32 i = 0; i < count && in.status() == QDataStream::Ok; ++i) {
        CadDrawing::Text t;
        double x = 0, y = 0;
        qint32 layer = 0;
        quint32 color = 0;
        qint8 h = 0, v = 0;
        in >> x >> y >> t.height >> t.rotation >> t.text >> layer >> color >> h >> v;
        t.at = QPointF(x, y);
        t.layer = layer;
        t.color = color;
        t.halign = h;
        t.valign = v;
        b->texts.append(t);
    }
    in >> count;
    for (qint32 i = 0; i < count && in.status() == QDataStream::Ok; ++i) {
        CadDrawing::Insert ins;
        qint32 block = 0, layer = 0;
        quint32 color = 0;
        double m11, m12, m21, m22, dx, dy;
        in >> block >> m11 >> m12 >> m21 >> m22 >> dx >> dy >> layer >> color >> ins.linetype;
        ins.block = block;
        ins.m = QTransform(m11, m12, m21, m22, dx, dy);
        ins.layer = layer;
        ins.color = color;
        b->inserts.append(ins);
    }
    return in.status() == QDataStream::Ok;
}
} // namespace

QByteArray CadDrawing::pack() const {
    QByteArray raw;
    QDataStream out(&raw, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_6_0);
    out.setFloatingPointPrecision(QDataStream::DoublePrecision);
    out << qint32(3) << unitMm << skipped << paperMm;
    out << qint32(layers.size());
    for (const Layer &l : layers)
        out << l.name << quint32(l.color) << l.off << l.dashed;
    out << qint32(blocks.size());
    for (const Block &b : blocks) {
        QByteArray part;
        QDataStream s(&part, QIODevice::WriteOnly);
        s.setVersion(QDataStream::Qt_6_0);
        writeBlock(s, b);
        out << part;
    }
    return qCompress(raw, 9);
}

bool CadDrawing::unpack(const QByteArray &data, CadDrawing *out) {
    const QByteArray raw = qUncompress(data);
    if (raw.isEmpty())
        return false;
    QDataStream in(raw);
    in.setVersion(QDataStream::Qt_6_0);
    qint32 version = 0, count = 0;
    CadDrawing d;
    in >> version;
    if (version != 2 && version != 3)
        return false;
    in >> d.unitMm >> d.skipped;
    if (version >= 3)
        in >> d.paperMm;
    in >> count;
    for (qint32 i = 0; i < count && in.status() == QDataStream::Ok; ++i) {
        Layer l;
        quint32 color = 0;
        in >> l.name >> color >> l.off >> l.dashed;
        l.color = color;
        d.layers.append(l);
    }
    in >> count;
    for (qint32 i = 0; i < count && in.status() == QDataStream::Ok; ++i) {
        QByteArray part;
        in >> part;
        QDataStream s(part);
        s.setVersion(QDataStream::Qt_6_0);
        Block b;
        if (!readBlock(s, &b))
            return false;
        d.blocks.append(b);
    }
    if (in.status() != QDataStream::Ok)
        return false;
    d.flatten();
    *out = std::move(d);
    return true;
}

// ---------------------------------------------------------------- reading

QRgb Cad::aciColor(int index) {
    static const QRgb fixed[10] = {0xff000000, 0xffff0000, 0xffffff00, 0xff00ff00, 0xff00ffff,
                                   0xff0000ff, 0xffff00ff, 0xffffffff, 0xff808080, 0xffc0c0c0};
    index = std::abs(index);
    if (index < 10)
        return fixed[index];
    if (index >= 250) {
        static const int greys[6] = {0x33, 0x50, 0x69, 0x82, 0xbe, 0xff};
        const int g = greys[std::min(index, 255) - 250];
        return qRgb(g, g, g);
    }
    // Hues 15° apart; five shades a hue, each full and half saturated.
    const int hue = (index / 10 - 1) * 15;
    const int shade = index % 10;
    static const double values[5] = {1.0, 0.8, 0.6, 0.5, 0.3};
    const double value = values[shade / 2];
    const double saturation = shade % 2 ? 0.5 : 1.0;
    return QColor::fromHsvF(float(hue) / 360.f, float(saturation), float(value)).rgb();
}

bool Cad::readDxf(const QByteArray &data, CadDrawing *out, QString *error) {
    auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return false;
    };
    if (data.startsWith("AutoCAD Binary DXF"))
        return fail(QStringLiteral("binary DXF"));
    CadDrawing drawing;
    Builder b(&drawing);
    Reader reader(data);
    QList<Entity> model, layerEntries;
    QString version;
    double units = 0;
    bool sections = false;
    Group g;
    while (reader.next(&g)) {
        if (g.code != 0 || g.value.trimmed() != "SECTION")
            continue;
        if (!reader.next(&g) || g.code != 2)
            break;
        sections = true;
        const QByteArray name = g.value.trimmed().toByteArray();
        if (name == "HEADER") {
            QByteArray variable;
            while (reader.next(&g)) {
                if (g.code == 0 && g.value.trimmed() == "ENDSEC")
                    break;
                if (g.code == 9)
                    variable = g.value.trimmed().toByteArray();
                else if (variable == "$ACADVER" && g.code == 1)
                    version = QString::fromLatin1(g.value.trimmed());
                else if (variable == "$INSUNITS" && g.code == 70)
                    units = g.value.trimmed().toInt();
            }
            b.decode.utf8 = version.isEmpty() || version >= QLatin1String("AC1021");
        } else if (name == "TABLES") {
            readTables(reader, b, &layerEntries);
        } else if (name == "BLOCKS") {
            SourceBlock *current = nullptr;
            while (reader.next(&g)) {
                if (g.code != 0)
                    continue;
                const QByteArrayView type = g.value.trimmed();
                if (type == "ENDSEC")
                    break;
                const Entity e = readEntity(reader, type);
                if (e.type == "BLOCK") {
                    const QString blockName = b.decode(e.value(2)).trimmed().toUpper();
                    current = &b.blocks[blockName];
                    current->base = e.point(10);
                } else if (e.type == "ENDBLK") {
                    current = nullptr;
                } else if (current) {
                    current->entities.append(e);
                }
            }
        } else if (name == "ENTITIES") {
            while (reader.next(&g)) {
                if (g.code != 0)
                    continue;
                const QByteArrayView type = g.value.trimmed();
                if (type == "ENDSEC")
                    break;
                model.append(readEntity(reader, type));
            }
        } else {
            while (reader.next(&g))
                if (g.code == 0 && g.value.trimmed() == "ENDSEC")
                    break;
        }
    }
    if (!sections)
        return fail(QStringLiteral("not a DXF file"));
    for (const Entity &e : std::as_const(layerEntries)) {
        const QString name = b.decode(e.value(2)).trimmed();
        if (name.isEmpty())
            continue;
        const int i = b.layer(name);
        CadDrawing::Layer &l = drawing.layers[i];
        const int aci = e.integer(62, 7);
        l.color = e.has(420) ? QRgb(0xff000000u | (uint(e.integer(420)) & 0xffffffu)) : aciColor(aci);
        l.off = aci < 0 || (e.integer(70) & 1);
        if (const QString type = b.decode(e.value(6)).trimmed().toUpper(); !type.isEmpty())
            b.layerLinetype.insert(name.toUpper(), type);
    }
    for (CadDrawing::Layer &l : drawing.layers)
        l.dashed = b.dashedTypes.contains(b.layerLinetype.value(l.name.toUpper()));
    // Some writers (LibreDWG) leave the model space's entities in its block.
    if (model.isEmpty())
        model = b.blocks.value(QStringLiteral("*MODEL_SPACE")).entities;
    b.model(model);
    // AutoCAD's units: inches, feet, mm, cm, m.
    static const QHash<int, double> mm{{1, 25.4}, {2, 304.8}, {4, 1}, {5, 10}, {6, 1000}, {14, 100}};
    drawing.unitMm = mm.value(int(units), 0);
    QStringList skipped;
    for (auto it = b.skipped.cbegin(); it != b.skipped.cend(); ++it)
        skipped.append(QStringLiteral("%1 %2").arg(it.key()).arg(it.value()));
    drawing.skipped = skipped.join(QStringLiteral(", "));
    drawing.flatten();
    // Layers nothing is drawn on are left out of the list.
    QList<int> used(drawing.layers.size(), 0);
    for (const CadDrawing::Path &p : std::as_const(drawing.paths))
        ++used[p.layer];
    for (const CadDrawing::Text &t : std::as_const(drawing.texts))
        ++used[t.layer];
    QList<int> renumber(drawing.layers.size(), -1);
    QList<CadDrawing::Layer> kept;
    for (qsizetype i = 0; i < drawing.layers.size(); ++i)
        if (used[i]) {
            renumber[i] = int(kept.size());
            kept.append(drawing.layers[i]);
        }
    // Those of the blocks' contents that are on no layer kept (layer 0 unused, say) go on the first.
    auto renumbered = [&](int layer) { return layer < 0 ? -1 : std::max(0, renumber.value(layer, 0)); };
    for (CadDrawing::Block &block : drawing.blocks) {
        for (CadDrawing::Path &p : block.paths)
            p.layer = renumbered(p.layer);
        for (CadDrawing::Text &t : block.texts)
            t.layer = renumbered(t.layer);
        for (CadDrawing::Insert &in : block.inserts)
            in.layer = renumbered(in.layer);
    }
    drawing.layers = kept;
    if (drawing.layers.isEmpty())
        return fail(QStringLiteral("nothing in its model space"));
    drawing.flatten();
    if (drawing.isEmpty())
        return fail(QStringLiteral("nothing in its model space"));
    *out = std::move(drawing);
    return true;
}

QString Cad::dwgConverter() {
    QStringList candidates;
    for (const char *name : {"ODAFileConverter", "dwg2dxf"})
        if (const QString found = QStandardPaths::findExecutable(QString::fromLatin1(name)); !found.isEmpty())
            candidates.append(found);
    // Where the ODA File Converter installs itself.
    for (const QString &pattern : {QStringLiteral("/usr/bin/ODAFileConverter_*"), QStringLiteral("/opt/ODAFileConverter*"),
                                   QStringLiteral("C:/Program Files/ODA/ODAFileConverter*"),
                                   QStringLiteral("/Applications/ODAFileConverter.app")}) {
        const QFileInfo info(pattern);
        const QDir dir(info.path());
        for (const QFileInfo &f : dir.entryInfoList({info.fileName()}, QDir::Dirs | QDir::Files, QDir::Name | QDir::Reversed)) {
            for (const QString &exe : {f.filePath() + QStringLiteral("/ODAFileConverter"), f.filePath() + QStringLiteral("/ODAFileConverter.exe"),
                                       f.filePath() + QStringLiteral("/Contents/MacOS/ODAFileConverter")})
                if (QFileInfo(exe).isExecutable())
                    candidates.append(exe);
        }
    }
    // The ODA one first: it reads every DWG.
    std::stable_sort(candidates.begin(), candidates.end(), [](const QString &a, const QString &b) {
        return a.contains(QLatin1String("ODAFileConverter")) && !b.contains(QLatin1String("ODAFileConverter"));
    });
    return candidates.value(0);
}

bool Cad::dwgToDxf(const QString &path, QByteArray *dxf, QString *error) {
    auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return false;
    };
    const QString converter = dwgConverter();
    if (converter.isEmpty())
        return fail(QStringLiteral("no converter"));
    QTemporaryDir dir;
    if (!dir.isValid())
        return fail(QStringLiteral("no temporary folder"));
    QDir(dir.path()).mkdir(QStringLiteral("in"));
    QDir(dir.path()).mkdir(QStringLiteral("out"));
    // A plain name, whatever the file's own (spaces, accents).
    const QString in = dir.filePath(QStringLiteral("in/drawing.dwg"));
    if (!QFile::copy(path, in))
        return fail(QStringLiteral("could not copy it"));
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    QString out;
    if (converter.contains(QLatin1String("ODAFileConverter"))) {
        out = dir.filePath(QStringLiteral("out/drawing.dxf"));
        process.start(converter, {dir.filePath(QStringLiteral("in")), dir.filePath(QStringLiteral("out")), QStringLiteral("ACAD2018"),
                                  QStringLiteral("DXF"), QStringLiteral("0"), QStringLiteral("1"), QStringLiteral("*.DWG")});
    } else {
        out = dir.filePath(QStringLiteral("out/drawing.dxf"));
        process.start(converter, {QStringLiteral("-y"), QStringLiteral("-o"), out, in});
    }
    if (!process.waitForStarted(10000))
        return fail(QStringLiteral("%1 did not start").arg(QFileInfo(converter).fileName()));
    if (!process.waitForFinished(180000)) {
        process.kill();
        return fail(QStringLiteral("%1 took too long").arg(QFileInfo(converter).fileName()));
    }
    QFile file(out);
    if (!file.open(QIODevice::ReadOnly) || file.size() == 0) {
        const QString said = QString::fromLocal8Bit(process.readAll()).trimmed().section(QLatin1Char('\n'), -3);
        return fail(QStringLiteral("%1 wrote nothing%2").arg(QFileInfo(converter).fileName(), said.isEmpty() ? QString() : QStringLiteral(": ") + said));
    }
    *dxf = file.readAll();
    return true;
}

bool Cad::readFile(const QString &path, CadDrawing *out, QString *error) {
    QByteArray data;
    const QString suffix = QFileInfo(path).suffix();
    if (suffix.compare(QLatin1String("pdf"), Qt::CaseInsensitive) == 0) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            if (error)
                *error = file.errorString();
            return false;
        }
        return readPdf(file.readAll(), out, error);
    }
    if (suffix.compare(QLatin1String("dwg"), Qt::CaseInsensitive) == 0) {
        if (!dwgToDxf(path, &data, error))
            return false;
    } else {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            if (error)
                *error = file.errorString();
            return false;
        }
        data = file.readAll();
    }
    return readDxf(data, out, error);
}
