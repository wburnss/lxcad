#pragma once

#include <QByteArray>
#include <QColor>
#include <QElapsedTimer>
#include <QHash>
#include <QMatrix4x4>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QVector3D>

#include "gdtf.h"

class Library;
class Plan;
struct Fixture;

// The rig lit as DMX says: each fixture's GDTF mode read from its channels,
// its yoke and head turned on pan and tilt, its beams given their intensity,
// color, zoom and shutter. The DMX is LXCAD's own: a programmer sets values
// on the selected fixtures (intensity, position, color, zoom, strobe), and
// each fixture's channels are worked out from its GDTF mode as a console
// would send them.
class Simulator : public QObject {
    Q_OBJECT
    // On, the 3D view shows the rig as the programmer sets it; off, as drawn.
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    // Goes up whenever what the 3D view shows changes.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    // What the selected fixtures can do: { dimmer, pan: {min, max}, tilt: {min, max},
    // color: "mix" | "wheel", wheel: [colors], zoom: {min, max}, strobe: {max} }.
    Q_PROPERTY(QVariantMap controls READ controls NOTIFY selectionChanged)
    // The programmer's values on the first selected fixture.
    Q_PROPERTY(QVariantMap values READ values NOTIFY valuesChanged)
    // How many fixtures the programmer holds values for.
    Q_PROPERTY(int programmed READ programmed NOTIFY valuesChanged)

public:
    Simulator(Plan *plan, Library *library, QObject *parent = nullptr);
    ~Simulator() override;

    bool active() const { return m_active; }
    void setActive(bool active);
    int revision() const { return m_revision; }
    QVariantMap controls() const;
    QVariantMap values() const;
    int programmed() const { return int(m_values.size()); }

    // One fixture as the 3D view draws it now: { joints: [{ position,
    // rotation }] (how each joint has turned, in the fixture, Qt's axes and
    // centimetres), beams: [{ on, color, intensity, angle, length }] }.
    Q_INVOKABLE QVariantMap pose(const QString &uuid, int revision);
    // Where the beams meet the floor: [{ position, rotation, scale, color, intensity }],
    // intensity as the pool looks (dimmer the wider it spreads).
    Q_INVOKABLE QVariantList spots(int revision);

    // The programmer, on the selected fixtures: "dimmer" (0 to 1), "pan" and
    // "tilt" (degrees), "color" ("#rrggbb"), "zoom" (degrees), "strobe" (Hz, 0 open).
    Q_INVOKABLE void set(const QString &attribute, const QVariant &value);
    Q_INVOKABLE void release();     // the selection's values let go
    Q_INVOKABLE void releaseAll();
    // Turns the selected fixtures to point at a place in the 3D scene
    // (centimetres, Qt's axes); false when none of them can move.
    Q_INVOKABLE bool aimAt(const QVector3D &scenePoint);
    // Snapshots: the programmer's values kept in the plan under a name (the
    // same name again replaces it), and brought back.
    Q_INVOKABLE void storeSnapshot(const QString &name);
    Q_INVOKABLE void recallSnapshot(int index);
    Q_INVOKABLE void deleteSnapshot(int index);
    Q_INVOKABLE void renameSnapshot(int index, const QString &name);

    // A fixture's programmer values, and the DMX a universe carries now.
    QVariantMap valuesOf(const QString &uuid) const { return m_values.value(uuid); }
    // A fixture's DMX as the programmer sets it, from its first channel.
    QByteArray dmx(const QString &uuid);

    // How a fixture type in one of its modes moves and lights, its channels
    // tied to its joints and beams.
    struct Use {
        int channel = 0;
        QList<int> bytes;      // in the fixture's DMX, from 0
    };
    struct Rig {
        bool valid = false;
        QList<GdtfChannel> channels;
        struct Joint {
            QMatrix4x4 rest;
            int parent = -1;
            QList<Use> pan, tilt;
        };
        QList<Joint> joints;
        // The body a hand tilts on its yoke (GdtfType::tiltJoint), 0 for none.
        int bodyJoint = 0;
        struct Beam {
            QMatrix4x4 rest;
            int joint = 0;
            double angle = 25, radius = 0.05;
            QList<Use> uses;
        };
        QList<Beam> beams;
        QList<Use> all;        // every channel where it is, references repeated
        int frameSize = 0;
        QHash<QString, QList<QColor>> wheels;
        QHash<QString, QStringList> wheelNames, wheelMedia;
        QHash<QString, QColor> emitters;
        QString file;          // the type whose wheels these are, for its gobo images
        double punch = 1;      // how bright its beams look, from its luminous flux
    };
    const Rig &rig(const QString &type, const QString &modeName);

signals:
    void activeChanged();
    void revisionChanged();
    void selectionChanged();
    void valuesChanged();

private:
    struct BeamState {
        double intensity = 0;
        QColor color = Qt::white;
        double angle = 25;
        bool strobing = false;
        QString gobo;          // its image's URL, empty when open
    };
    struct FixtureState {
        QList<QMatrix4x4> deltas;   // each joint's turn, in the fixture (GDTF axes, meters)
        QList<BeamState> beams;
        QMatrix4x4 world;           // the fixture in the plan, meters
    };
    QByteArray encode(const Fixture &f, const Rig &rig) const;
    double reach(const QVector3D &origin, const QVector3D &direction) const;
    FixtureState evaluate(const Fixture &f);
    static QList<QMatrix4x4> deltas(const Rig &rig, const QList<double> &pan, const QList<double> &tilt);
    const Fixture *fixture(const QString &uuid) const;
    void changed();

    Plan *m_plan;
    Library *m_library;
    bool m_active = false;
    int m_revision = 0;
    QTimer m_tick;          // gathers changes into one redraw, and runs strobes
    QElapsedTimer m_clock;
    bool m_strobing = false;
    QHash<QString, Rig> m_rigs;
    QHash<QString, QVariantMap> m_values;      // the programmer: uuid -> attribute -> value
    QHash<QString, FixtureState> m_states;     // for this revision
    int m_statesRevision = -1;
    QHash<QString, int> m_index;               // uuid -> fixture index, for this plan revision
    int m_indexRevision = -1;
};
