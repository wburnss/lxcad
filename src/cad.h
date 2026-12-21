#pragma once

#include <QByteArray>
#include <QColor>
#include <QList>
#include <QPolygonF>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QTransform>

// A CAD drawing read from a DXF file (or a DWG turned into one), flattened
// to what is seen from above: every line, arc, circle, polyline, spline and
// block insert as polylines, and its texts, in the drawing's own units.
//
// It keeps its blocks as blocks (a seat drawn once, inserted a thousand
// times), which is what is stored; `paths` and `texts` are them laid out
// everywhere they are inserted, made by flatten().
struct CadDrawing {
    struct Layer {
        QString name;
        QRgb color = 0xffffffff; // its ACI or true color
        bool off = false;        // turned off or frozen in the file
        bool dashed = false;     // its linetype has dashes
    };
    // In a block: a layer of -1 is the insert's ("0"), a color of kByBlock
    // its color, and a linetype by layer, continuous, dashed or by block.
    static constexpr QRgb kByBlock = 0x00000001;
    enum Linetype : quint8 { ByLayer, Continuous, Dashed, ByBlock };
    struct Path {
        QPolygonF points;
        bool closed = false;
        bool dashed = false; // a linetype with dashes (overhead, hidden)
        int layer = 0;
        QRgb color = 0; // its own color, 0: its layer's
        quint8 linetype = ByLayer; // in a block, before it is laid out
        QRectF bounds;  // worked out when laid out, not stored
    };
    struct Text {
        QPointF at;
        double height = 0;
        double rotation = 0; // degrees, counter-clockwise
        QString text;        // lines split by '\n'
        int layer = 0;
        QRgb color = 0;
        int halign = 0; // 0 left, 1 centre, 2 right
        int valign = 0; // 0 baseline, 1 bottom, 2 middle, 3 top
    };
    struct Insert {
        int block = 0;
        QTransform m; // the block's units to where it goes
        int layer = -1;
        QRgb color = 0;
        quint8 linetype = ByLayer;
    };
    struct Block {
        QList<Path> paths;
        QList<Text> texts;
        QList<Insert> inserts;
    };
    QList<Layer> layers;
    // The model space first, then the blocks it inserts.
    QList<Block> blocks;
    // Everything laid out where it goes, in the drawing's axes.
    QList<Path> paths;
    QList<Text> texts;
    // Millimetres a drawing unit, as the file says ($INSUNITS); 0 when it
    // does not say.
    double unitMm = 0;
    // A PDF's page: millimetres of paper a unit (a point, 0.353 mm); 0 for a
    // CAD file. Its scale is then the user's to give, unitMm = paperMm × scale.
    double paperMm = 0;
    QRectF bounds;
    // What was left out, by kind: "HATCH 120, MLEADER 3".
    QString skipped;

    bool isEmpty() const { return paths.isEmpty() && texts.isEmpty(); }
    QRgb colorOf(const Path &p) const { return p.color ? p.color : layers.value(p.layer).color; }
    QRgb colorOf(const Text &t) const { return t.color ? t.color : layers.value(t.layer).color; }
    // The units it is most likely drawn in, mm a unit, when the file does not
    // say: by how big it is (a venue is some 10 to 100 m across).
    double guessedUnitMm() const;
    // Lays the blocks out into paths and texts, and works out the bounds.
    void flatten();

    // Packed for the plan's file, compressed.
    QByteArray pack() const;
    static bool unpack(const QByteArray &data, CadDrawing *out);
};

namespace Cad {

// Reads an ASCII DXF file's model space. False with `error` set when it can't.
bool readDxf(const QByteArray &data, CadDrawing *out, QString *error);
// AutoCAD's colour index, as an RGB color (7: white).
QRgb aciColor(int index);
// The program that turns a DWG into a DXF here, if there is one: the ODA
// File Converter, or LibreDWG's dwg2dxf. Empty when neither is installed.
QString dwgConverter();
// The DWG at `path` as a DXF, through that program.
bool dwgToDxf(const QString &path, QByteArray *dxf, QString *error);
// Reads what is drawn on a PDF's page (the first one by default), in points.
// `error` is "encrypted", "scanned" (images only) or "nothing drawn" for those.
bool readPdf(const QByteArray &data, CadDrawing *out, QString *error, int page = 0);
// Reads a DXF, a DWG or a PDF file.
bool readFile(const QString &path, CadDrawing *out, QString *error);

} // namespace Cad
