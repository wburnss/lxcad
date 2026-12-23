#include "simulator.h"

#include "library.h"
#include "plan.h"

#include <QJsonArray>
#include <QQmlEngine>
#include <QJsonObject>
#include <QQuaternion>
#include <QRegularExpression>
#include <QUrl>

#include <algorithm>
#include <cmath>

namespace {

constexpr double kPi = 3.14159265358979323846;

// GDTF's axes (Z up, Y away) to Qt Quick 3D's (Y up, Z towards the viewer).
QMatrix4x4 toQt(const QMatrix4x4 &m) {
    QMatrix4x4 p(1, 0, 0, 0,
                 0, 0, 1, 0,
                 0, -1, 0, 0,
                 0, 0, 0, 1);
    return p * m * p.transposed();
}

QVariantMap placement(const QMatrix4x4 &gdtf) {
    const QMatrix4x4 q = toQt(gdtf);
    return {
        {QStringLiteral("position"), QVector3D(q(0, 3), q(1, 3), q(2, 3)) * 100},
        {QStringLiteral("rotation"), QQuaternion::fromRotationMatrix(q.toGenericMatrix<3, 3>())},
    };
}

bool hasFunction(const GdtfChannel &c, const QString &attribute) {
    return std::any_of(c.functions.cbegin(), c.functions.cend(), [&](const GdtfFunction &f) { return f.attribute == attribute; });
}

bool isAdditive(const QString &a) {
    return a.startsWith(QLatin1String("ColorAdd_")) || a.startsWith(QLatin1String("ColorRGB_"));
}

// The first gobo wheel's selection (not its shake, spin or rotation).
bool isGobo(const GdtfFunction &f) {
    return !f.wheel.isEmpty() && f.attribute == QLatin1String("Gobo1");
}

QString goboUrl(const QString &file, const QString &media) {
    return QStringLiteral("image://gobo/") + QString::fromLatin1(QUrl::toPercentEncoding(file)) + QLatin1Char('/')
           + QString::fromLatin1(QUrl::toPercentEncoding(media));
}

bool isWheelColor(const GdtfFunction &f) {
    static const QRegularExpression color(QStringLiteral("^Color\\d+$"));
    return !f.wheel.isEmpty() && color.match(f.attribute).hasMatch();
}

// What an LED adds when the file gives it no color of its own, by its
// attribute's last word.
QColor emitterGuess(const QString &attribute) {
    const QString k = attribute.section(QLatin1Char('_'), -1).toLower();
    if (k == QLatin1String("r") || k == QLatin1String("red")) return QColor::fromRgbF(1, 0, 0);
    if (k == QLatin1String("g") || k == QLatin1String("green")) return QColor::fromRgbF(0, 1, 0);
    if (k == QLatin1String("b") || k == QLatin1String("blue")) return QColor::fromRgbF(0, 0, 1);
    if (k == QLatin1String("ww")) return QColor::fromRgbF(1, 0.85f, 0.62f);
    if (k == QLatin1String("cw")) return QColor::fromRgbF(0.9f, 0.95f, 1);
    if (k == QLatin1String("a") || k == QLatin1String("amber")) return QColor::fromRgbF(1, 0.62f, 0);
    if (k == QLatin1String("uv")) return QColor::fromRgbF(0.35f, 0, 1);
    if (k == QLatin1String("l") || k == QLatin1String("lime") || k == QLatin1String("gy")) return QColor::fromRgbF(0.65f, 1, 0);
    if (k == QLatin1String("c") || k == QLatin1String("cyan")) return QColor::fromRgbF(0, 1, 1);
    if (k == QLatin1String("m") || k == QLatin1String("magenta")) return QColor::fromRgbF(1, 0, 1);
    if (k == QLatin1String("y") || k == QLatin1String("yellow")) return QColor::fromRgbF(1, 1, 0);
    if (k == QLatin1String("ry")) return QColor::fromRgbF(1, 0.45f, 0);
    return QColor::fromRgbF(1, 1, 1);
}

// Which of red, green, blue and white an additive channel is, for mixing a
// color: 0-2 for red, green and blue, 3 for white, -1 for the others.
int primary(const QString &attribute) {
    const QString k = attribute.section(QLatin1Char('_'), -1).toLower();
    if (k == QLatin1String("r") || k == QLatin1String("red")) return 0;
    if (k == QLatin1String("g") || k == QLatin1String("green")) return 1;
    if (k == QLatin1String("b") || k == QLatin1String("blue")) return 2;
    if (k == QLatin1String("w") || k == QLatin1String("white") || k == QLatin1String("ww") || k == QLatin1String("cw")) return 3;
    return -1;
}

// A white light's color at a color temperature, brightest component 1.
QVector3D kelvin(double k) {
    const double t = std::clamp(k, 1000.0, 40000.0) / 100;
    double r = t <= 66 ? 255 : 329.698727446 * std::pow(t - 60, -0.1332047592);
    double g = t <= 66 ? 99.4708025861 * std::log(t) - 161.1195681661 : 288.1221695283 * std::pow(t - 60, -0.0755148492);
    double b = t >= 66 ? 255 : t <= 19 ? 0 : 138.5177312231 * std::log(t - 10) - 305.0447927307;
    r = std::clamp(r, 0.0, 255.0);
    g = std::clamp(g, 0.0, 255.0);
    b = std::clamp(b, 0.0, 255.0);
    const double top = std::max({r, g, b, 1.0});
    return QVector3D(float(r / top), float(g / top), float(b / top));
}

qint64 valueAt(const QByteArray &frame, const QList<int> &bytes) {
    qint64 v = 0;
    for (int b : bytes)
        v = (v << 8) | (b >= 0 && b < frame.size() ? quint8(frame[b]) : 0);
    return v;
}

void write(QByteArray &frame, const QList<int> &bytes, qint64 value) {
    for (int i = int(bytes.size()) - 1; i >= 0; --i) {
        const int b = bytes[i];
        if (b >= 0 && b < frame.size())
            frame[b] = char(value & 0xff);
        value >>= 8;
    }
}

struct Reading {
    const GdtfFunction *function = nullptr;
    double physical = 0;
    const GdtfChannelSet *set = nullptr;
};

Reading read(const GdtfChannel &c, qint64 v) {
    Reading r;
    if (c.functions.isEmpty())
        return r;
    const int i = c.functionAt(v);
    const GdtfFunction &f = c.functions[i];
    const qint64 end = c.functionEnd(i);
    const double fraction = end > f.from ? double(v - f.from) / double(end - f.from) : 0;
    r.function = &f;
    r.physical = f.physicalFrom + std::clamp(fraction, 0.0, 1.0) * (f.physicalTo - f.physicalFrom);
    for (const GdtfChannelSet &s : f.sets)
        if (s.from <= v)
            r.set = &s;
    return r;
}

// The channel's value for `physical` in the first function `match` accepts
// whose range holds it (or comes nearest), -1 when none does.
template <typename Match>
qint64 encodePhysical(const GdtfChannel &c, Match match, double physical) {
    int best = -1;
    double bestOff = 1e300;
    for (int i = 0; i < c.functions.size(); ++i) {
        const GdtfFunction &f = c.functions[i];
        if (!match(f))
            continue;
        const double lo = std::min(f.physicalFrom, f.physicalTo), hi = std::max(f.physicalFrom, f.physicalTo);
        const double off = physical < lo ? lo - physical : physical > hi ? physical - hi : 0;
        if (off < bestOff) {
            bestOff = off;
            best = i;
        }
    }
    if (best < 0)
        return -1;
    const GdtfFunction &f = c.functions[best];
    const qint64 end = c.functionEnd(best);
    if (f.physicalTo == f.physicalFrom || end <= f.from)
        return f.from;
    const double fraction = std::clamp((physical - f.physicalFrom) / (f.physicalTo - f.physicalFrom), 0.0, 1.0);
    return f.from + qint64(std::llround(fraction * double(end - f.from)));
}

// A pan or tilt function's range in degrees. Files that leave it at GDTF's
// 0 to 1 get a common moving head's.
QPair<double, double> degrees(const GdtfFunction &f, bool pan) {
    if (f.physicalFrom == 0 && f.physicalTo == 1)
        return pan ? qMakePair(-270.0, 270.0) : qMakePair(-135.0, 135.0);
    return {f.physicalFrom, f.physicalTo};
}

double angleOf(const GdtfChannel &c, const QByteArray &frame, const QList<int> &bytes, const QString &attribute) {
    const Reading r = read(c, valueAt(frame, bytes));
    if (!r.function || r.function->attribute != attribute)
        return 0;
    const auto [from, to] = degrees(*r.function, attribute == QLatin1String("Pan"));
    const qint64 end = c.functionEnd(c.functionAt(valueAt(frame, bytes)));
    const double fraction = end > r.function->from ? double(valueAt(frame, bytes) - r.function->from) / double(end - r.function->from) : 0;
    return from + std::clamp(fraction, 0.0, 1.0) * (to - from);
}

// A level attribute's physical top: files give the dimmer or an LED as 0 to
// 1, or else as 0 to 100.
double levelTop(const GdtfChannel &c, const QString &attribute) {
    for (const GdtfFunction &f : c.functions)
        if (f.attribute == attribute) {
            const double top = std::max(std::abs(f.physicalFrom), std::abs(f.physicalTo));
            return top > 1.5 ? top : 1;
        }
    return 1;
}

// A level (0 to 1) as the channel's value, whichever scale the file uses.
qint64 encodeLevel(const GdtfChannel &c, const QString &attribute, double level) {
    return encodePhysical(c, [&](const GdtfFunction &f) { return f.attribute == attribute; }, level * levelTop(c, attribute));
}

double levelOf(const Reading &r) {
    const double top = std::max(std::abs(r.function->physicalFrom), std::abs(r.function->physicalTo));
    return std::clamp(top > 1.5 ? r.physical / top : r.physical, 0.0, 1.0);
}

// How bright a beam looks for its luminous flux, about 1 for a 10,000 lm
// light: a blinder's 25,000 lm stands out, a small LED's 1,000 does not.
double punchOf(double flux) {
    return flux > 0 ? std::clamp(std::sqrt(flux / 10000), 0.6, 1.8) : 1;
}

QVariantMap range(double lo, double hi) {
    return {{QStringLiteral("min"), std::min(lo, hi)}, {QStringLiteral("max"), std::max(lo, hi)}};
}

} // namespace

Simulator::Simulator(Plan *plan, Library *library, QObject *parent)
    : QObject(parent), m_plan(plan), m_library(library) {
    m_goboData = new GoboData;
    QQmlEngine::setObjectOwnership(m_goboData, QQmlEngine::CppOwnership);
    m_clock.start();
    // Changes gathered into one redraw a frame, and strobes kept flashing.
    m_tick.setInterval(33);
    connect(&m_tick, &QTimer::timeout, this, [this] {
        ++m_revision;
        emit revisionChanged();
        if (!m_strobing)
            m_tick.stop();
    });
    connect(m_plan, &Plan::changed, this, [this] {
        m_indexRevision = -1;
        changed();
    });
    connect(m_plan, &Plan::selectionChanged, this, [this] {
        emit selectionChanged();
        emit valuesChanged();
    });
    auto forget = [this] {
        m_rigs.clear();
        changed();
    };
    connect(m_library, &Library::typeAdded, this, forget);
    connect(m_library, &Library::countChanged, this, forget);
}

Simulator::~Simulator() { delete m_goboData; }

void Simulator::setActive(bool active) {
    if (active == m_active)
        return;
    m_active = active;
    emit activeChanged();
    changed();
}

void Simulator::changed() {
    m_statesRevision = -1;
    if (!m_tick.isActive())
        m_tick.start();
}

const Fixture *Simulator::fixture(const QString &uuid) const {
    auto *self = const_cast<Simulator *>(this);
    if (m_indexRevision != m_plan->revision() || m_indexRevision < 0) {
        self->m_index.clear();
        const QList<Fixture> &all = m_plan->fixtures();
        for (int i = 0; i < all.size(); ++i)
            self->m_index.insert(all[i].uuid, i);
        self->m_indexRevision = m_plan->revision();
    }
    const auto it = m_index.constFind(uuid);
    return it == m_index.constEnd() || *it >= m_plan->fixtures().size() ? nullptr : &m_plan->fixtures()[*it];
}

// ---- The fixture types' rigs ----------------------------------------------

const Simulator::Rig &Simulator::rig(const QString &type, const QString &modeName) {
    QString mode = modeName;
    const QString key = type + QLatin1Char('\n') + mode;
    const auto cached = m_rigs.constFind(key);
    if (cached != m_rigs.constEnd())
        return *cached;
    Rig r;
    const GdtfType *t = m_library->type(type);
    // Files trimmed by other software (Capture's, inside its MVRs) have no
    // geometry and stand-in channels; a complete file for the same fixture
    // gives both, in the mode of the same name or else of as many channels.
    const GdtfType *v = m_library->visual(type);
    if (!v)
        v = t;
    if (t && v != t && !v->modes.isEmpty()) {
        const int footprint = t->modeIndex(mode) >= 0 ? t->modes[t->modeIndex(mode)].footprint : 0;
        int mi = v->modeIndex(mode);
        for (int i = 0; mi < 0 && i < v->modes.size(); ++i)
            if (footprint > 0 && v->modes[i].footprint == footprint)
                mi = i;
        t = v;
        if (mi >= 0)
            mode = v->modes[mi].name;
    }
    if (t && !t->modes.isEmpty()) {
        int mi = t->modeIndex(mode);
        if (mi < 0)
            mi = 0;
        r.valid = true;
        r.channels = t->modes[mi].channels;
        r.wheels = t->wheels;
        r.wheelNames = t->wheelNames;
        r.wheelMedia = t->wheelMedia;
        r.file = t->fileName;
        r.punch = punchOf(t->luminousFlux > 0 ? t->luminousFlux : v->luminousFlux);
        r.emitters = t->emitterColors;
        QSet<QString> names;
        for (const GdtfJoint &j : v->joints)
            names.insert(j.geometry);
        for (const GdtfBeam &b : v->beams)
            for (const QString &n : b.chain)
                names.insert(n);
        auto shifted = [](const QList<int> &offsets, int base) {
            QList<int> out;
            for (int o : offsets)
                out.append(o - 1 + base);
            return out;
        };
        QHash<QString, Use> all;
        auto keep = [&](const Use &u) {
            QString k = QString::number(u.channel);
            for (int b : u.bytes)
                k += QLatin1Char(',') + QString::number(b);
            all.insert(k, u);
        };
        QSet<int> placed;
        for (int i = 0; i < v->joints.size(); ++i) {
            const GdtfJoint &j = v->joints[i];
            Rig::Joint joint{j.rest, j.parent, {}, {}};
            if (i > 0)
                for (int c = 0; c < r.channels.size(); ++c) {
                    if (r.channels[c].geometry != j.geometry)
                        continue;
                    const Use u{c, shifted(r.channels[c].offsets, j.inReference ? j.referenceOffset - 1 : 0)};
                    if (hasFunction(r.channels[c], QStringLiteral("Pan")))
                        joint.pan.append(u);
                    if (hasFunction(r.channels[c], QStringLiteral("Tilt")))
                        joint.tilt.append(u);
                    keep(u);
                    placed.insert(c);
                }
            r.joints.append(joint);
        }
        if (r.joints.isEmpty())
            r.joints.append(Rig::Joint());
        r.bodyJoint = v->tiltJoint < r.joints.size() ? v->tiltJoint : 0;
        for (const GdtfBeam &b : v->beams) {
            Rig::Beam beam{b.world, b.joint, b.angle, b.radius, {}};
            for (int c = 0; c < r.channels.size(); ++c) {
                const int at = int(b.chain.indexOf(r.channels[c].geometry));
                // A channel on a geometry this file doesn't have acts on every beam.
                if (at < 0 && names.contains(r.channels[c].geometry))
                    continue;
                const Use u{c, shifted(r.channels[c].offsets, at >= 0 && at < b.referenceFrom ? b.referenceOffset - 1 : 0)};
                beam.uses.append(u);
                keep(u);
                placed.insert(c);
            }
            r.beams.append(beam);
        }
        if (r.beams.isEmpty()) {
            // No beam in the file: one at the fixture's origin, every channel on it.
            Rig::Beam beam;
            beam.angle = t->beamAngle > 0 ? t->beamAngle : 25;
            for (int c = 0; c < r.channels.size(); ++c) {
                const Use u{c, shifted(r.channels[c].offsets, 0)};
                beam.uses.append(u);
                keep(u);
                placed.insert(c);
            }
            r.beams.append(beam);
        }
        // Pan and tilt on a geometry this file doesn't have: the first joints.
        for (int c = 0; c < r.channels.size(); ++c) {
            if (placed.contains(c) || names.contains(r.channels[c].geometry))
                continue;
            const Use u{c, shifted(r.channels[c].offsets, 0)};
            if (hasFunction(r.channels[c], QStringLiteral("Pan")) && r.joints.size() > 1)
                r.joints[1].pan.append(u);
            if (hasFunction(r.channels[c], QStringLiteral("Tilt")) && r.joints.size() > 1)
                r.joints.last().tilt.append(u);
            keep(u);
            placed.insert(c);
        }
        for (int c = 0; c < r.channels.size(); ++c)
            if (!placed.contains(c))
                keep({c, shifted(r.channels[c].offsets, 0)});
        r.all = all.values();
        for (const Use &u : std::as_const(r.all))
            for (int b : u.bytes)
                r.frameSize = std::max(r.frameSize, b + 1);
        r.frameSize = std::max(r.frameSize, t->modes[mi].footprint);
    }
    return *m_rigs.insert(key, r);
}

// ---- DMX in and out of a fixture -------------------------------------------

// The fixture's DMX as the programmer sets it: every channel at rest, then
// the values it was given.
QByteArray Simulator::encode(const Fixture &f, const Rig &rig) const {
    QByteArray frame(rig.frameSize, '\0');
    for (const Use &u : rig.all)
        write(frame, u.bytes, rig.channels[u.channel].initial);
    const QVariantMap values = m_values.value(f.uuid);
    if (values.isEmpty())
        return frame;
    const bool hasDimmer = std::any_of(rig.all.cbegin(), rig.all.cend(),
                                       [&](const Use &u) { return hasFunction(rig.channels[u.channel], QStringLiteral("Dimmer")); });
    bool hasWhite = false, hasAdditive = false, hasSubtractive = false;
    for (const Use &u : rig.all) {
        const QString a = rig.channels[u.channel].functions.first().attribute;
        hasAdditive = hasAdditive || isAdditive(a);
        hasWhite = hasWhite || (isAdditive(a) && primary(a) == 3);
        hasSubtractive = hasSubtractive || a.startsWith(QLatin1String("ColorSub_"));
    }
    const double dimmer = std::clamp(values.value(QStringLiteral("dimmer"), 1.0).toDouble(), 0.0, 1.0);
    const bool colored = values.contains(QStringLiteral("color"));
    const QColor color = colored ? QColor(values.value(QStringLiteral("color")).toString()) : QColor(Qt::white);
    double rgbw[4] = {color.redF(), color.greenF(), color.blueF(), 0};
    if (hasWhite) {
        rgbw[3] = std::min({rgbw[0], rgbw[1], rgbw[2]});
        for (int i = 0; i < 3; ++i)
            rgbw[i] -= rgbw[3];
    }
    const double strobe = values.value(QStringLiteral("strobe"), 0.0).toDouble();
    for (const Use &u : rig.all) {
        const GdtfChannel &c = rig.channels[u.channel];
        const QString main = c.functions.first().attribute;
        auto put = [&](qint64 v) {
            if (v >= 0)
                write(frame, u.bytes, v);
        };
        auto is = [](const QString &a) { return [a](const GdtfFunction &f) { return f.attribute == a; }; };
        if (values.contains(QStringLiteral("dimmer")) && hasFunction(c, QStringLiteral("Dimmer"))) {
            put(encodeLevel(c, QStringLiteral("Dimmer"), dimmer));
        } else if (values.contains(QStringLiteral("pan")) && hasFunction(c, QStringLiteral("Pan"))) {
            const double deg = values.value(QStringLiteral("pan")).toDouble();
            for (const GdtfFunction &fn : c.functions)
                if (fn.attribute == QLatin1String("Pan")) {
                    const auto [lo, hi] = degrees(fn, true);
                    GdtfFunction scaled = fn;
                    scaled.physicalFrom = lo;
                    scaled.physicalTo = hi;
                    GdtfChannel one = c;
                    for (GdtfFunction &g : one.functions)
                        if (g.attribute == QLatin1String("Pan"))
                            g = scaled;
                    put(encodePhysical(one, is(QStringLiteral("Pan")), deg));
                    break;
                }
        } else if (values.contains(QStringLiteral("tilt")) && hasFunction(c, QStringLiteral("Tilt"))) {
            const double deg = values.value(QStringLiteral("tilt")).toDouble();
            GdtfChannel one = c;
            for (GdtfFunction &g : one.functions)
                if (g.attribute == QLatin1String("Tilt")) {
                    const auto [lo, hi] = degrees(g, false);
                    g.physicalFrom = lo;
                    g.physicalTo = hi;
                }
            put(encodePhysical(one, is(QStringLiteral("Tilt")), deg));
        } else if (main.startsWith(QLatin1String("Shutter"))
                   && (values.contains(QStringLiteral("dimmer")) || values.contains(QStringLiteral("strobe")))) {
            if (strobe > 0) {
                put(encodePhysical(c, [](const GdtfFunction &fn) {
                    return fn.attribute.startsWith(QLatin1String("Shutter")) && fn.attribute.endsWith(QLatin1String("Strobe"));
                }, strobe));
            } else {
                // Open: the step named so, else the function.
                qint64 open = -1;
                for (const GdtfFunction &fn : c.functions)
                    if (fn.attribute.startsWith(QLatin1String("Shutter")))
                        for (const GdtfChannelSet &s : fn.sets)
                            if (open < 0 && s.name.contains(QLatin1String("open"), Qt::CaseInsensitive))
                                open = s.from;
                for (const GdtfFunction &fn : c.functions)
                    if (open < 0 && fn.attribute.startsWith(QLatin1String("Shutter")) && !fn.attribute.contains(QLatin1String("Strobe"))
                        && fn.name.contains(QLatin1String("open"), Qt::CaseInsensitive) && !fn.name.contains(QLatin1String("close"), Qt::CaseInsensitive))
                        open = fn.from;
                put(open);
            }
        } else if (isAdditive(main) && (colored || (!hasDimmer && values.contains(QStringLiteral("dimmer"))))) {
            const int p = primary(main);
            const double level = (colored ? (p >= 0 ? rgbw[p] : 0.0) : 1.0) * (hasDimmer ? 1.0 : dimmer);
            put(encodeLevel(c, main, level));
        } else if (colored && main.startsWith(QLatin1String("ColorSub_"))) {
            const QString k = main.section(QLatin1Char('_'), -1);
            const double v = k == QLatin1String("C") ? 1 - color.redF() : k == QLatin1String("M") ? 1 - color.greenF()
                           : k == QLatin1String("Y") ? 1 - color.blueF() : 0;
            put(encodeLevel(c, main, v));
        } else if (colored && isWheelColor(c.functions.first())) {
            // The nearest filter on the wheel, or none where the light mixes its own.
            const QList<QColor> filters = rig.wheels.value(c.functions.first().wheel);
            int best = 1;
            if (!hasSubtractive && !hasAdditive) {
                double bestDistance = 1e9;
                for (int i = 0; i < filters.size(); ++i) {
                    const QColor &w = filters[i];
                    const double d = std::pow(w.redF() - color.redF(), 2) + std::pow(w.greenF() - color.greenF(), 2)
                                     + std::pow(w.blueF() - color.blueF(), 2);
                    if (d < bestDistance) {
                        bestDistance = d;
                        best = i + 1;
                    }
                }
            }
            for (const GdtfChannelSet &s : c.functions.first().sets)
                if (s.wheelSlot == best) {
                    put(s.from);
                    break;
                }
        } else if (values.contains(QStringLiteral("gobo")) && std::any_of(c.functions.cbegin(), c.functions.cend(), isGobo)) {
            // Its slot, still: the first step that holds it.
            const int slot = values.value(QStringLiteral("gobo")).toInt();
            qint64 at = -1;
            for (const GdtfFunction &fn : c.functions)
                if (isGobo(fn))
                    for (const GdtfChannelSet &s : fn.sets)
                        if (at < 0 && s.wheelSlot == slot)
                            at = s.from;
            put(at);
        } else if (values.contains(QStringLiteral("zoom")) && hasFunction(c, QStringLiteral("Zoom"))) {
            put(encodePhysical(c, is(QStringLiteral("Zoom")), values.value(QStringLiteral("zoom")).toDouble()));
        }
    }
    return frame;
}

QList<QMatrix4x4> Simulator::deltas(const Rig &rig, const QList<double> &pan, const QList<double> &tilt) {
    QList<QMatrix4x4> out(rig.joints.size());
    for (int j = 1; j < rig.joints.size(); ++j) {
        const Rig::Joint &joint = rig.joints[j];
        const QMatrix4x4 parent = joint.parent >= 0 && joint.parent < j ? out[joint.parent] : QMatrix4x4();
        QMatrix4x4 turn;
        turn.rotate(float(pan.value(j)), 0, 0, 1);
        turn.rotate(float(tilt.value(j)), 1, 0, 0);
        out[j] = parent * joint.rest * turn * joint.rest.inverted();
    }
    return out;
}

Simulator::FixtureState Simulator::evaluate(const Fixture &f) {
    FixtureState state;
    state.world.translate(float(f.pos.x() / 1000), float(f.pos.y() / 1000), float(f.z / 1000));
    const Rig &r = rig(f.type, f.mode);
    // A body a hand tilts on its yoke turns alone; any other fixture whole.
    state.world.rotate(r.bodyJoint > 0 ? f.orientationUntilted() : f.orientation());
    if (!r.valid)
        return state;
    const QByteArray frame = encode(f, r);
    QList<double> pan(r.joints.size()), tilt(r.joints.size());
    for (int j = 1; j < r.joints.size(); ++j) {
        if (!r.joints[j].pan.isEmpty())
            pan[j] = angleOf(r.channels[r.joints[j].pan.first().channel], frame, r.joints[j].pan.first().bytes, QStringLiteral("Pan"));
        if (!r.joints[j].tilt.isEmpty())
            tilt[j] = angleOf(r.channels[r.joints[j].tilt.first().channel], frame, r.joints[j].tilt.first().bytes, QStringLiteral("Tilt"));
    }
    if (r.bodyJoint > 0)
        tilt[r.bodyJoint] = f.tilt;
    state.deltas = deltas(r, pan, tilt);
    const double now = m_clock.elapsed() / 1000.0;
    for (const Rig::Beam &b : r.beams) {
        BeamState s;
        double dimmer = 1, shutter = 1, iris = 1;
        QVector3D add, filter(1, 1, 1);
        bool additive = false;
        s.angle = b.angle;
        for (const Use &u : b.uses) {
            const GdtfChannel &c = r.channels[u.channel];
            const Reading rd = read(c, valueAt(frame, u.bytes));
            if (!rd.function)
                continue;
            const QString &a = rd.function->attribute;
            if (a == QLatin1String("Dimmer")) {
                dimmer *= levelOf(rd);
            } else if (a.startsWith(QLatin1String("Shutter"))) {
                if (a.contains(QLatin1String("Strobe"))) {
                    const double hz = rd.physical > 0 ? std::min(rd.physical, 25.0) : 5;
                    s.strobing = true;
                    shutter *= std::fmod(now * hz, 1.0) < 0.35 ? 1 : 0;
                } else if (rd.set && rd.set->name.contains(QLatin1String("close"), Qt::CaseInsensitive)) {
                    shutter = 0;
                }
            } else if (isAdditive(a)) {
                additive = true;
                const QColor e = r.emitters.value(rd.function->emitter, emitterGuess(a));
                add += QVector3D(float(e.redF()), float(e.greenF()), float(e.blueF())) * float(levelOf(rd));
            } else if (a.startsWith(QLatin1String("ColorSub_"))) {
                const QString k = a.section(QLatin1Char('_'), -1);
                const float v = 1 - float(levelOf(rd));
                if (k == QLatin1String("C")) filter.setX(filter.x() * v);
                else if (k == QLatin1String("M")) filter.setY(filter.y() * v);
                else if (k == QLatin1String("Y")) filter.setZ(filter.z() * v);
            } else if (isWheelColor(*rd.function)) {
                const QList<QColor> wheel = r.wheels.value(rd.function->wheel);
                const int slot = rd.set ? rd.set->wheelSlot : 0;
                if (slot > 0 && slot <= wheel.size()) {
                    const QColor &w = wheel[slot - 1];
                    filter *= QVector3D(float(w.redF()), float(w.greenF()), float(w.blueF()));
                }
            } else if (isGobo(*rd.function)) {
                const int slot = rd.set ? rd.set->wheelSlot : 0;
                const QString media = r.wheelMedia.value(rd.function->wheel).value(slot - 1);
                if (slot > 0 && !media.isEmpty())
                    s.gobo = goboUrl(r.file, media);
            } else if (a == QLatin1String("CTO") || a == QLatin1String("CTC") || a == QLatin1String("CTB")) {
                if (rd.physical > 1000)
                    filter *= kelvin(rd.physical) / kelvin(6500);
            } else if (a == QLatin1String("Zoom")) {
                if (std::abs(rd.function->physicalTo - rd.function->physicalFrom) > 1.5)
                    s.angle = std::clamp(rd.physical, 0.5, 120.0);
            } else if (a == QLatin1String("Iris")) {
                if (std::max(rd.function->physicalFrom, rd.function->physicalTo) <= 1)
                    iris = std::clamp(rd.physical, 0.1, 1.0);
            }
        }
        QVector3D rgb = additive ? add : QVector3D(1, 0.97f, 0.9f);
        double level = dimmer * shutter;
        if (additive) {
            const float top = std::max({rgb.x(), rgb.y(), rgb.z()});
            level *= std::min(1.0f, top);
            rgb = top > 0 ? rgb / top : QVector3D(1, 1, 1);
        }
        rgb *= filter;
        const float top = std::max({rgb.x(), rgb.y(), rgb.z()});
        level *= top;
        if (top > 0)
            rgb /= top;
        s.intensity = std::clamp(level, 0.0, 1.0);
        s.color = QColor::fromRgbF(rgb.x(), rgb.y(), rgb.z());
        s.angle *= iris;
        state.beams.append(s);
    }
    return state;
}

// ---- What the 3D view draws ------------------------------------------------

// How far along a ray (meters, plan axes) it meets what light falls on: the
// top of a box on the plan (a stage, a riser) or else the floor; -1 when it
// meets neither.
double Simulator::reach(const QVector3D &o, const QVector3D &d, bool *onUpright, QVector3D *normal) const {
    double best = d.z() < -1e-4 && o.z() > 0 ? -o.z() / d.z() : -1;
    // Props (people, furniture) aside: their shadows show where they stand.
    for (const Tape &t : m_plan->tapes()) {
        if (!t.isBox() || !t.onPlan() || t.isProp())
            continue;
        const double top = (t.base + t.tall) / 1000;
        if (d.z() > -1e-4 || o.z() <= top)
            continue;
        const double k = (top - o.z()) / d.z();
        if (best >= 0 && k >= best)
            continue;
        // Inside its outline, a rectangle's or any other (mm).
        const QPointF at((o.x() + d.x() * k) * 1000, (o.y() + d.y() * k) * 1000);
        if (t.outline().containsPoint(at, Qt::OddEvenFill))
            best = k;
    }
    const double flat = best;
    QVector3D face(0, 0, 1);
    // Upright faces: a drape (along its line), a box's sides (a wall's, a riser's).
    // A beam stops on the first; a gobo cast on it then lights nothing behind.
    auto upright = [&](const QPointF &p, const QPointF &q, double low, double high) {
        const QVector2D a(float(p.x() / 1000), float(p.y() / 1000)), e(float((q.x() - p.x()) / 1000), float((q.y() - p.y()) / 1000));
        const QVector2D o2(o.x(), o.y()), d2(d.x(), d.y());
        const float den = d2.x() * e.y() - d2.y() * e.x();
        if (std::abs(den) < 1e-6f)
            return;
        const QVector2D w = a - o2;
        const double k = (w.x() * e.y() - w.y() * e.x()) / den;   // along the beam
        const double s = (w.x() * d2.y() - w.y() * d2.x()) / den; // along the face
        if (k <= 0.05 || s < 0 || s > 1 || (best >= 0 && k >= best))
            return;
        const double z = o.z() + d.z() * k;
        if (z >= low / 1000 && z <= high / 1000) {
            best = k;
            face = QVector3D(e.y(), -e.x(), 0).normalized();
        }
    };
    for (const Tape &t : m_plan->tapes()) {
        if (!t.onPlan() || t.isProp())
            continue;
        if (t.kind == QLatin1String("drape")) {
            upright(t.a, t.b, t.base, t.base + t.tall);
        } else if (t.isBox()) {
            const QPolygonF ring = t.outline();
            for (int i = 0; i < ring.size(); ++i)
                if (ring[i] != ring[(i + 1) % ring.size()])
                    upright(ring[i], ring[(i + 1) % ring.size()], t.base, t.base + t.tall);
        }
    }
    if (onUpright)
        *onUpright = best != flat;
    if (normal)
        *normal = face;
    return best;
}

// How far along a beam it still lights: as far as the farthest thing its rays
// meet, the axis and rays round the cone, at its edge and half way (a wide beam
// at a slant meets the floor near on one side, a stage far off on the other; a
// column in its middle leaves the rest of it going on); a little past, onto what
// the pool spills on. Rays meeting nothing are left out: -1 when all do.
double Simulator::farReach(const QVector3D &o, const QVector3D &d, const QVector3D &across, double tanHalf, double lens) const
{
    const QVector3D up = QVector3D::crossProduct(d, across);
    double farthest = -1;
    for (int k = 0; k < 17; ++k) {
        QVector3D from = o, dir = d;
        if (k > 0) {
            const double turn = (k - 1) % 8 * kPi / 4, edge = k <= 8 ? 0.98 : 0.5;
            const QVector3D side = across * float(std::cos(turn)) + up * float(std::sin(turn));
            from = o + side * float(lens * edge);
            dir = (d + side * float(tanHalf * edge)).normalized();
        }
        bool upright = false;
        QVector3D normal(0, 0, 1);
        const double hit = reach(from, dir, &upright, &normal);
        if (hit < 0)
            continue;
        const double along = QVector3D::dotProduct(from + dir * float(hit) - o, d);
        // Past it: on a floor or a stage's top, its edge's spill to the floor below.
        farthest = std::max(farthest, along + (upright ? 0.05 : 1.5));
    }
    return farthest;
}

QVariantMap Simulator::pose(const QString &uuid, int) {
    if (!m_active)
        return {};
    if (m_statesRevision != m_revision) {
        m_states.clear();
        m_strobing = false;
        m_statesRevision = m_revision;
    }
    const Fixture *f = fixture(uuid);
    if (!f)
        return {};
    auto it = m_states.find(uuid);
    if (it == m_states.end()) {
        it = m_states.insert(uuid, evaluate(*f));
        for (const BeamState &b : it->beams)
            if (b.strobing && !m_strobing) {
                m_strobing = true;
                if (!m_tick.isActive())
                    m_tick.start();
            }
    }
    const FixtureState &s = *it;
    const Rig &r = rig(f->type, f->mode);
    QVariantList joints, beams;
    for (const QMatrix4x4 &d : s.deltas)
        joints.append(placement(d));
    for (int i = 0; i < s.beams.size() && i < r.beams.size(); ++i) {
        const BeamState &b = s.beams[i];
        const QMatrix4x4 m = s.world * s.deltas.value(r.beams[i].joint) * r.beams[i].rest;
        const QVector3D o = m.map(QVector3D()), d = m.mapVector(QVector3D(0, 0, -1)).normalized();
        // To the farthest its light goes, or 12 m out when it misses all:
        // what is nearer (a column in it, the floor under one side) hides the
        // rest of it, drawn after the scene.
        QVector3D across = m.mapVector(QVector3D(1, 0, 0));
        across = (across - d * QVector3D::dotProduct(across, d)).normalized();
        const double hit = farReach(o, d, across, std::tan(std::min(80.0, b.angle) / 2 * kPi / 180), r.beams[i].radius);
        const double t = hit >= 0 ? std::min(41.5, hit) : 12.0;
        // Its throw, along its axis: how far its light spreads, for its brightness.
        const double axis = reach(o, d);
        const double thrown = axis >= 0 ? std::min(t, axis) : t;
        beams.append(QVariantMap{
            {QStringLiteral("on"), b.intensity > 0.01},
            {QStringLiteral("color"), b.color},
            {QStringLiteral("intensity"), b.intensity},
            {QStringLiteral("angle"), b.angle},
            {QStringLiteral("length"), std::max(0.5, t) * 100},
            {QStringLiteral("throw"), std::max(0.5, thrown) * 100},
            {QStringLiteral("punch"), r.punch},
            {QStringLiteral("gobo"), b.gobo},
        });
    }
    return {{QStringLiteral("joints"), joints}, {QStringLiteral("beams"), beams}};
}

QVariantList Simulator::spots(int revision) {
    QVariantList out;
    if (!m_active)
        return out;
    for (const Fixture &f : m_plan->fixtures()) {
        pose(f.uuid, revision);
        const auto it = m_states.constFind(f.uuid);
        if (it == m_states.constEnd())
            continue;
        const Rig &r = rig(f.type, f.mode);
        // Many-celled fixtures: one spot for the lot would do, the first cells stand for it.
        const int n = std::min<int>(int(it->beams.size()), 16);
        for (int i = 0; i < n && i < r.beams.size() && out.size() < 600; ++i) {
            const BeamState &b = it->beams[i];
            if (b.intensity <= 0.02)
                continue;
            const QMatrix4x4 m = it->world * it->deltas.value(r.beams[i].joint) * r.beams[i].rest;
            const QVector3D o = m.map(QVector3D()), d = m.mapVector(QVector3D(0, 0, -1)).normalized();
            if (d.z() > -0.05)
                continue;
            bool upright = false;
            const double t = reach(o, d, &upright);
            // A pool lies on a floor or a stage's top; on a drape or a wall, only a gobo is cast.
            if (t < 0 || t > 40 || upright)
                continue;
            const QVector3D hit = o + d * float(t);
            const double radius = std::tan(b.angle / 2 * kPi / 180) * t + r.beams[i].radius;
            // Grazing beams spread long; past three times as long as wide they fade out anyway.
            const double across = std::max(0.33, double(std::abs(d.z())));
            const double heading = std::atan2(double(d.y()), double(d.x())) * 180 / kPi;
            const QQuaternion turn = QQuaternion::fromAxisAndAngle(0, 1, 0, float(heading))
                                     * QQuaternion::fromAxisAndAngle(1, 0, 0, -90);
            out.append(QVariantMap{
                {QStringLiteral("position"), QVector3D(hit.x() * 100, hit.z() * 100 + 0.6f, -hit.y() * 100)},
                {QStringLiteral("rotation"), turn},
                {QStringLiteral("scale"), QVector3D(float(radius / across * 2), float(radius * 2), 1)},
                {QStringLiteral("color"), b.color},
                {QStringLiteral("gobo"), b.gobo},
                // As light on a floor: the same light over a bigger pool is dimmer.
                // A gobo lets through only its pattern, which carries the light then.
                // Spread wide, it fades, but less than the area grows: the eye
                // sees a blinder's flood still bright.
                {QStringLiteral("intensity"), std::min(b.gobo.isEmpty() ? 0.8 : 0.95,
                                                       (b.gobo.isEmpty() ? 0.9 : 3.5) * r.punch * b.intensity / (1 + radius / 2.5 / across))
                                                  / std::sqrt(std::max(1.0, double(it->beams.size())))},
            });
        }
    }
    return out;
}

int Simulator::goboRow(const QString &uuid, int beam, int revision) {
    gobos(revision);
    return m_goboRows.value(uuid + QLatin1Char('/') + QString::number(beam), -1);
}

QVariantList Simulator::shadowCameras(int revision) {
    gobos(revision);
    return m_shadowCameras;
}

int Simulator::gobos(int revision) {
    // Once a revision: the effect, the cones and the shadow cameras all ask.
    if (revision == m_gobosRevision && m_active == m_gobosActive)
        return m_goboCount;
    m_gobosRevision = revision;
    m_gobosActive = m_active;
    QList<GoboData::Beam> beams;
    QStringList images;
    m_shadowCameras.clear();
    m_goboRows.clear();
    if (m_active) {
        // Plan metres to the scene's centimetres, Y up, the audience at +Z.
        const auto scene = [](const QVector3D &v) { return QVector3D(v.x(), v.z(), -v.y()); };
        for (const Fixture &f : m_plan->fixtures()) {
            pose(f.uuid, revision);
            const auto it = m_states.constFind(f.uuid);
            if (it == m_states.constEnd())
                continue;
            const Rig &r = rig(f.type, f.mode);
            const int n = int(std::min(it->beams.size(), r.beams.size()));
            for (int i = 0; i < n && beams.size() < 256; ++i) {
                const BeamState &b = it->beams[i];
                if (b.gobo.isEmpty() || b.intensity <= 0.02)
                    continue;
                int slot = int(images.indexOf(b.gobo));
                if (slot < 0) {
                    if (images.size() >= 8)
                        continue;
                    slot = int(images.size());
                    images.append(b.gobo);
                }
                const QMatrix4x4 m = it->world * it->deltas.value(r.beams[i].joint) * r.beams[i].rest;
                const QVector3D o = m.map(QVector3D()), d = m.mapVector(QVector3D(0, 0, -1)).normalized();
                const double tanHalf = std::tan(std::min(80.0, b.angle) / 2 * kPi / 180);
                QVector3D across = m.mapVector(QVector3D(1, 0, 0));
                across = (across - d * QVector3D::dotProduct(across, d)).normalized();
                const QVector3D up = QVector3D::crossProduct(d, across);
                const double lens = r.beams[i].radius;
                const double farthest = farReach(o, d, across, tanHalf, lens);
                const double t = farthest >= 0 ? std::min(41.5, farthest) : 40.0;
                const double strength = std::min(1.2, 3.5 * r.punch * b.intensity) / std::sqrt(std::max(1.0, double(it->beams.size())));
                GoboData::Beam g;
                g.origin = scene(o) * 100;
                g.direction = scene(d);
                g.across = scene(across);
                g.tanHalf = float(tanHalf);
                g.lensRadius = float(r.beams[i].radius * 100);
                g.reach = float(t * 100);
                g.tint = QVector4D(float(b.color.redF() * strength), float(b.color.greenF() * strength),
                                   float(b.color.blueF() * strength), float(slot));
                // Its shadows: a camera at the lens looking down the beam, a little
                // wider than it, across to the right and up (across × direction) up.
                if (m_shadowCameras.size() < kShadowTiles) {
                    const double half = std::atan(tanHalf + lens / std::max(0.5, t)) * 1.08;
                    g.shadowTan = float(std::tan(half));
                    g.shadowTile = float(m_shadowCameras.size());
                    // Its shadows stop it where something is in the way: no need to cut it short.
                    g.reach = 50000;
                    const QVector3D x = scene(across), z = -scene(d), y = QVector3D::crossProduct(z, x);
                    m_shadowCameras.append(QVariantMap{
                        {QStringLiteral("tile"), int(m_shadowCameras.size())},
                        {QStringLiteral("position"), scene(o) * 100},
                        {QStringLiteral("rotation"), QQuaternion::fromAxes(x, y, z)},
                        {QStringLiteral("fov"), half * 2 * 180 / kPi},
                    });
                }
                m_goboRows.insert(f.uuid + QLatin1Char('/') + QString::number(i), int(beams.size()));
                beams.append(g);
            }
        }
    }
    m_goboData->setBeams(beams);
    if (images != m_goboImages) {
        m_goboImages = images;
        emit goboImagesChanged();
    }
    m_goboCount = int(beams.size());
    return m_goboCount;
}

// ---- The programmer --------------------------------------------------------

QVariantMap Simulator::controls() const {
    auto *self = const_cast<Simulator *>(this);
    QVariantMap out;
    int fixtures = 0;
    double panLo = 1e9, panHi = -1e9, tiltLo = 1e9, tiltHi = -1e9, zoomLo = 1e9, zoomHi = -1e9, strobeHi = 0;
    bool dimmer = false, mix = false, wheel = false;
    QVariantList wheelColors, gobos;
    for (const QString &uuid : m_plan->selection()) {
        const Fixture *f = fixture(uuid);
        if (!f)
            continue;
        const Rig &r = self->rig(f->type, f->mode);
        if (!r.valid)
            continue;
        ++fixtures;
        for (const Use &u : r.all) {
            const GdtfChannel &c = r.channels[u.channel];
            for (const GdtfFunction &fn : c.functions) {
                const QString &a = fn.attribute;
                if (a == QLatin1String("Dimmer"))
                    dimmer = true;
                else if (isAdditive(a) || a.startsWith(QLatin1String("ColorSub_"))) {
                    mix = true;
                    dimmer = dimmer || isAdditive(a);
                }
                else if (a == QLatin1String("Pan")) {
                    const auto [lo, hi] = degrees(fn, true);
                    panLo = std::min({panLo, lo, hi});
                    panHi = std::max({panHi, lo, hi});
                } else if (a == QLatin1String("Tilt")) {
                    const auto [lo, hi] = degrees(fn, false);
                    tiltLo = std::min({tiltLo, lo, hi});
                    tiltHi = std::max({tiltHi, lo, hi});
                } else if (a == QLatin1String("Zoom") && std::abs(fn.physicalTo - fn.physicalFrom) > 1.5) {
                    zoomLo = std::min({zoomLo, fn.physicalFrom, fn.physicalTo});
                    zoomHi = std::max({zoomHi, fn.physicalFrom, fn.physicalTo});
                } else if (a.startsWith(QLatin1String("Shutter")) && a.endsWith(QLatin1String("Strobe"))) {
                    strobeHi = std::max({strobeHi, fn.physicalFrom, fn.physicalTo});
                } else if (isGobo(fn) && gobos.isEmpty()) {
                    // The first light's gobos: [{slot, name, image}], 1 on.
                    const QStringList names = r.wheelNames.value(fn.wheel), media = r.wheelMedia.value(fn.wheel);
                    for (int i = 0; i < names.size(); ++i) {
                        const bool held = std::any_of(fn.sets.cbegin(), fn.sets.cend(),
                                                      [&](const GdtfChannelSet &s) { return s.wheelSlot == i + 1; });
                        if (held)
                            gobos.append(QVariantMap{{QStringLiteral("slot"), i + 1},
                                                     {QStringLiteral("name"), names[i]},
                                                     {QStringLiteral("image"), media[i].isEmpty() ? QString() : goboUrl(r.file, media[i])}});
                    }
                } else if (isWheelColor(fn) && fn.attribute == QLatin1String("Color1")) {
                    if (!wheel)
                        for (const QColor &w : r.wheels.value(fn.wheel))
                            wheelColors.append(w.name());
                    wheel = true;
                }
            }
        }
    }
    out.insert(QStringLiteral("fixtures"), fixtures);
    out.insert(QStringLiteral("dimmer"), dimmer);
    if (panHi > panLo)
        out.insert(QStringLiteral("pan"), range(panLo, panHi));
    if (tiltHi > tiltLo)
        out.insert(QStringLiteral("tilt"), range(tiltLo, tiltHi));
    if (zoomHi > zoomLo)
        out.insert(QStringLiteral("zoom"), range(zoomLo, zoomHi));
    if (strobeHi > 0)
        out.insert(QStringLiteral("strobe"), QVariantMap{{QStringLiteral("max"), std::min(strobeHi, 25.0)}});
    if (mix || wheel)
        out.insert(QStringLiteral("color"), mix ? QStringLiteral("mix") : QStringLiteral("wheel"));
    if (wheel)
        out.insert(QStringLiteral("wheel"), wheelColors);
    if (gobos.size() > 1)
        out.insert(QStringLiteral("gobos"), gobos);
    return out;
}

QVariantMap Simulator::values() const {
    for (const QString &uuid : m_plan->selection())
        if (fixture(uuid))
            return m_values.value(uuid);
    return {};
}

void Simulator::set(const QString &attribute, const QVariant &value) {
    bool any = false;
    for (const QString &uuid : m_plan->selection()) {
        if (!fixture(uuid))
            continue;
        QVariantMap &v = m_values[uuid];
        if (attribute == QLatin1String("color"))
            v.insert(attribute, QColor(value.toString()).name());
        else
            v.insert(attribute, value.toDouble());
        any = true;
    }
    if (!any)
        return;
    emit valuesChanged();
    changed();
}

void Simulator::release() {
    bool any = false;
    for (const QString &uuid : m_plan->selection())
        any = m_values.remove(uuid) > 0 || any;
    if (!any)
        return;
    emit valuesChanged();
    changed();
}

void Simulator::releaseAll() {
    if (m_values.isEmpty())
        return;
    m_values.clear();
    emit valuesChanged();
    changed();
}

QByteArray Simulator::dmx(const QString &uuid) {
    const Fixture *f = fixture(uuid);
    if (!f)
        return {};
    const Rig &r = rig(f->type, f->mode);
    return r.valid ? encode(*f, r) : QByteArray();
}

bool Simulator::aimAt(const QVector3D &scenePoint) {
    const QVector3D target(scenePoint.x() / 100, -scenePoint.z() / 100, scenePoint.y() / 100);
    bool any = false;
    for (const QString &uuid : m_plan->selection()) {
        const Fixture *f = fixture(uuid);
        if (!f)
            continue;
        const Rig &r = rig(f->type, f->mode);
        if (!r.valid || r.beams.isEmpty())
            continue;
        // The joint pan turns and the one tilt turns, and how far each goes.
        int panJoint = -1, tiltJoint = -1;
        double panLo = 0, panHi = 0, tiltLo = 0, tiltHi = 0;
        for (int j = 1; j < r.joints.size(); ++j) {
            if (panJoint < 0 && !r.joints[j].pan.isEmpty())
                for (const GdtfFunction &fn : r.channels[r.joints[j].pan.first().channel].functions)
                    if (fn.attribute == QLatin1String("Pan")) {
                        panJoint = j;
                        std::tie(panLo, panHi) = degrees(fn, true);
                        break;
                    }
            if (tiltJoint < 0 && !r.joints[j].tilt.isEmpty())
                for (const GdtfFunction &fn : r.channels[r.joints[j].tilt.first().channel].functions)
                    if (fn.attribute == QLatin1String("Tilt")) {
                        tiltJoint = j;
                        std::tie(tiltLo, tiltHi) = degrees(fn, false);
                        break;
                    }
        }
        if (panJoint < 0 && tiltJoint < 0)
            continue;
        if (panLo > panHi)
            std::swap(panLo, panHi);
        if (tiltLo > tiltHi)
            std::swap(tiltLo, tiltHi);
        QMatrix4x4 world;
        world.translate(float(f->pos.x() / 1000), float(f->pos.y() / 1000), float(f->z / 1000));
        world.rotate(f->orientation());
        const QVariantMap now = m_values.value(uuid);
        const double panNow = now.value(QStringLiteral("pan"), 0.0).toDouble(), tiltNow = now.value(QStringLiteral("tilt"), 0.0).toDouble();
        const Rig::Beam &beam = r.beams.first();
        // How far off the beam points, plus a little for turning far from
        // where it is: of the ways to get there, the nearest.
        auto miss = [&](double p, double t) {
            QList<double> pan(r.joints.size()), tilt(r.joints.size());
            if (panJoint > 0)
                pan[panJoint] = p;
            if (tiltJoint > 0)
                tilt[tiltJoint] = t;
            const QMatrix4x4 m = world * deltas(r, pan, tilt).value(beam.joint) * beam.rest;
            const QVector3D o = m.map(QVector3D()), d = m.mapVector(QVector3D(0, 0, -1)).normalized();
            const double cosine = std::clamp(double(QVector3D::dotProduct(d, (target - o).normalized())), -1.0, 1.0);
            return std::acos(cosine) + 0.00002 * (std::abs(p - panNow) + std::abs(t - tiltNow));
        };
        if (panJoint < 0)
            panLo = panHi = 0;
        if (tiltJoint < 0)
            tiltLo = tiltHi = 0;
        // Every 4 degrees over the whole range, then closer in round the best.
        double bestP = std::clamp(panNow, panLo, panHi), bestT = std::clamp(tiltNow, tiltLo, tiltHi);
        double best = miss(bestP, bestT), step = 4;
        for (double p = panLo; p <= panHi + 1e-9; p += step)
            for (double t = tiltLo; t <= tiltHi + 1e-9; t += step) {
                const double e = miss(p, t);
                if (e < best) {
                    best = e;
                    bestP = p;
                    bestT = t;
                }
            }
        for (int round = 0; round < 3; ++round) {
            const double s = step / 8, cp = bestP, ct = bestT;
            for (int i = -8; i <= 8; ++i)
                for (int k = -8; k <= 8; ++k) {
                    const double p = std::clamp(cp + i * s, panLo, panHi), t = std::clamp(ct + k * s, tiltLo, tiltHi);
                    const double e = miss(p, t);
                    if (e < best) {
                        best = e;
                        bestP = p;
                        bestT = t;
                    }
                }
            step = s;
        }
        QVariantMap &v = m_values[uuid];
        if (panJoint > 0)
            v.insert(QStringLiteral("pan"), std::round(bestP * 100) / 100);
        if (tiltJoint > 0)
            v.insert(QStringLiteral("tilt"), std::round(bestT * 100) / 100);
        any = true;
    }
    if (any) {
        emit valuesChanged();
        changed();
    }
    return any;
}

void Simulator::storeSnapshot(const QString &name) {
    const QString n = name.trimmed();
    if (n.isEmpty())
        return;
    QJsonObject values;
    for (auto it = m_values.cbegin(); it != m_values.cend(); ++it)
        if (fixture(it.key()))
            values.insert(it.key(), QJsonObject::fromVariantMap(*it));
    QJsonArray snapshots = QJsonArray::fromVariantList(m_plan->snapshots());
    const QJsonObject snapshot{{QStringLiteral("name"), n}, {QStringLiteral("values"), values}};
    for (int i = 0; i < snapshots.size(); ++i)
        if (snapshots[i].toObject().value(QStringLiteral("name")).toString() == n) {
            snapshots[i] = snapshot;
            m_plan->setSnapshots(snapshots);
            return;
        }
    snapshots.append(snapshot);
    m_plan->setSnapshots(snapshots);
}

void Simulator::recallSnapshot(int index) {
    const QVariantList snapshots = m_plan->snapshots();
    if (index < 0 || index >= snapshots.size())
        return;
    const QVariantMap values = snapshots[index].toMap().value(QStringLiteral("values")).toMap();
    m_values.clear();
    for (auto it = values.cbegin(); it != values.cend(); ++it)
        m_values.insert(it.key(), it->toMap());
    emit valuesChanged();
    changed();
}

void Simulator::deleteSnapshot(int index) {
    QJsonArray snapshots = QJsonArray::fromVariantList(m_plan->snapshots());
    if (index < 0 || index >= snapshots.size())
        return;
    snapshots.removeAt(index);
    m_plan->setSnapshots(snapshots);
}

void Simulator::renameSnapshot(int index, const QString &name) {
    QJsonArray snapshots = QJsonArray::fromVariantList(m_plan->snapshots());
    if (index < 0 || index >= snapshots.size() || name.trimmed().isEmpty())
        return;
    QJsonObject snapshot = snapshots[index].toObject();
    snapshot.insert(QStringLiteral("name"), name.trimmed());
    snapshots[index] = snapshot;
    m_plan->setSnapshots(snapshots);
}
