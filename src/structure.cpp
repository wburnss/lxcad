#include "structure.h"

#include "truss.h"

#include <QtMath>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace Structure {

namespace {
// A hoist's chain sideways: a pendulum's pull back, about its load over
// its length (some 1500 N on 3 m of chain), N/mm.
constexpr double kPendulum = 0.5;

double tubeArea(double d, double wall) {
    const double inner = std::max(0.0, d - 2 * wall);
    return M_PI / 4 * (d * d - inner * inner);
}

double tubeInertia(double d, double wall) {
    const double inner = std::max(0.0, d - 2 * wall);
    return M_PI / 64 * (std::pow(d, 4) - std::pow(inner, 4));
}

// A chord's wall: 3 mm for the 48-51 mm tubes trusses are made of, 2 for
// the small ones, 4 for the heavy (ø 60 and up). Makers seldom print it.
double chordWall(double d) {
    return d >= 58 ? 4 : d >= 40 ? 3 : 2;
}

} // namespace

Section sectionOf(const TrussModel *model) {
    Section s;
    const double E = kAluminiumE, G = kAluminiumG;
    if (!model || model->shape == TrussModel::Tube) {
        const double d = model ? model->chord : 48.3, wall = model ? chordWall(d) : 4;
        const double A = tubeArea(d, wall), I = tubeInertia(d, wall);
        s.EA = E * A;
        s.EIy = s.EIz = E * I;
        s.GJ = G * 2 * I;
        s.GAy = s.GAz = G * A / 2; // a round tube's shear area, about half
        s.kgPerMeter = A * 1000 * kAluminiumDensity;
        return s;
    }
    const QList<QPair<double, double>> chords = model->chords();
    const double d = model->chord, wall = chordWall(d);
    const double A = tubeArea(d, wall), I = tubeInertia(d, wall);
    // About the section's centre: the chords' areas at their distances.
    double cy = 0, cz = 0;
    for (const auto &[y, z] : chords) {
        cy += y;
        cz += z;
    }
    cy /= chords.size();
    cz /= chords.size();
    double Iy = 0, Iz = 0; // Iy: bending up and down (about y), Iz: sideways
    for (const auto &[y, z] : chords) {
        Iy += A * (z - cz) * (z - cz) + I;
        Iz += A * (y - cy) * (y - cy) + I;
    }
    s.EA = E * A * chords.size();
    s.EIy = E * Iy;
    s.EIz = E * Iz;
    // Each face's lacing, one diagonal a pitch: its shear stiffness
    // E·Ad·sin²α·cos α (α the diagonal's angle to the chords).
    const double brace = model->braceDiameter();
    const double Ad = tubeArea(brace, brace >= 25 ? 3 : 2);
    const double pitch = model->lacingPitch();
    QList<QPair<double, double>> ring = chords;
    if (ring.size() == 4) // round the section: bottom left, bottom right, top right, top left
        ring = {chords[0], chords[1], chords[3], chords[2]};
    const int faces = ring.size() == 2 ? 1 : int(ring.size());
    double sumH2overS = 0, area = 0;
    for (int i = 0; i < faces; ++i) {
        const auto &p = ring[i], &q = ring[(i + 1) % ring.size()];
        const double dy = q.first - p.first, dz = q.second - p.second, h = std::hypot(dy, dz);
        if (h <= 0)
            continue;
        const double alpha = std::atan2(h, pitch);
        const double S = E * Ad * std::pow(std::sin(alpha), 2) * std::cos(alpha);
        s.GAy += S * (dy / h) * (dy / h);
        s.GAz += S * (dz / h) * (dz / h);
        sumH2overS += h * h / S;
        area += p.first * q.second - q.first * p.second;
    }
    area = std::abs(area) / 2;
    // Closed: its faces in shear round it (Bredt); a ladder twists on its tubes.
    s.GJ = G * 2 * I * chords.size() + (faces >= 3 && sumH2overS > 0 ? 4 * area * area / sumH2overS : 0);
    // A face without lacing in that direction still shears on its chords bending.
    s.GAy = std::max(s.GAy, G * A * 0.05);
    s.GAz = std::max(s.GAz, G * A * 0.05);
    // Its weight: from its lengths when published, else from its tubes.
    double kg = 0, mm = 0;
    for (const TrussModel::Section &piece : model->sections)
        if (piece.weight > 0 && piece.length >= 1000) {
            kg += piece.weight;
            mm += piece.length;
        }
    s.kgPerMeter = mm > 0 ? kg / mm * 1000 : A * chords.size() * 1000 * kAluminiumDensity * 1.6;
    return s;
}

namespace {

using Matrix12 = std::array<std::array<double, 12>, 12>;

// In its own axes: x along, y across, z up; at each end u v w, then turns about x y z.
Matrix12 localStiffness(const Section &s, double L) {
    Matrix12 k{};
    const double ax = s.EA / L, tor = s.GJ / L;
    k[0][0] = k[6][6] = ax;
    k[0][6] = k[6][0] = -ax;
    k[3][3] = k[9][9] = tor;
    k[3][9] = k[9][3] = -tor;
    // Bending in x-y (v, θz), with shear.
    {
        const double phi = 12 * s.EIz / (s.GAy * L * L), c = s.EIz / ((1 + phi) * L * L * L);
        const int v1 = 1, r1 = 5, v2 = 7, r2 = 11;
        k[v1][v1] = k[v2][v2] = 12 * c;
        k[v1][v2] = k[v2][v1] = -12 * c;
        k[v1][r1] = k[r1][v1] = k[v1][r2] = k[r2][v1] = 6 * c * L;
        k[v2][r1] = k[r1][v2] = k[v2][r2] = k[r2][v2] = -6 * c * L;
        k[r1][r1] = k[r2][r2] = (4 + phi) * c * L * L;
        k[r1][r2] = k[r2][r1] = (2 - phi) * c * L * L;
    }
    // Bending in x-z (w, θy): the same with the turns' signs the other way.
    {
        const double phi = 12 * s.EIy / (s.GAz * L * L), c = s.EIy / ((1 + phi) * L * L * L);
        const int w1 = 2, r1 = 4, w2 = 8, r2 = 10;
        k[w1][w1] = k[w2][w2] = 12 * c;
        k[w1][w2] = k[w2][w1] = -12 * c;
        k[w1][r1] = k[r1][w1] = k[w1][r2] = k[r2][w1] = -6 * c * L;
        k[w2][r1] = k[r1][w2] = k[w2][r2] = k[r2][w2] = 6 * c * L;
        k[r1][r1] = k[r2][r2] = (4 + phi) * c * L * L;
        k[r1][r2] = k[r2][r1] = (2 - phi) * c * L * L;
    }
    return k;
}

struct Axes {
    QVector3D x, y, z;
};

Axes axesOf(const QVector3D &a, const QVector3D &b, const QVector3D &upHint) {
    Axes r;
    r.x = (b - a).normalized();
    QVector3D z = upHint - r.x * QVector3D::dotProduct(upHint, r.x);
    if (z.lengthSquared() < 1e-8) {
        // Upright: any square direction.
        const QVector3D other = std::abs(r.x.x()) < 0.9f ? QVector3D(1, 0, 0) : QVector3D(0, 1, 0);
        z = other - r.x * QVector3D::dotProduct(other, r.x);
    }
    r.z = z.normalized();
    r.y = QVector3D::crossProduct(r.z, r.x);
    return r;
}

// From world to the element's axes, a 3-vector at a time.
std::array<double, 12> toLocal(const Axes &ax, const std::array<double, 12> &g) {
    std::array<double, 12> l{};
    for (int block = 0; block < 4; ++block) {
        const double gx = g[block * 3], gy = g[block * 3 + 1], gz = g[block * 3 + 2];
        l[block * 3] = ax.x.x() * gx + ax.x.y() * gy + ax.x.z() * gz;
        l[block * 3 + 1] = ax.y.x() * gx + ax.y.y() * gy + ax.y.z() * gz;
        l[block * 3 + 2] = ax.z.x() * gx + ax.z.y() * gy + ax.z.z() * gz;
    }
    return l;
}

// Rows: local, columns: world.
std::array<std::array<double, 3>, 3> rotation(const Axes &ax) {
    return {{{ax.x.x(), ax.x.y(), ax.x.z()}, {ax.y.x(), ax.y.y(), ax.y.z()}, {ax.z.x(), ax.z.y(), ax.z.z()}}};
}

// Its uniform load as forces and moments at its ends, in its own axes.
std::array<double, 12> fixedEnd(const Axes &ax, double load, double L) {
    const QVector3D w = QVector3D(0, 0, float(-load));
    const double wx = QVector3D::dotProduct(w, ax.x), wy = QVector3D::dotProduct(w, ax.y), wz = QVector3D::dotProduct(w, ax.z);
    std::array<double, 12> f{};
    f[0] = f[6] = wx * L / 2;
    f[1] = f[7] = wy * L / 2;
    f[2] = f[8] = wz * L / 2;
    f[5] = wy * L * L / 12;
    f[11] = -wy * L * L / 12;
    f[4] = -wz * L * L / 12;
    f[10] = wz * L * L / 12;
    return f;
}

// Cholesky in place on a dense symmetric matrix; false when not positive.
bool cholesky(std::vector<double> &a, int n) {
    for (int j = 0; j < n; ++j) {
        double d = a[size_t(j) * n + j];
        for (int k = 0; k < j; ++k)
            d -= a[size_t(j) * n + k] * a[size_t(j) * n + k];
        if (!(d > 0))
            return false;
        d = std::sqrt(d);
        a[size_t(j) * n + j] = d;
        for (int i = j + 1; i < n; ++i) {
            double s = a[size_t(i) * n + j];
            const double *ri = &a[size_t(i) * n], *rj = &a[size_t(j) * n];
            for (int k = 0; k < j; ++k)
                s -= ri[k] * rj[k];
            a[size_t(i) * n + j] = s / d;
        }
    }
    return true;
}

void choleskySolve(const std::vector<double> &l, int n, std::vector<double> &b) {
    for (int i = 0; i < n; ++i) {
        double s = b[i];
        for (int k = 0; k < i; ++k)
            s -= l[size_t(i) * n + k] * b[k];
        b[i] = s / l[size_t(i) * n + i];
    }
    for (int i = n - 1; i >= 0; --i) {
        double s = b[i];
        for (int k = i + 1; k < n; ++k)
            s -= l[size_t(k) * n + i] * b[k];
        b[i] = s / l[size_t(i) * n + i];
    }
}

} // namespace

Result solve(const QList<Node> &nodes, const QList<Element> &elements) {
    Result result;
    const int n = int(nodes.size());
    const int dofs = 6 * n;
    if (n == 0 || elements.isEmpty()) {
        result.problem = Problem::Empty;
        return result;
    }
    // The whole frame's stiffness and loads, in world axes.
    std::vector<double> K(size_t(dofs) * dofs, 0.0), F(dofs, 0.0);
    struct Local {
        Axes axes;
        Matrix12 k;
        std::array<double, 12> fixed;
        double L;
    };
    std::vector<Local> locals;
    locals.reserve(elements.size());
    for (const Element &e : elements) {
        const QVector3D a = nodes[e.a].at, b = nodes[e.b].at;
        const double L = (b - a).length();
        if (L < 1e-3) {
            result.problem = Problem::NoLength;
            return result;
        }
        Local loc{axesOf(a, b, e.up), localStiffness(e.section, L), {}, L};
        loc.fixed = fixedEnd(loc.axes, e.load, L);
        const auto R = rotation(loc.axes);
        // k_world = Tᵀ k T, T block-diagonal of R.
        Matrix12 kg{};
        for (int i = 0; i < 12; ++i)
            for (int j = 0; j < 12; ++j) {
                double s = 0;
                const int bi = i / 3, ri = i % 3, bj = j / 3, rj = j % 3;
                for (int p = 0; p < 3; ++p)
                    for (int q = 0; q < 3; ++q)
                        s += R[p][ri] * loc.k[bi * 3 + p][bj * 3 + q] * R[q][rj];
                kg[i][j] = s;
            }
        const int map[2] = {e.a, e.b};
        for (int i = 0; i < 12; ++i)
            for (int j = 0; j < 12; ++j)
                K[size_t(map[i / 6] * 6 + i % 6) * dofs + map[j / 6] * 6 + j % 6] += kg[i][j];
        // Its load at its ends, back in world axes.
        for (int block = 0; block < 4; ++block)
            for (int c = 0; c < 3; ++c) {
                double s = 0;
                for (int p = 0; p < 3; ++p)
                    s += R[p][c] * loc.fixed[block * 3 + p];
                F[size_t(map[block / 2] * 6 + (block % 2) * 3 + c)] += s;
            }
        locals.push_back(loc);
    }
    for (int i = 0; i < n; ++i)
        F[size_t(i) * 6 + 2] -= nodes[i].load;
    // A whisker of stiffness against turning at every node: a run hung on
    // its own axis would otherwise spin freely, with nothing to turn it.
    double biggest = 0;
    for (int i = 0; i < dofs; ++i)
        biggest = std::max(biggest, K[size_t(i) * dofs + i]);
    for (int i = 0; i < n; ++i)
        for (int r = 3; r < 6; ++r)
            K[size_t(i * 6 + r) * dofs + i * 6 + r] += biggest * 1e-9;

    QList<bool> holding;
    for (const Node &node : nodes)
        holding.append(node.support);
    result.slack = QList<bool>(n, false);
    std::vector<double> u;
    for (int round = 0; round <= n; ++round) {
        // A hoist holds its point up and lets it turn. Sideways its chain only
        // hangs: it gives way as a pendulum does, with a spring too soft to
        // push or pull the frame along (no thrust where the frame slopes).
        std::vector<int> freeDofs, index(dofs, -1);
        int supports = 0;
        for (int i = 0; i < n; ++i) {
            supports += holding[i] ? 1 : 0;
            for (int r = 0; r < 6; ++r)
                if (!(holding[i] && r == 2)) {
                    index[i * 6 + r] = int(freeDofs.size());
                    freeDofs.push_back(i * 6 + r);
                }
        }
        if (supports == 0) {
            result.problem = Problem::NoHoist;
            return result;
        }
        if (supports == 1) {
            result.problem = Problem::OneHoist;
            return result;
        }
        const int m = int(freeDofs.size());
        std::vector<double> A(size_t(m) * m), b(m);
        for (int i = 0; i < m; ++i) {
            b[i] = F[freeDofs[i]];
            for (int j = 0; j <= i; ++j)
                A[size_t(i) * m + j] = K[size_t(freeDofs[i]) * dofs + freeDofs[j]];
            const int node = freeDofs[i] / 6, r = freeDofs[i] % 6;
            if (holding[node] && r < 2)
                A[size_t(i) * m + i] += kPendulum;
        }
        if (!cholesky(A, m)) {
            result.problem = supports == 1 ? Problem::OneHoist : Problem::Floating;
            return result;
        }
        choleskySolve(A, m, b);
        u.assign(dofs, 0.0);
        for (int i = 0; i < m; ++i)
            u[freeDofs[i]] = b[i];
        // What each hoist holds: the frame's push on it.
        result.reactions = QList<double>(n, 0.0);
        int worst = -1;
        for (int i = 0; i < n; ++i) {
            if (!holding[i])
                continue;
            const size_t row = size_t(i * 6 + 2) * dofs;
            double s = -F[i * 6 + 2];
            for (int j = 0; j < dofs; ++j)
                s += K[row + j] * u[j];
            result.reactions[i] = s;
            if (s < -1 && (worst < 0 || s < result.reactions[worst]))
                worst = i;
        }
        // Held only by the whisker: it would tip over (its hoists in a line, its load off it).
        double moved = 0;
        for (int i = 0; i < n; ++i)
            moved = std::max(moved, std::abs(u[size_t(i) * 6 + 2]));
        if (moved > 5000) {
            result.problem = Problem::Tips;
            return result;
        }
        if (worst < 0)
            break;
        // A chain cannot push: that hoist goes slack, and the rest take it all.
        holding[worst] = false;
        result.slack[worst] = true;
    }
    result.displacement.clear();
    for (int i = 0; i < n; ++i)
        result.displacement.append(QVector3D(float(u[i * 6]), float(u[i * 6 + 1]), float(u[i * 6 + 2])));
    // Each element's forces from its ends' movements, less its own load.
    for (size_t e = 0; e < locals.size(); ++e) {
        const Local &loc = locals[e];
        std::array<double, 12> g{};
        const int map[2] = {elements[int(e)].a, elements[int(e)].b};
        for (int i = 0; i < 12; ++i)
            g[i] = u[size_t(map[i / 6] * 6 + i % 6)];
        const std::array<double, 12> ul = toLocal(loc.axes, g);
        std::array<double, 12> f{};
        for (int i = 0; i < 12; ++i) {
            double s = -loc.fixed[i];
            for (int j = 0; j < 12; ++j)
                s += loc.k[i][j] * ul[j];
            f[i] = s;
        }
        const double m1 = std::hypot(f[4], f[5]), m2 = std::hypot(f[10], f[11]);
        // Between its ends: the mean of theirs and its own load's sag, an upper bound.
        const double mid = std::hypot((f[10] - f[4]) / 2, (f[11] - f[5]) / 2) + std::abs(elements[int(e)].load) * loc.L * loc.L / 8;
        result.moment.append(std::max({m1, m2, mid}));
        result.shear.append(std::max(std::hypot(f[1], f[2]), std::hypot(f[7], f[8])));
    }
    result.ok = true;
    return result;
}

} // namespace Structure
