#include "truss.h"

#include <QHash>
#include <QtMath>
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

// Two-way corners at 45, 60, 90, 120 and 135°, the sharp ones on longer legs,
// then a T and a cross on the short legs when the series has them (weight 0: not on the sheet).
QList<TrussModel::Corner> cornerSet(double longLeg, double shortLeg, std::initializer_list<double> kg, double tee = -1,
                                  double cross = -1) {
    const double angles[5] = {45, 60, 90, 120, 135};
    QList<TrussModel::Corner> out;
    int i = 0;
    for (double w : kg) {
        if (i < 5)
            out.append({angles[i], 2, angles[i] < 90 ? longLeg : shortLeg, w});
        ++i;
    }
    if (tee >= 0)
        out.append({90, 3, shortLeg, tee});
    if (cross >= 0)
        out.append({90, 4, shortLeg, cross});
    return out;
}

// Stacco's sheets give the chords' spacing ("entraxe"); the outer size adds a chord.
TrussModel stacco(const char *id, const char *series, TrussModel::Shape shape, double entraxe, double chord,
                  QList<TrussModel::Section> lengths, double entraxeHigh = 0) {
    const double high = shape == TrussModel::Triangle ? entraxe * std::sqrt(3.0) / 2
                        : entraxeHigh > 0             ? entraxeHigh
                                                      : entraxe;
    TrussModel t = asd(id, series, shape, std::round(entraxe + chord), std::round(high + chord), chord, std::move(lengths));
    t.maker = QStringLiteral("Stacco");
    return t;
}

// A corner, a T and a cross, each on its own legs (node to the end, read off the drawings).
QList<TrussModel::Corner> blocks(double leg2, double kg2, double leg3, double kg3, double leg4, double kg4) {
    QList<TrussModel::Corner> out{{90, 2, leg2, kg2}};
    if (kg3 >= 0)
        out.append({90, 3, leg3, kg3});
    if (kg4 >= 0)
        out.append({90, 4, leg4, kg4});
    return out;
}

TrussModel with(TrussModel t, QList<TrussModel::Corner> c) {
    t.corners = std::move(c);
    return t;
}

} // namespace

const TrussModel::Corner *TrussModel::corner(double angle, int ways) const {
    for (const Corner &c : corners)
        if (c.ways == ways && std::abs(c.angle - std::abs(angle)) < 0.5)
            return &c;
    return nullptr;
}

double TrussModel::hubOffset(double angle, int ways) const {
    const double half = width / 2;
    if (ways != 2)
        return half;
    const double a = qDegreesToRadians(std::clamp(std::abs(angle), 20.0, 180.0)) / 2;
    return std::max(half * 0.5, half / std::tan(a));
}

// Lengths and weights from ASD's data sheets (alusd.com, "poutres livrées sans
// kit"). The section is in each series' name; the tube is ø 50 where the
// sheets say so, a smaller one is assumed for the 150 and 250 series.
const QList<TrussModel> &TrussModel::catalogue() {
    using S = TrussModel;
    static const QList<TrussModel> list = {
        with(asd("asd-ex50", "EX 50", S::Tube, 50, 50, 50,
            lengths({0.25, 0.29, 0.45, 0.5, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {0.53, 0.56, 0.695, 0.7, 1.15, 1.56, 2, 2.4, 2.8, 3.2, 3.6})),
             cornerSet(250, 250, {}, 1.25, 1.5) + QList<TrussModel::Corner>{{90, 2, 250, 0.8}}),
        with(asd("asd-fx50", "FX 50", S::Tube, 50, 50, 50,
            lengths({0.25, 0.29, 0.45, 0.5, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {0.59, 0.65, 0.85, 0.9, 1.5, 2.19, 2.7, 3.3, 3.9, 4.5, 5.1})),
             cornerSet(250, 250, {}, 1.25, 1.5) + QList<TrussModel::Corner>{{90, 2, 250, 0.8}}),
        with(asd("asd-sd150", "SD 150", S::Triangle, 150, 130, 30,
            lengths({0.25, 0.35, 0.5, 0.7, 1, 1.5, 2, 2.5, 3}, {0.7, 0.8, 0.95, 1.1, 1.5, 2.15, 2.8, 3.45, 4})),
             cornerSet(400, 250, {1.1, 1.1, 0.8, 0.8, 0.8}, 1.2, 1.6)),
        with(asd("asd-sc150", "SC 150", S::Square, 150, 150, 30,
            lengths({0.25, 0.35, 0.5, 0.7, 1, 1.5, 2, 2.5, 3}, {0.7, 0.8, 0.95, 1.1, 2.4, 2.15, 2.8, 3.45, 4})),
             cornerSet(400, 250, {1.1, 1.1, 0.8, 0.8, 0.8}, 1.2, 1.5)),
        with(asd("asd-sd250", "SD 250", S::Triangle, 250, 217, 35,
            lengths({0.25, 0.29, 0.5, 0.71, 0.74, 1, 1.5, 2, 2.5, 3},
                     {1.75, 1.75, 2.1, 2.25, 2.25, 2.5, 5.15, 6.65, 8.25, 10.5})),
             cornerSet(800, 400, {3, 3, 2.4, 3, 3}, 3.5)),
        with(asd("asd-sc250", "SC 250", S::Square, 250, 250, 35,
            lengths({0.25, 0.29, 0.5, 0.71, 0.74, 1, 1.5, 2, 2.5, 3},
                     {1.75, 1.75, 2.1, 2.25, 2.25, 2.5, 5.15, 6.65, 8.25, 10.5})),
             cornerSet(800, 500, {4.5, 4.5, 3.5, 3.5, 3.5}, 4.7, 5.8)),
        asd("asd-ex290", "EX 290", S::Ladder, 290, 50, 50,
            lengths({0.25, 0.29, 0.5, 0.71, 0.74, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {1.3, 1.3, 1.5, 2, 2, 2.3, 3.4, 4.5, 5.6, 6.3, 7.5, 8.4})),
        with(asd("asd-sx290", "SX 290", S::Triangle, 290, 251, 50,
            lengths({0.25, 0.29, 0.5, 0.71, 0.742, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {2, 2, 2.7, 3.45, 3.5, 4.3, 5.9, 7.45, 9.1, 10.5, 13, 14.5})),
             cornerSet(1000, 500, {6, 6, 3.5, 4, 4}, 5)),
        with(asd("asd-sx290fc", "SX 290 FC", S::Triangle, 290, 251, 50,
            lengths({0.25, 0.29, 0.5, 0.71, 0.742, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {2.5, 2.5, 2.9, 5, 5, 5.5, 7.9, 10.5, 13.3, 16, 18.5, 22})),
             cornerSet(1000, 500, {7.5, 7.5, 4.8, 5.2, 5.2}, 7.5)),
        with(asd("asd-sz290", "SZ 290", S::Square, 290, 290, 50,
            lengths({0.25, 0.29, 0.5, 0.71, 0.74, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {2.7, 2.7, 3.6, 4, 4.3, 5.7, 8, 10, 12, 18.5, 19, 19.8})),
             cornerSet(1000, 500, {7.1, 7.1, 4.7, 5.5, 5.5})),
        with(asd("asd-sz290fc", "SZ 290 FC", S::Square, 290, 290, 50,
            lengths({0.145, 0.25, 0.29, 0.5, 0.645, 0.71, 0.74, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {3, 3, 3, 4.1, 6, 6, 6, 7.1, 10, 13, 16, 20, 22, 25})),
             cornerSet(1000, 500, {8.3, 8.3, 6, 6.1, 6.1})),
        with(asd("asd-sc300", "SC 300", S::Square, 300, 300, 50,
            lengths({0.145, 0.25, 0.29, 0.5, 0.645, 0.71, 0.74, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {3, 3, 3, 4.1, 6, 6, 6, 7.1, 10, 13, 16, 20, 22, 25})),
             cornerSet(1000, 500, {8.3, 8.3, 6, 6.1, 6.1}, 7.5)),
        with(asd("asd-sx390", "SX 390", S::Triangle, 390, 338, 50,
            lengths({0.25, 0.29, 0.5, 0.6, 0.81, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {4, 4, 5.6, 5.9, 6.3, 7, 9, 11, 13.5, 16, 19, 21.5})),
             cornerSet(1200, 600, {12, 12, 6, 6, 6}, 9.5)),
        with(asd("asd-sc390", "SC 390", S::Square, 390, 390, 50,
            lengths({0.25, 0.29, 0.5, 0.6, 0.81, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {4.3, 4.3, 5, 8, 8.5, 9, 12, 15, 18, 21, 24, 27})),
             cornerSet(1200, 600, {9, 9, 7.5, 8, 8}, 0, 0)),
        with(asd("asd-sr5030", "SR 5030", S::Rectangle, 500, 300, 50,
            lengths({0.29, 0.5, 0.71, 1, 1.5, 2, 2.5, 3, 3.5, 4}, {2.6, 4.5, 7, 8, 13, 17, 21.5, 25.5, 30, 39})),
             QList<TrussModel::Corner>{{90, 2, 500, 0}, {90, 3, 500, 0}, {90, 4, 500, 0}}),
        with(asd("asd-st500", "ST 500", S::Triangle, 500, 433, 50,
            lengths({0.7, 1.4, 2.1, 2.8}, {12, 15, 24, 31})),
             QList<TrussModel::Corner>{{90, 2, 250, 12}}),
        with(asd("asd-sc500", "SC 500", S::Square, 500, 500, 50,
            lengths({0.7, 1.4, 2.1, 2.8}, {12, 18, 24, 31})),
             QList<TrussModel::Corner>{{90, 2, 250, 56}, {90, 3, 250, 56}, {90, 4, 250, 56}}),
        // A pre-rig truss, sold in one length.
        asd("asd-sr6043r", "SR 6043 R", S::Rectangle, 599, 429, 50, lengths({2.4}, {})),

        // Stacco (stacco.com, "Poutres" and "Divers" data sheets). Corner legs
        // are read off the sheets' drawings; 45, 120 and 135° exist in the 300
        // range with no weight given.
        with(stacco("stacco-150", "150", S::Triangle, 140, 16,
                    lengths({0.25, 0.5, 1, 1.5, 2, 2.5, 3}, {0.6, 1.2, 2.2, 3.2, 4.2, 5.4, 6.4})),
             blocks(195, 1.0, 125, 1.1, 125, 1.2)),
        with(stacco("stacco-300u", "300 U", S::Triangle, 239, 50,
                    lengths({0.5, 1, 1.5, 2, 3, 4}, {3.1, 4.7, 6.2, 7.9, 11.2, 15.2})),
             blocks(500, 4, 380, 5, 380, 6)
                 + QList<TrussModel::Corner>{{45, 2, 500, 0}, {60, 2, 500, 7}, {120, 2, 500, 0}, {135, 2, 500, 0}}),
        with(stacco("stacco-300uc", "300 U square", S::Square, 239, 50,
                    lengths({0.5, 1, 1.5, 2, 3, 4}, {4.3, 6.5, 8.7, 10.8, 15.5, 19.7})),
             blocks(500, 5.7, 380, 7, 380, 8.5)),
        with(stacco("stacco-300e", "300 E", S::Triangle, 239, 50,
                    lengths({0.5, 1, 1.5, 2, 3, 4}, {2.8, 4.0, 5.7, 7.4, 10.5, 14.5})),
             blocks(370, 3, 250, 3.5, 250, 4.5)),
        with(stacco("stacco-300", "300", S::Triangle, 273, 50,
                    lengths({0.7, 1.4, 2.1, 2.8}, {9.3, 15.9, 21.7, 27.5})),
             blocks(420, 8.8, 285, 13, 285, 16.5)),
        with(stacco("stacco-400u", "400 U", S::Triangle, 330, 50,
                    lengths({0.5, 1, 2, 3}, {7, 10, 19, 25})),
             blocks(465, 6.5, 300, 9, 300, 12)),
        stacco("stacco-400c", "400 square", S::Square, 350, 50,
               lengths({0.7, 0.81, 1.4, 2.8}, {14, 17, 28, 42})),
        with(stacco("stacco-500", "500", S::Triangle, 497, 50,
                    lengths({0.7, 1.4, 2.1, 2.8}, {14.6, 18.2, 24.5, 31.0})),
             blocks(645, 18, 322, 24, 322, 28)),
        with(stacco("stacco-500p", "500 folding", S::Triangle, 497, 50,
                    lengths({0.7, 1.4, 2.1, 2.8}, {16, 22, 30, 35})),
             blocks(645, 18, 322, 24, 322, 28)),
        with(stacco("stacco-500s", "500 steel", S::Triangle, 497, 48.3,
                    lengths({0.7, 1.4, 2.1, 2.8, 5.6}, {12.7, 16.3, 21.5, 27.5, 110})),
             QList<TrussModel::Corner>{{90, 4, 322, 36}}),
        stacco("stacco-500c", "500 square", S::Square, 497, 50,
               lengths({0.7, 1.4, 2.8}, {16.6, 28.8, 47.8})),
        with(stacco("stacco-500cs", "500 square steel", S::Square, 497, 48.3,
                    lengths({1.4, 2.8, 5.6}, {58, 77, 152})),
             QList<TrussModel::Corner>{{90, 4, 322, 52}}),
        stacco("stacco-500800", "500/800 steel", S::Rectangle, 497, 48.3,
               lengths({1.4, 2.8, 5.6}, {88, 145, 255}), 800),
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

QList<TrussModel::Bar> TrussModel::bars(double length, const QList<double> &parts, bool startPlate) const {
    QList<Bar> out;
    if (length <= 0)
        return out;
    const float len = float(length);
    const float y = float(std::max(0.0, width - chord) / 2), z0 = float(chord / 2);
    const float z1 = shape == Tube || shape == Ladder ? z0 : float(z0 + std::max(0.0, height - chord));
    const float brace = float(chord * 0.45), rung = float(chord * 0.4), frame = float(chord * 0.5);
    const QList<QPair<double, double>> tubes = chords();
    for (const auto &[cy, cz] : tubes)
        out.append({{0, float(cy), float(cz)}, {len, float(cy), float(cz)}, float(chord)});

    const QList<double> at = joints(length, parts);
    if (shape != Tube) {
        const double pitch = shape == Ladder ? std::max(250.0, width) : width;
        for (int i = 0; i + 1 < at.size(); ++i) {
            const int panels = std::max(1, int(std::lround((at[i + 1] - at[i]) / pitch)));
            const double step = (at[i + 1] - at[i]) / panels;
            for (int k = 0; k < panels; ++k) {
                const float a = float(at[i] + k * step), b = float(a + step);
                const float y0 = k % 2 ? y : -y;
                const bool even = k % 2 == 0;
                if (k > 0) { // a rung across at each node
                    out.append({{a, -y, z0}, {a, y, z0}, rung});
                    if (shape == Square || shape == Rectangle)
                        out.append({{a, -y, z1}, {a, y, z1}, rung});
                }
                switch (shape) {
                case Ladder:
                    out.append({{a, y0, z0}, {b, -y0, z0}, brace});
                    break;
                case Triangle:
                    // Each sloping face zigzags to the top chord; the bottom one crosses below.
                    out.append({{a, -y0, z0}, {b, y0, z0}, brace});
                    for (float side : {-y, y}) {
                        if (even)
                            out.append({{a, side, z0}, {b, 0, z1}, brace});
                        else
                            out.append({{a, 0, z1}, {b, side, z0}, brace});
                    }
                    break;
                default:
                    out.append({{a, y0, z1}, {b, -y0, z1}, brace});  // top face
                    out.append({{a, -y0, z0}, {b, y0, z0}, brace});  // bottom face
                    for (float side : {-y, y}) {                       // the two sides
                        if (even)
                            out.append({{a, side, z0}, {b, side, z1}, brace});
                        else
                            out.append({{a, side, z1}, {b, side, z0}, brace});
                    }
                    break;
                }
            }
        }
    }
    // At each joint: a frame across, and couplers on the chords.
    const float cl = float(std::max(35.0, chord * 0.8));
    for (int i = 0; i < at.size(); ++i) {
        if (i == 0 && !startPlate)
            continue;
        const float s = float(at[i]);
        if (shape != Tube) {
            out.append({{s, -y, z0}, {s, y, z0}, frame});
            if (shape == Square || shape == Rectangle) {
                out.append({{s, -y, z1}, {s, y, z1}, frame});
                out.append({{s, -y, z0}, {s, -y, z1}, frame});
                out.append({{s, y, z0}, {s, y, z1}, frame});
            } else if (shape == Triangle) {
                out.append({{s, -y, z0}, {s, 0, z1}, frame});
                out.append({{s, y, z0}, {s, 0, z1}, frame});
            }
        }
        const float from = std::max(0.f, s - cl), to = std::min(len, s + cl);
        for (const auto &[cy, cz] : tubes)
            out.append({{from, float(cy), float(cz)}, {to, float(cy), float(cz)}, float(chord * 1.35)});
    }
    return out;
}

QList<TrussModel::Bar> TrussModel::mitred(double length, const QList<double> &parts, bool startPlate, double x0,
                                          double slope) const {
    QList<Bar> out = clipped(bars(length, parts, startPlate), x0, slope);
    if (startPlate || (x0 == 0 && slope == 0) || shape == Tube || length <= 0)
        return out;
    const double y = std::max(0.0, width - chord) / 2, z0 = chord / 2;
    const double z1 = shape == Ladder ? z0 : z0 + std::max(0.0, height - chord);
    auto on = [&](double cy, double cz) { return QVector3D(float(x0 + slope * cy), float(cy), float(cz)); };
    const float d = float(chord * 0.6);
    out.append({on(-y, z0), on(y, z0), d});
    if (shape == Square || shape == Rectangle) {
        out.append({on(-y, z1), on(y, z1), d});
        out.append({on(-y, z0), on(-y, z1), d});
        out.append({on(y, z0), on(y, z1), d});
    } else if (shape == Triangle) {
        out.append({on(-y, z0), on(0, z1), d});
        out.append({on(y, z0), on(0, z1), d});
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

QList<TrussModel::Bar> TrussModel::clipped(const QList<Bar> &bars, double x0, double slope) {
    if (x0 == 0 && slope == 0)
        return bars;
    QList<Bar> out;
    for (const Bar &bar : bars) {
        const double fa = bar.a.x() - x0 - slope * bar.a.y(), fb = bar.b.x() - x0 - slope * bar.b.y();
        if (fa >= -1e-3 && fb >= -1e-3) {
            out.append(bar);
        } else if (fa > 0 || fb > 0) {
            const float t = float(fa / (fa - fb));
            const QVector3D cut = bar.a + (bar.b - bar.a) * t;
            out.append(fa > 0 ? Bar{bar.a, cut, bar.diameter} : Bar{cut, bar.b, bar.diameter});
        }
    }
    return out;
}
