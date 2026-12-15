// The plan from above with its tilted structures laid level, as they are
// put together on the ground before they go up.
#include "plan.h"

#include <QJsonDocument>
#include <QtMath>

QList<Plan::Leveling> Plan::levelings() const {
    QList<Leveling> out;
    const QHash<QString, int> heads = structureHeads();
    QMap<int, QList<int>> structures;
    for (int i = 0; i < m_pipes.size(); ++i)
        if (!m_pipes[i].isStand())
            structures[heads.value(m_pipes[i].uuid, i)].append(i);
    for (const QList<int> &members : std::as_const(structures)) {
        // Its way up: its runs' up, longer ones counting more; towers and
        // legs standing up say nothing of it.
        QVector3D up, centre;
        for (int i : members) {
            const Pipe &p = m_pipes[i];
            QVector3D along, across, u;
            p.frame(&along, &across, &u);
            centre += (p.a3() + p.b3()) / 2 + QVector3D(0, 0, float(p.halfSection()));
            if (p.isCorner() || std::abs(along.z()) > 0.9f)
                continue;
            up += (u.z() < 0 ? -u : u) * float(std::max(1.0, p.trueLength()));
        }
        if (up.length() < 1e-3f)
            continue;
        up.normalize();
        if (up.z() > std::cos(qDegreesToRadians(0.5)))
            continue; // level already
        Leveling l;
        for (int i : members)
            l.pipes.insert(m_pipes[i].uuid);
        l.turn = QQuaternion::rotationTo(up, QVector3D(0, 0, 1));
        l.about = centre / float(members.size());
        out.append(l);
    }
    return out;
}

void Plan::level(const Leveling &l) {
    const auto turned = [&](const QVector3D &p) { return l.about + l.turn.rotatedVector(p - l.about); };
    // As a turn in a view turns them (applyTurn): about the middle of each section.
    for (Pipe &p : m_pipes) {
        if (!l.pipes.contains(p.uuid))
            continue;
        QVector3D along, across, up;
        p.frame(&along, &across, &up);
        const float mid = float(p.halfSection());
        const QVector3D from = turned(p.a3() + QVector3D(0, 0, mid)), to = turned(p.b3() + QVector3D(0, 0, mid));
        p.a = QPointF(from.x(), from.y());
        p.b = QPointF(to.x(), to.y());
        p.height = from.z() - mid;
        p.rise = to.z() - from.z();
        if (std::abs(p.rise) < 1e-3)
            p.rise = 0;
        p.setAcross(l.turn.rotatedVector(across));
    }
    for (Fixture &f : m_fixtures) {
        if (f.pipe.isEmpty() || !l.pipes.contains(f.pipe))
            continue;
        const QVector3D at = turned(QVector3D(float(f.pos.x()), float(f.pos.y()), float(f.z)));
        f.pos = QPointF(at.x(), at.y());
        f.z = at.z();
        if (!f.fixedAim)
            f.setOrientation(l.turn * f.orientation());
    }
    // Their chains plumb: where they are hung from has no place on the ground.
    for (Hoist &h : m_hoists)
        if (l.pipes.contains(h.pipe))
            h.anchor = plumbAnchor(h, std::max(double(h.anchor.z()), double(hoistPoint(h).z()) + 1000));
}

const Plan &Plan::laidFlat() const {
    // Again at each change, a drag's steps included.
    if (m_flatFor != m_revision) {
        m_flatFor = m_revision;
        m_levelings = levelings();
        if (!m_levelings.isEmpty()) {
            // One copy kept, its fixtures' drawings with it, loaded again each change.
            if (!m_flat) {
                m_flat = std::make_unique<Plan>(m_library);
                m_flat->m_isLaidFlat = true;
            }
            m_flat->fromJson(toJson());
            for (Leveling &l : m_levelings) {
                m_flat->level(l);
                QRectF covers;
                for (const Pipe &p : std::as_const(m_flat->m_pipes))
                    if (l.pipes.contains(p.uuid))
                        covers = covers.united(QRectF(p.a, p.b).normalized().adjusted(-1, -1, 1, 1));
                l.flat = covers.adjusted(-1500, -1500, 1500, 1500);
            }
            // Its loads as worked out here, hung as it really is.
            m_flat->m_loads = structureLoads();
            m_flat->m_loadsFor = m_flat->m_content;
        }
    }
    if (m_levelings.isEmpty() || !m_flat)
        return *this;
    m_flat->m_selection = m_selection;
    return *m_flat;
}

bool Plan::hasTilted() const {
    laidFlat();
    return !m_levelings.isEmpty();
}

QPointF Plan::unflatten(double x, double y) const {
    laidFlat();
    const Leveling *best = nullptr;
    double nearest = 1e18;
    for (const Leveling &l : std::as_const(m_levelings)) {
        if (!l.flat.contains(x, y))
            continue;
        const double d = QLineF(l.flat.center(), QPointF(x, y)).length();
        if (d < nearest) {
            nearest = d;
            best = &l;
        }
    }
    if (!best)
        return QPointF(x, y);
    // On its level plane, turned back up as it hangs.
    const QVector3D flat(float(x), float(y), best->about.z());
    const QVector3D real = best->about + best->turn.conjugated().rotatedVector(flat - best->about);
    return QPointF(real.x(), real.y());
}

QString Plan::flatItemAt(double x, double y, double tolerance) const {
    return laidFlat().itemAt(x, y, tolerance);
}

void Plan::selectInFlat(double x1, double y1, double x2, double y2, bool additive) {
    const Plan &flat = laidFlat();
    if (&flat == this) {
        selectIn(x1, y1, x2, y2, additive);
        return;
    }
    Plan &copy = const_cast<Plan &>(flat);
    copy.selectIn(x1, y1, x2, y2, additive);
    if (copy.m_selection == m_selection)
        return;
    m_selection = copy.m_selection;
    emit selectionChanged();
    updateSelectionInfo();
    ++m_revision;
    emit changed();
}
