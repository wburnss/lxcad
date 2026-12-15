#include "truss.h"

#include <QHash>
#include <QtMath>
#include <QVector>
#include <algorithm>
#include <climits>
#include <cmath>
#include <functional>

namespace {

// Marks a kit's text for the translators (en.json lists every tr("…")); it
// is translated where it is shown.
constexpr const char *(tr)(const char *text) { return text; }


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

// Corners as ASD's and Prolyte's drawings give them: a bend's legs measured on its
// outside edge (`longOuter` for 45 and 60°, `shortOuter` from 90° up; kg in
// that order, negative where the series has none), a T's and a cross's from
// end to end, so the legs from the node (what a Corner holds) take off what
// lies beyond the node on the outside.
QList<TrussModel::Corner> outerCorners(double width, double longOuter, double shortOuter, std::initializer_list<double> kg,
                                     double tee = -1, double cross = -1) {
    const double angles[5] = {45, 60, 90, 120, 135};
    const double half = width / 2;
    QList<TrussModel::Corner> out;
    int i = 0;
    for (double w : kg) {
        if (i < 5 && w >= 0) {
            const double outer = angles[i] < 90 ? longOuter : shortOuter;
            out.append({angles[i], 2, outer - half / std::tan(qDegreesToRadians(angles[i]) / 2), w});
        }
        ++i;
    }
    if (tee >= 0)
        out.append({90, 3, shortOuter - half, tee});
    if (cross >= 0)
        out.append({90, 4, shortOuter - half, cross});
    return out;
}

TrussModel prolyte(const char *id, const char *series, TrussModel::Shape shape, double width, double height,
                   double chord, double brace, QList<TrussModel::Section> lengths) {
    TrussModel t = asd(id, series, shape, width, height, chord, std::move(lengths));
    t.maker = QStringLiteral("Prolyte");
    t.brace = brace;
    return t;
}

// Its maker's load tables, read back to the most they allow: the bending
// moment from the long spans' centre point loads, the shear from the short
// spans'.
TrussModel allowing(TrussModel t, double moment, double shear) {
    t.allowMoment = moment;
    t.allowShear = shear;
    return t;
}

TrussModel joined(TrussModel t, const char *kit, double weight) {
    t.coupling.kit = QString::fromUtf8(kit);
    t.coupling.weight = weight;
    return t;
}

// Prolyte's conical couplers, a coupler and two spigots with their R-springs
// on every chord (catalogue 2021: CCS6-600 0.148 kg, -603 0.042, -605 0.003;
// CCS7-700 0.310, -703 0.115, -705 0.012).
TrussModel ccs(TrussModel t, int system) {
    const int chords = int(t.chords().size());
    const double each = system == 7 ? 0.310 + 2 * 0.115 + 2 * 0.012 : 0.148 + 2 * 0.042 + 2 * 0.003;
    t.coupling.kit = QString::fromUtf8(system == 7 ? tr("CCS7: %1 couplers, %2 spigots, %2 R-springs")
                                                    : tr("CCS6: %1 couplers, %2 spigots, %2 R-springs"));
    t.coupling.kitChords = chords;
    t.coupling.weight = std::round(chords * each * 100) / 100;
    if (system == 7) {
        t.coupling.sleeve = 36;
        t.coupling.pin = 17;
        t.coupling.pinAt = 28;
    }
    return t;
}

// Stacco 500: cast square forks on every chord end, one pin through each pair.
TrussModel forks(TrussModel t, const char *kit) {
    t.coupling.kind = TrussModel::Coupling::Fork;
    t.coupling.kit = QString::fromUtf8(kit);
    t.coupling.sleeve = 37;
    t.coupling.sleeveDiameter = t.chord * 1.5;
    t.coupling.pin = 20;
    t.coupling.pinAt = 0;
    return t;
}

TrussModel tubes(TrussModel t, double brace, double rung = 0) {
    t.brace = brace;
    t.rung = rung;
    return t;
}

// Stacco's 500 triangle: diagonals on the two sloping faces only, a V every
// 700 mm from the top chord, and cross tubes on the bottom face (`traverses`
// a length, ends included, from the sheet).
TrussModel openTriangle(TrussModel t, double brace, double rung, std::initializer_list<int> traverses) {
    t.brace = brace;
    t.rung = rung;
    t.pitch = 350;
    t.openBottom = true;
    auto n = traverses.begin();
    for (TrussModel::Section &s : t.sections)
        if (n != traverses.end())
            s.traverses = *n++;
    return t;
}

TrussModel withPitch(TrussModel t, double pitch) {
    t.pitch = pitch;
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

// What joins each series' pieces. ASD: jonctionsassemblage.pdf (alusd.com,
// a kit a joint, its weight); Prolyte: its conical couplers (catalogue 2021);
// Stacco 500: cast forks and pins (poutre-serie-500.pdf, no weights).
// What the makers' load tables allow, kN·m and kN, single spans:
// - Prolyte (Catalogue 2026, "Allowable Loading", self-weight included): the
//   bending moment the lowest of the 4 to 10 m spans reaches under its centre
//   point or uniform load, its own weight added; the shear its 3 m span reaches.
// - ASD (alusd.com fiche_<series>.pdf, "charges maximales (1/100)", read
//   2026-12-15): the same from its table, its "SW" own weight added where
//   given; the short-span series (EX/FX 50, SD/SC 150, EX 290) from their
//   shortest spans, the longer ones being held by their sag. ST 500 from its
//   point-down table (the weaker), SR 6043 R from its top tube's. The FC
//   variants take their series' values.
// - Prolyte H30L, a ladder, from its table without sideways support (its top
//   chord buckles sideways first): the 4 m span's. Held every metre it bears
//   about four times as much; this keeps to the safe side.
// Stacco publishes none ("contact us"): its series stay unchecked.
static QList<TrussModel> withLoadTables(QList<TrussModel> list) {
    const QHash<QString, QPair<double, double>> tables = {
        {QStringLiteral("prolyte-x30d"), {4.9, 6.6}},   {QStringLiteral("prolyte-x30v"), {9.6, 9.6}},
        {QStringLiteral("prolyte-h30d"), {6.8, 8.3}},   {QStringLiteral("prolyte-h30v"), {12.9, 9.6}},
        {QStringLiteral("prolyte-h40d"), {9.7, 10.7}},  {QStringLiteral("prolyte-h40v"), {16.9, 12.4}},
        {QStringLiteral("prolyte-h40r"), {16.9, 12.4}}, {QStringLiteral("prolyte-s36r"), {22.7, 22.7}},
        {QStringLiteral("prolyte-s36v"), {22.7, 22.7}}, {QStringLiteral("prolyte-s52v"), {27.9, 27.9}},
        {QStringLiteral("prolyte-h30l"), {1.43, 4.8}},
        {QStringLiteral("asd-ex50"), {0.26, 1.0}},      {QStringLiteral("asd-fx50"), {0.36, 1.5}},
        {QStringLiteral("asd-sd150"), {0.48, 0.97}},    {QStringLiteral("asd-sc150"), {1.5, 3.2}},
        {QStringLiteral("asd-sd250"), {9.6, 9.6}},      {QStringLiteral("asd-sc250"), {7.6, 7.6}},
        {QStringLiteral("asd-ex290"), {0.95, 1.3}},     {QStringLiteral("asd-sx290"), {7.6, 6.6}},
        {QStringLiteral("asd-sx290fc"), {7.6, 6.6}},    {QStringLiteral("asd-sz290"), {9.3, 7.6}},
        {QStringLiteral("asd-sz290fc"), {9.3, 7.6}},    {QStringLiteral("asd-sc300"), {11.4, 7.6}},
        {QStringLiteral("asd-sx390"), {14.2, 10.4}},    {QStringLiteral("asd-sc390"), {16.4, 12.0}},
        {QStringLiteral("asd-sr5030"), {23.9, 33.7}},   {QStringLiteral("asd-st500"), {18.0, 16.3}},
        {QStringLiteral("asd-sc500"), {38.5, 20.8}},    {QStringLiteral("asd-sr6043r"), {16.6, 13.9}},
    };
    for (TrussModel &t : list)
        if (const auto it = tables.constFind(t.id); it != tables.constEnd())
            t = allowing(t, it->first, it->second);
    return list;
}

static QList<TrussModel> withCouplings(QList<TrussModel> list) {
    const QHash<QString, std::function<TrussModel(TrussModel)>> setups = {
        {"asd-ex50", [](TrussModel t) { return joined(t, tr("EX 5090: 1 hub, 2 pins, 2 clips"), 0.25); }},
        {"asd-fx50", [](TrussModel t) { return joined(t, tr("EX 5090: 1 hub, 2 pins, 2 clips"), 0.25); }},
        {"asd-sd150", [](TrussModel t) { return joined(t, tr("MD 150: 4 screws, 4 wing nuts"), 0.1); }},
        {"asd-sc150", [](TrussModel t) { return joined(t, tr("MD 150: 4 screws, 4 wing nuts"), 0.1); }},
        {"asd-sd250", [](TrussModel t) { return joined(t, tr("MD 250: 3 steel sleeves, 9 M10 screws, 9 nuts"), 1.65); }},
        {"asd-sc250", [](TrussModel t) { return joined(t, tr("MDC 250: 4 screws, 4 lock nuts, 4 wing nuts"), 0.1); }},
        {"asd-ex290", [](TrussModel t) { return joined(t, tr("2 MO XZ 29 hubs, 4 GO XZ 29 pins, 4 BETAS clips"), 0.52); }},
        {"asd-sx290", [](TrussModel t) { return joined(t, tr("MX 290: 3 hubs, 6 pins, 6 clips"), 0.78); }},
        {"asd-sx290fc", [](TrussModel t) { return joined(t, tr("MX 290: 3 hubs, 6 pins, 6 clips"), 0.78); }},
        {"asd-sx390", [](TrussModel t) { return joined(t, tr("MX 290: 3 hubs, 6 pins, 6 clips"), 0.78); }},
        {"asd-sz290", [](TrussModel t) { return joined(t, tr("MZ 290: 4 hubs, 8 pins, 8 clips"), 1); }},
        {"asd-sz290fc", [](TrussModel t) { return joined(t, tr("MZ 290: 4 hubs, 8 pins, 8 clips"), 1); }},
        {"asd-sc300", [](TrussModel t) { return joined(t, tr("MZ 290: 4 hubs, 8 pins, 8 clips"), 1); }},
        {"asd-sc390", [](TrussModel t) { return joined(t, tr("MZ 290: 4 hubs, 8 pins, 8 clips"), 1); }},
        {"asd-sr5030", [](TrussModel t) { return joined(t, tr("MZ 290: 4 hubs, 8 pins, 8 clips"), 1); }},
        {"asd-sr6043r", [](TrussModel t) { return joined(t, tr("MZ 290: 4 hubs, 8 pins, 8 clips"), 1); }},
        {"asd-st500", [](TrussModel t) { return forks(t, tr("3 GO 500 pins ø 25, 3 GOS 500 clips")); }},
        {"asd-sc500", [](TrussModel t) { return forks(t, tr("4 GO 500 pins ø 25, 4 GOS 500 clips")); }},
        {"stacco-500", [](TrussModel t) { return forks(t, tr("3 PG0/070 pins")); }},
        {"stacco-300", [](TrussModel t) { return forks(t, tr("3 PG0/070 pins")); }},
        {"stacco-300u", [](TrussModel t) { return joined(t, tr("3 conical studs, 6 pins"), 0); }},
        {"stacco-300e", [](TrussModel t) { return joined(t, tr("3 plates, bolts"), 0); }},
        {"stacco-300uc", [](TrussModel t) { return joined(t, tr("4 conical studs, 8 pins"), 0); }},
        {"stacco-400u", [](TrussModel t) { return joined(t, tr("3 PAG/020 studs, 6 PG0/400/U pins"), 0); }},
        {"stacco-500p", [](TrussModel t) { return forks(t, tr("3 PAG/050/PZ studs, 3 PG0/500/PZ pins")); }},
    };
    for (TrussModel &t : list) {
        if (t.maker == QLatin1String("Prolyte"))
            t = ccs(t, t.series.startsWith(QLatin1Char('S')) ? 7 : 6);
        else if (const auto it = setups.constFind(t.id); it != setups.constEnd())
            t = it.value()(t);
    }
    return list;
}

// From ASD's data sheets (alusd.com/telechargements/structure_aluminium/<series>/
// fiche_<series>.pdf, checked 2026-12-14): lengths and weights ("poutres livrées
// sans kit"), the section and its tubes (outer sizes here, the sheets give the
// chords' spacing too), and the flat corners, T and cross with their weights.
const QList<TrussModel> &TrussModel::catalogue() {
    using S = TrussModel;
    static const QList<TrussModel> list = withLoadTables(withCouplings({
        // Tube corners: 250 to the outside of the other tube, a T and a cross 450 end to end.
        with(asd("asd-ex50", "EX 50", S::Tube, 50, 50, 50,
            lengths({0.25, 0.29, 0.45, 0.5, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {0.53, 0.56, 0.695, 0.7, 1.15, 1.56, 2, 2.4, 2.8, 3.2, 3.6})),
             outerCorners(50, 0, 250, {-1, -1, 0.8, -1, -1}, 1.25, 1.5)),
        with(asd("asd-fx50", "FX 50", S::Tube, 50, 50, 50,
            lengths({0.25, 0.29, 0.45, 0.5, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {0.59, 0.65, 0.85, 0.9, 1.5, 2.19, 2.7, 3.3, 3.9, 4.5, 5.1})),
             outerCorners(50, 0, 250, {-1, -1, 0.8, -1, -1}, 1.25, 1.5)),
        // 130 between ø 20 chords, ø 10 lacing; no flat T (ASD153 turns down).
        with(tubes(asd("asd-sd150", "SD 150", S::Triangle, 150, 133, 20,
            lengths({0.25, 0.35, 0.5, 0.7, 1, 1.5, 2, 2.5, 3}, {0.7, 0.8, 0.95, 1.1, 1.5, 2.15, 2.8, 3.45, 4})), 10),
             outerCorners(150, 400, 250, {1.1, 1.1, 0.8, 0.8, 0.8}, -1, 1.6)),
        with(tubes(asd("asd-sc150", "SC 150", S::Square, 150, 150, 20,
            lengths({0.25, 0.35, 0.5, 0.7, 1, 1.5, 2, 2.5, 3}, {0.7, 0.8, 0.95, 1.1, 2.4, 2.15, 2.8, 3.45, 4})), 10),
             outerCorners(150, 400, 250, {1.1, 1.1, 0.8, 0.8, 0.8}, 1.2, 1.5)),
        // 203 between ø 50 chords, ø 16 lacing.
        with(tubes(asd("asd-sd250", "SD 250", S::Triangle, 253, 226, 50,
            lengths({0.25, 0.29, 0.5, 0.71, 0.74, 1, 1.5, 2, 2.5, 3},
                     {1.75, 1.75, 2.1, 2.25, 2.25, 2.5, 5.15, 6.65, 8.25, 10.5})), 16),
             outerCorners(253, 800, 400, {3, 3, 2.4, 3, 3}, 3.7, 4.2)),
        with(tubes(asd("asd-sc250", "SC 250", S::Square, 253, 253, 50,
            lengths({0.25, 0.29, 0.5, 0.71, 0.74, 1, 1.5, 2, 2.5, 3},
                     {1.75, 1.75, 2.1, 2.25, 2.25, 2.5, 5.15, 6.65, 8.25, 10.5})), 16),
             outerCorners(253, 800, 500, {4.5, 4.5, 3.5, 3.5, 3.5}, 5, 5.8)),
        // The 290s: 239 between ø 50 chords, ø 16 lacing (a triangle 207 high at the axes).
        with(tubes(asd("asd-ex290", "EX 290", S::Ladder, 289, 50, 50,
            lengths({0.25, 0.29, 0.5, 0.71, 0.74, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {1.3, 1.3, 1.5, 2, 2, 2.3, 3.4, 4.5, 5.6, 6.3, 7.5, 8.4})), 16),
             outerCorners(289, 1000, 500, {4.8, 4.8, 2.5, 2.8, 2.8}, 3.7, 4.2)),
        with(tubes(asd("asd-sx290", "SX 290", S::Triangle, 289, 257, 50,
            lengths({0.25, 0.29, 0.5, 0.71, 0.742, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {2, 2, 2.7, 3.45, 3.5, 4.3, 5.9, 7.45, 9.1, 10.5, 13, 14.5})), 16),
             outerCorners(289, 1000, 500, {6, 6, 3.5, 4, 4}, 5.7, 6.2)),
        with(tubes(asd("asd-sx290fc", "SX 290 FC", S::Triangle, 289, 257, 50,
            lengths({0.25, 0.29, 0.5, 0.71, 0.742, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {2.5, 2.5, 2.9, 5, 5, 5.5, 7.9, 10.5, 13.3, 16, 18.5, 22})), 16),
             outerCorners(289, 1000, 500, {7.5, 7.5, 4.8, 5.2, 5.2}, 8, 9.2)),
        with(tubes(asd("asd-sz290", "SZ 290", S::Square, 289, 289, 50,
            lengths({0.25, 0.29, 0.5, 0.71, 0.74, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {2.7, 2.7, 3.6, 4, 4.3, 5.7, 8, 10, 12, 18.5, 19, 19.8})), 16),
             outerCorners(289, 1000, 500, {7.1, 7.1, 4.7, 5.5, 5.5}, 6.3, 7.5)),
        with(tubes(asd("asd-sz290fc", "SZ 290 FC", S::Square, 289, 289, 50,
            lengths({0.145, 0.25, 0.29, 0.5, 0.645, 0.71, 0.74, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {3, 3, 3, 4.1, 6, 6, 6, 7.1, 10, 13, 16, 20, 22, 25})), 16),
             outerCorners(289, 1000, 500, {8.3, 8.3, 6, 6.1, 6.1}, 7.5, 8.7)),
        // Named 300, built on the 290's section.
        with(tubes(asd("asd-sc300", "SC 300", S::Square, 289, 289, 50,
            lengths({0.145, 0.25, 0.29, 0.5, 0.645, 0.71, 0.74, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {3, 3, 3, 4.1, 6, 6, 6, 7.1, 10, 13, 16, 20, 22, 25})), 16),
             outerCorners(289, 1000, 500, {8.3, 8.3, 6, 6.1, 6.1}, 7.5, 8.7)),
        // The 390s: 339 between ø 50 chords, ø 20 lacing (294 high at the axes).
        with(tubes(asd("asd-sx390", "SX 390", S::Triangle, 389, 344, 50,
            lengths({0.25, 0.29, 0.5, 0.6, 0.81, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {4, 4, 5.6, 5.9, 6.3, 7, 9, 11, 13.5, 16, 19, 21.5})), 20),
             outerCorners(389, 1200, 600, {12, 12, 6, 6, 6}, 7, 8.2)),
        with(tubes(asd("asd-sc390", "SC 390", S::Square, 389, 389, 50,
            lengths({0.25, 0.29, 0.5, 0.6, 0.81, 1, 1.5, 2, 2.5, 3, 3.5, 4},
                     {4.3, 4.3, 5, 8, 8.5, 9, 12, 15, 18, 21, 24, 27})), 20),
             outerCorners(389, 1200, 600, {9, 9, 7.5, 8, 8}, 10.5, 12.8)),
        // 239 × 489 between ø 50 chords, upright, ø 30 lacing; no weights for its corners.
        with(tubes(asd("asd-sr5030", "SR 5030", S::Rectangle, 289, 539, 50,
            lengths({0.29, 0.5, 0.71, 1, 1.5, 2, 2.5, 3, 3.5, 4}, {2.6, 4.5, 7, 8, 13, 17, 21.5, 25.5, 30, 39})), 30),
             outerCorners(289, 0, 500, {-1, -1, 0, -1, -1}, 0, 0)),
        // Stacco's 500 section (497 between ø 50 chords, ø 30 lacing, ø 50
        // bottom cross tubes); corners 497 at the axes, 571 to a leg's end
        // plates, 645 across: 322.5 from the node.
        with(openTriangle(asd("asd-st500", "ST 500", S::Triangle, 547, 480, 50,
            lengths({0.7, 1.4, 2.1, 2.8}, {12, 15, 24, 31})), 30, 50, {}),
             QList<TrussModel::Corner>{{90, 2, 322.5, 12}, {90, 4, 322.5, 44}}),
        with(tubes(asd("asd-sc500", "SC 500", S::Square, 547, 547, 50,
            lengths({0.7, 1.4, 2.1, 2.8}, {12, 18, 24, 31})), 30, 50),
             QList<TrussModel::Corner>{{90, 4, 322.5, 56}}),
        // A pre-rig truss, sold in one length: ø 50 chords, ø 30 lacing.
        tubes(asd("asd-sr6043r", "SR 6043 R", S::Rectangle, 599, 429, 50, lengths({2.4}, {})), 30),

        // Prolyte (prolyte.com product pages for lengths, weights and tubes; the
        // sections and corners measured on its STEP drawings, support/symbols:
        // chords 239, 339, 299 or 470 apart, a triangle 207 or 293.6 high at
        // the axes; corners 1000 / 500 on the outside, 1200 / 600 for the 40s,
        // a T and a cross 713 or 813 end to end). Corner weights are not
        // published (0), and only the corners in those drawings are listed.
        // Checked 2026-12-15 against the Prolyte Catalogue 2026: its corner
        // tables give the same sizes (A 1000 / D 500, 1200 / 600 for the 40s)
        // and no weights but the BoxCorners'.
        with(prolyte("prolyte-h30v", "H30V", S::Square, 287, 287, 48, 16,
            lengths({0.25, 0.29, 0.5, 0.71, 0.75, 1, 1.5, 2, 2.5, 3, 4},
                    {2.7, 2.9, 4.2, 5.4, 5.7, 7, 10.1, 12.9, 15.7, 18.9, 24.6})),
             outerCorners(287, 1000, 500, {0, 0, 0, 0, 0}, -1, 0)),
        with(prolyte("prolyte-h30d", "H30D", S::Triangle, 287, 255, 48, 16,
            lengths({0.25, 0.29, 0.5, 0.71, 0.75, 1, 1.5, 2, 2.5, 3, 4},
                    {2, 2.9, 3.13, 3.9, 4.1, 5.1, 7.4, 9.27, 11.39, 13.51, 17.75})),
             outerCorners(287, 1000, 500, {0, 0, 0, 0, 0}, 0, 0)),
        prolyte("prolyte-h30l", "H30L", S::Ladder, 287, 48, 48, 16,
            lengths({0.25, 0.29, 0.5, 0.75, 1, 1.5, 2, 2.5, 3, 4}, {1.1, 1.2, 1.8, 2.4, 3.1, 4.4, 5.6, 7, 8.2, 11})),
        // X30's corners are H30's (Catalogue 2026, "X/H30V" and "X/H30D": A 1000, D 500).
        with(prolyte("prolyte-x30v", "X30V", S::Square, 290, 290, 51, 16,
            lengths({0.25, 0.29, 0.5, 0.71, 0.75, 1, 1.5, 2, 2.5, 3, 4},
                    {2.7, 2.8, 3.8, 4.8, 4.9, 6, 8.3, 10.7, 12.8, 15.4, 20})),
             outerCorners(290, 1000, 500, {0, 0, 0, 0, 0}, -1, 0)),
        with(prolyte("prolyte-x30d", "X30D", S::Triangle, 290, 258, 51, 16,
            lengths({0.25, 0.29, 0.5, 0.71, 0.75, 1, 1.5, 2, 2.5, 3, 4},
                    {1.9, 2, 2.7, 3.5, 3.7, 4.4, 6.1, 7.9, 9.5, 11.1, 14.5})),
             outerCorners(290, 1000, 500, {0, 0, 0, 0, 0}, 0, 0)),
        // Its 90° corner is not in the drawings; the series' rule gives it.
        with(prolyte("prolyte-h40v", "H40V", S::Square, 387, 387, 48, 20,
            lengths({0.25, 0.5, 0.75, 0.81, 1, 1.5, 2, 2.5, 3, 4},
                    {3.4, 4.7, 6.3, 6.7, 8.1, 11, 13.9, 17.7, 20.8, 26.8})),
             outerCorners(387, 1200, 600, {0, 0, 0, 0, 0}, 0, 0)),
        with(prolyte("prolyte-h40d", "H40D", S::Triangle, 387, 342, 48, 20,
            lengths({0.25, 0.5, 0.75, 0.81, 1, 1.5, 2, 2.5, 3, 3.5, 4, 4.5, 5},
                    {2.35, 3.3, 4.34, 4.7, 5.7, 8.1, 10.2, 13.1, 15.1, 17.4, 20, 22.4, 24.4})),
             outerCorners(387, 1200, 600, {0, 0, 0, 0, 0}, 0, 0)),
        // Upright: 287 wide, 387 high.
        prolyte("prolyte-h40r", "H40R", S::Rectangle, 287, 387, 48, 20,
            lengths({0.5, 1, 1.5, 2, 2.5, 3, 4}, {4.91, 7.89, 10.91, 14.24, 16.9, 20.22, 26.48})),
        prolyte("prolyte-s36v", "S36V", S::Square, 349, 349, 50, 25,
            lengths({0.5, 0.6, 0.8, 1, 1.2, 1.5, 1.6, 2, 2.5, 3, 3.2, 4},
                    {9.1, 9.9, 11.2, 13.7, 15.2, 18.3, 16.54, 22.9, 27, 31.6, 33.21, 41.1})),
        // Upright: 257 wide, 349 high.
        prolyte("prolyte-s36r", "S36R", S::Rectangle, 257, 349, 50, 25,
            lengths({0.5, 0.6, 0.8, 1, 1.2, 1.5, 1.6, 2, 2.4, 2.5, 3, 3.2, 4},
                    {8.3, 8.9, 10.4, 12.4, 13.9, 16.4, 14.37, 20.5, 23.3, 23.68, 28.3, 30.1, 36.6})),
        prolyte("prolyte-s52v", "S52V", S::Square, 520, 520, 50, 30,
            lengths({0.6, 0.8, 1, 1.2, 1.5, 1.6, 2, 2.4, 2.5, 3, 3.2, 4},
                    {12.7, 14.1, 15.5, 18.5, 20.9, 21.7, 26.2, 30.1, 30.2, 36, 38.11, 46.9})),

        // Stacco (stacco.com: poutre-serie-300/400/500.pdf, poutres-deco.pdf,
        // checked 2026-12-14). A 2D corner's sheet sizes run from a leg's end to
        // the far chord's axis, the outside one; its leg from the node is half an
        // entraxe less, as long as the T's and the cross's (half their end-to-end
        // size). 45, 120 and 135° exist in the 300 U range with no size or weight
        // given: drawn with the 90°'s legs.
        with(tubes(stacco("stacco-150", "150", S::Triangle, 140, 16,
                          lengths({0.25, 0.5, 1, 1.5, 2, 2.5, 3}, {0.6, 1.2, 2.2, 3.2, 4.2, 5.4, 6.4})),
                   6, 14),
             blocks(125, 1.0, 125, 1.1, 125, 1.2)),
        with(tubes(stacco("stacco-300u", "300 U", S::Triangle, 239, 50,
                          lengths({0.5, 1, 1.5, 2, 3, 4}, {3.1, 4.7, 6.2, 7.9, 11.2, 15.2})),
                   16),
             blocks(380.5, 4, 380.5, 5, 380.5, 6)
                 + QList<TrussModel::Corner>{{45, 2, 380.5, 0}, {60, 2, 380.5, 7}, {120, 2, 380.5, 0}, {135, 2, 380.5, 0}}),
        with(tubes(stacco("stacco-300uc", "300 U square", S::Square, 239, 50,
                          lengths({0.5, 1, 1.5, 2, 3, 4}, {4.3, 6.5, 8.7, 10.8, 15.5, 19.7})),
                   16),
             blocks(380.5, 5.7, 380.5, 7, 380.5, 8.5)),
        with(tubes(stacco("stacco-300e", "300 E", S::Triangle, 239, 50,
                          lengths({0.5, 1, 1.5, 2, 3, 4}, {2.8, 4.0, 5.7, 7.4, 10.5, 14.5})),
                   16),
             blocks(250, 3, 250, 3.5, 250, 4.5)),
        // As the 500: diagonals on the two sloping faces, ø 50 cross tubes on the bottom one.
        with(openTriangle(stacco("stacco-300", "300", S::Triangle, 273, 50,
                                 lengths({0.7, 1.4, 2.1, 2.8}, {9.3, 15.9, 21.7, 27.5})),
                          30, 50, {}),
             blocks(285, 8.8, 285, 13, 285, 16.5)),
        with(withPitch(openTriangle(stacco("stacco-400u", "400 U", S::Triangle, 330, 50,
                                           lengths({0.5, 1, 2, 3}, {7, 10, 19, 25})),
                                    30, 30, {}),
                       0),
             blocks(300, 6.5, 300, 9, 300, 12)),
        tubes(stacco("stacco-400c", "400 square", S::Square, 350, 50,
                     lengths({0.7, 0.81, 1.4, 2.8}, {14, 17, 28, 42})),
              30, 50),
        // The 500 corners (PAR/502, /503, /504): 323 from the node along the
        // top chord, 571 from the far bottom chord, 645 across the cross.
        with(openTriangle(stacco("stacco-500", "500", S::Triangle, 497, 50,
                                 lengths({0.7, 1.4, 2.1, 2.8}, {14.6, 18.2, 24.5, 31.0})),
                          30, 50, {2, 2, 3, 4}),
             blocks(322.5, 18, 322.5, 24, 322.5, 28)),
        with(openTriangle(stacco("stacco-500p", "500 folding", S::Triangle, 497, 50,
                                 lengths({0.7, 1.4, 2.1, 2.8}, {16, 22, 30, 35})),
                          30, 50, {2, 2, 3, 4}),
             blocks(322.5, 18, 322.5, 24, 322.5, 28)),
        with(openTriangle(stacco("stacco-500s", "500 steel", S::Triangle, 497, 48.3,
                                 lengths({0.7, 1.4, 2.1, 2.8, 5.6}, {12.7, 16.3, 21.5, 27.5, 110})),
                          26.9, 48.3, {2, 2, 3, 4}),
             QList<TrussModel::Corner>{{90, 4, 322.5, 36}}),
        stacco("stacco-500c", "500 square", S::Square, 497, 50,
               lengths({0.7, 1.4, 2.8}, {16.6, 28.8, 47.8})),
        with(stacco("stacco-500cs", "500 square steel", S::Square, 497, 48.3,
                    lengths({1.4, 2.8, 5.6}, {58, 77, 152})),
             QList<TrussModel::Corner>{{90, 4, 322, 52}}),
        stacco("stacco-500800", "500/800 steel", S::Rectangle, 497, 48.3,
               lengths({1.4, 2.8, 5.6}, {88, 145, 255}), 800),
    }));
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

QList<double> TrussModel::traversesIn(double length) const {
    int n = 0;
    for (const Section &s : sections)
        if (std::abs(s.length - length) < 1)
            n = s.traverses;
    if (n <= 0) // about one every 930 mm, as the 2.80 m length has
        n = 1 + std::max(1, int(std::lround(length / 933)));
    QList<double> out;
    for (int i = 1; i + 1 < n; ++i)
        out.append(length * i / (n - 1));
    return out;
}

QList<TrussModel::Bar> TrussModel::bars(double length, const QList<double> &parts, bool startPlate) const {
    QList<Bar> out;
    if (length <= 0)
        return out;
    const float len = float(length);
    const float y = float(std::max(0.0, width - chord) / 2), z0 = float(chord / 2);
    const float z1 = shape == Tube || shape == Ladder ? z0 : float(z0 + std::max(0.0, height - chord));
    const float brace = float(braceDiameter()), rung = float(rungDiameter());
    const float frame = openBottom ? brace : float(chord * 0.5);
    const QList<QPair<double, double>> tubes = chords();
    const QList<double> at = joints(length, parts);
    // Each piece on its own: its chords stop short of the joint by the
    // seam between the two couplings, its end frames stand back from its
    // ends by a coupling's length, so where one ends and the next begins shows.
    const float seam = 2.5f; // half the gap between two pieces' couplings
    const float half = float(coupling.sleeve);
    const auto hasFrame = [&](int i) { return i > 0 || startPlate; };
    // Lacing starts at the piece's end frame, just inside its coupling (as
    // the makers' drawings show it).
    const auto inset = [&](int i) { return hasFrame(i) ? double(half) : 0.0; };
    const int last = int(at.size()) - 1;
    for (int i = 0; i < last; ++i) {
        const float a = float(at[i]) + (i > 0 ? seam : 0.f), b = float(at[i + 1]) - (i + 1 < last ? seam : 0.f);
        for (const auto &[cy, cz] : tubes)
            out.append({{a, float(cy), float(cz)}, {b, float(cy), float(cz)}, float(chord)});
    }

    const bool open = openBottom && shape == Triangle;
    if (shape != Tube) {
        const double pitch = lacingPitch();
        for (int i = 0; i + 1 < at.size(); ++i) {
            if (open)
                for (double x : traversesIn(at[i + 1] - at[i]))
                    out.append({{float(at[i] + x), -y, z0}, {float(at[i] + x), y, z0}, rung});
            // The lacing between the piece's end frames.
            const double s0 = at[i] + inset(i), s1 = at[i + 1] - inset(i + 1);
            const int panels = std::max(1, int(std::lround((s1 - s0) / pitch)));
            const double step = (s1 - s0) / panels;
            for (int k = 0; k < panels; ++k) {
                const float a = float(s0 + k * step), b = float(a + step);
                const float y0 = k % 2 ? y : -y;
                const bool even = (k % 2 == 0) != open;
                if (k > 0 && !open) { // a rung across at each node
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
                    if (!open)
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
    // At each joint: each piece's end frame across, and on every chord its
    // half of the coupling: the receivers with the pins across them, or the
    // cast forks with their pin laid across; a spigot across the seam.
    const float sleeve = float(coupling.sleeveDiameter > 0 ? coupling.sleeveDiameter : chord + 6);
    const float pin = float(coupling.pin), reach = float(chord / 2 + 10);
    for (int i = 0; i < at.size(); ++i) {
        if (i == 0 && !startPlate)
            continue;
        const float s = float(at[i]);
        if (shape != Tube) {
            for (const float side : {-1.f, 1.f}) {
                const float f = s + side * half;
                if (f < 0 || f > len)
                    continue;
                out.append({{f, -y, z0}, {f, y, z0}, open ? rung : frame});
                if (shape == Square || shape == Rectangle) {
                    out.append({{f, -y, z1}, {f, y, z1}, frame});
                    out.append({{f, -y, z0}, {f, -y, z1}, frame});
                    out.append({{f, y, z0}, {f, y, z1}, frame});
                } else if (shape == Triangle) {
                    out.append({{f, -y, z0}, {f, 0, z1}, frame});
                    out.append({{f, y, z0}, {f, 0, z1}, frame});
                }
            }
        }
        for (const auto &[cy, cz] : tubes) {
            const float y0 = float(cy), z0 = float(cz);
            if (s - seam > 0)
                out.append({{std::max(0.f, s - half), y0, z0}, {s - seam, y0, z0}, sleeve});
            if (s + seam < len)
                out.append({{s + seam, y0, z0}, {std::min(len, s + half), y0, z0}, sleeve});
            if (s - seam > 0 && s + seam < len)
                out.append({{s - seam - 1, y0, z0}, {s + seam + 1, y0, z0}, float(chord * 0.55)});
            if (coupling.kind == Coupling::Fork) {
                // Its pin through the forks across the chord, lying flat so it cannot drop out.
                out.append({{s, y0 - sleeve * 0.75f, z0}, {s, y0 + sleeve * 0.75f, z0}, pin});
                continue;
            }
            for (const float side : {-1.f, 1.f}) {
                const float x = s + side * float(coupling.pinAt);
                if (x >= 0 && x <= len)
                    out.append({{x, y0 - reach, z0}, {x, y0 + reach, z0}, pin});
            }
        }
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
