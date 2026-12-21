// The rig on its hoists: each structure made into a 3D frame and worked out
// (structure.h), what each hoist holds, and how hard its trusses work.

#include "gdtf.h"
#include "library.h"
#include "linearray.h"
#include "plan.h"

#include <QQuaternion>
#include "structure.h"
#include "truss.h"

#include <QLocale>
#include <QMap>
#include <QQuaternion>
#include <QUuid>
#include <algorithm>
#include <cmath>

namespace {

double distanceToSegment3d(const QVector3D &p, const QVector3D &a, const QVector3D &b, double *t) {
    const QVector3D ab = b - a;
    const double len2 = QVector3D::dotProduct(ab, ab);
    const double s = len2 > 0 ? std::clamp(double(QVector3D::dotProduct(p - a, ab)) / len2, 0.0, 1.0) : 0;
    if (t)
        *t = s;
    return (a + ab * float(s) - p).length();
}

// How near two ends must be to be one joint, mm.
constexpr double kJoined = 80;
// Moving farther than this (mm) to hang still, a frame does not hang where it
// is drawn at all: said, not worked out.
constexpr double kSettleFar = 1500;

// The closest points of two segments: along each, 0 to 1. Their distance.
double segmentsApart(const QVector3D &a, const QVector3D &b, const QVector3D &c, const QVector3D &d, double *s, double *t) {
    const QVector3D u = b - a, v = d - c, w = a - c;
    const double uu = QVector3D::dotProduct(u, u), uv = QVector3D::dotProduct(u, v), vv = QVector3D::dotProduct(v, v);
    const double uw = QVector3D::dotProduct(u, w), vw = QVector3D::dotProduct(v, w);
    const double den = uu * vv - uv * uv;
    double sc = den > 1e-9 * uu * vv ? std::clamp((uv * vw - vv * uw) / den, 0.0, 1.0) : 0;
    double tc = vv > 0 ? std::clamp((uv * sc + vw) / vv, 0.0, 1.0) : 0;
    sc = uu > 0 ? std::clamp((uv * tc - uw) / uu, 0.0, 1.0) : 0;
    *s = sc;
    *t = tc;
    return ((a + u * float(sc)) - (c + v * float(tc))).length();
}
// The longest element: shorter ones follow the bending closely enough.
constexpr double kStep = 500;

// Hung on chains from fixed points, a frame moves until it hangs still: where
// the chains' pulls sideways balance. Found by moving it as a whole, by what
// its worked-out movement shows, and working it out again, its chains turned
// to their anchors each time. The last pass is the answer; how far it moved,
// in `moved` (mm).
Structure::Result hangStill(QList<Structure::Node> &nodes, const QList<Structure::Element> &elements,
                         const QHash<int, QStringList> &hoistsAt, double *moved, int *passes) {
    QList<QVector3D> anchors(nodes.size());
    for (auto it = hoistsAt.cbegin(); it != hoistsAt.cend(); ++it)
        anchors[it.key()] = nodes[it.key()].at + nodes[it.key()].chain;
    const QList<Structure::Node> drawn = nodes;
    Structure::Result r;
    *moved = 0;
    for (int pass = 0; pass < 25; ++pass) {
        *passes = pass + 1;
        r = Structure::solve(nodes, elements);
        if (!r.ok)
            return r;
        // Its movement as a whole: the translation and turn closest to how its
        // hoists' points move (they do not bend: the rest's sag stays out of it).
        QList<int> held;
        for (int i = 0; i < nodes.size(); ++i)
            if (nodes[i].support && !r.slack.value(i))
                held.append(i);
        if (held.isEmpty())
            break;
        QVector3D centre;
        for (int i : std::as_const(held))
            centre += nodes[i].at;
        centre /= float(held.size());
        QVector3D t;
        for (int i : std::as_const(held))
            t += r.displacement[i];
        t /= float(held.size());
        double J[3][3] = {}, m[3] = {};
        for (int i : std::as_const(held)) {
            const QVector3D p = nodes[i].at - centre, u = r.displacement[i] - t;
            const QVector3D c = QVector3D::crossProduct(p, u);
            const double pv[3] = {p.x(), p.y(), p.z()}, pp = QVector3D::dotProduct(p, p);
            for (int a = 0; a < 3; ++a) {
                m[a] += (a == 0 ? c.x() : a == 1 ? c.y() : c.z());
                for (int b = 0; b < 3; ++b)
                    J[a][b] += (a == b ? pp : 0) - pv[a] * pv[b];
            }
        }
        // ω = J⁻¹ m, J nudged so a straight run (no turn about its axis) solves.
        double trace = J[0][0] + J[1][1] + J[2][2];
        for (int a = 0; a < 3; ++a)
            J[a][a] += 1e-6 * trace + 1e-9;
        const double det = J[0][0] * (J[1][1] * J[2][2] - J[1][2] * J[2][1]) - J[0][1] * (J[1][0] * J[2][2] - J[1][2] * J[2][0])
                           + J[0][2] * (J[1][0] * J[2][1] - J[1][1] * J[2][0]);
        double w[3] = {};
        if (std::abs(det) > 0) {
            const double inv[3][3] = {
                {(J[1][1] * J[2][2] - J[1][2] * J[2][1]) / det, (J[0][2] * J[2][1] - J[0][1] * J[2][2]) / det, (J[0][1] * J[1][2] - J[0][2] * J[1][1]) / det},
                {(J[1][2] * J[2][0] - J[1][0] * J[2][2]) / det, (J[0][0] * J[2][2] - J[0][2] * J[2][0]) / det, (J[0][2] * J[1][0] - J[0][0] * J[1][2]) / det},
                {(J[1][0] * J[2][1] - J[1][1] * J[2][0]) / det, (J[0][1] * J[2][0] - J[0][0] * J[2][1]) / det, (J[0][0] * J[1][1] - J[0][1] * J[1][0]) / det}};
            for (int a = 0; a < 3; ++a)
                w[a] = inv[a][0] * m[0] + inv[a][1] * m[1] + inv[a][2] * m[2];
        }
        const QVector3D omega{float(w[0]), float(w[1]), float(w[2])};
        // Still where it is, its elastic sag aside: settled.
        double step = t.length();
        for (int i : std::as_const(held))
            step = std::max(step, double(r.displacement[i].length()));
        if (step < 1)
            break;
        // Moved so, as a rigid body; its chains turned to their anchors.
        const float angle = omega.length();
        const QQuaternion turn = angle > 1e-9f ? QQuaternion::fromAxisAndAngle(omega / angle, qRadiansToDegrees(angle)) : QQuaternion();
        for (int i = 0; i < nodes.size(); ++i) {
            nodes[i].at = centre + t + turn.rotatedVector(nodes[i].at - centre);
            if (nodes[i].support)
                nodes[i].chain = anchors[i] - nodes[i].at;
        }
    }
    for (int i = 0; i < nodes.size(); ++i)
        *moved = std::max(*moved, double((nodes[i].at - drawn[i].at).length()));
    if (*moved > kSettleFar)
        r.problem = Structure::Problem::Swings, r.ok = false;
    return r;
}

} // namespace

const Hoist *Plan::hoist(const QString &uuid) const {
    for (const Hoist &h : m_hoists)
        if (h.uuid == uuid)
            return &h;
    return nullptr;
}

QVector3D Plan::hoistPoint(const Hoist &h) const {
    const Pipe *p = pipe(h.pipe);
    if (!p)
        return {};
    QVector3D along, across, up;
    p->frame(&along, &across, &up);
    const QVector3D middle = up * float(p->halfSection());
    if (p->isCorner())
        return p->a3() + middle;
    const QVector3D a = p->a3(), b = p->b3();
    const double length = (b - a).length();
    const double at = std::clamp(h.at, 0.0, length);
    return a + (length > 0 ? (b - a) / float(length) * float(at) : QVector3D()) + middle;
}

QVector3D Plan::plumbAnchor(const Hoist &h, double height) const {
    const QVector3D at = hoistPoint(h);
    const Pipe *p = pipe(h.pipe);
    const double top = at.z() + (p ? p->halfSection() : 0) + 1000;
    return QVector3D(at.x(), at.y(), float(std::max(height, top)));
}

QString Plan::addHoist(double x, double y, double tolerance) {
    const QPointF p(x, y);
    const Pipe *best = nullptr;
    double bestDistance = tolerance, bestT = 0;
    for (const Pipe &pipe : m_pipes) {
        if (!isVisible(pipe) || pipe.isStand())
            continue;
        const QLineF line(pipe.a, pipe.b);
        double t = 0, d;
        if (pipe.isCorner()) {
            d = QLineF(p, pipe.a).length();
        } else {
            const QPointF ab = pipe.b - pipe.a;
            const double len2 = QPointF::dotProduct(ab, ab);
            t = len2 > 0 ? std::clamp(QPointF::dotProduct(p - pipe.a, ab) / len2, 0.0, 1.0) : 0;
            d = QLineF(p, pipe.a + ab * t).length();
        }
        if (d <= bestDistance) {
            bestDistance = d;
            best = &pipe;
            bestT = t;
        }
    }
    if (!best)
        return {};
    checkpoint();
    Hoist h;
    h.uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
    h.pipe = best->uuid;
    h.at = best->isCorner() ? 0 : std::round(bestT * best->trueLength());
    h.weight = Hoist::estimatedWeight(h.capacity);
    h.chainKgPerM = Hoist::chainKgPerMeter(h.capacity);
    int n = 1;
    QStringList names;
    for (const Hoist &other : m_hoists)
        names.append(other.name);
    while (names.contains(tr("Hoist %1").arg(n)))
        ++n;
    h.name = tr("Hoist %1").arg(n);
    // Hung from straight over it, as high as the last one's or the default.
    h.anchor = plumbAnchor(h, m_hoists.isEmpty() ? kAnchorHeight : double(m_hoists.last().anchor.z()));
    m_hoists.append(h);
    m_selection = {h.uuid};
    emit selectionChanged();
    commit();
    return h.uuid;
}

const QList<Plan::StructureLoad> &Plan::structureLoads() const {
    if (m_loadsFor == m_content)
        return m_loads;
    m_loadsFor = m_content;
    m_loads.clear();
    const double g = Structure::kGravity;
    const QHash<QString, int> heads = structureHeads();
    // The structures that have hoists: their pipes by their head.
    QMap<int, QList<int>> structures;
    for (int i = 0; i < m_pipes.size(); ++i) {
        const Pipe &p = m_pipes[i];
        if (!p.isStand() && isVisible(p))
            structures[heads.value(p.uuid, i)].append(i);
    }
    for (auto it = structures.cbegin(); it != structures.cend(); ++it) {
        QSet<QString> uuids;
        for (int i : it.value())
            uuids.insert(m_pipes[i].uuid);
        QList<const Hoist *> hoists;
        for (const Hoist &h : m_hoists)
            if (uuids.contains(h.pipe))
                hoists.append(&h);
        if (hoists.isEmpty())
            continue;
        StructureLoad load;
        load.name = m_pipes[it.key()].name;
        for (int i : it.value())
            load.pipes.append(m_pipes[i].uuid);

        // Its members: each run, each corner's legs, straight from end to end
        // through the middle of its section.
        struct Member {
            QVector3D a, b;
            const Pipe *pipe;
            const TrussModel *model;
            Structure::Section section;
            QVector3D up;
            double perMm = 0; // N/mm, its own weight
            QList<QPair<double, double>> loads; // along it, N
            QList<QPair<double, QString>> hoists;
            QList<double> stations;
            double length() const { return (b - a).length(); }
        };
        QList<Member> members;
        for (int i : it.value()) {
            const Pipe &p = m_pipes[i];
            const TrussModel *model = TrussModel::find(p.truss);
            const Structure::Section section = Structure::sectionOf(model, model ? 0 : p.kgPerMeter);
            QVector3D along, across, up;
            p.frame(&along, &across, &up);
            const QVector3D middle = up * float(p.halfSection());
            if (p.isCorner()) {
                const QList<QVector3D> ends = p.legEnds3d();
                double legs = 0;
                for (const QVector3D &e : ends)
                    legs += (e - p.a3()).length();
                const TrussModel::Corner *c = model ? model->corner(p.corner, p.ways) : nullptr;
                double perMm = section.kgPerMeter / 1000 * g;
                if (c && c->weight > 0 && legs > 0)
                    perMm = c->weight * g / legs;
                else
                    load.estimated = true;
                for (const QVector3D &e : ends) {
                    Member m{p.a3() + middle, e + middle, &p, model, section, up, perMm, {}, {}, {}};
                    members.append(m);
                }
                continue;
            }
            Member m{p.a3() + middle, p.b3() + middle, &p, model, section, up, section.kgPerMeter / 1000 * g, {}, {}, {}};
            const double length = m.length();
            if (model) {
                double built = 0;
                const QList<TrussModel::Section> pieces = model->pieces(p.trueLength(), p.parts, &built);
                double kg = 0;
                bool known = !pieces.isEmpty();
                for (const TrussModel::Section &s : pieces) {
                    kg += s.weight;
                    known = known && s.weight > 0;
                }
                if (known && length > 0)
                    m.perMm = kg * g / length;
                else
                    load.estimated = true;
                // Its couplings: a kit at each joint between its lengths, half a kit at each end.
                if (model->coupling.weight > 0) {
                    const QList<double> joints = model->joints(p.trueLength(), p.parts);
                    for (int k = 1; k + 1 < joints.size(); ++k) // its ends are given half below
                        m.loads.append({joints[k], model->coupling.weight * g});
                    m.loads.append({0, model->coupling.weight * g / 2});
                    m.loads.append({length, model->coupling.weight * g / 2});
                    load.couplingKg += model->coupling.weight * std::max<qsizetype>(1, joints.size() - 1);
                }
            } else if (p.kgPerMeter <= 0) {
                load.estimated = true; // a pipe: aluminium ø 48.3 × 4 taken
            }
            load.trussKg += m.perMm * length / g;
            members.append(m);
        }
        for (const Member &m : std::as_const(members))
            if (m.pipe->isCorner())
                load.cornerKg += m.perMm * m.length() / g;
        // The fixtures on it, where they hang along their pipe.
        for (const Fixture &f : m_fixtures) {
            if (!uuids.contains(f.pipe) || !isVisible(f))
                continue;
            const GdtfType *type = m_library ? m_library->visual(f.type) : nullptr;
            const double kg = type && type->weight > 0 ? type->weight : 0;
            if (kg <= 0) {
                load.estimated = true;
                ++load.unweighed;
                continue;
            }
            const QVector3D at(float(f.pos.x()), float(f.pos.y()), float(f.z));
            Member *best = nullptr;
            double bestD = 1e18, bestT = 0;
            for (Member &m : members) {
                if (m.pipe->uuid != f.pipe)
                    continue;
                // Seen from above, unless it stands upright.
                QVector3D a = m.a, b = m.b, p = at;
                const bool upright = QVector2D(b.toVector2D() - a.toVector2D()).length() < 1;
                if (!upright) {
                    a.setZ(0);
                    b.setZ(0);
                    p.setZ(0);
                }
                double t = 0;
                const double d = distanceToSegment3d(p, a, b, &t);
                if (d < bestD) {
                    bestD = d;
                    best = &m;
                    bestT = t;
                }
            }
            if (best) {
                best->loads.append({bestT * best->length(), kg * g});
                load.fixtureKg += kg;
                ++load.fixtures;
                load.points.append({best->a + (best->b - best->a) * float(bestT), kg});
            }
        }
        // Line arrays hung from it: all their weight where their frame is picked up.
        for (const Tape &t : m_tapes) {
            if (!t.isLineArray() || !isVisible(t))
                continue;
            const QString pipe = arrayPipe(t);
            if (!uuids.contains(pipe))
                continue;
            const ArrayShape s = LineArray::shape(t);
            Member *best = nullptr;
            double bestD = 1e18, bestT = 0;
            for (Member &m : members) {
                if (m.pipe->uuid != pipe)
                    continue;
                QVector3D a = m.a, b = m.b, p = s.pickup;
                a.setZ(0);
                b.setZ(0);
                p.setZ(0);
                double tt = 0;
                if (const double d = distanceToSegment3d(p, a, b, &tt); d < bestD) {
                    bestD = d;
                    best = &m;
                    bestT = tt;
                }
            }
            if (!best)
                continue;
            best->loads.append({bestT * best->length(), s.kg * g});
            load.arrayKg += s.kg;
            ++load.arrays;
            load.points.append({best->a + (best->b - best->a) * float(bestT), s.kg});
        }
        // The hoists, on their pipe: a corner's at its node.
        for (const Hoist *h : std::as_const(hoists))
            for (Member &m : members)
                if (m.pipe->uuid == h->pipe) {
                    const double along = m.pipe->isCorner() ? 0 : std::clamp(h->at, 0.0, m.length());
                    m.hoists.append({along, h->uuid});
                    // Climbing, its body hangs on the truss where its hook is.
                    if (h->climbing && h->weight > 0) {
                        m.loads.append({along, h->weight * g});
                        load.hoistKg += h->weight;
                        ++load.climbing;
                    }
                    break;
                }
        // Where an end meets another member along it (a run butted onto
        // another's side), that member gets a station there.
        for (int i = 0; i < members.size(); ++i)
            for (const QVector3D &end : {members[i].a, members[i].b})
                for (int j = 0; j < members.size(); ++j) {
                    if (i == j)
                        continue;
                    double t = 0;
                    if (distanceToSegment3d(end, members[j].a, members[j].b, &t) < kJoined)
                        members[j].stations.append(t * members[j].length());
                }

        // Pieces that bear on each other without meeting end to end (a truss
        // laid across another, clamped to its side): tied where their middles
        // come closest, if that is within their half sections of each other.
        QList<QPair<QVector3D, QVector3D>> ties;
        // Pieces already bolted where an end of one meets the other (a corner's
        // legs and the runs on them): no tie between them.
        QSet<QPair<const Pipe *, const Pipe *>> bolted;
        for (const Member &m : std::as_const(members))
            for (const Member &o : std::as_const(members)) {
                double along = 0;
                if (m.pipe != o.pipe
                    && (distanceToSegment3d(m.a, o.a, o.b, &along) < kJoined || distanceToSegment3d(m.b, o.a, o.b, &along) < kJoined)) {
                    bolted.insert(qMakePair(m.pipe, o.pipe));
                    bolted.insert(qMakePair(o.pipe, m.pipe));
                }
            }
        for (int i = 0; i < members.size(); ++i)
            for (int j = i + 1; j < members.size(); ++j) {
                Member &m = members[i], &o = members[j];
                if (m.pipe == o.pipe)
                    continue;
                if (bolted.contains(qMakePair(m.pipe, o.pipe)))
                    continue;
                double s = 0, t = 0;
                const double apart = segmentsApart(m.a, m.b, o.a, o.b, &s, &t);
                const auto half = [](const TrussModel *t) { return t ? std::max(t->height, t->width) / 2 : 25.0; };
                if (apart > half(m.model) + half(o.model) + kJoined)
                    continue;
                // End to end, across a corner they both bolt onto: no bearing there.
                const auto inside = [](double x) { return x > 0.01 && x < 0.99; };
                if (!inside(s) && !inside(t))
                    continue;
                // Crossing: a node shared there; apart: a tie between them.
                m.stations.append(s * m.length());
                o.stations.append(t * o.length());
                if (apart >= kJoined)
                    ties.append({m.a + (m.b - m.a) * float(s), o.a + (o.b - o.a) * float(t)});
            }

        // The frame: nodes where members meet (within a joint's reach), along
        // each member at its loads and hoists and at least every half metre.
        QList<Structure::Node> nodes;
        QList<Structure::Element> elements;
        QList<const TrussModel *> elementModel;
        QHash<int, QStringList> hoistsAt;
        const auto nodeAt = [&](const QVector3D &p) {
            for (int k = 0; k < nodes.size(); ++k)
                if ((nodes[k].at - p).length() < kJoined)
                    return k;
            nodes.append(Structure::Node{p, false, 0, {}});
            return int(nodes.size() - 1);
        };
        for (Member &m : members) {
            const double length = m.length();
            if (length < 1)
                continue;
            QList<double> at = m.stations;
            at << 0 << length;
            for (const auto &l : std::as_const(m.loads))
                at << std::clamp(l.first, 0.0, length);
            for (const auto &h : std::as_const(m.hoists))
                at << h.first;
            std::sort(at.begin(), at.end());
            QList<double> stations;
            for (double s : std::as_const(at)) {
                if (!stations.isEmpty() && s - stations.last() < 1)
                    continue;
                if (!stations.isEmpty()) {
                    const double gap = s - stations.last();
                    const int steps = int(std::ceil(gap / kStep));
                    const double from = stations.last();
                    for (int k = 1; k < steps; ++k)
                        stations << from + gap * k / steps;
                }
                stations << s;
            }
            const QVector3D dir = (m.b - m.a) / float(length);
            QList<int> ids;
            for (double s : std::as_const(stations))
                ids << nodeAt(m.a + dir * float(s));
            const auto nearest = [&](double s) {
                int best = 0;
                for (int k = 1; k < stations.size(); ++k)
                    if (std::abs(stations[k] - s) < std::abs(stations[best] - s))
                        best = k;
                return ids[best];
            };
            for (const auto &l : std::as_const(m.loads))
                nodes[nearest(l.first)].load += l.second;
            for (const auto &h : std::as_const(m.hoists)) {
                const int k = nearest(h.first);
                nodes[k].support = true;
                hoistsAt[k].append(h.second);
                // Its chain, towards where it is hung from.
                if (const Hoist *hoist = this->hoist(h.second))
                    nodes[k].chain = hoist->anchor - nodes[k].at;
            }
            for (int k = 0; k + 1 < ids.size(); ++k)
                if (ids[k] != ids[k + 1]) {
                    elements.append({ids[k], ids[k + 1], m.section, m.up, m.perMm});
                    elementModel.append(m.model);
                }
        }
        // The ties: short and stiff, weightless; not truss, so out of its figures.
        const qsizetype firstTie = elements.size();
        for (const auto &tie : std::as_const(ties)) {
            const int a = nodeAt(tie.first), b = nodeAt(tie.second);
            if (a == b)
                continue;
            const QVector3D d = (tie.second - tie.first).normalized();
            QVector3D up = QVector3D::crossProduct(d, QVector3D(1, 0, 0));
            if (up.length() < 0.1f)
                up = QVector3D::crossProduct(d, QVector3D(0, 1, 0));
            Structure::Section stiff = Structure::sectionOf(nullptr);
            for (double *k : {&stiff.EA, &stiff.EIy, &stiff.EIz, &stiff.GJ, &stiff.GAy, &stiff.GAz})
                *k *= 100;
            stiff.kgPerMeter = 0;
            elements.append({a, b, stiff, up.normalized(), 0});
            elementModel.append(nullptr);
        }
        for (const Structure::Node &n : std::as_const(nodes))
            load.kg += n.load / g;
        for (const Structure::Element &e : std::as_const(elements))
            load.kg += e.load * (nodes[e.b].at - nodes[e.a].at).length() / g;

        // A piece joined to nothing that a hoist holds: said by its name, not
        // worked out (it would only swing, or seem to tip).
        QString loose;
        {
            QList<int> root(nodes.size());
            for (int k = 0; k < root.size(); ++k)
                root[k] = k;
            const auto find = [&](int k) {
                while (root[k] != k)
                    k = root[k] = root[root[k]];
                return k;
            };
            for (const Structure::Element &e : std::as_const(elements))
                root[find(e.a)] = find(e.b);
            QSet<int> held;
            for (int k = 0; k < nodes.size(); ++k)
                if (nodes[k].support)
                    held.insert(find(k));
            for (const Member &m : std::as_const(members)) {
                const int k = nodeAt(m.a);
                if (!held.contains(find(k))) {
                    loose = m.pipe->name;
                    break;
                }
            }
        }
        Structure::Result r;
        QList<Structure::Node> hung = nodes; // as it hangs still, once settled
        if (loose.isNull())
            r = hangStill(hung, elements, hoistsAt, &load.settle, &load.settlePasses);
        else
            r.problem = Structure::Problem::Floating;
        load.ok = r.ok;
        switch (r.problem) {
        case Structure::Problem::None: break;
        case Structure::Problem::Empty:
        case Structure::Problem::NoLength: load.error = tr("It has nothing to work out."); break;
        case Structure::Problem::NoHoist: load.error = tr("No hoist holds it."); break;
        case Structure::Problem::OneHoist: load.error = tr("One hoist cannot hold it level."); break;
        case Structure::Problem::Floating:
            load.error = loose.isEmpty() ? tr("Part of it hangs on no hoist.")
                                         : tr("%1 touches nothing a hoist holds: move it onto the rest, or hang a hoist on it.").arg(loose);
            break;
        case Structure::Problem::Tips: load.error = tr("It would tip over: its hoists are in a line, its load off it."); break;
        case Structure::Problem::Swings:
            load.error = tr("It would swing far from where it is drawn: its chains lean too much, or all the same way. Hang them plumb, or leaning against each other.");
            break;
        }
        for (const Hoist *h : std::as_const(hoists)) {
            HoistLoad hl;
            hl.uuid = h->uuid;
            if (r.ok)
                for (auto k = hoistsAt.cbegin(); k != hoistsAt.cend(); ++k)
                    if (k.value().contains(h->uuid)) {
                        hl.kg = r.reactions[k.key()] / g / k.value().size();
                        hl.slack = r.slack[k.key()];
                        const QVector3D d = hung[k.key()].chain.normalized();
                        hl.node = k.key();
                        hl.anchor = h->anchor;
                        hl.chain = hung[k.key()].chain.length();
                        hl.angle = qRadiansToDegrees(std::acos(std::clamp(double(d.z()), -1.0, 1.0)));
                        hl.sideKg = hl.kg * std::hypot(d.x(), d.y());
                    }
            for (auto k = hoistsAt.cbegin(); k != hoistsAt.cend(); ++k)
                if (k.value().contains(h->uuid))
                    hl.at = nodes[k.key()].at;
            if (r.ok) {
                hl.chainKg = hl.chain / 1000 * h->chainKgPerM;
                const double pull = hl.slack ? 0 : hl.kg, lean = qDegreesToRadians(hl.angle);
                hl.anchorDownKg = pull * std::cos(lean) + hl.chainKg + (h->climbing ? 0 : h->weight);
                hl.anchorSideKg = pull * std::sin(lean);
                hl.anchorKg = std::hypot(hl.anchorDownKg, hl.anchorSideKg);
            }
            load.hoists.append(hl);
        }
        if (r.ok) {
            for (int e = 0; e < firstTie; ++e) {
                const double moment = r.moment[e] / 1e6, shear = r.shear[e] / 1000;
                const TrussModel *model = elementModel[e];
                const QVector3D a = nodes[elements[e].a].at, b = nodes[elements[e].b].at;
                load.segments.append({a, b, moment, model && model->allowMoment > 0 ? moment / model->allowMoment : -1,
                                      elements[e].a, elements[e].b});
                if (moment > load.moment)
                    load.momentAt = (a + b) / 2;
                load.moment = std::max(load.moment, moment);
                load.shear = std::max(load.shear, shear);
                if (std::abs(r.axial[e]) / 1000 > std::abs(load.axial))
                    load.axial = r.axial[e] / 1000;
                if (model && model->allowMoment > 0 && moment / model->allowMoment > load.momentRatio) {
                    load.momentRatio = moment / model->allowMoment;
                    load.truss = model->label();
                    load.allowMoment = model->allowMoment;
                    load.allowShear = model->allowShear;
                    load.momentAt = (a + b) / 2;
                }
                if (model && model->allowShear > 0)
                    load.shearRatio = std::max(load.shearRatio, shear / model->allowShear);
            }
            for (const QVector3D &d : r.displacement)
                load.sag = std::max(load.sag, double(-d.z()));
            // Its nodes, for the drawing of it moved and bent.
            load.elements = int(firstTie);
            for (int k = 0; k < nodes.size(); ++k) {
                load.drawnNodes.append(nodes[k].at);
                load.hungNodes.append(hung[k].at);
                load.bend.append(r.displacement.value(k));
            }
            for (PointLoad &p : load.points) {
                double best = 1e18;
                for (int k = 0; k < nodes.size(); ++k)
                    if (const double d = (nodes[k].at - p.at).lengthSquared(); d < best) {
                        best = d;
                        p.node = k;
                    }
            }
        }
        m_loads.append(load);
    }
    return m_loads;
}

QVariantList Plan::loadsInfo() const {
    QVariantList out;
    for (const StructureLoad &s : structureLoads()) {
        QVariantList hoists;
        for (const HoistLoad &h : s.hoists) {
            const Hoist *hoist = this->hoist(h.uuid);
            hoists.append(QVariantMap{{QStringLiteral("uuid"), h.uuid},
                                      {QStringLiteral("name"), hoist ? hoist->name : QString()},
                                      {QStringLiteral("kg"), h.kg},
                                      {QStringLiteral("capacity"), hoist ? hoist->capacity : 0},
                                      {QStringLiteral("slack"), h.slack}});
        }
        out.append(QVariantMap{{QStringLiteral("name"), s.name},
                               {QStringLiteral("pipes"), s.pipes},
                               {QStringLiteral("ok"), s.ok},
                               {QStringLiteral("error"), s.error},
                               {QStringLiteral("kg"), s.kg},
                               {QStringLiteral("estimated"), s.estimated},
                               {QStringLiteral("hoists"), hoists},
                               {QStringLiteral("moment"), s.moment},
                               {QStringLiteral("momentRatio"), s.momentRatio},
                               {QStringLiteral("shear"), s.shear},
                               {QStringLiteral("shearRatio"), s.shearRatio},
                               {QStringLiteral("sag"), s.sag},
                               {QStringLiteral("settle"), s.settle},
                               {QStringLiteral("truss"), s.truss}});
    }
    return out;
}

namespace {
// The turn and move, as a whole, that best takes `from` onto `to`: about
// from's centre, worked out a small turn at a time.
void rigidFit(const QList<QVector3D> &from, const QList<QVector3D> &to, QVector3D *centre, QQuaternion *turn, QVector3D *move) {
    QVector3D c, d;
    for (int i = 0; i < from.size(); ++i)
        c += from[i], d += to[i];
    c /= float(from.size());
    d /= float(from.size());
    QQuaternion q;
    for (int pass = 0; pass < 60; ++pass) {
        double J[3][3] = {}, m[3] = {};
        for (int i = 0; i < from.size(); ++i) {
            const QVector3D p = q.rotatedVector(from[i] - c), u = (to[i] - d) - p;
            const QVector3D x = QVector3D::crossProduct(p, u);
            const double pv[3] = {p.x(), p.y(), p.z()}, pp = QVector3D::dotProduct(p, p);
            m[0] += x.x(), m[1] += x.y(), m[2] += x.z();
            for (int a = 0; a < 3; ++a)
                for (int b = 0; b < 3; ++b)
                    J[a][b] += (a == b ? pp : 0) - pv[a] * pv[b];
        }
        // Damped: a straight run has no turn about its own axis to find, and
        // must not be given one; the passes make up for the damping elsewhere.
        const double trace = J[0][0] + J[1][1] + J[2][2];
        for (int a = 0; a < 3; ++a)
            J[a][a] += 1e-3 * trace + 1e-9;
        const double det = J[0][0] * (J[1][1] * J[2][2] - J[1][2] * J[2][1]) - J[0][1] * (J[1][0] * J[2][2] - J[1][2] * J[2][0])
                           + J[0][2] * (J[1][0] * J[2][1] - J[1][1] * J[2][0]);
        if (std::abs(det) <= 0)
            break;
        const double inv[3][3] = {
            {(J[1][1] * J[2][2] - J[1][2] * J[2][1]) / det, (J[0][2] * J[2][1] - J[0][1] * J[2][2]) / det, (J[0][1] * J[1][2] - J[0][2] * J[1][1]) / det},
            {(J[1][2] * J[2][0] - J[1][0] * J[2][2]) / det, (J[0][0] * J[2][2] - J[0][2] * J[2][0]) / det, (J[0][2] * J[1][0] - J[0][0] * J[1][2]) / det},
            {(J[1][0] * J[2][1] - J[1][1] * J[2][0]) / det, (J[0][1] * J[2][0] - J[0][0] * J[2][1]) / det, (J[0][0] * J[1][1] - J[0][1] * J[1][0]) / det}};
        const QVector3D w(float(inv[0][0] * m[0] + inv[0][1] * m[1] + inv[0][2] * m[2]),
                          float(inv[1][0] * m[0] + inv[1][1] * m[1] + inv[1][2] * m[2]),
                          float(inv[2][0] * m[0] + inv[2][1] * m[1] + inv[2][2] * m[2]));
        const float angle = std::min(w.length(), 0.05f);
        if (angle < 1e-8f)
            break;
        q = (QQuaternion::fromAxisAndAngle(w.normalized(), qRadiansToDegrees(angle)) * q).normalized();
    }
    *centre = c;
    *turn = q;
    *move = d - c;
}
} // namespace

namespace {
// The structures picked: by a pipe of theirs or a hoist on one, by their head.
QSet<int> pickedStructures(const QStringList &selection, const QList<Pipe> &pipes, const QList<Hoist> &hoists,
                           const QHash<QString, int> &heads) {
    QSet<int> picked;
    for (const Pipe &p : pipes)
        if (selection.contains(p.uuid))
            picked.insert(heads.value(p.uuid, -1));
    for (const Hoist &h : hoists)
        if (selection.contains(h.uuid))
            picked.insert(heads.value(h.pipe, -1));
    picked.remove(-1);
    return picked;
}
} // namespace

bool Plan::letHang() {
    const QSet<int> picked = pickedStructures(m_selection, m_pipes, m_hoists, structureHeads());
    checkpoint();
    if (!moveToHangStill(m_selection.isEmpty() ? nullptr : &picked)) {
        m_undo.removeLast();
        return false;
    }
    commit();
    return true;
}

void Plan::setHangs(bool on) {
    const QHash<QString, int> heads = structureHeads();
    const QSet<int> picked = pickedStructures(m_selection, m_pipes, m_hoists, heads);
    if (picked.isEmpty())
        return;
    bool any = false;
    for (const Pipe &p : std::as_const(m_pipes))
        any |= picked.contains(heads.value(p.uuid, -1)) && p.hangs != on;
    if (!any)
        return;
    checkpoint();
    for (Pipe &p : m_pipes)
        if (picked.contains(heads.value(p.uuid, -1)))
            p.hangs = on;
    commit(); // and there it goes, when on
}

bool Plan::moveToHangStill(const QSet<int> *picked) {
    const QHash<QString, int> heads = structureHeads();
    bool any = false;
    // A few times over: once moved, its chains lean less, and it settles nearer.
    for (int pass = 0; pass < 6; ++pass) {
        bool moved = false;
        const QList<StructureLoad> loads = structureLoads();
        for (const StructureLoad &s : loads) {
            if (s.pipes.isEmpty() || s.settle < 1 || s.drawnNodes.size() != s.hungNodes.size() || s.drawnNodes.size() < 2)
                continue;
            if (picked && !picked->contains(heads.value(s.pipes.first(), -1)))
                continue;
            QVector3D c, t;
            QQuaternion q;
            rigidFit(s.drawnNodes, s.hungNodes, &c, &q, &t);
            const auto map = [&](const QVector3D &p) { return c + t + q.rotatedVector(p - c); };
            const QSet<QString> members(s.pipes.cbegin(), s.pipes.cend());
            for (Pipe &p : m_pipes) {
                if (!members.contains(p.uuid))
                    continue;
                const QVector3D a = map(p.a3()), b = map(p.b3());
                p.a = QPointF(a.x(), a.y());
                p.b = QPointF(b.x(), b.y());
                p.height = a.z();
                p.rise = b.z() - a.z();
            }
            for (Fixture &f : m_fixtures) {
                if (!members.contains(f.pipe))
                    continue;
                const QVector3D at = map(QVector3D(float(f.pos.x()), float(f.pos.y()), float(f.z)));
                f.pos = QPointF(at.x(), at.y());
                f.z = at.z();
                if (!f.fixedAim)
                    f.setOrientation(q * f.orientation());
                if (const Pipe *on = pipe(f.pipe))
                    rehang(f, *on);
            }
            moved = any = true;
        }
        if (!moved)
            break;
        ++m_content; // worked out again from where it is now
    }
    return any;
}
