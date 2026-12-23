#pragma once

#include <QColor>
#include <QList>
#include <QPainterPath>
#include <QString>
#include <QVector2D>
#include <QVector3D>

#include <array>

struct Tape;
namespace ModelImport {
struct Model;
}

// Props: people, musicians and furniture to set on a plan, modelled here from
// smooth volumes (limbs shaped as a mannequin's, rounded blocks, turned
// shells) rather than read from files. A prop is a box of role "prop" with a
// model; its model stretched to the box, so a table is made longer as a box
// is. It faces -Y, the audience, turned as the box is.
namespace Props {
// What each part of a prop is, for its color: clothes (or wood, upholstery),
// skin, black (shoes, hair, stands, legs), an instrument's or a cushion's
// color, metal (cymbals, chrome).
enum Part { Body, Skin, Dark, Accent, Metal, PartCount };
}

struct PropModel {
    QString id;
    QString category; // "people", "musicians" or "furniture"
    std::array<QColor, Props::PartCount> colors;
    static const QList<PropModel> &all();
    static const PropModel *find(const QString &id);
};

// A prop's shape: its triangles part by part, smooth where its volume is
// (a normal at each point), and how it looks from above (each volume's
// outline, with how high its top is, so what is higher is drawn over what is
// lower). Millimetres, x across, y to the back, z up from its feet; its middle
// over 0.
struct PropShape {
    struct Mesh {
        QList<QVector3D> points;
        QList<QVector3D> normals;
        QList<quint32> triangles;
        QList<QVector2D> uvs; // each point's place on its look's picture, when it has one
    };
    std::array<Mesh, Props::PartCount> parts;
    // An imported model's materials as its file gives them: a colour, a
    // picture (JPEG or PNG) and its average colour (for a sketch); and its
    // triangles look by look (each corner its own point). Its parts' Body
    // holds them all too.
    struct Look {
        QColor color;
        QByteArray image;
        QColor average;
    };
    QList<Look> looks;
    QList<Mesh> surfaces;
    struct Outline {
        QPainterPath path;
        double top = 0;
        int part = Props::Body;
    };
    QList<Outline> plan;
    QVector3D size; // its width, depth and height as drawn
};

namespace Props {
// A model read from a file (ModelImport), its points already in mm, Z up,
// facing -Y; each of its parts (`groups`) outlined apart on the plan, each
// material a look. Known from then on by `id`, as the built-in ones are.
void addImported(const QString &id, const QString &name, const ModelImport::Model &model);
// A look's picture, decoded (null: it has none).
QImage lookImage(const QString &id, int look);
bool isImported(const QString &id);
// An imported model as kept in a plan's file (compressed), and back.
QByteArray importedData(const QString &id);
bool addImportedData(const QString &id, const QString &name, const QByteArray &data);
// Every imported model known, in the order they came.
QStringList importedIds();
// A model's shape as drawn, at its own size (kept once made).
const PropShape &shape(const QString &id);
// Its size as drawn: width, depth, height (mm).
QVector3D size(const QString &id);
// Its name, and its category's, in the app's language.
QString name(const QString &id);
QString categoryName(const QString &category);
// A part's name ("body", "skin", "dark", "accent", "metal"), and back (-1: none).
QString partName(int part);
int partIndex(const QString &name);
// How shiny a part is: { roughness, metalness }.
std::pair<double, double> finish(int part);
// A point of its shape where the box puts it on the plan (mm, z up from the
// floor), and a normal of it turned and stretched as the box does.
QVector3D place(const Tape &t, const QVector3D &p);
QVector3D placeNormal(const Tape &t, const QVector3D &n);
}
