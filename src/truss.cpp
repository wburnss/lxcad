#include "truss.h"

#include <QHash>
#include <QVector>
#include <algorithm>
#include <climits>
#include <cmath>

namespace {

QList<TrussModel::Section> lengths(std::initializer_list<double> metres, std::initializer_list<double> kg) {
    QList<TrussModel::Section> out;
    auto w = kg.begin();
    for (double m : metres)
        out.append({m * 1000, w != kg.end() ? *w++ : 0});
    return out;
}

TrussModel asd(const char *id, const char *series, TrussModel::Shape shape, double width, double height, double chord,
               QList<TrussModel::Section> lengths) {
    TrussModel t;
    t.id = QString::fromLatin1(id);
    t.maker = QStringLiteral("ASD");
    t.series = QString::fromLatin1(series);
    t.shape = shape;
    t.width = width;
    t.height = height;
    t.chord = chord;
    t.sections = std::move(lengths);
    return t;
}

} // namespace

// Lengths and weights from ASD's data sheets (alusd.com, "poutres livrées sans
// kit"). The section is in each series' name; the tube is ø 50 where the
// sheets say so, a smaller one is assumed for the 150 and 250 series.
const QList<TrussModel> &TrussModel::catalogue() {
    using S = TrussModel;
    static const QList<TrussModel> list = {
        asd("asd-ex50", "EX 50", S::Tube, 50, 50, 50,
            lengths({0.25, 0.29, 0.45, 0.5, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {0.53, 0.56, 0.695, 0.7, 1.15, 1.56, 2, 2.4, 2.8, 3.2, 3.6})),
        asd("asd-fx50", "FX 50", S::Tube, 50, 50, 50,
            lengths({0.25, 0.29, 0.45, 0.5, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {0.59, 0.65, 0.85, 0.9, 1.5, 2.19, 2.7, 3.3, 3.9, 4.5, 5.1})),
        asd("asd-sd150", "SD 150", S::Triangle, 150, 130, 30,
            lengths({0.25, 0.35, 0.5, 0.7, 1, 1.5, 2, 2.5, 3}, {0.7, 0.8, 0.95, 1.1, 1.5, 2.15, 2.8, 3.45, 4})),
        asd("asd-sc150", "SC 150", S::Square, 150, 150, 30,
            lengths({0.25, 0.35, 0.5, 0.7, 1, 1.5, 2, 2.5, 3}, {0.7, 0.8, 0.95, 1.1, 2.4, 2.15, 2.8, 3.45, 4})),
        asd("asd-sd250", "SD 250", S::Triangle, 250, 217, 35,
            lengths({0.25, 0.29, 0.5, 0.71, 0.74, 1, 1.5, 2, 2.5, 3},
                     {1.75, 1.75, 2.1, 2.25, 2.25, 2.5, 5.15, 6.65, 8.25, 10.5})),
        asd("asd-sc250", "SC 250", S::Square, 250, 250, 35,
            lengths({0.25, 0.29, 0.5, 0.71, 0.74, 1, 1.5, 2, 2.5, 3},
                     {1.75, 1.75, 2.1, 2.25, 2.25, 2.5, 5.15, 6.65, 8.25, 10.5})),
        asd("asd-ex290", "EX 290", S::Ladder, 290, 50, 50,
            lengths({0.25, 0.29, 0.5, 0.71, 0.74, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {1.3, 1.3, 1.5, 2, 2, 2.3, 3.4, 4.5, 5.6, 6.3, 7.5, 8.4})),
        asd("asd-sx290", "SX 290", S::Triangle, 290, 251, 50,
            lengths({0.25, 0.29, 0.5, 0.71, 0.742, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {2, 2, 2.7, 3.45, 3.5, 4.3, 5.9, 7.45, 9.1, 10.5, 13, 14.5})),
        asd("asd-sx290fc", "SX 290 FC", S::Triangle, 290, 251, 50,
            lengths({0.25, 0.29, 0.5, 0.71, 0.742, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {2.5, 2.5, 2.9, 5, 5, 5.5, 7.9, 10.5, 13.3, 16, 18.5, 22})),
        asd("asd-sz290", "SZ 290", S::Square, 290, 290, 50,
            lengths({0.25, 0.29, 0.5, 0.71, 0.74, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {2.7, 2.7, 3.6, 4, 4.3, 5.7, 8, 10, 12, 18.5, 19, 19.8})),
        asd("asd-sz290fc", "SZ 290 FC", S::Square, 290, 290, 50,
            lengths({0.145, 0.25, 0.29, 0.5, 0.645, 0.71, 0.74, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {3, 3, 3, 4.1, 6, 6, 6, 7.1, 10, 13, 16, 20, 22, 25})),
        asd("asd-sc300", "SC 300", S::Square, 300, 300, 50,
            lengths({0.145, 0.25, 0.29, 0.5, 0.645, 0.71, 0.74, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {3, 3, 3, 4.1, 6, 6, 6, 7.1, 10, 13, 16, 20, 22, 25})),
        asd("asd-sx390", "SX 390", S::Triangle, 390, 338, 50,
            lengths({0.25, 0.29, 0.5, 0.6, 0.81, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {4, 4, 5.6, 5.9, 6.3, 7, 9, 11, 13.5, 16, 19, 21.5})),
        asd("asd-sc390", "SC 390", S::Square, 390, 390, 50,
            lengths({0.25, 0.29, 0.5, 0.6, 0.81, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {4.3, 4.3, 5, 8, 8.5, 9, 12, 15, 18, 21, 24, 27})),
        asd("asd-sr5030", "SR 5030", S::Rectangle, 500, 300, 50,
            lengths({0.29, 0.5, 0.71, 1, 1.5, 2, 2.5, 3, 3.5, 4}, {2.6, 4.5, 7, 8, 13, 17, 21.5, 25.5, 30, 39})),
        asd("asd-st500", "ST 500", S::Triangle, 500, 433, 50,
            lengths({0.7, 1.4, 2.1, 2.8}, {12, 15, 24, 31})),
        asd("asd-sc500", "SC 500", S::Square, 500, 500, 50,
            lengths({0.7, 1.4, 2.1, 2.8}, {12, 18, 24, 31})),
        // A pre-rig truss, sold in one length.
        asd("asd-sr6043r", "SR 6043 R", S::Rectangle, 599, 429, 50, lengths({2.4}, {})),
    };
    return list;
}

const TrussModel *TrussModel::find(const QString &id) {
    if (id.isEmpty())
        return nullptr;
    for (const TrussModel &t : catalogue())
        if (t.id == id)
            return &t;
    return nullptr;
}

QList<TrussModel::Section> TrussModel::split(double length, double *built) const {
    if (built)
        *built = 0;
    const int target = int(std::lround(length));
    if (target <= 0 || sections.isEmpty())
        return {};
    const int tolerance = 5;
    const int top = target + tolerance;
    // Fewest pieces to reach each length, in whole millimetres.
    QVector<int> count(top + 1, INT_MAX), last(top + 1, -1);
    count[0] = 0;
    for (int at = 0; at <= top; ++at) {
        if (count[at] == INT_MAX)
            continue;
        for (int i = 0; i < sections.size(); ++i) {
            const int next = at + int(std::lround(sections[i].length));
            if (next <= top && count[at] + 1 < count[next]) {
                count[next] = count[at] + 1;
                last[next] = i;
            }
        }
    }
    auto pieces = [&](int at) {
        QList<Section> out;
        while (at > 0 && last[at] >= 0) {
            out.append(sections[last[at]]);
            at -= int(std::lround(sections[last[at]].length));
        }
        std::sort(out.begin(), out.end(), [](const Section &a, const Section &b) { return a.length > b.length; });
        return out;
    };
    // Within the tolerance: the fewest pieces, then the closest.
    int best = -1;
    for (int at = target - tolerance; at <= top; ++at)
        if (at > 0 && count[at] != INT_MAX
            && (best < 0 || count[at] < count[best]
                || (count[at] == count[best] && std::abs(at - target) < std::abs(best - target))))
            best = at;
    if (best > 0) {
        if (built)
            *built = best;
        return pieces(best);
    }
    if (built)
        for (int at = target; at > 0; --at)
            if (count[at] != INT_MAX) {
                *built = at;
                break;
            }
    return {};
}

QList<TrussModel::Section> TrussModel::pieces(double length, const QList<double> &parts, double *built) const {
    double sum = 0;
    for (double p : parts)
        sum += p;
    if (parts.isEmpty() || std::abs(sum - length) > 5)
        return split(length, built);
    if (built)
        *built = sum;
    QList<Section> out;
    for (double p : parts) {
        Section s{p, 0};
        for (const Section &known : sections)
            if (std::abs(known.length - p) < 1)
                s.weight = known.weight;
        out.append(s);
    }
    return out;
}

QList<double> TrussModel::joints(double length, const QList<double> &parts) const {
    QList<double> out = {0};
    for (const Section &s : pieces(length, parts))
        out.append(out.last() + s.length);
    if (out.size() < 2)
        out.append(length);
    out.last() = length;
    return out;
}

QList<QPair<QVector3D, QVector3D>> TrussModel::braces(double length, const QList<double> &parts) const {
    QList<QPair<QVector3D, QVector3D>> out;
    if (shape == Tube || length <= 0)
        return out;
    const double y = std::max(0.0, width - chord) / 2, z0 = chord / 2, z1 = z0 + std::max(0.0, height - chord);
    const QList<double> at = joints(length, parts);
    const double pitch = shape == Ladder ? std::max(250.0, width) : std::max(150.0, height);
    for (int i = 0; i + 1 < at.size(); ++i) {
        const int panels = std::max(1, int(std::lround((at[i + 1] - at[i]) / pitch)));
        const double step = (at[i + 1] - at[i]) / panels;
        for (int k = 0; k <= panels; ++k) {
            const float a = float(at[i] + k * step), b = float(a + step);
            if (shape == Ladder) {
                out.append({{a, float(-y), float(z0)}, {a, float(y), float(z0)}});
                continue;
            }
            if (k == panels)
                break;
            const bool up = k % 2 == 0;
            // A zigzag up each side; a triangle's sides lean in to its top chord.
            const float top = shape == Triangle ? 0.f : float(y);
            for (float side : {float(-y), float(y)}) {
                const QVector3D low(up ? a : b, side, float(z0));
                const QVector3D high(up ? b : a, shape == Triangle ? top : side, float(z1));
                out.append({low, high});
            }
        }
    }
    return out;
}

QList<QPair<double, double>> TrussModel::chords() const {
    const double y = std::max(0.0, width - chord) / 2, top = std::max(0.0, height - chord);
    const double z = chord / 2;
    switch (shape) {
    case Tube: return {{0, z}};
    case Ladder: return {{-y, z}, {y, z}};
    case Triangle: return {{-y, z}, {y, z}, {0, z + top}}; // point up
    case Square:
    case Rectangle: return {{-y, z}, {y, z}, {-y, z + top}, {y, z + top}};
    }
    return {};
}
