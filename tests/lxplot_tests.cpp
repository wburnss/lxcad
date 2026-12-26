#include <QBuffer>
#include <QClipboard>
#include <QDomDocument>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlExpression>
#include <QQmlContext>
#include <QSGRendererInterface>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>
#include <QVector3D>

#include "backend.h"
#include "filepicker.h"
#include "gdtf.h"
#include "planrenderer.h"
#include <tuple>
#include "glb.h"
#include "proplook.h"
#include <QPainter>
#include <QElapsedTimer>
#include <QQuickItemGrabResult>
#include <QPdfWriter>
#include <QStyleHints>
#include <QImage>
#include "gdtfshare.h"
#include "library.h"
#include "planview.h"
#include "sheetview.h"
#include "trussgeometry.h"
#include "plan.h"
#include "linearray.h"
#include "subwoofer.h"
#include "props.h"
#include "barrier.h"
#include "structure.h"
#include "truss.h"
#include "drapegeometry.h"
#include "prismgeometry.h"
#include "detailgeometry.h"
#include "underlaygeometry.h"
#include "cad.h"
#include "theme.h"
#include <QStandardPaths>
#include "recovery.h"
#include "simulator.h"
#include "sheetimage.h"
#include "thumbnails.h"
#include "translator.h"
#include "ziparchive.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    // src/platform's too: each system's own pieces.
    QFileInfoList files;
    for (QDirIterator it(folder, {"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files, QDirIterator::Subdirectories); it.hasNext();)
        files.append(QFileInfo(it.next()));
    for (const QFileInfo &info : std::as_const(files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}


// A fixture type small enough to read at a glance: a moving head with a
// 3-channel mode (pan coarse and fine, dimmer) and a pixel bar mode whose 4
// pixels repeat 3 channels each after a 2-channel header.
const char *kDescription = R"(<?xml version="1.0" encoding="UTF-8"?>
<GDTF DataVersion="1.2">
  <FixtureType Name="Probe" ShortName="Prb" LongName="Probe Spot" Manufacturer="Acme" FixtureTypeID="11111111-2222-3333-4444-555555555555" Thumbnail="">
    <PhysicalDescriptions><Properties><Weight Value="12.5"/><PowerConsumption Value="400"/></Properties><Connectors><Connector Name="Power in" Type="PowerconTRUE1"/><Connector Name="DMX In" Type="XLR5"/></Connectors></PhysicalDescriptions>
    <Models>
      <Model Name="Base" Length="0.4" Width="0.3" Height="0.1"/>
      <Model Name="Head" Length="0.2" Width="0.2" Height="0.3"/>
      <Model Name="Pixel" Length="0.05" Width="0.05" Height="0.02"/>
    </Models>
    <Geometries>
      <Geometry Name="Base" Model="Base" Position="{1,0,0,0}{0,1,0,0}{0,0,1,0}{0,0,0,1}">
        <Axis Name="Yoke" Model="Head" Position="{1,0,0,0}{0,1,0,0}{0,0,1,-0.2}{0,0,0,1}">
          <Beam Name="Beam" BeamAngle="20" FieldAngle="30" BeamRadius="0.05" BeamType="Spot" LuminousFlux="10000" Position="{1,0,0,0}{0,1,0,0}{0,0,1,-0.1}{0,0,0,1}"/>
        </Axis>
        <GeometryReference Name="P1" Geometry="Pixel" Position="{1,0,0,-0.15}{0,1,0,0}{0,0,1,0}{0,0,0,1}"><Break DMXBreak="1" DMXOffset="3"/></GeometryReference>
        <GeometryReference Name="P2" Geometry="Pixel" Position="{1,0,0,-0.05}{0,1,0,0}{0,0,1,0}{0,0,0,1}"><Break DMXBreak="1" DMXOffset="6"/></GeometryReference>
        <GeometryReference Name="P3" Geometry="Pixel" Position="{1,0,0,0.05}{0,1,0,0}{0,0,1,0}{0,0,0,1}"><Break DMXBreak="1" DMXOffset="9"/></GeometryReference>
        <GeometryReference Name="P4" Geometry="Pixel" Position="{1,0,0,0.15}{0,1,0,0}{0,0,1,0}{0,0,0,1}"><Break DMXBreak="1" DMXOffset="12"/></GeometryReference>
      </Geometry>
      <Geometry Name="Pixel" Model="Pixel" Position="{1,0,0,0}{0,1,0,0}{0,0,1,0}{0,0,0,1}"/>
    </Geometries>
    <DMXModes>
      <DMXMode Name="Basic" Geometry="Base">
        <DMXChannels>
          <DMXChannel DMXBreak="1" Offset="1,2" Geometry="Yoke"/>
          <DMXChannel DMXBreak="1" Offset="3" Geometry="Base"/>
          <DMXChannel DMXBreak="1" Offset="None" Geometry="Base"/>
        </DMXChannels>
      </DMXMode>
      <DMXMode Name="Pixels" Geometry="Base">
        <DMXChannels>
          <DMXChannel DMXBreak="1" Offset="1" Geometry="Base"/>
          <DMXChannel DMXBreak="1" Offset="2" Geometry="Base"/>
          <DMXChannel DMXBreak="Overwrite" Offset="1" Geometry="Pixel"/>
          <DMXChannel DMXBreak="Overwrite" Offset="2" Geometry="Pixel"/>
          <DMXChannel DMXBreak="Overwrite" Offset="3" Geometry="Pixel"/>
        </DMXChannels>
      </DMXMode>
    </DMXModes>
  </FixtureType>
</GDTF>
)";

// A moving head: base, yoke (pan), head (tilt) and its beam; pan and tilt
// 16-bit, dimmer, red, green, blue, a shutter and a zoom.
const char kMovingHead[] = R"(<?xml version="1.0" encoding="UTF-8"?>
<GDTF DataVersion="1.2">
  <FixtureType Name="Mover" Manufacturer="Acme" FixtureTypeID="22222222-2222-2222-2222-222222222222">
    <PhysicalDescriptions><Emitters>
      <Emitter Name="Red" Color="0.7,0.29,10"/>
    </Emitters></PhysicalDescriptions>
    <Wheels>
      <Wheel Name="Gobo 1">
        <Slot Name="Open" Color="0.3127,0.329,100"/>
        <Slot Name="Star" Color="0.3127,0.329,100" MediaFileName="star"/>
      </Wheel>
    </Wheels>
    <Models>
      <Model Name="Base" Length="0.3" Width="0.3" Height="0.1" PrimitiveType="Cube"/>
      <Model Name="Yoke" Length="0.3" Width="0.1" Height="0.3" PrimitiveType="Cube"/>
      <Model Name="Head" Length="0.2" Width="0.2" Height="0.3" PrimitiveType="Cube"/>
    </Models>
    <Geometries>
      <Geometry Name="Base" Model="Base" Position="{1,0,0,0}{0,1,0,0}{0,0,1,0}{0,0,0,1}">
        <Axis Name="Yoke" Model="Yoke" Position="{1,0,0,0}{0,1,0,0}{0,0,1,-0.1}{0,0,0,1}">
          <Axis Name="Head" Model="Head" Position="{1,0,0,0}{0,1,0,0}{0,0,1,-0.25}{0,0,0,1}">
            <Beam Name="Beam" Position="{1,0,0,0}{0,1,0,0}{0,0,1,-0.15}{0,0,0,1}" BeamAngle="20" BeamRadius="0.05"/>
          </Axis>
        </Axis>
      </Geometry>
    </Geometries>
    <DMXModes>
      <DMXMode Name="Standard" Geometry="Base">
        <DMXChannels>
          <DMXChannel DMXBreak="1" Offset="1,2" Geometry="Yoke" InitialFunction="Yoke_Pan.Pan.Pan">
            <LogicalChannel Attribute="Pan"><ChannelFunction Name="Pan" Attribute="Pan" DMXFrom="0/2" Default="32768/2" PhysicalFrom="-270" PhysicalTo="270"/></LogicalChannel>
          </DMXChannel>
          <DMXChannel DMXBreak="1" Offset="3,4" Geometry="Head" InitialFunction="Head_Tilt.Tilt.Tilt">
            <LogicalChannel Attribute="Tilt"><ChannelFunction Name="Tilt" Attribute="Tilt" DMXFrom="0/2" Default="32768/2" PhysicalFrom="-135" PhysicalTo="135"/></LogicalChannel>
          </DMXChannel>
          <DMXChannel DMXBreak="1" Offset="5" Geometry="Head" InitialFunction="Head_Dimmer.Dimmer.Dimmer">
            <LogicalChannel Attribute="Dimmer"><ChannelFunction Name="Dimmer" Attribute="Dimmer" DMXFrom="0/1" Default="0/1" PhysicalFrom="0" PhysicalTo="1"/></LogicalChannel>
          </DMXChannel>
          <DMXChannel DMXBreak="1" Offset="6" Geometry="Head" InitialFunction="Head_ColorAdd_R.ColorAdd_R.Red">
            <LogicalChannel Attribute="ColorAdd_R"><ChannelFunction Name="Red" Attribute="ColorAdd_R" Emitter="Red" DMXFrom="0/1" Default="255/1"/></LogicalChannel>
          </DMXChannel>
          <DMXChannel DMXBreak="1" Offset="7" Geometry="Head" InitialFunction="Head_ColorAdd_G.ColorAdd_G.Green">
            <LogicalChannel Attribute="ColorAdd_G"><ChannelFunction Name="Green" Attribute="ColorAdd_G" DMXFrom="0/1" Default="255/1"/></LogicalChannel>
          </DMXChannel>
          <DMXChannel DMXBreak="1" Offset="8" Geometry="Head" InitialFunction="Head_ColorAdd_B.ColorAdd_B.Blue">
            <LogicalChannel Attribute="ColorAdd_B"><ChannelFunction Name="Blue" Attribute="ColorAdd_B" DMXFrom="0/1" Default="255/1"/></LogicalChannel>
          </DMXChannel>
          <DMXChannel DMXBreak="1" Offset="9" Geometry="Head" InitialFunction="Head_Shutter1.Shutter1.Shutter">
            <LogicalChannel Attribute="Shutter1">
              <ChannelFunction Name="Shutter" Attribute="Shutter1" DMXFrom="0/1" Default="0/1">
                <ChannelSet Name="Shutter closed" DMXFrom="0/1"/>
                <ChannelSet Name="Shutter open" DMXFrom="32/1"/>
              </ChannelFunction>
              <ChannelFunction Name="Strobe" Attribute="Shutter1Strobe" DMXFrom="64/1" PhysicalFrom="1" PhysicalTo="20"/>
            </LogicalChannel>
          </DMXChannel>
          <DMXChannel DMXBreak="1" Offset="10" Geometry="Head" InitialFunction="Head_Zoom.Zoom.Zoom">
            <LogicalChannel Attribute="Zoom"><ChannelFunction Name="Zoom" Attribute="Zoom" DMXFrom="0/1" Default="0/1" PhysicalFrom="40" PhysicalTo="5"/></LogicalChannel>
          </DMXChannel>
          <DMXChannel DMXBreak="1" Offset="11" Geometry="Head" InitialFunction="Head_Gobo1.Gobo1.Gobo">
            <LogicalChannel Attribute="Gobo1">
              <ChannelFunction Name="Gobo" Attribute="Gobo1" Wheel="Gobo 1" DMXFrom="0/1" Default="0/1">
                <ChannelSet Name="Open" DMXFrom="0/1" WheelSlotIndex="1"/>
                <ChannelSet Name="Star" DMXFrom="10/1" WheelSlotIndex="2"/>
              </ChannelFunction>
              <ChannelFunction Name="Gobo shake" Attribute="Gobo1SelectShake" Wheel="Gobo 1" DMXFrom="128/1">
                <ChannelSet Name="Star shake" DMXFrom="128/1" WheelSlotIndex="2"/>
              </ChannelFunction>
            </LogicalChannel>
          </DMXChannel>
        </DMXChannels>
      </DMXMode>
    </DMXModes>
  </FixtureType>
</GDTF>
)";

QString writeGdtf(const QString &folder, const QString &name = QStringLiteral("Acme@Probe@1.gdtf")) {
    const QString path = folder + "/" + name;
    Zip::write(path, {{QStringLiteral("description.xml"), QByteArray(kDescription)}});
    return path;
}

// A file with its DMX alone: one part, no size, no 3D file.
const char *kShapeless = R"(<?xml version="1.0" encoding="UTF-8"?>
<GDTF DataVersion="1.1"><FixtureType Name="Bare" ShortName="Bare" LongName="Bare" Manufacturer="Acme" FixtureTypeID="00000000-0000-0000-0000-000000000001">
<Models><Model Name="Base"/></Models>
<Geometries><Geometry Model="Base" Name="Base" Position="{1,0,0,0}{0,1,0,0}{0,0,1,0}{0,0,0,1}"/></Geometries>
<DMXModes><DMXMode Name="Basic" Geometry="Base"><DMXChannels/></DMXMode></DMXModes>
</FixtureType></GDTF>)";

// Answers the file dialogs at once with the paths a test sets.
class FakePicker : public FilePicker {
public:
    QString nextSave;
    QList<QUrl> nextOpen;
    QStringList asked;
    void open(const QString &purpose, const QString &, const QList<FileFilter> &, bool) override {
        asked << purpose;
        if (!nextOpen.isEmpty())
            emit opened(purpose, nextOpen);
    }
    void save(const QString &purpose, const QString &, const QString &, const FileFilter &) override {
        asked << purpose;
        if (!nextSave.isEmpty())
            emit saved(purpose, QUrl::fromLocalFile(nextSave));
    }
    void openFolder(const QString &purpose, const QString &, const QString &) override {
        asked << purpose;
        if (!nextOpen.isEmpty())
            emit opened(purpose, nextOpen);
    }
};

// A library holding the probe type, read synchronously.
struct Fixture_ {
    QTemporaryDir dir;
    Library library{dir.path() + "/library"};
    Plan plan{&library};
    Fixture_() { library.loadNow(writeGdtf(library.folder())); }
};

// A DXF of a small venue in centimetres: a room, an arc, a seat block
// inserted turned and scaled, texts, an L-shaped riser and a hidden layer.
// A section drawn in metres: a floor 10 m long, a wall 6 m high at its left end,
// a gallery 0.5 m thick at 4 m, its 0 two metres under the floor.
QByteArray sectionDxf() {
    QByteArray dxf;
    auto g = [&dxf](int code, const QByteArray &value) { dxf += QByteArray::number(code) + "\n" + value + "\n"; };
    auto line = [&](double x1, double y1, double x2, double y2) {
        g(0, "LINE");
        g(8, "0");
        g(10, QByteArray::number(x1));
        g(20, QByteArray::number(y1));
        g(11, QByteArray::number(x2));
        g(21, QByteArray::number(y2));
    };
    g(0, "SECTION");
    g(2, "ENTITIES");
    line(0, 2, 10, 2);
    line(0, 2, 0, 8);
    line(3, 6, 7, 6);
    line(3, 6.5, 7, 6.5);
    g(0, "ENDSEC");
    g(0, "EOF");
    return dxf;
}

QByteArray sampleDxf() {
    QByteArray dxf;
    auto g = [&dxf](int code, const QByteArray &value) { dxf += QByteArray::number(code) + "\n" + value + "\n"; };
    auto lwpolyline = [&](const QByteArray &layer, const QList<QPointF> &points, bool closed, const QList<double> &bulges = {}) {
        g(0, "LWPOLYLINE");
        g(8, layer);
        g(90, QByteArray::number(points.size()));
        g(70, closed ? "1" : "0");
        for (int i = 0; i < points.size(); ++i) {
            g(10, QByteArray::number(points[i].x()));
            g(20, QByteArray::number(points[i].y()));
            if (i < bulges.size())
                g(42, QByteArray::number(bulges[i]));
        }
    };
    g(0, "SECTION");
    g(2, "HEADER");
    g(9, "$ACADVER");
    g(1, "AC1027");
    g(9, "$INSUNITS");
    g(70, "5");
    g(0, "ENDSEC");
    g(0, "SECTION");
    g(2, "TABLES");
    g(0, "TABLE");
    g(2, "LTYPE");
    g(0, "LTYPE");
    g(2, "DASHED");
    g(49, "0.5");
    g(49, "-0.25");
    g(0, "ENDTAB");
    g(0, "TABLE");
    g(2, "LAYER");
    for (const auto &[name, color, type] : {std::tuple<QByteArray, QByteArray, QByteArray>{"0", "7", "CONTINUOUS"},
                                            {"WALLS", "1", "CONTINUOUS"}, {"SEATS", "3", "DASHED"}, {"HIDDEN", "-5", "CONTINUOUS"}}) {
        g(0, "LAYER");
        g(2, name);
        g(62, color);
        g(6, type);
    }
    g(0, "ENDTAB");
    g(0, "ENDSEC");
    g(0, "SECTION");
    g(2, "BLOCKS");
    g(0, "BLOCK");
    g(2, "SEAT");
    g(10, "10");
    g(20, "0");
    g(0, "LINE");
    g(8, "0");
    g(62, "0"); // BYBLOCK
    g(10, "10");
    g(20, "0");
    g(11, "60");
    g(21, "0");
    g(0, "CIRCLE");
    g(8, "0");
    g(10, "35");
    g(20, "20");
    g(40, "10");
    g(0, "ENDBLK");
    g(0, "ENDSEC");
    g(0, "SECTION");
    g(2, "ENTITIES");
    lwpolyline("WALLS", {{0, 0}, {1000, 0}, {1000, 500}, {0, 500}}, true);
    lwpolyline("WALLS", {{0, 0}, {100, 0}}, false, {1});
    lwpolyline("WALLS", {{2000, 2000}, {3000, 2000}, {3000, 2500}, {2500, 2500}, {2500, 3000}, {2000, 3000}}, true);
    g(0, "INSERT");
    g(8, "SEATS");
    g(62, "5");
    g(2, "SEAT");
    g(10, "200");
    g(20, "100");
    g(41, "2");
    g(42, "2");
    g(50, "90");
    g(0, "TEXT");
    g(8, "WALLS");
    g(10, "480");
    g(20, "250");
    g(40, "25");
    g(1, "Sc\\U+00E8ne %%c50");
    g(72, "1");
    g(11, "500");
    g(21, "250");
    g(0, "MTEXT");
    g(8, "WALLS");
    g(10, "100");
    g(20, "400");
    g(40, "20");
    g(71, "1");
    g(1, "{\\fArial|b0;Line one}\\PLine two");
    g(0, "CIRCLE");
    g(8, "HIDDEN");
    g(10, "300");
    g(20, "300");
    g(40, "10");
    g(210, "0");
    g(220, "0");
    g(230, "-1");
    g(0, "HATCH");
    g(8, "WALLS");
    g(0, "ENDSEC");
    g(0, "EOF");
    return dxf;
}

} // namespace

// The popups (menus, dialogs, tooltips aside) open over a window, by their objectName or class.
static QStringList openPopups(QQuickWindow *window) {
    QStringList out;
    QQuickItem *root = window->contentItem() ? window->contentItem()->parentItem() : nullptr;
    if (!root)
        return out;
    for (QQuickItem *layer : root->childItems()) {
        if (!QByteArray(layer->metaObject()->className()).contains("Overlay"))
            continue;
        for (QQuickItem *popup : layer->childItems())
            if (popup->isVisible() && !QByteArray(popup->metaObject()->className()).contains("ToolTip")
                && popup->width() > 0 && popup->height() > 0)
                out << (popup->objectName().isEmpty() ? QString(popup->metaObject()->className()) : popup->objectName());
    }
    return out;
}

class LxplotTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QQuickStyle::setStyle("Material");
        // Recent files and recovery copies go to a test folder, not the user's.
        QStandardPaths::setTestModeEnabled(true);
    }

    void zipRoundTrips() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/a.zip";
        QVERIFY(Zip::write(path, {{"one.txt", "1"}, {"sub/two.bin", QByteArray(70000, 'x')}}));
        // Nothing after the end record (22 bytes, no comment): no block padding.
        QFile zip(path);
        QVERIFY(zip.open(QIODevice::ReadOnly));
        const QByteArray bytes = zip.readAll();
        QCOMPARE(bytes.mid(bytes.size() - 22, 4), QByteArray("PK\x05\x06"));
        QCOMPARE(Zip::list(path), QStringList({"one.txt", "sub/two.bin"}));
        QCOMPARE(Zip::read(path, "sub/two.bin").size(), 70000);
        QVERIFY(Zip::read(path, "missing").isNull());
    }

    void gdtfReadsModesFootprintsAndShape() {
        QTemporaryDir dir;
        QString error;
        const GdtfType t = Gdtf::load(writeGdtf(dir.path()), &error);
        QVERIFY2(t.isValid(), qPrintable(error));
        QCOMPARE(t.label(), QString("Acme Probe"));
        QCOMPARE(t.modes.size(), 2);
        QCOMPARE(t.modes[0].footprint, 3);  // 16-bit pan and a dimmer; the virtual channel takes none
        QCOMPARE(t.modes[1].footprint, 14); // 2 + 4 pixels of 3, the last at 12..14
        QVERIFY(t.moving);
        QCOMPARE(t.beamAngle, 20.0);
        QCOMPARE(t.weight, 12.5);
        QCOMPARE(t.power, 400.0);
        QCOMPARE(t.outline.size(), 6); // base, head, 4 pixels
        QCOMPARE(t.emitters.size(), 1);
        QVERIFY(qAbs(t.bounds().width() - 0.4) < 1e-6);
    }

    void gdtfRejectsWhatIsNotOne() {
        QTemporaryDir dir;
        QString error;
        QVERIFY(!Gdtf::load(dir.path() + "/none.gdtf", &error).isValid());
        QVERIFY(!error.isEmpty());
        const QString path = dir.path() + "/empty.gdtf";
        Zip::write(path, {{"description.xml", "<GDTF/>"}});
        QVERIFY(!Gdtf::load(path, &error).isValid());
    }

    void libraryDescribesTypesIn3d() {
        QTemporaryDir dir;
        Library library(dir.path() + "/library");
        library.setModelCache(dir.path() + "/models");
        QVERIFY(library.loadNow(writeGdtf(library.folder())));
        const QVariantMap scene = library.scene3d("Acme@Probe@1.gdtf");
        const QVariantList parts = scene.value("parts").toList();
        QCOMPARE(parts.size(), 6);
        // Qt's axes: Y up, centimetres. The base's 0.4 x 0.3 x 0.1 m box is
        // 40 long, 10 high, 30 deep; the head hangs 20 cm below it.
        const QVariantMap base = parts[0].toMap();
        QVERIFY((base.value("size").value<QVector3D>() - QVector3D(40, 10, 30)).length() < 1e-3);
        QVERIFY(base.value("model").toUrl().isEmpty()); // no glTF in the probe
        QVERIFY(qAbs(parts[1].toMap().value("position").value<QVector3D>().y() + 20) < 1e-3);
        // A pixel 0.15 m along GDTF's X stays along Qt's X.
        QVERIFY(qAbs(parts[2].toMap().value("position").value<QVector3D>().x() + 15) < 1e-3);
        const QVariantList beams = scene.value("beams").toList();
        QCOMPARE(beams.size(), 1);
        QVERIFY(qAbs(beams[0].toMap().value("position").value<QVector3D>().y() + 30) < 1e-3);
        QCOMPARE(beams[0].toMap().value("angle").toDouble(), 20.0);
        QVERIFY(library.scene3d("missing.gdtf").isEmpty());
    }

    void libraryImportsWithoutTouchingTheOriginal() {
        QTemporaryDir dir;
        Library library(dir.path() + "/library");
        const QString original = writeGdtf(dir.path());
        const QByteArray before = QFile(original).open(QIODevice::ReadOnly) ? QByteArray() : QByteArray();
        QCOMPARE(library.importFiles({QUrl::fromLocalFile(original)}), 1);
        QTRY_COMPARE(library.count(), 1);
        QVERIFY(QFile::exists(library.folder() + "/Acme@Probe@1.gdtf"));
        QVERIFY(QFile::exists(original));
        QVERIFY(library.type("Acme@Probe@1")); // MVR often leaves the extension off
        LibraryFilter filter(&library);
        filter.setQuery("acme prob");
        QCOMPARE(filter.rowCount(), 1);
        filter.setQuery("zzz");
        QCOMPARE(filter.rowCount(), 0);
        Q_UNUSED(before);
    }

    void fixturesStandOnStands() {
        Fixture_ f;
        const QString stand = f.plan.addStand(2000, 1000, 2000);
        const Pipe &s = f.plan.pipes().first();
        QVERIFY(s.isStand());
        QCOMPARE(s.a, s.b);
        QCOMPARE(qRound(s.standTop()), 2000);
        // Put down on its base: on its top, the right way up.
        f.plan.addFixture("Acme@Probe@1.gdtf", "", 2150, 1100);
        const Fixture &fx = f.plan.fixtures().first();
        QCOMPARE(fx.pipe, stand);
        QVERIFY(fx.standing);
        QCOMPARE(fx.pos, QPointF(2000, 1000));
        QCOMPARE(qRound(fx.z), 2000);
        // Its top set between 1.25 and 2.5 m, the fixture with it.
        f.plan.select(stand);
        f.plan.setSelected("standTop", 3000);
        QCOMPARE(qRound(f.plan.pipes().first().standTop()), 2500);
        QCOMPARE(qRound(f.plan.fixtures().first().z), 2500);
        f.plan.setSelected("standTop", 900);
        QCOMPARE(qRound(f.plan.fixtures().first().z), 1250);
        // The fixture's Z sets the stand's top, in the same bounds.
        f.plan.select(f.plan.fixtures().first().uuid);
        QVERIFY(f.plan.selectionInfo().value("onStand").toBool());
        f.plan.setSelected("z", 1800);
        QCOMPARE(qRound(f.plan.pipes().first().standTop()), 1800);
        QCOMPARE(qRound(f.plan.fixtures().first().z), 1800);
        f.plan.setSelected("z", 4000);
        QCOMPARE(qRound(f.plan.fixtures().first().z), 2500);
        // Moved, it takes the fixture along.
        f.plan.select(stand);
        f.plan.setSelected("x", 3000);
        QCOMPARE(f.plan.fixtures().first().pos, QPointF(3000, 1000));
        // Kept through a save.
        const QJsonObject json = f.plan.toJson();
        QVERIFY(json.value("pipes").toArray().first().toObject().value("base").toString() == "asd-eml50n");
        // Away from it, one put down stands on the floor.
        f.plan.addFixture("Acme@Probe@1.gdtf", "", -4000, 1000);
        QVERIFY(f.plan.fixtures().last().pipe.isEmpty());
        QCOMPARE(f.plan.fixtures().last().z, 0.0);
    }

    void opensPlansFromBeforeTheRename() {
        Fixture_ f;
        f.plan.addPipe(-2000, 3000, 2000, 3000, 6000, "LX1");
        QJsonObject json = f.plan.toJson();
        QCOMPARE(json.value("format").toString(), QString("lxplot"));
        json.insert("format", "rigplan"); // as Rig Plan saved it
        Plan old(&f.library);
        QVERIFY(old.fromJson(json));
        QCOMPARE(old.pipeCount(), 1);
        json.insert("format", "lxcad"); // as LXCAD did
        Plan later(&f.library);
        QVERIFY(later.fromJson(json));
        QCOMPARE(later.pipeCount(), 1);
        json.insert("format", "something else");
        QVERIFY(!old.fromJson(json));
    }

    void simulatorReadsGdtfChannels() {
        const GdtfType t = Gdtf::parseDescription(kMovingHead);
        QCOMPARE(t.joints.size(), 3);
        QCOMPARE(t.joints[1].geometry, QString("Yoke"));
        QCOMPARE(t.joints[2].parent, 1);
        QCOMPARE(t.beams.size(), 1);
        QCOMPARE(t.beams[0].joint, 2);
        QCOMPARE(t.beams[0].chain, (QStringList{"Beam", "Head", "Yoke", "Base"}));
        QCOMPARE(t.modes[0].channels.size(), 9);
        QCOMPARE(t.wheelMedia.value("Gobo 1"), (QStringList{"", "star"}));
        QCOMPARE(t.wheelNames.value("Gobo 1").last(), QString("Star"));
        QCOMPARE(t.modes[0].channels[0].offsets, (QList<int>{1, 2}));
        QCOMPARE(t.modes[0].channels[0].initial, 32768);
        QCOMPARE(t.modes[0].channels[6].functions.size(), 2);
        QCOMPARE(t.modes[0].channels[6].functionEnd(0), 63);
        QCOMPARE(Gdtf::dmxValue("128/1", 2), 32768);
        QCOMPARE(Gdtf::dmxValue("32768/2", 1), 128);
        QVERIFY(t.emitterColors.value("Red").redF() > 0.9);
    }

    void simulatorLightsAWideBlinder() {
        // A 2-lite blinder: two 90° floods, the dimmer given as 0 to 100.
        QByteArray xml(kMovingHead);
        xml.replace(R"(PhysicalFrom="0" PhysicalTo="1"/></LogicalChannel>)", R"(PhysicalFrom="0" PhysicalTo="100"/></LogicalChannel>)");
        xml.replace(R"(BeamAngle="20" BeamRadius="0.05"/>)", R"(BeamAngle="90" BeamRadius="0.05" LuminousFlux="25000"/>)");
        QTemporaryDir dir;
        Library library(dir.path() + "/library");
        QDir().mkpath(library.folder());
        const QString path = library.folder() + "/Acme@Blinder@1.gdtf";
        QVERIFY(Zip::write(path, {{"description.xml", xml}}));
        QVERIFY(library.loadNow(path));
        Plan plan(&library);
        Simulator sim(&plan, &library);
        const QString uuid = plan.addFixture("Acme@Blinder@1.gdtf", "Standard", 0, 0);
        plan.select(uuid);
        plan.setSelected("standing", false);
        plan.setSelected("z", 8000);
        sim.setActive(true);
        sim.set("dimmer", 1.0);
        // Full is 255, not 1 % of it.
        QCOMPARE(quint8(sim.dmx(uuid)[4]), quint8(255));
        const QVariantMap beam = sim.pose(uuid, sim.revision()).value("beams").toList().first().toMap();
        QCOMPARE(beam.value("intensity").toDouble(), 1.0);
        QVERIFY(beam.value("punch").toDouble() > 1.4);
        // Spread over meters of floor, its pool still shows.
        const QVariantList spots = sim.spots(sim.revision());
        QCOMPARE(spots.size(), 1);
        QVERIFY2(spots.first().toMap().value("intensity").toDouble() > 0.15,
                 qPrintable(QString::number(spots.first().toMap().value("intensity").toDouble())));
    }

    void libraryDeletesATypeToTheTrash() {
        QTemporaryDir dir;
        Library library(dir.path() + "/library");
        QDir().mkpath(library.folder());
        const QString path = library.folder() + "/Acme@Mover@1.gdtf";
        QVERIFY(Zip::write(path, {{"description.xml", kMovingHead}}));
        QVERIFY(library.loadNow(path));
        Plan plan(&library);
        QCOMPARE(plan.fixturesOfType("Acme@Mover@1.gdtf"), 0);
        plan.addFixture("Acme@Mover@1.gdtf", "Standard", 0, 0);
        QCOMPARE(plan.fixturesOfType("Acme@Mover@1.gdtf"), 1);
        QVERIFY(library.remove("Acme@Mover@1.gdtf"));
        QCOMPARE(library.count(), 0);
        QVERIFY(!library.type("Acme@Mover@1.gdtf"));
        QVERIFY(!QFile::exists(path));
        QVERIFY(!library.remove("Acme@Mover@1.gdtf"));
    }

    void groupsGoInGroups() {
        Fixture_ f;
        QStringList ids;
        for (int i = 0; i < 5; ++i)
            ids << f.plan.addFixture("Acme@Probe@1.gdtf", "Standard", i * 1000, 0);
        // Two groups, named, and a loose fixture: grouped together, each kept whole inside.
        f.plan.selectFixtures({ids[0], ids[1]});
        QVERIFY(f.plan.groupSelection());
        QVERIFY(f.plan.setGroupName("Left"));
        f.plan.selectFixtures({ids[2], ids[3]});
        QVERIFY(f.plan.groupSelection());
        QVERIFY(f.plan.setGroupName("Right"));
        f.plan.selectFixtures(ids);
        QVERIFY(f.plan.groupSelection());
        QVERIFY(f.plan.setGroupName("All"));
        QVERIFY(!f.plan.groupSelection()); // one group already
        // A click picks the outermost: all five.
        f.plan.select(ids[0]);
        QCOMPARE(f.plan.selection().size(), 5);
        QCOMPARE(f.plan.selectionInfo().value("groupName").toString(), QString("All"));
        // Lists say where it is: outer first.
        for (const QVariant &row : f.plan.rows()) {
            const QVariantMap r = row.toMap();
            if (r.value("uuid") == ids[0])
                QCOMPARE(r.value("group").toString(), QString("All › Left"));
            if (r.value("uuid") == ids[4])
                QCOMPARE(r.value("group").toString(), QString("All"));
        }
        // Kept in the file; a duplicate copies the nesting.
        Plan copy(&f.library);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        copy.select(ids[3]);
        QCOMPARE(copy.selection().size(), 5);
        f.plan.select(ids[0]);
        f.plan.duplicateSelection();
        const QStringList dup = f.plan.selection();
        QCOMPARE(dup.size(), 5);
        f.plan.select(dup.first());
        QCOMPARE(f.plan.selection().size(), 5);
        f.plan.undo();
        // Ungrouped: one level off, the inner groups as they were.
        f.plan.select(ids[0]);
        QVERIFY(f.plan.ungroupSelection());
        f.plan.select(ids[0]);
        QCOMPARE(f.plan.selection().size(), 2);
        QCOMPARE(f.plan.selectionInfo().value("groupName").toString(), QString("Left"));
        f.plan.select(ids[3]);
        QCOMPARE(f.plan.selection().size(), 2);
        f.plan.select(ids[4]);
        QCOMPARE(f.plan.selection().size(), 1);
    }

    void stepsThroughGroupsOfGroups() {
        Fixture_ f;
        QStringList ids;
        for (int i = 0; i < 5; ++i)
            ids << f.plan.addFixture("Acme@Probe@1.gdtf", "Standard", i * 1000, 0);
        f.plan.selectFixtures({ids[0], ids[1]});
        QVERIFY(f.plan.groupSelection());
        QVERIFY(f.plan.setGroupName("Left"));
        f.plan.selectFixtures({ids[2], ids[3]});
        QVERIFY(f.plan.groupSelection());
        QVERIFY(f.plan.setGroupName("Right"));
        f.plan.selectFixtures(ids);
        QVERIFY(f.plan.groupSelection());
        QVERIFY(f.plan.setGroupName("All"));
        const auto picked = [&] { QStringList s = f.plan.selection(); s.sort(); return s; };
        const auto sorted = [](QStringList s) { s.sort(); return s; };
        f.plan.select(ids[0]);
        QCOMPARE(picked().size(), 5);
        // Depth first: Left, its two, Right, its two, the loose one, All again.
        f.plan.stepGroup(false);
        QCOMPARE(picked(), sorted({ids[0], ids[1]}));
        QCOMPARE(f.plan.selectionInfo().value("groupName").toString(), QString("Left"));
        f.plan.stepGroup(false);
        QCOMPARE(picked(), QStringList({ids[0]}));
        f.plan.stepGroup(false);
        QCOMPARE(picked(), QStringList({ids[1]}));
        f.plan.stepGroup(false);
        QCOMPARE(picked(), sorted({ids[2], ids[3]}));
        // Named where it is: Right, not All.
        QVERIFY(f.plan.setGroupName("Right side"));
        QCOMPARE(f.plan.groupName(f.plan.groupId(ids[0])), QString("All"));
        // The inspector's path and members.
        const QVariantList crumbs = f.plan.selectionInfo().value("groupCrumbs").toList();
        QCOMPARE(crumbs.size(), 2);
        QCOMPARE(crumbs[0].toMap().value("label").toString(), QString("All"));
        QCOMPARE(crumbs[1].toMap().value("label").toString(), QString("Right side"));
        QCOMPARE(f.plan.selectionInfo().value("groupMembers").toList().size(), 2);
        // Up: All, whole.
        f.plan.stepGroup(true);
        QCOMPARE(picked().size(), 5);
        f.plan.stepGroup(true); // nothing above
        QCOMPARE(picked().size(), 5);
        // Picked from the inspector, and undone one level there: its two join All.
        f.plan.selectGroupNode(f.plan.selectionInfo().value("groupMembers").toList()[1].toMap().value("id").toString());
        QCOMPARE(picked(), sorted({ids[2], ids[3]}));
        QVERIFY(f.plan.ungroupSelection());
        f.plan.select(ids[2]);
        QCOMPARE(picked().size(), 5);
        f.plan.stepGroup(false);
        QCOMPARE(picked(), sorted({ids[0], ids[1]})); // Left still
    }

    void ctrlPicksSeveralInAGroupLookedThrough() {
        // All = Left (0, 1) + Right (2, 3) + 4.
        Fixture_ f;
        QStringList ids;
        for (int i = 0; i < 5; ++i)
            ids << f.plan.addFixture("Acme@Probe@1.gdtf", "Standard", i * 1000, 0);
        f.plan.selectFixtures({ids[0], ids[1]});
        QVERIFY(f.plan.groupSelection());
        f.plan.selectFixtures({ids[2], ids[3]});
        QVERIFY(f.plan.groupSelection());
        f.plan.selectFixtures(ids);
        QVERIFY(f.plan.groupSelection());
        const auto picked = [&] { QStringList s = f.plan.selection(); s.sort(); return s; };
        const auto sorted = [](QStringList s) { s.sort(); return s; };
        // Outside a group looked through, Ctrl+click takes the whole group as before.
        f.plan.clearSelection();
        f.plan.select(ids[4], true);
        QCOMPARE(picked().size(), 5);
        // Alt+click one out of Left, then Ctrl+click its neighbour: the two, not All.
        f.plan.select(ids[0], false, true);
        QCOMPARE(picked(), QStringList({ids[0]}));
        f.plan.select(ids[1], true);
        QCOMPARE(picked(), sorted({ids[0], ids[1]}));
        // Stepped into All (Alt+G): Ctrl+click adds what is straight in it, Right whole or the loose one.
        f.plan.select(ids[0]);
        f.plan.stepGroup(false); // Left
        QCOMPARE(picked(), sorted({ids[0], ids[1]}));
        f.plan.select(ids[4], true);
        QCOMPARE(picked(), sorted({ids[0], ids[1], ids[4]}));
        f.plan.select(ids[2], true);
        QCOMPARE(picked().size(), 5);
        // Again: taken out.
        f.plan.select(ids[3], true);
        QCOMPARE(picked(), sorted({ids[0], ids[1], ids[4]}));
        // The inspector lists All's members, those picked marked, and picks with Ctrl too.
        const QVariantList members = f.plan.selectionInfo().value("groupMembers").toList();
        QCOMPARE(members.size(), 3);
        int marked = 0;
        for (const QVariant &m : members)
            marked += m.toMap().value("picked").toBool();
        QCOMPARE(marked, 2);
        f.plan.selectGroupNode(ids[4], true);
        QCOMPARE(picked(), sorted({ids[0], ids[1]}));
        // A plain click starts again: the whole group.
        f.plan.select(ids[4]);
        QCOMPARE(picked().size(), 5);
    }

    void unpatchesAFixtureASubGroupOrAGroup() {
        // All = Left (0, 1) + Right (2, 3) + 4, all patched.
        Fixture_ f;
        QStringList ids;
        for (int i = 0; i < 5; ++i)
            ids << f.plan.addFixture("Acme@Probe@1.gdtf", "Standard", i * 1000, 0);
        f.plan.selectFixtures({ids[0], ids[1]});
        QVERIFY(f.plan.groupSelection());
        QVERIFY(f.plan.setGroupName("Left"));
        f.plan.selectFixtures({ids[2], ids[3]});
        QVERIFY(f.plan.groupSelection());
        f.plan.selectFixtures(ids);
        QVERIFY(f.plan.groupSelection());
        QVERIFY(f.plan.setGroupName("All"));
        f.plan.autoPatch(1, 1);
        const auto patched = [&] {
            int n = 0;
            for (const Fixture &x : f.plan.fixtures()) n += x.address > 0;
            return n;
        };
        QCOMPARE(patched(), 5);
        // The fixture, its sub-group, its group.
        QVariantList choices = f.plan.unpatchChoices(ids[0]);
        QCOMPARE(choices.size(), 3);
        QCOMPARE(choices[0].toMap().value("node").toString(), ids[0]);
        QCOMPARE(choices[1].toMap().value("label").toString(), QString("Sub-group “Left”"));
        QCOMPARE(choices[1].toMap().value("patched").toInt(), 2);
        QCOMPARE(choices[2].toMap().value("label").toString(), QString("Group “All”"));
        QCOMPARE(choices[2].toMap().value("fixtures").toInt(), 5);
        // A loose one in All: itself and All.
        QCOMPARE(f.plan.unpatchChoices(ids[4]).size(), 2);
        QCOMPARE(f.plan.unpatchNode(ids[0]), 1);
        QCOMPARE(patched(), 4);
        QCOMPARE(f.plan.unpatchNode(choices[1].toMap().value("node").toString()), 1); // ids[1], the other already was
        QCOMPARE(patched(), 3);
        QCOMPARE(f.plan.unpatchChoices(ids[0])[1].toMap().value("patched").toInt(), 0);
        QCOMPARE(f.plan.unpatchNode(choices[2].toMap().value("node").toString()), 3);
        QCOMPARE(patched(), 0);
        QCOMPARE(f.plan.unpatchNode(ids[0]), 0); // nothing left: no undo step
        f.plan.undo();
        QCOMPARE(patched(), 3);
        f.plan.undo();
        f.plan.undo();
        QCOMPARE(patched(), 5);
    }

    void proposesTheNextFreeAddress() {
        // Probe Standard: 3 channels. Two patched at 1.001 and 1.007, a gap of 3 between.
        Fixture_ f;
        QStringList ids;
        for (int i = 0; i < 4; ++i)
            ids << f.plan.addFixture("Acme@Probe@1.gdtf", "Standard", i * 1000, 0);
        QVERIFY(f.plan.setFixtureValue(ids[0], "patch", "1.1"));
        QVERIFY(f.plan.setFixtureValue(ids[1], "patch", "1.7"));
        // One fixture: the gap. Two: after the second, where both fit together.
        f.plan.selectFixtures({ids[2]});
        QCOMPARE(f.plan.nextFreeAddress(1), 4);
        f.plan.selectFixtures({ids[2], ids[3]});
        QCOMPARE(f.plan.nextFreeAddress(1), 10);
        QCOMPARE(f.plan.nextFreeAddress(2), 1);
        // Patched there, one after the other.
        f.plan.autoPatch(1, f.plan.nextFreeAddress(1));
        QCOMPARE(f.plan.fixtures()[2].address, 10);
        QCOMPARE(f.plan.fixtures()[3].address, 13);
        // A fixture already patched counts its own place as free.
        f.plan.selectFixtures({ids[1]});
        QCOMPARE(f.plan.nextFreeAddress(1), 4);
        // A full universe: none.
        f.plan.selectFixtures({ids[3]});
        QVERIFY(f.plan.setFixtureValue(ids[0], "patch", "3.1"));
        Plan full(&f.library);
        QStringList many;
        for (int i = 0; i < 171; ++i)
            many << full.addFixture("Acme@Probe@1.gdtf", "Standard", i * 100, 0);
        full.selectFixtures(many.mid(0, 170));
        full.autoPatch(1, 1); // 510 channels
        full.selectFixtures({many.last()});
        QCOMPARE(full.nextFreeAddress(1), 0);
        QCOMPARE(full.nextFreeAddress(2), 1);
    }

    void aPageTakenOutShowsTheOneBefore() {
        Fixture_ f;
        for (const char *k : {"top", "front", "report"})
            f.plan.setSheetPage(k, true);
        f.plan.setSheetPage("positions", false);
        SheetView v;
        v.setPlan(&f.plan);
        // Shown, then taken out: the page before it, not the one after.
        v.show("front");
        QCOMPARE(v.kind(), QString("front"));
        f.plan.setSheetPage("front", false);
        QCOMPARE(v.kind(), QString("top"));
        // Another taken out: it stays where it is.
        f.plan.setSheetPage("front", true);
        v.show("top");
        f.plan.setSheetPage("front", false);
        QCOMPARE(v.kind(), QString("top"));
    }

    void contactsInTheTitleBlock() {
        Fixture_ f;
        f.plan.addFixture("Acme@Probe@1.gdtf", "Standard", 0, 0);
        QCOMPARE(f.plan.addContact(), 0);
        f.plan.setContact(0, "firstName", " Alex ");
        f.plan.setContact(0, "lastName", "Example");
        f.plan.setContact(0, "role", "Lighting designer");
        f.plan.setContact(0, "company", "Example Lights");
        f.plan.setContact(0, "phone", "+33 6 00 00 00 00");
        QCOMPARE(f.plan.addContact(), 1);
        f.plan.setContact(1, "firstName", "Sam");
        f.plan.setContact(1, "role", "Rigger");
        f.plan.setContact(1, "email", "sam@example.com");
        QCOMPARE(f.plan.contacts().size(), 2);
        QCOMPARE(f.plan.contacts()[0].toMap().value("firstName").toString(), QString("Alex"));
        QTemporaryDir dir;
        f.plan.setContactsShown(false);
        QVERIFY(f.plan.exportPdf(dir.filePath("off.pdf")));
        f.plan.setContactsShown(true);
        QVERIFY(f.plan.exportPdf(dir.filePath("on.pdf")));
        QVERIFY(QFileInfo(dir.filePath("on.pdf")).size() > QFileInfo(dir.filePath("off.pdf")).size());
        // Kept in the file, and undone like the rest.
        Plan copy(&f.library);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QCOMPARE(copy.contacts().size(), 2);
        QCOMPARE(copy.contacts()[1].toMap().value("email").toString(), QString("sam@example.com"));
        QCOMPARE(copy.contacts()[0].toMap().value("company").toString(), QString("Example Lights"));
        QVERIFY(copy.contactsShown());
        f.plan.removeContact(0);
        QCOMPARE(f.plan.contacts().size(), 1);
        f.plan.undo();
        QCOMPARE(f.plan.contacts().size(), 2);
        // The date: shown unless taken off, kept and undone like the rest.
        QVERIFY(f.plan.dateShown());
        const QRectF page(0, 0, 400, 277);
        f.plan.setBlockOnPlan(true);
        const double dated = f.plan.sheetBlock(page, 1).height();
        f.plan.setDateShown(false);
        QVERIFY(f.plan.sheetBlock(page, 1).height() < dated);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QVERIFY(!copy.dateShown());
        f.plan.undo();
        QVERIFY(f.plan.dateShown());
        // The one contact of before still opens.
        QJsonObject old = f.plan.toJson();
        old.remove("contacts");
        old.insert("contact", QJsonObject{{"shown", true}, {"firstName", "Old"}, {"phone", "1"}});
        Plan legacy(&f.library);
        QVERIFY(legacy.fromJson(old));
        QCOMPARE(legacy.contacts().size(), 1);
        QVERIFY(legacy.contactsShown());
    }

    void titleBlockWidthAndHeight() {
        Fixture_ f;
        for (int i = 0; i < 6; ++i)
            f.plan.addFixture(QString("Acme@Probe%1@1.gdtf").arg(i), "Standard", i * 1000, 0);
        const QRectF page(0, 0, 400, 277);
        const QRectF before = f.plan.sheetBlockFrame(page, 1);
        f.plan.beginBlockMove();
        f.plan.resizeBlockWidth(2);
        f.plan.resizeBlockHeight(150);
        f.plan.endBlockMove();
        const QRectF after = f.plan.sheetBlockFrame(page, 1);
        QVERIFY(after.width() > before.width() * 1.9);
        QCOMPARE(after.height(), 150.0);
        QTemporaryFile file;
        QVERIFY(file.open());
        Plan copy(&f.library);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QCOMPARE(copy.blockWidth(), 2.0);
        QCOMPARE(copy.blockHeight(), 150.0);
        f.plan.resetBlockSize();
        QCOMPARE(f.plan.blockWidth(), 1.0);
        QCOMPARE(f.plan.blockHeight(), 0.0);
    }

    void namesGroups() {
        Fixture_ f;
        const QString a = f.plan.addFixture("Acme@Probe@1.gdtf", "Standard", 0, 0);
        const QString b = f.plan.addFixture("Acme@Probe@1.gdtf", "Standard", 1000, 0);
        QVERIFY(!a.isEmpty() && !b.isEmpty());
        f.plan.select(a);
        QVERIFY(!f.plan.setGroupName("Front wash")); // in no group
        f.plan.selectFixtures({a, b});
        QCOMPARE(f.plan.selection().size(), 2);
        QVERIFY(f.plan.groupSelection());
        QVERIFY(f.plan.selectionInfo().value("oneGroup").toBool());
        QVERIFY(f.plan.setGroupName("  Front wash "));
        QCOMPARE(f.plan.selectionInfo().value("groupName").toString(), QString("Front wash"));
        // The patch list shows it, and the report can.
        for (const QVariant &row : f.plan.rows())
            QCOMPARE(row.toMap().value("group").toString(), QString("Front wash"));
        // Kept in the file, and undone like the rest.
        Plan copy(&f.library);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QCOMPARE(copy.groupName(copy.groupId(a)), QString("Front wash"));
        f.plan.undo();
        QCOMPARE(f.plan.groupName(f.plan.groupId(a)), QString());
        f.plan.redo();
        QCOMPARE(f.plan.groupName(f.plan.groupId(a)), QString("Front wash"));
        // A duplicate is a group of its own, its name told apart.
        f.plan.select(a);
        f.plan.duplicateSelection();
        const QString copyGroup = f.plan.groupId(f.plan.selection().first());
        QVERIFY(copyGroup != f.plan.groupId(a));
        QCOMPARE(f.plan.groupName(copyGroup), QString("Front wash copy"));
        QVERIFY(!f.plan.reportColumnShown("group"));
        f.plan.setReportColumn("group", true);
        QVERIFY(f.plan.reportColumnShown("group"));
    }

    void simulatorProgramsAndAims() {
        QTemporaryDir dir;
        Library library(dir.path() + "/library");
        const QString path = library.folder() + "/Acme@Mover@1.gdtf";
        QDir().mkpath(library.folder());
        QImage star(32, 32, QImage::Format_ARGB32);
        star.fill(Qt::transparent);
        for (int i = 8; i < 24; ++i)
            for (int j = 13; j < 19; ++j)
                star.setPixel(i, j, qRgba(255, 255, 255, 255));
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        star.save(&buffer, "PNG");
        QVERIFY(Zip::write(path, {{"description.xml", kMovingHead}, {"wheels/star.png", png}}));
        QVERIFY(library.loadNow(path));
        Plan plan(&library);
        Simulator sim(&plan, &library);
        const QString uuid = plan.addFixture("Acme@Mover@1.gdtf", "Standard", 0, 0);
        QVERIFY(!uuid.isEmpty());
        plan.setFixtureValue(uuid, "patch", "1.001");
        plan.select(uuid);
        plan.setSelected("standing", false);
        plan.setSelected("z", 6000);
        QCOMPARE(plan.fixtures().first().z, 6000.0);
        sim.setActive(true);

        // At rest: pan and tilt centred, dark, the shutter closed.
        QByteArray dmx = sim.dmx(uuid);
        QCOMPARE(quint8(dmx[0]), quint8(128));
        QCOMPARE(quint8(dmx[4]), quint8(0));
        QVERIFY(!sim.pose(uuid, sim.revision()).value("beams").toList().first().toMap().value("on").toBool());

        const QVariantMap controls = sim.controls();
        QCOMPARE(controls.value("fixtures").toInt(), 1);
        QVERIFY(controls.value("dimmer").toBool());
        QCOMPARE(controls.value("pan").toMap().value("max").toDouble(), 270.0);
        QCOMPARE(controls.value("color").toString(), QString("mix"));
        QCOMPARE(controls.value("zoom").toMap().value("min").toDouble(), 5.0);

        // Full in red, the shutter opens, zoomed in.
        sim.set("dimmer", 1.0);
        sim.set("color", "#ff0000");
        sim.set("zoom", 10.0);
        dmx = sim.dmx(uuid);
        QCOMPARE(quint8(dmx[4]), quint8(255));
        QCOMPARE(quint8(dmx[5]), quint8(255));
        QCOMPARE(quint8(dmx[6]), quint8(0));
        QCOMPARE(quint8(dmx[8]), quint8(32));
        QVariantMap beam = sim.pose(uuid, sim.revision()).value("beams").toList().first().toMap();
        QVERIFY(beam.value("on").toBool());
        QCOMPARE(beam.value("intensity").toDouble(), 1.0);
        QVERIFY(beam.value("color").value<QColor>().redF() > 0.9);
        QVERIFY(beam.value("color").value<QColor>().greenF() < 0.1);
        QVERIFY(std::abs(beam.value("angle").toDouble() - 10) < 0.2);
        // Hung straight down: its beam reaches the floor below the lens; its
        // cone a little past, for its edge to spill (the floor hides the rest).
        const double z = plan.fixtures().first().z;
        QVERIFY2(std::abs(beam.value("throw").toDouble() - (z - 100 - 250 - 150) / 10.0) < 1,
                 qPrintable(QString("%1 at %2").arg(beam.value("throw").toDouble()).arg(z)));
        QVERIFY(beam.value("length").toDouble() >= beam.value("throw").toDouble());

        // Over a 1 m stage, it stops on the stage's top, and its pool lies there.
        const QString deck = plan.addShape("box", -2000, -2000, 2000, 2000);
        QVERIFY(!deck.isEmpty());
        beam = sim.pose(uuid, sim.revision()).value("beams").toList().first().toMap();
        QVERIFY2(std::abs(beam.value("throw").toDouble() - (z - 1000 - 100 - 250 - 150) / 10.0) < 1,
                 qPrintable(QString::number(beam.value("throw").toDouble())));
        QVERIFY(std::abs(sim.spots(sim.revision()).first().toMap().value("position").value<QVector3D>().y() - 100.6f) < 0.1f);
        plan.undo();
        plan.select(uuid);

        // Pan 90: the yoke turns a quarter about the vertical.
        sim.set("pan", 90.0);
        dmx = sim.dmx(uuid);
        QCOMPARE((quint8(dmx[0]) << 8) | quint8(dmx[1]), 43690);
        const QQuaternion yoke = sim.pose(uuid, sim.revision()).value("joints").toList()[1].toMap().value("rotation").value<QQuaternion>();
        QVERIFY(qFuzzyCompare(std::abs(QQuaternion::dotProduct(yoke, QQuaternion::fromAxisAndAngle(0, 1, 0, 90))), 1.0f));

        // A strobe flashes; the shutter channel says so.
        sim.set("strobe", 10.0);
        QVERIFY(quint8(sim.dmx(uuid)[8]) >= 64);
        sim.set("strobe", 0.0);

        // A gobo: its slot's first step on the channel, its picture in the spot.
        const QVariantList gobos = sim.controls().value("gobos").toList();
        QCOMPARE(gobos.size(), 2);
        QCOMPARE(gobos[1].toMap().value("name").toString(), QString("Star"));
        sim.set("gobo", 2);
        QCOMPARE(quint8(sim.dmx(uuid)[10]), quint8(10));
        const QString goboImage = sim.spots(sim.revision()).first().toMap().value("gobo").toString();
        QCOMPARE(goboImage, gobos[1].toMap().value("image").toString());
        QVERIFY(goboImage.startsWith("image://gobo/"));
        GoboImages images(&library);
        const QImage seen = images.requestImage(goboImage.mid(13), nullptr, {});
        QCOMPARE(seen.size(), QSize(256, 256));
        QVERIFY(qGray(seen.pixel(128, 128)) > 200); // the bar of light
        QCOMPARE(qGray(seen.pixel(128, 40)), 0);     // dark around it
        sim.set("gobo", 1);
        QVERIFY(sim.spots(sim.revision()).first().toMap().value("gobo").toString().isEmpty());

        // Aimed at a point on the floor 3 m to the side: its spot lands there.
        QVERIFY(sim.aimAt(QVector3D(300, 0, 0)));
        const QVariantList spots = sim.spots(sim.revision());
        QCOMPARE(spots.size(), 1);
        const QVector3D at = spots.first().toMap().value("position").value<QVector3D>();
        QVERIFY2((at - QVector3D(300, 0.6f, 0)).length() < 5, qPrintable(QString("%1 %2 %3").arg(at.x()).arg(at.y()).arg(at.z())));

        // A snapshot keeps the programmer's values in the plan, and brings them back.
        sim.storeSnapshot("Red side");
        QCOMPARE(plan.snapshots().size(), 1);
        sim.releaseAll();
        QCOMPARE(sim.programmed(), 0);
        QVERIFY(!sim.pose(uuid, sim.revision()).value("beams").toList().first().toMap().value("on").toBool());
        sim.recallSnapshot(0);
        QCOMPARE(sim.values().value("dimmer").toDouble(), 1.0);
        QCOMPARE(sim.values().value("color").toString(), QString("#ff0000"));
        Plan copy(&library);
        QVERIFY(copy.fromJson(plan.toJson()));
        QCOMPARE(copy.snapshots().first().toMap().value("name").toString(), QString("Red side"));
        sim.storeSnapshot("Red side"); // the same name replaces it
        QCOMPARE(plan.snapshots().size(), 1);
        sim.renameSnapshot(0, "Side");
        QCOMPARE(plan.snapshots().first().toMap().value("name").toString(), QString("Side"));
        plan.undo();
        QCOMPARE(plan.snapshots().first().toMap().value("name").toString(), QString("Red side"));
        sim.deleteSnapshot(0);
        QVERIFY(plan.snapshots().isEmpty());

        // Off, the 3D view draws the rig as it is.
        sim.setActive(false);
        QVERIFY(sim.pose(uuid, sim.revision()).isEmpty());
    }

    void sketchDetailSimplifiesModels() {
        // A 1 m square in two triangles, with a sliver 5 mm off one corner: on
        // a 15 mm grid the sliver's points join the corner's and it goes.
        Glb::Mesh mesh;
        mesh.points = {QVector3D(0, 0, 0), QVector3D(1, 0, 0), QVector3D(1, 1, 0), QVector3D(0, 1, 0),
                       QVector3D(0.005f, 0.003f, 0), QVector3D(0.003f, 0.005f, 0)};
        mesh.triangles = {0, 1, 2, 0, 2, 3, 0, 4, 5};
        QCOMPARE(Glb::simplify(mesh, 0).triangles.size(), 9);
        const Glb::Mesh simple = Glb::simplify(mesh, 0.015f);
        QCOMPARE(simple.triangles.size(), 6);
        QCOMPARE(simple.points.size(), 4);
        // The level is the plan's, kept through a save, one undo step.
        Fixture_ f;
        QCOMPARE(f.plan.sketchDetail(), 0);
        f.plan.setSketchDetail(2);
        Plan copy(&f.library);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QCOMPARE(copy.sketchDetail(), 2);
        f.plan.setSketchDetail(9);
        QCOMPARE(f.plan.sketchDetail(), 3);
        f.plan.undo();
        QCOMPARE(f.plan.sketchDetail(), 2);
    }

    void titleBlockGoesOnThePlan() {
        Fixture_ f;
        f.plan.addPipe(-5000, 3000, 5000, 3000, 6000, "LX1");
        f.plan.addFixture("Acme@Probe@1.gdtf", "", 0, 3000);
        const QRectF page(0, 0, 400, 277);
        QRectF beside;
        f.plan.sheetTransform(page, 1, nullptr, &beside);
        QVERIFY(beside.width() < page.width() - 80);
        QVERIFY(f.plan.sheetBlock(page, 1).left() > beside.right());
        // On the plan: the drawing takes the whole sheet, the block smaller, in a corner.
        f.plan.setBlockOnPlan(true);
        QRectF drawing;
        f.plan.sheetTransform(page, 1, nullptr, &drawing);
        QCOMPARE(drawing, page);
        const QRectF block = f.plan.sheetBlock(page, 1);
        QVERIFY(block.width() < 80);
        QVERIFY(drawing.contains(block));
        QVERIFY(block.bottom() > page.bottom() - 5 && block.right() > page.right() - 5);
        // Moved to the top left, kept there, and through a save.
        f.plan.beginBlockMove();
        f.plan.moveBlock(QPointF(-1, 0));
        f.plan.endBlockMove();
        const QRectF moved = f.plan.sheetBlock(page, 1);
        QVERIFY(moved.left() < 5 && moved.top() < 5);
        Plan copy(&f.library);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QVERIFY(copy.blockOnPlan());
        QCOMPARE(copy.blockPlace(), QPointF(0, 0));
        // One undo step back to the corner it was in.
        f.plan.undo();
        QCOMPARE(f.plan.blockPlace(), QPointF(1, 1));
        // Each view its own: the front beside its drawing until put on it, then moved alone.
        QVERIFY(!f.plan.blockOnPlan("front"));
        QRectF front;
        f.plan.sheetTransform(page, 1, nullptr, &front, "front");
        QVERIFY(front.width() < page.width() - 80);
        f.plan.setBlockOnPlan(true, "front");
        f.plan.sheetTransform(page, 1, nullptr, &front, "front");
        QCOMPARE(front, page);
        f.plan.beginBlockMove();
        f.plan.moveBlock(QPointF(0, 1), "front");
        f.plan.endBlockMove();
        QCOMPARE(f.plan.blockPlace("front"), QPointF(0, 1));
        QCOMPARE(f.plan.blockPlace(), QPointF(1, 1));
        QVERIFY(f.plan.sheetBlock(page, 1, nullptr, "front").left() < 5);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QCOMPARE(copy.blockPlace("front"), QPointF(0, 1));
        QVERIFY(!copy.blockOnPlan("side"));
    }

    void drawingMovesInItsFrame() {
        Fixture_ f;
        f.plan.addPipe(-5000, 3000, 5000, 3000, 6000, "LX1");
        const QRectF page(0, 0, 400, 277);
        int scale = 0;
        const QTransform before = f.plan.sheetTransform(page, 1, &scale);
        const QPointF at = before.map(QPointF(0, 3000));
        // Moved 2 m along x: drawn further along, at the same scale; one undo step.
        f.plan.beginSheetMove();
        f.plan.moveSheetBy(QPointF(1000, 0));
        f.plan.moveSheetBy(QPointF(1000, 0));
        f.plan.endSheetMove();
        int moved = 0;
        const QPointF now = f.plan.sheetTransform(page, 1, &moved).map(QPointF(0, 3000));
        QCOMPARE(moved, scale);
        QVERIFY(qAbs(QLineF(at, now).length() - 2000.0 / scale) < 0.01);
        QVERIFY(f.plan.hasSheetOffset() && !f.plan.hasSheetOffset("front"));
        Plan copy(&f.library);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QCOMPARE(copy.sheetOffset(), QPointF(2000, 0));
        f.plan.undo();
        QVERIFY(!f.plan.hasSheetOffset());
        f.plan.redo();
        // The whole plan again: in the middle.
        f.plan.setSheetArea(0, 0, 0, 0);
        QVERIFY(!f.plan.hasSheetOffset());
        QCOMPARE(f.plan.sheetTransform(page, 1).map(QPointF(0, 3000)), at);
    }

    void titleBlockShrinks() {
        Fixture_ f;
        f.plan.addPipe(-5000, 3000, 5000, 3000, 6000, "LX1");
        f.plan.addFixture("Acme@Probe@1.gdtf", "", 0, 3000);
        const QRectF page(0, 0, 400, 277);
        // Beside the drawing: narrower, and the drawing wider for it.
        QRectF before, after;
        f.plan.sheetTransform(page, 1, nullptr, &before);
        const double wide = f.plan.sheetBlock(page, 1).width();
        f.plan.beginBlockMove();
        f.plan.resizeBlock(0.6);
        f.plan.resizeBlock(0.7);
        f.plan.endBlockMove();
        QCOMPARE(f.plan.blockSize(), 0.7);
        f.plan.sheetTransform(page, 1, nullptr, &after);
        QVERIFY(qAbs(f.plan.sheetBlock(page, 1).width() - 0.7 * wide) < 0.01);
        QVERIFY(after.width() > before.width() + 20);
        // Only that view's; kept within its bounds, near 1 snapped to it.
        QCOMPARE(f.plan.blockSize("front"), 1.0);
        f.plan.setBlockSize(0.1, "front");
        QCOMPARE(f.plan.blockSize("front"), Plan::kMinBlockSize);
        f.plan.setBlockSize(1.02, "front");
        QCOMPARE(f.plan.blockSize("front"), 1.0);
        // On the plan, smaller and still in its corner.
        f.plan.setBlockOnPlan(true);
        const QRectF block = f.plan.sheetBlock(page, 1);
        QVERIFY(block.right() > page.right() - 5 && block.width() < 0.7 * 60);
        // Through a save, and one undo step back.
        Plan copy(&f.library);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QCOMPARE(copy.blockSize(), 0.7);
        for (int i = 0; i < 3; ++i) // the plan's place and the front's two sizes
            f.plan.undo();
        QCOMPARE(f.plan.blockSize(), 0.7);
        f.plan.undo();
        QCOMPARE(f.plan.blockSize(), 1.0);
    }

    void mitredCornersAreClosed() {
        const TrussModel *truss = TrussModel::find("asd-sz290"); // square
        QVERIFY(truss);
        // A leg cut at 45°: a post up each side of the cut, and rungs across it, on that plane.
        const double x0 = 250, slope = 1;
        const QList<TrussModel::Bar> plain = TrussModel::clipped(truss->bars(2000, {2000}, false), x0, slope);
        const QList<TrussModel::Bar> closed = truss->mitred(2000, {2000}, false, x0, slope);
        QCOMPARE(closed.size(), plain.size() + 4);
        int posts = 0;
        for (const TrussModel::Bar &bar : closed.mid(plain.size())) {
            for (const QVector3D &p : {bar.a, bar.b})
                QVERIFY(std::abs(p.x() - (x0 + slope * p.y())) < 0.01);
            posts += std::abs(bar.a.z() - bar.b.z()) > 100;
        }
        QCOMPARE(posts, 2);
        // A straight run's start keeps its plate, and nothing more.
        QCOMPARE(truss->mitred(2000, {2000}, true, 0, 0).size(), truss->bars(2000, {2000}, true).size());
        // A triangle's: its three sides.
        const TrussModel *tri = TrussModel::find("stacco-500");
        QCOMPARE(tri->mitred(2000, {2000}, false, x0, slope).size(),
                 TrussModel::clipped(tri->bars(2000, {2000}, false), x0, slope).size() + 3);
    }

    void labelsMoveOnEachView() {
        Fixture_ f;
        f.plan.addPipe(-3000, 3000, 3000, 3000, 6000, "LX1");
        f.plan.addFixture("Acme@Probe@1.gdtf", "", 0, 3000);
        const QString uuid = f.plan.fixtures().first().uuid;
        f.plan.select(uuid);
        f.plan.setSelected("fixtureId", 7);
        const QRectF page(0, 0, 400, 277);
        auto box = [&](const QString &view, const QString &part) {
            QRectF drawing;
            const QTransform t = f.plan.sheetTransform(page, 3, nullptr, &drawing, view);
            QImage scratch(1, 1, QImage::Format_ARGB32_Premultiplied);
            QPainter painter(&scratch);
            QList<PlanRenderer::LabelBox> labels;
            PlanStyle style = PlanRenderer::sheetStyle(3);
            style.showPatch = true;
            if (view == "top")
                PlanRenderer::paint(painter, f.plan, t, drawing, style, &labels);
            else
                PlanRenderer::paintElevation(painter, f.plan, t, drawing, style, view, [] {}, &labels);
            for (const auto &l : labels)
                if (l.uuid == uuid && l.part == part) return l.rect;
            return QRectF();
        };
        const QRectF front = box("front", "id"), side = box("side", "id"), top = box("top", "id");
        QVERIFY(!front.isNull() && !side.isNull());
        // 10 mm right and 5 mm up the paper on the front only, in one undo step.
        f.plan.beginLabelMove(uuid, "id", true, "front");
        f.plan.moveLabelBy(4, 2);
        f.plan.moveLabelBy(10, 5);
        f.plan.endLabelMove();
        QCOMPARE(box("front", "id").center() - front.center(), QPointF(30, -15));
        QCOMPARE(box("side", "id"), side);
        QCOMPARE(box("top", "id"), top);
        // The pipe's name too, and kept through a save.
        const QString pipe = f.plan.pipes().first().uuid;
        f.plan.beginLabelMove(pipe, "name", true, "side");
        f.plan.moveLabelBy(0, 8);
        f.plan.endLabelMove();
        Plan copy(&f.library);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QCOMPARE(copy.fixtures().first().viewOffsets.value("front:id"), QPointF(10, 5));
        QCOMPARE(copy.pipes().first().viewOffsets.value("side:name"), QPointF(0, 8));
        f.plan.undo();
        f.plan.undo();
        QCOMPARE(box("front", "id"), front);
        // Put back with the others.
        f.plan.redo();
        f.plan.select(uuid);
        f.plan.resetLabels();
        QVERIFY(f.plan.fixtures().first().viewOffsets.isEmpty());
    }

    void sheetPagesAreChosen() {
        Fixture_ f;
        f.plan.addPipe(-5000, 3000, 5000, 3000, 6000, "LX1");
        f.plan.addFixture("Acme@Probe@1.gdtf", "", 0, 3000);
        // No 3D page until one is taken from the 3D view.
        QCOMPARE(f.plan.sheetPages(), QStringList({"top", "report", "positions"}));
        f.plan.setSheetPage("positions", false);
        // Added in their own order, whatever order they are ticked in.
        f.plan.setSheetPage("side", true);
        f.plan.setSheetPage("front", true);
        f.plan.setSheetPage("3d", true);
        QCOMPARE(f.plan.sheetPages(), QStringList({"top", "front", "side", "3d", "report"}));
        f.plan.setSheetPage("3d", false);
        f.plan.setSheetPage("report", false);
        f.plan.setSheetPage("top", false);
        f.plan.setSheetPage("side", false);
        // The last one stays.
        f.plan.setSheetPage("front", false);
        QCOMPARE(f.plan.sheetPages(), QStringList({"front"}));
        // An elevation stands on the sheet's bottom, from the floor up.
        const QRectF page(0, 0, 400, 277);
        QRectF drawing;
        const QTransform t = f.plan.sheetTransform(page, 1, nullptr, &drawing, "front");
        QVERIFY(t.map(QPointF(0, 0)).y() > drawing.center().y());
        QVERIFY(t.map(QPointF(0, 6000)).y() > drawing.top());
        // Zoomed to an area of its own, apart from the plan's.
        f.plan.setSheetArea(-2000, 4000, 2000, 7000, "front");
        QVERIFY(f.plan.hasSheetArea("front") && !f.plan.hasSheetArea("top") && !f.plan.hasSheetArea("side"));
        int whole = 0, zoomed = 0;
        f.plan.sheetTransform(page, 1, &zoomed, nullptr, "front");
        f.plan.sheetTransform(page, 1, &whole, nullptr, "side");
        QVERIFY(zoomed < whole);
        // A free scale: the area all but fills the drawing, across or up, at a
        // scale drawings are made at (1:47 is 1:50), or a round one.
        f.plan.setFreeScale(true, "front");
        QRectF fill;
        int freeScale = 0;
        const QTransform free = f.plan.sheetTransform(page, 1, &freeScale, &fill, "front");
        const QRectF mapped = free.mapRect(QRectF(-2000, 4000, 4000, 3000));
        QVERIFY(mapped.width() * 1.2 >= fill.width() || mapped.height() * 1.2 >= fill.height());
        QVERIFY(fill.contains(mapped.adjusted(0.01, 0.01, -0.01, -0.01)));
        QVERIFY(!f.plan.freeScale("top"));
        // Kept through a save, and in the PDF as one page.
        Plan copy(&f.library);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QCOMPARE(copy.sheetPages(), QStringList({"front"}));
        QVERIFY(copy.hasSheetArea("front") && !copy.hasSheetArea("top"));
        QVERIFY(copy.freeScale("front"));
        // An area that would fill the drawing at 1:47 prints at 1:50; at 1:42, at 1:45.
        for (const auto &[exact, printed] : {std::pair{47.0, 50}, std::pair{42.0, 45}, std::pair{98.0, 100}}) {
            const double w = exact * fill.width();
            copy.setSheetArea(-w / 2, 4000, w / 2, 4300, "front");
            copy.sheetTransform(page, 1, &freeScale, nullptr, "front");
            QCOMPARE(freeScale, printed);
        }
        f.plan.undo(); // the free scale
        // Labels hidden on one view only; the report's columns chosen, in their order, one at least.
        QVERIFY(f.plan.sheetLabelShown("top", "id") && f.plan.sheetLabelShown("front", "id") && !f.plan.sheetLabelShown("front", "patch"));
        f.plan.setSheetLabelShown("front", "id", false);
        f.plan.setSheetLabelShown("front", "patch", true);
        QCOMPARE(f.plan.reportColumns().size(), 8);
        f.plan.setReportColumn("weight", true);
        f.plan.setReportColumn("layer", true);
        for (const char *k : {"id", "type", "mode", "channels", "patch", "x", "y", "z"})
            f.plan.setReportColumn(k, false);
        QCOMPARE(f.plan.reportColumns(), QStringList({"layer", "weight"}));
        f.plan.setReportColumn("weight", false);
        f.plan.setReportColumn("layer", false);
        QCOMPARE(f.plan.reportColumns(), QStringList({"layer"}));
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QVERIFY(!copy.sheetLabelShown("front", "id") && copy.sheetLabelShown("front", "patch") && copy.sheetLabelShown("top", "id"));
        QCOMPARE(copy.reportColumns(), QStringList({"layer"}));
        for (int i = 0; i < 13; ++i)
            f.plan.undo();
        f.plan.setSheetArea(0, 0, 0, 0, "front");
        QVERIFY(!f.plan.hasSheetArea("front"));
        f.plan.undo();
        const QString pdf = f.dir.path() + "/front.pdf";
        QVERIFY(f.plan.exportPdf(pdf));
        QFile file(pdf);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll().count("/Type /Page\n"), 1);
        QVERIFY(f.plan.hasSheetArea("front"));
        f.plan.undo(); // the area
        f.plan.undo();
        QCOMPARE(f.plan.sheetPages(), QStringList({"front", "side"}));
    }

    void pagesStandUpOrLieAcross() {
        Fixture_ f;
        f.plan.addPipe(-5000, 3000, 5000, 3000, 6000, "LX1");
        f.plan.addFixture("Acme@Probe@1.gdtf", "", 0, 3000);
        f.plan.setSheetPage("front", true);
        f.plan.setSheetPage("3d", true);
        f.plan.addSketchView(QVector3D(0, -20000, 5000), QVector3D(0, 1, 0));
        QCOMPARE(f.plan.sketchViewCount(), 2);
        // Landscape until chosen; each drawing its own, the report never.
        QCOMPARE(f.plan.pageSize("top"), QSizeF(420, 297));
        f.plan.setPagePortrait("top", 0, true);
        f.plan.setPagePortrait("3d", 1, true);
        f.plan.setPagePortrait("report", 0, true);
        QCOMPARE(f.plan.pageSize("top"), QSizeF(297, 420));
        QVERIFY(!f.plan.pagePortrait("front") && !f.plan.pagePortrait("3d", 0) && f.plan.pagePortrait("3d", 1));
        QVERIFY(!f.plan.pagePortrait("report"));
        // Moving the camera keeps it upright.
        f.plan.setSketchCamera(QVector3D(1000, -20000, 5000), QVector3D(0, 1, 0), 1);
        QVERIFY(f.plan.pagePortrait("3d", 1));
        // Kept through a save; undone.
        Plan copy(&f.library);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QVERIFY(copy.pagePortrait("top") && !copy.pagePortrait("3d", 0) && copy.pagePortrait("3d", 1));
        // In the PDF, each page as it stands.
        const QString pdf = f.dir.path() + "/portrait.pdf";
        QVERIFY(f.plan.exportPdf(pdf));
        QFile file(pdf);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray bytes = file.readAll();
        static const QRegularExpression box(QStringLiteral("/MediaBox \\[0 0 ([0-9.]+) ([0-9.]+)\\]"));
        QStringList shapes;
        for (auto it = box.globalMatch(QString::fromLatin1(bytes)); it.hasNext();) {
            const auto m = it.next();
            shapes << (m.captured(1).toDouble() > m.captured(2).toDouble() ? "L" : "P");
        }
        const QStringList pages = f.plan.sheetPageList();
        QStringList expected;
        int sketch = 0;
        for (const QString &k : pages)
            expected << (k == "top" || (k == "3d" && sketch++ == 1) ? "P" : "L");
        QCOMPARE(shapes, expected);
        f.plan.undo();
        f.plan.undo();
        QVERIFY(!f.plan.pagePortrait("3d", 1));
        f.plan.undo();
        QVERIFY(!f.plan.pagePortrait("top"));
    }

    void drawingPagesHaveCopiesOfTheirOwn() {
        Fixture_ f;
        const QString pipe = f.plan.addPipe(-5000, 3000, 5000, 3000, 6000, "LX1");
        const QString left = f.plan.addFixture("Acme@Probe@1.gdtf", "", -2000, 3000);
        const QString right = f.plan.addFixture("Acme@Probe@1.gdtf", "", 2000, 3000);
        QVERIFY(!pipe.isEmpty() && !left.isEmpty() && !right.isEmpty());
        f.plan.setSheetPage("front", true);
        // A copy right after its page, set as it is.
        f.plan.setSheetLabelShown("top", "heights", true);
        const QString copy = f.plan.copySheetPage("top");
        QCOMPARE(copy, QString("top#2"));
        QVERIFY(Plan::isDrawingPage(copy) && Plan::isPageCopy(copy) && Plan::pageView(copy) == "top");
        QVERIFY(!Plan::isDrawingPage("top#1") && !Plan::isDrawingPage("report#2") && !Plan::isDrawingPage("top#x"));
        QCOMPARE(f.plan.sheetPages().indexOf(copy), f.plan.sheetPages().indexOf("top") + 1);
        QVERIFY(f.plan.sheetLabelShown(copy, "heights"));
        QCOMPARE(f.plan.copySheetPage("top"), QString("top#3"));
        QCOMPARE(f.plan.copySheetPage("front"), QString("front#2"));
        // Each its own: area, name, line weights, what it hides.
        f.plan.setSheetArea(-3000, 2000, 0, 4000, copy);
        QVERIFY(f.plan.hasSheetArea(copy) && !f.plan.hasSheetArea("top"));
        f.plan.setPageName(copy, "  Stage   right ");
        QCOMPARE(f.plan.pageName(copy), QString("Stage right"));
        f.plan.setPageLine(copy, "structure", 3);
        f.plan.setPageLine(copy, "fixtures", 9);
        QCOMPARE(f.plan.pageLine(copy, "structure"), 3.0);
        QCOMPARE(f.plan.pageLine(copy, "fixtures"), Plan::kMaxPageLine);
        QCOMPARE(f.plan.pageLine("top", "structure"), 1.0);
        f.plan.hideOnPage(copy, {right});
        QCOMPARE(f.plan.pageHiddenCount(copy), 1);
        const Fixture *r = nullptr;
        for (const Fixture &x : f.plan.fixtures())
            if (x.uuid == right)
                r = &x;
        QVERIFY(r && f.plan.isVisible(*r));
        {
            const Plan::PageScope scope(&f.plan, copy);
            QVERIFY(!f.plan.isVisible(*r));
            const Plan::PageScope inner(&f.plan, "top");
            QVERIFY(f.plan.isVisible(*r));
        }
        QVERIFY(f.plan.isVisible(*r));
        // Heavier lines draw more ink; the copy's hidden fixture none.
        const auto ink = [&](const QString &page, int report) {
            QImage image(1200, 850, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::white);
            QPainter painter(&image);
            f.plan.paintSheetPage(painter, QRectF(0, 0, 1200, 850), 1200 / 420.0 * 1.5, page, report);
            painter.end();
            int dark = 0;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    dark += qGray(image.pixel(x, y)) < 128;
            return dark;
        };
        f.plan.setSheetArea(-6000, 1000, 6000, 5000, "top#3");
        const int usual = ink("top#3", 0);
        f.plan.setPageLine("top#3", "structure", 4);
        f.plan.setPageLine("top#3", "fixtures", 4);
        QVERIFY2(ink("top#3", 0) > usual * 1.2, qPrintable(QString("%1 vs %2").arg(ink("top#3", 0)).arg(usual)));
        f.plan.setPageLine("top#3", "structure", 1);
        f.plan.setPageLine("top#3", "fixtures", 1);
        QCOMPARE(ink("top#3", 0), usual);
        f.plan.hideOnPage("top#3", {right, left});
        QVERIFY(ink("top#3", 0) < usual);
        f.plan.showAllOnPage("top#3");
        QCOMPARE(ink("top#3", 0), usual);
        // The elevations' drawing too, fixtures and truss.
        const int front = ink("front#2", 0);
        f.plan.setPageLine("front#2", "structure", 4);
        f.plan.setPageLine("front#2", "fixtures", 4);
        QVERIFY2(ink("front#2", 0) > front * 1.1, qPrintable(QString("%1 vs %2").arg(ink("front#2", 0)).arg(front)));
        QCOMPARE(ink("front", 0), front);
        // A layer left off one page only.
        const QString layer = f.plan.layerList().first().uuid;
        f.plan.setPageLayerShown("front#2", layer, false);
        QVERIFY(!f.plan.pageLayerShown("front#2", layer) && f.plan.pageLayerShown("front", layer));
        // Kept through a save.
        Plan again(&f.library);
        QVERIFY(again.fromJson(f.plan.toJson()));
        QCOMPARE(again.sheetPages(), f.plan.sheetPages());
        QCOMPARE(again.pageName(copy), QString("Stage right"));
        QVERIFY(again.hasSheetArea(copy) && again.sheetLabelShown(copy, "heights"));
        QCOMPARE(again.pageLine(copy, "structure"), 3.0);
        QCOMPARE(again.pageHiddenCount(copy), 1);
        QVERIFY(!again.pageLayerShown("front#2", layer));
        // In the PDF, every page.
        QVERIFY(f.plan.exportPdf(f.dir.path() + "/copies.pdf"));
        // Taken out, it goes with what it was set to; the original stays.
        f.plan.removeSheetPage(int(f.plan.sheetPageList().indexOf(copy)));
        QVERIFY(!f.plan.sheetPages().contains(copy) && f.plan.sheetPages().contains("top"));
        QVERIFY(!f.plan.hasSheetArea(copy) && f.plan.pageName(copy).isEmpty() && !f.plan.sheetLabelShown(copy, "heights"));
        f.plan.undo();
        QVERIFY(f.plan.sheetPages().contains(copy) && f.plan.pageName(copy) == "Stage right");
    }

    void pagesTakePicturesAndContactsALogo() {
        Fixture_ f;
        f.plan.addPipe(-5000, 3000, 5000, 3000, 6000, "LX1");
        QTemporaryDir dir;
        // An SVG (a red square, twice as wide as tall) and a PNG.
        const QString svg = dir.path() + "/logo.svg";
        {
            QFile file(svg);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 200 100'><rect width='200' height='100' fill='#ff0000'/></svg>");
        }
        const QString png = dir.path() + "/photo.png";
        QImage blue(300, 300, QImage::Format_RGB32);
        blue.fill(Qt::blue);
        QVERIFY(blue.save(png));
        const QString svgData = SheetImage::fromFile(svg), pngData = SheetImage::fromFile(png);
        QVERIFY(svgData.startsWith("data:image/svg+xml;base64,"));
        QVERIFY(pngData.startsWith("data:image/png;base64,"));
        QCOMPARE(SheetImage::size(svgData), QSizeF(200, 100));
        QString error;
        QVERIFY(SheetImage::fromFile(dir.path() + "/none.png", &error).isEmpty() && !error.isEmpty());

        const auto ink = [&](const QString &page, int index = 0) {
            QImage image(1200, 850, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::white);
            QPainter painter(&image);
            f.plan.paintSheetPage(painter, QRectF(0, 0, 1200, 850), 3, page, index);
            painter.end();
            return image;
        };
        // On the plan's page, centred on (100, 80) mm, 40 mm wide: 20 high, red there.
        const QString id = f.plan.addPageImage("top", 0, svgData, 100, 80, 40);
        QVERIFY(!id.isEmpty());
        QCOMPARE(f.plan.pageImage(id).value("rect").toRectF(), QRectF(80, 70, 40, 20));
        QCOMPARE(ink("top").pixelColor(300, 240), QColor(Qt::red));
        // Moved and resized (proportions kept), in one undo step each.
        f.plan.beginBlockMove();
        f.plan.movePageImage(id, 10, 10);
        f.plan.endBlockMove();
        f.plan.beginBlockMove();
        f.plan.resizePageImage(id, 60);
        f.plan.endBlockMove();
        QCOMPARE(f.plan.pageImage(id).value("rect").toRectF(), QRectF(10, 10, 60, 30));
        QCOMPARE(ink("top").pixelColor(int(40 * 3), int(25 * 3)), QColor(Qt::red));
        f.plan.undo();
        QCOMPARE(f.plan.pageImage(id).value("rect").toRectF(), QRectF(10, 10, 40, 20));
        // On a report page too, its own; a photo over the SVG.
        const QString photo = f.plan.addPageImage("report", 0, pngData, 20, 20, 20);
        QVERIFY(!photo.isEmpty());
        QCOMPARE(ink("report").pixelColor(60, 60), QColor(Qt::blue));
        QVERIFY(ink("top").pixelColor(60, 60) != QColor(Qt::blue));
        // Copied with its page, kept through a save, gone with a delete.
        const QString copy = f.plan.copySheetPage("top");
        QCOMPARE(f.plan.pageImages().size(), 3);
        QCOMPARE(ink(copy).pixelColor(60, 45), QColor(Qt::red));
        f.plan.removeSheetPage(int(f.plan.sheetPageList().indexOf(copy)));
        QCOMPARE(f.plan.pageImages().size(), 2);
        Plan again(&f.library);
        QVERIFY(again.fromJson(f.plan.toJson()));
        QCOMPARE(again.pageImages().size(), 2);
        QCOMPARE(again.pageImage(id).value("rect").toRectF(), QRectF(10, 10, 40, 20));
        f.plan.removePageImage(photo);
        QCOMPARE(f.plan.pageImages().size(), 1);

        // A contact's logo, beside its name in the title block.
        f.plan.setContactsShown(true);
        f.plan.setContact(0, "firstName", "Ada");
        const QImage plain = ink("top");
        f.plan.setContact(0, "logo", pngData);
        QCOMPARE(f.plan.contacts().first().toMap().value("logo").toString(), pngData);
        const QImage logo = ink("top");
        QVERIFY(logo != plain);
        int blues = 0;
        for (int y = 0; y < logo.height(); y += 2)
            for (int x = 0; x < logo.width(); x += 2)
                blues += logo.pixelColor(x, y) == QColor(Qt::blue);
        QVERIFY2(blues > 100, qPrintable(QString::number(blues)));
        QVERIFY(again.fromJson(f.plan.toJson()));
        QCOMPARE(again.contacts().first().toMap().value("logo").toString(), pngData);
        // A contact with only a logo still counts.
        f.plan.setContact(0, "firstName", "");
        QVERIFY(again.fromJson(f.plan.toJson()));
        QCOMPARE(again.contacts().size(), 1);
        f.plan.setContact(0, "logo", "");
        QCOMPARE(ink("top") == plain, false); // the name is gone too
    }

    void sheetPagesTakeNotesAndLegendSymbolsTurn() {
        Fixture_ f;
        f.plan.addPipe(-5000, 3000, 5000, 3000, 6000, "LX1");
        f.plan.addFixture("Acme@Probe@1.gdtf", "", 0, 3000);
        const auto ink = [&](const QString &page) {
            QImage image(1200, 850, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::white);
            QPainter painter(&image);
            f.plan.paintSheetPage(painter, QRectF(0, 0, 1200, 850), 1200 / 420.0 * 1.5, page, 0);
            painter.end();
            return image;
        };
        const QImage before = ink("top");
        // A note on the plan's page only, with an arrow; not on a page that is not a drawing.
        QVERIFY(f.plan.addSheetNote("report", 0, 0, 0, 0, "No").isEmpty());
        const QString id = f.plan.addSheetNote("top", -2000, 1000, 0, 3000, "  FOH side  ");
        QVERIFY(!id.isEmpty());
        QCOMPARE(f.plan.sheetNote(id).value("text").toString(), QString("FOH side"));
        QVERIFY(ink("top") != before);
        // Copied with its page, gone with the copy.
        const QString copy = f.plan.copySheetPage("top");
        QCOMPARE(f.plan.sheetNotes().size(), 2);
        f.plan.removeSheetPage(int(f.plan.sheetPageList().indexOf(copy)));
        QCOMPARE(f.plan.sheetNotes().size(), 1);
        // Moved by its text, the arrow staying; edited; bigger; kept through a save.
        f.plan.beginBlockMove();
        f.plan.moveSheetNote(id, "text", -3000, 500);
        f.plan.endBlockMove();
        QCOMPARE(f.plan.sheetNote(id).value("at").toPointF(), QPointF(-3000, 500));
        QCOMPARE(f.plan.sheetNote(id).value("tip").toPointF(), QPointF(0, 3000));
        f.plan.setSheetNoteText(id, "Front of house");
        f.plan.scaleSheetNote(id, 1.25);
        Plan again(&f.library);
        QVERIFY(again.fromJson(f.plan.toJson()));
        QCOMPARE(again.sheetNotes().size(), 1);
        QCOMPARE(again.sheetNote(id).value("text").toString(), QString("Front of house"));
        QCOMPARE(again.sheetNote(id).value("size").toDouble(), 1.25);
        f.plan.removeSheetNote(id);
        QVERIFY(f.plan.sheetNotes().isEmpty());
        QCOMPARE(ink("top"), before);
        // The legend's symbol turned, by quarters, back upright.
        const QString key = f.plan.legendKeys().first();
        f.plan.turnLegendSymbol(key, 90);
        f.plan.turnLegendSymbol(key, 90);
        f.plan.turnLegendSymbol(key, 270);
        QCOMPARE(f.plan.legendRotation(key), 90.0);
        QVERIFY(ink("top") != before);
        f.plan.turnLegendSymbol(key, -45);
        QCOMPARE(f.plan.legendRotation(key), 45.0);
        QVERIFY(again.fromJson(f.plan.toJson()));
        QCOMPARE(again.legendRotation(key), 45.0);
        f.plan.resetLegendRotation(key);
        QCOMPARE(f.plan.legendRotation(key), 0.0);
        QCOMPARE(ink("top"), before);
    }

    void readsADxfFromAbove() {
        CadDrawing d;
        QString error;
        QVERIFY2(Cad::readDxf(sampleDxf(), &d, &error), qPrintable(error));
        QCOMPARE(d.unitMm, 10.0);
        // Layer 0 holds nothing once the seat's lines take the insert's layer.
        QStringList names;
        for (const CadDrawing::Layer &l : d.layers)
            names << l.name;
        QCOMPARE(names, QStringList({"WALLS", "SEATS", "HIDDEN"}));
        QVERIFY(d.layers[2].off);
        QVERIFY(d.layers[1].dashed);
        QCOMPARE(d.skipped, QString("HATCH 1"));
        // The room, the arc, the L and the hidden circle; then the seat's line and circle.
        QCOMPARE(d.paths.size(), 6);
        QVERIFY(d.paths[0].closed);
        QCOMPARE(d.paths[0].points.size(), 4);
        // A bulge of 1 is a half circle, anticlockwise: under its chord.
        const QPolygonF arc = d.paths[1].points;
        QVERIFY(std::any_of(arc.cbegin(), arc.cend(), [](const QPointF &p) { return QLineF(p, QPointF(50, -50)).length() < 0.5; }));
        // The seat: its base taken off, doubled, turned a quarter, where it is inserted.
        const CadDrawing::Path &line = d.paths[4];
        QCOMPARE(line.points.size(), 2);
        QVERIFY(QLineF(line.points[0], QPointF(200, 100)).length() < 1e-6);
        QVERIFY(QLineF(line.points[1], QPointF(200, 200)).length() < 1e-6);
        QCOMPARE(line.layer, 1);
        QCOMPARE(d.colorOf(line), QRgb(0xff0000ff)); // BYBLOCK: the insert's blue
        QVERIFY(line.dashed);                        // its layer's dashes
        const QRectF circle = d.paths[5].bounds;
        QVERIFY(QLineF(circle.center(), QPointF(160, 150)).length() < 0.1);
        QVERIFY(std::abs(circle.width() - 40) < 0.1);
        QCOMPARE(d.colorOf(d.paths[5]), d.layers[1].color);
        // Seen from below (its extrusion down): mirrored across.
        QVERIFY(QLineF(d.paths[3].bounds.center(), QPointF(-300, 300)).length() < 0.1);
        // Texts: escapes and codes read, a paragraph a line, aligned as said.
        QCOMPARE(d.texts.size(), 2);
        QCOMPARE(d.texts[0].text, QString("Scène Ø50"));
        QCOMPARE(d.texts[0].at, QPointF(500, 250));
        QCOMPARE(d.texts[0].halign, 1);
        QCOMPARE(d.texts[1].text, QString("Line one\nLine two"));
        QCOMPARE(d.texts[1].valign, 3);
        // Kept as blocks, the same once unpacked.
        QCOMPARE(d.blocks.size(), 2);
        CadDrawing back;
        QVERIFY(CadDrawing::unpack(d.pack(), &back));
        QCOMPARE(back.paths.size(), d.paths.size());
        QCOMPARE(back.texts.size(), d.texts.size());
        QVERIFY(QLineF(back.paths[4].points[1], QPointF(200, 200)).length() < 1e-4);
        QCOMPARE(back.bounds, d.bounds);
        // Not a DXF.
        QVERIFY(!Cad::readDxf("hello", &back, &error));
    }

    void sectionStandsInTheRoom() {
        const QByteArray dxf = sectionDxf();
        CadDrawing d;
        QString error;
        QVERIFY2(Cad::readDxf(dxf, &d, &error), qPrintable(error));
        Fixture_ f;
        const QString uuid = f.plan.addUnderlay(d, "Section");
        QCOMPARE(f.plan.underlays().first().unitMm, 1000.0);
        QVERIFY(!f.plan.hasStandingDrawing());

        // Its floor's left end, where the plan has (2, 1) m, running along +y.
        const QPointF floorLeft = f.plan.underlays().first().transform().map(QPointF(0, 2));
        f.plan.standUnderlay(uuid, floorLeft.x(), floorLeft.y(), 2000, 1000, 2000, 9000);
        const Underlay u = f.plan.underlays().first();
        QVERIFY(u.standing);
        QVERIFY(f.plan.hasStandingDrawing());
        QVERIFY((u.roomPoint(QPointF(0, 2)) - QVector3D(2000, 1000, 0)).length() < 0.01f);
        QVERIFY((u.roomPoint(QPointF(10, 8)) - QVector3D(2000, 11000, 6000)).length() < 0.01f);
        // Seen from the side it shows across; from the front, edge on, not at all.
        QTransform side;
        QVERIFY(u.viewTransform("side", &side));
        QCOMPARE(side.map(QPointF(3, 6)), Plan::project("side", u.roomPoint(QPointF(3, 6))));
        QTransform front;
        QVERIFY(!u.viewTransform("front", &front));
        // The magnet holds on the gallery's corner, and the volume tool takes its heights from there.
        const QPointF gallery = Plan::project("side", QVector3D(2000, 4000, 4000));
        const QVariantMap held = f.plan.objectSnapInView("side", gallery.x() + 40, gallery.y() - 30, 100);
        QCOMPARE(QPointF(held.value("x").toDouble(), held.value("y").toDouble()), gallery);
        // Not laid on the plan any more: no outline, no corner there.
        QPointF to;
        QVERIFY(!f.plan.underlaySnap(QPointF(2000, 1000), 100, &to));
        // In 3D, its lines stand where it does.
        bool high = false;
        for (const auto &l : f.plan.underlayLines())
            high = high || std::abs(l.first.z() - 6000) < 0.5f || std::abs(l.second.z() - 6000) < 0.5f;
        QVERIFY(high);

        // Saved and opened again, it still stands.
        Fixture_ g2;
        const QString path = f.dir.path() + "/section.lxplot";
        QVERIFY(f.plan.save(path));
        QVERIFY(g2.plan.load(path));
        QCOMPARE(g2.plan.underlays().size(), 1);
        QVERIFY(g2.plan.underlays().first().standing);
        QCOMPARE(g2.plan.underlays().first().base, u.base);

        // Laid flat again: back on the plan, its floor point where it stood.
        f.plan.layUnderlayFlat(uuid);
        QVERIFY(!f.plan.underlays().first().standing);
        QVERIFY(QLineF(f.plan.underlays().first().transform().map(QPointF(0, 2)), QPointF(2000, 1000)).length() < 0.01);
    }

    void readsAPdfsLines() {
        // A plan printed to PDF by Qt (compressed, y down on its painter):
        // pipes in blue, one of them in two pieces, the room in black, a
        // number's tick too short to be a pipe, and a white sheet behind.
        QTemporaryDir dir;
        const QString path = dir.path() + "/venue.pdf";
        {
            QPdfWriter writer(path);
            writer.setResolution(72);
            writer.setPageSize(QPageSize(QPageSize::A4));
            writer.setPageMargins(QMarginsF(0, 0, 0, 0));
            QPainter p(&writer);
            p.fillRect(QRectF(0, 0, 595, 842), Qt::white);
            p.setPen(QPen(Qt::black, 1));
            p.drawRect(QRectF(50, 50, 450, 650));
            p.setPen(QPen(QColor(0, 0, 221), 1));
            p.drawLine(QPointF(100, 700), QPointF(400, 700));
            p.drawLine(QPointF(100, 660), QPointF(250, 660));
            p.drawLine(QPointF(250, 660), QPointF(400, 660));
            p.drawLine(QPointF(400, 620), QPointF(100, 620));
            p.drawLine(QPointF(450, 700), QPointF(450, 500));
            p.drawLine(QPointF(90, 700), QPointF(90, 697));
            p.setBrush(Qt::magenta);
            p.setPen(Qt::NoPen);
            p.drawEllipse(QPointF(300, 300), 20, 20);
        }
        CadDrawing d;
        QString error;
        QVERIFY2(Cad::readFile(path, &d, &error), qPrintable(error));
        QVERIFY(d.paperMm > 0);
        QStringList names;
        for (const auto &l : d.layers)
            names << l.name;
        QVERIFY2(names.contains("Blue #0000DD"), qPrintable(names.join(", ")));
        QVERIFY(names.contains("Black #000000"));
        QVERIFY(names.contains("Magenta #FF00FF"));
        QVERIFY(!names.contains("White #FFFFFF"));
        // Points, y up: the room's rectangle 450 × 650.
        bool room = false;
        for (const auto &p : d.paths)
            room = room || (d.layers[p.layer].name.startsWith("Black") && qRound(p.bounds.width()) == 450 && qRound(p.bounds.height()) == 650);
        QVERIFY(room);
        // The circle, round.
        for (const auto &p : d.paths)
            if (d.layers[p.layer].name.startsWith("Magenta"))
                QVERIFY(p.points.size() >= 16 && qRound(p.bounds.width()) == 40);

        Fixture_ f;
        const QString uuid = f.plan.addUnderlay(d, "venue");
        // At 1:100 until said otherwise.
        QCOMPARE(qRound(f.plan.underlayInfo(uuid).value("scale").toDouble()), 100);
        f.plan.setUnderlay(uuid, "scale", 50);
        QCOMPARE(qRound(f.plan.underlayInfo(uuid).value("scale").toDouble()), 50);
        // Every blue line a metre long or more: three across, the cut one whole, and one up and down.
        QCOMPARE(f.plan.pipesFromUnderlay(uuid, "Blue #0000DD"), 4);
        QCOMPARE(f.plan.pipes().size(), 4);
        const double pt = 25.4 / 72 * 50;
        for (int i = 0; i < 3; ++i) {
            const Pipe &p = f.plan.pipes()[i];
            QCOMPARE(qRound(QLineF(p.a, p.b).length()), qRound(300 * pt));
            QVERIFY(p.a.x() < p.b.x());
            QCOMPARE(qRound(p.a.y()), qRound(p.b.y()));
        }
        // Numbered from the bottom up.
        QVERIFY(f.plan.pipes()[0].a.y() < f.plan.pipes()[1].a.y() && f.plan.pipes()[1].a.y() < f.plan.pipes()[2].a.y());
        QCOMPARE(qRound(QLineF(f.plan.pipes()[3].a, f.plan.pipes()[3].b).length()), qRound(200 * pt));
        // Again: none, they are there.
        QCOMPARE(f.plan.pipesFromUnderlay(uuid, "Blue #0000DD"), 0);
        f.plan.undo();
        QCOMPARE(f.plan.pipes().size(), 0);
        // One clicked: the cut line, whole.
        const Pipe cut = [&] {
            f.plan.pipesFromUnderlay(uuid, "Blue #0000DD");
            const Pipe p = f.plan.pipes()[1];
            f.plan.undo();
            return p;
        }();
        const QPointF onIt = cut.a + (cut.b - cut.a) * 0.2;
        QVERIFY(!f.plan.pipeFromUnderlayAt(onIt.x(), onIt.y() + 30, 100).isEmpty());
        QCOMPARE(qRound(QLineF(f.plan.pipes().last().a, f.plan.pipes().last().b).length()), qRound(300 * pt));
        QVERIFY(f.plan.pipeFromUnderlayAt(onIt.x(), onIt.y() + 3000, 100).isEmpty());
        // Scaled from a length: that pipe is really 12 m, its left end stays.
        f.plan.scaleUnderlay(uuid, cut.a.x(), cut.a.y(), cut.b.x(), cut.b.y(), 12000);
        const QVariantMap line = f.plan.underlayLineAt(onIt.x(), onIt.y(), 100);
        QCOMPARE(qRound(line.value("x1").toDouble()), qRound(cut.a.x()));
        QCOMPARE(qRound(line.value("y1").toDouble()), qRound(cut.a.y()));
        QCOMPARE(qRound(QLineF(line.value("x1").toDouble(), line.value("y1").toDouble(), line.value("x2").toDouble(),
                               line.value("y2").toDouble()).length()), 12000);
        // Saved and opened again, still a PDF at its scale.
        QVERIFY(f.plan.save(dir.path() + "/venue.lxplot"));
        Plan again(&f.library);
        QVERIFY(again.load(dir.path() + "/venue.lxplot"));
        QCOMPARE(qRound(again.underlayInfo(again.underlays().first().uuid).value("scale").toDouble() * 10),
                 qRound(12000 / (300 * 25.4 / 72) * 10));
    }

    void straightDrawingLinesAreDrawn() {
        // A line straight up has empty bounds: it is drawn all the same.
        Fixture_ f;
        CadDrawing d;
        d.layers.append({"0", 0xffffffff, false, false});
        CadDrawing::Block model;
        CadDrawing::Path up;
        up.points = QPolygonF({QPointF(0, -2), QPointF(0, 2)});
        model.paths.append(up);
        d.blocks.append(model);
        d.unitMm = 1000;
        d.flatten();
        f.plan.addUnderlay(d, "line");
        QImage image(200, 200, QImage::Format_ARGB32_Premultiplied);
        PlanStyle style;
        image.fill(style.background);
        QPainter painter(&image);
        PlanRenderer::paint(painter, f.plan, PlanRenderer::transform(QRectF(0, 0, 200, 200), QPointF(0, 0), 30), QRectF(0, 0, 200, 200), style);
        painter.end();
        int marked = 0;
        for (int y = 40; y < 160; ++y)
            for (int x = 95; x <= 105; ++x)
                marked += image.pixelColor(x, y) != style.background;
        QVERIFY(marked > 60);
    }

    void drawingBecomesWallsDoorsAndMore() {
        // A drawing in metres: a wall line, a room outline, a door's swing,
        // a drape drawn as a wave, a sub's rectangle.
        Fixture_ f;
        CadDrawing d;
        d.layers.append({"0", 0xffffffff, false, false});
        CadDrawing::Block model;
        auto path = [&](QPolygonF pts, bool closed) {
            CadDrawing::Path p;
            p.points = pts;
            p.closed = closed;
            model.paths.append(p);
        };
        path({QPointF(0, 0), QPointF(10, 0)}, false);                                        // a wall
        path({QPointF(0, 20), QPointF(8, 20), QPointF(8, 26), QPointF(0, 26)}, true);        // a room
        QPolygonF swing;                                                                      // hinge (2, 0), 0.9 m
        for (int i = 0; i <= 16; ++i) {
            const double a = M_PI / 2 * i / 16;
            swing << QPointF(2 + 0.9 * std::cos(a), 0.9 * std::sin(a));
        }
        path(swing, false);
        QPolygonF wave;
        for (int i = 0; i <= 40; ++i)
            wave << QPointF(i * 0.2, 12 + 0.1 * std::sin(i));
        path(wave, false);
        path({QPointF(14, 0), QPointF(15.2, 0), QPointF(15.2, 0.8), QPointF(14, 0.8)}, true); // a sub
        d.blocks.append(model);
        d.unitMm = 1000;
        d.flatten();
        f.plan.addUnderlay(d, "venue");

        // The line: straight, a wall, a pipe, a drape, a door.
        QVariantMap e = f.plan.underlayElementAt(6000, 30, 100);
        QVERIFY(e.value("straight").toBool());
        QVERIFY(!e.value("closed").toBool());
        QCOMPARE(qRound(e.value("x2").toDouble() - e.value("x1").toDouble()), 10000);
        // The room: inside it, its outline.
        e = f.plan.underlayElementAt(4000, 23000, 100);
        QVERIFY(e.value("closed").toBool());
        QCOMPARE(e.value("points").toList().size(), 4);
        // The swing: a door from its hinge along the wall, the leaf toward +y (left of +x).
        e = f.plan.underlayElementAt(2000 + 900 * std::cos(0.7), 900 * std::sin(0.7), 50);
        const QVariantMap door = e.value("door").toMap();
        QVERIFY(!door.isEmpty());
        QCOMPARE(qRound(door.value("x1").toDouble()), 2000);
        QCOMPARE(qRound(door.value("y1").toDouble()), 0);
        // The wave: a drape end to end.
        e = f.plan.underlayElementAt(4000, 12050, 150);
        QVERIFY(!e.value("straight").toBool());
        const QVariantMap drape = e.value("drape").toMap();
        QCOMPARE(qRound(drape.value("x2").toDouble() - drape.value("x1").toDouble()), 8000);

        // Walls round the room: four, grouped, into the corners.
        e = f.plan.underlayElementAt(4000, 23000, 100);
        QVERIFY(!f.plan.addWall(e.value("points").toList(), true, 200, 3000).isEmpty());
        QCOMPARE(f.plan.tapes().size(), 4);
        for (const Tape &t : f.plan.tapes()) {
            QVERIFY(t.isWall());
            QCOMPARE(t.group, f.plan.tapes().first().group);
            QCOMPARE(qRound(t.size().height()), 200);
        }
        QCOMPARE(qRound(f.plan.tapes().first().size().width()), 8200);
        f.plan.undo();
        QCOMPARE(f.plan.tapes().size(), 0);

        // The wall, then the door in it: two pieces and a lintel over 2.1 m.
        QVERIFY(!f.plan.addWall(QVariantList{QPointF(0, 0), QPointF(10000, 0)}, false, 200, 4000).isEmpty());
        QCOMPARE(qRound(f.plan.tapes().first().size().width()), 10000);
        QVERIFY(!f.plan.addDoor(door.value("x1").toDouble(), door.value("y1").toDouble(), door.value("x2").toDouble(),
                                door.value("y2").toDouble(), 2100, door.value("flip").toBool()).isEmpty());
        QList<double> widths;
        double lintel = 0;
        QString group;
        for (const Tape &t : f.plan.tapes()) {
            if (t.isDoor()) {
                group = t.group;
                continue;
            }
            QVERIFY(t.isWall());
            widths << qRound(t.size().width());
            if (t.base > 0)
                lintel = t.base;
        }
        std::sort(widths.begin(), widths.end());
        QCOMPARE(widths, QList<double>({900, 2000, 7100}));
        QCOMPARE(lintel, 2100.0);
        QVERIFY(!group.isEmpty());
        for (const Tape &t : f.plan.tapes())
            QCOMPARE(t.group, group);

        // A sub and a hung line array: boxes that say what they are, saved so.
        e = f.plan.underlayElementAt(14600, 400, 100);
        QVERIFY(e.value("closed").toBool());
        QVERIFY(!f.plan.extrudeOutline(e.value("points").toList(), 600, false, 0, "sub").isEmpty());
        QVERIFY(!f.plan.extrudeOutline(e.value("points").toList(), 4000, false, 6000, "array").isEmpty());
        QTemporaryDir dir;
        QVERIFY(f.plan.save(dir.path() + "/roles.lxplot"));
        Plan again(&f.library);
        QVERIFY(again.load(dir.path() + "/roles.lxplot"));
        QStringList roles;
        for (const Tape &t : again.tapes())
            roles << (t.isDoor() ? QString("door%1").arg(qRound(t.tall)) : t.role);
        std::sort(roles.begin(), roles.end());
        QCOMPARE(roles, QStringList({"array", "door2100", "sub", "wall", "wall", "wall"}));
        // Drawn on the plan without trouble.
        QImage image(400, 300, QImage::Format_ARGB32_Premultiplied);
        QPainter painter(&image);
        PlanRenderer::paint(painter, again, PlanRenderer::transform(QRectF(0, 0, 400, 300), QPointF(5000, 0), 30), QRectF(0, 0, 400, 300),
                            PlanStyle());
    }

    void wallsMeetCleanly() {
        auto line = [](QPointF a, QPointF b) { return QVariantMap{{"points", QVariantList{a, b}}, {"closed", false}}; };
        auto has = [](const QPolygonF &poly, QPointF p) {
            for (const QPointF &q : poly)
                if (QLineF(q, p).length() < 1)
                    return true;
            return false;
        };
        {
            // Four lines round a room, picked together: one outline, the walls outside it, mitred.
            Fixture_ f;
            const QStringList made = f.plan.addWalls({line({0, 0}, {8000, 0}), line({8000, 0}, {8000, 6000}),
                                                      line({0, 6000}, {8000, 6000}), line({0, 0}, {0, 6000})},
                                                     200, 3000, "wall", 1);
            QCOMPARE(made.size(), 4);
            QPolygonF all;
            for (const Tape &t : f.plan.tapes())
                all += t.outline();
            QCOMPARE(all.boundingRect(), QRectF(-200, -200, 8400, 6400));
            // The front wall: its inner face on the line, its ends cut at 45°.
            const Tape *front = nullptr;
            for (const Tape &t : f.plan.tapes())
                if (t.outline().boundingRect().bottom() <= 1)
                    front = &t;
            QVERIFY(front);
            const QPolygonF o = front->outline();
            QVERIFY(has(o, {0, 0}) && has(o, {8000, 0}) && has(o, {-200, -200}) && has(o, {8200, -200}));
            // Inside instead: within the room.
            f.plan.undo();
            f.plan.addWalls({line({0, 0}, {8000, 0}), line({8000, 0}, {8000, 6000}), line({0, 6000}, {8000, 6000}), line({0, 0}, {0, 6000})},
                            200, 3000, "wall", -1);
            all.clear();
            for (const Tape &t : f.plan.tapes())
                all += t.outline();
            QCOMPARE(all.boundingRect(), QRectF(0, 0, 8000, 6000));
            // What would be laid, shown before.
            QCOMPARE(f.plan.wallFootprints({line({0, 9000}, {4000, 9000})}, 200).size(), 1);
        }
        {
            // A wall, then another from its end: both mitred at the corner.
            Fixture_ f;
            f.plan.addWall({QPointF(0, 0), QPointF(5000, 0)}, false, 200, 3000);
            f.plan.addWall({QPointF(5000, 0), QPointF(5000, 4000)}, false, 200, 3000);
            QCOMPARE(f.plan.tapes().size(), 2);
            QVERIFY(has(f.plan.tapes()[0].outline(), {5100, -100}) && has(f.plan.tapes()[0].outline(), {4900, 100}));
            QVERIFY(has(f.plan.tapes()[1].outline(), {5100, -100}) && has(f.plan.tapes()[1].outline(), {4900, 100}));
            // One coming onto its side stops on its face.
            f.plan.addWall({QPointF(2500, 3000), QPointF(2500, 0)}, false, 200, 3000);
            QCOMPARE(qRound(f.plan.tapes()[2].outline().boundingRect().top()), 100);
            QCOMPARE(qRound(f.plan.tapes()[2].outline().boundingRect().bottom()), 3000);
            // A door in the mitred wall: the corner kept on the piece left.
            f.plan.addDoor(1000, 0, 1900, 0, 2100);
            bool corner = false;
            int pieces = 0;
            for (const Tape &t : f.plan.tapes())
                if (t.isWall() && t.outline().boundingRect().bottom() <= 101) {
                    ++pieces;
                    corner = corner || has(t.outline(), {5100, -100});
                }
            QCOMPARE(pieces, 3);
            QVERIFY(corner);
            f.plan.addWalls({line({0, 6000}, {3000, 6000}), line({3000, 6000}, {3000, 9000}), line({3000, 9000}, {0, 9000}),
                             line({0, 9000}, {0, 6000})}, 300, 3000, "wall", 1);
            f.plan.addWalls({line({6000, 6000}, {9000, 8000})}, 1000, 1200, "barrier", 1);
            if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOTS"))
                f.plan.save(qEnvironmentVariable("LXPLOT_SHOTS") + "/walls.lxplot");
        }
        {
            // A line drawn on the plan made into a wall, in its place, in one undo.
            Fixture_ f;
            const QString drawn = f.plan.addShape("line", 0, 0, 4000, 0);
            const QVariantMap e = f.plan.shapeElementAt(2000, 50, 100);
            QCOMPARE(e.value("source").toString(), drawn);
            QVERIFY(e.value("straight").toBool() && e.contains("door") && e.contains("drape"));
            f.plan.beginBatch();
            f.plan.addWalls({QVariantMap{{"points", e.value("points")}, {"closed", false}}}, 200, 3000, "wall", 0);
            f.plan.removeShapes({drawn});
            f.plan.endBatch();
            QCOMPARE(f.plan.tapes().size(), 1);
            QVERIFY(f.plan.tapes().first().isWall());
            f.plan.undo();
            QCOMPARE(f.plan.tapes().size(), 1);
            QCOMPARE(f.plan.tapes().first().kind, QString("line"));
            // A rectangle drawn: an outline.
            const QString rect = f.plan.addShape("rect", 0, 2000, 2000, 3000);
            QVERIFY(f.plan.shapeElement(rect).value("closed").toBool());
        }
    }

    void picksJoinIntoOne() {
        Fixture_ f;
        // A swing (a quarter circle about 0,0, radius 900, from +y to +x) and its leaf, picked apart.
        QVariantList arc;
        for (int i = 0; i <= 12; ++i)
            arc.append(QPointF(900 * std::sin(i * M_PI / 24), 900 * std::cos(i * M_PI / 24)));
        const QVariantMap swing{{"points", arc}, {"closed", false}};
        const QVariantMap leaf{{"points", QVariantList{QPointF(0, 0), QPointF(0, 900)}}, {"closed", false}};
        const QVariantMap door = f.plan.joinElements({swing, leaf}).value("door").toMap();
        // The leaf stands up the y axis: the opening runs along x, from the hinge.
        QCOMPARE(qRound(door.value("x1").toDouble()), 0);
        QCOMPARE(qRound(door.value("y1").toDouble()), 0);
        QCOMPARE(qRound(door.value("x2").toDouble()), 900);
        QCOMPARE(qRound(door.value("y2").toDouble()), 0);
        // The leaf the other way: the opening along y.
        const QVariantMap other{{"points", QVariantList{QPointF(0, 0), QPointF(900, 0)}}, {"closed", false}};
        const QVariantMap door2 = f.plan.joinElements({swing, other}).value("door").toMap();
        QCOMPARE(qRound(door2.value("x2").toDouble()), 0);
        QCOMPARE(qRound(door2.value("y2").toDouble()), 900);
        // A wall line ending at the swing, joined with it: the wall leaves the door out, square at its end.
        const QVariantMap wallLine{{"points", QVariantList{QPointF(-3000, 900), QPointF(0, 900)}}, {"closed", false}};
        const QVariantMap withWall = f.plan.joinElements({wallLine, swing, other});
        QVERIFY(withWall.contains("door"));
        const QVariantList wp = withWall.value("wallParts").toList();
        QCOMPARE(wp.size(), 1);
        QCOMPARE(wp.first().toMap().value("points").toList().size(), 2);
        // Made in a wall along x: cut out of it.
        f.plan.addWall({QPointF(-3000, -100), QPointF(4000, -100)}, false, 200, 3000);
        f.plan.addDoor(door.value("x1").toDouble(), door.value("y1").toDouble(), door.value("x2").toDouble(), door.value("y2").toDouble(),
                       2100, door.value("flip").toBool());
        int walls = 0;
        for (const Tape &t : f.plan.tapes())
            walls += t.isWall();
        QCOMPARE(walls, 3);
        // Two drawn lines end to end: one run, both shapes its sources; straight ones one straight line.
        const QString a = f.plan.addShape("line", 0, 5000, 2000, 5000), b = f.plan.addShape("line", 2000, 5000, 2000, 7000);
        const QVariantMap l = f.plan.joinElements({f.plan.shapeElement(a), f.plan.shapeElement(b)});
        QCOMPARE(l.value("parts").toList().size(), 1);
        QCOMPARE(l.value("points").toList().size(), 3);
        QCOMPARE(l.value("sources").toList().size(), 2);
        QVERIFY(!l.value("straight").toBool());
        const QString c = f.plan.addShape("line", 2000, 5000, 5000, 5000);
        const QVariantMap s = f.plan.joinElements({f.plan.shapeElement(a), f.plan.shapeElement(c)});
        QVERIFY(s.value("straight").toBool());
        QCOMPARE(qRound(s.value("x2").toDouble() - s.value("x1").toDouble()), 5000);
    }

    void readsAPdfsLayers() {
        // A PDF with layers of its own (optional content), one turned off, a
        // form drawn twice, a CMYK stroke, a curve, and text left out.
        const QByteArray content =
            "/OC /L1 BDC 0 0 1 RG 10 10 m 300 10 l S EMC\n"
            "/OC /L2 BDC 1 0 0 0 K 10 50 m 10 150 l S q 1 0 0 1 100 0 cm /F Do Q q 1 0 0 1 200 0 cm /F Do Q EMC\n"
            "BT /F1 12 Tf 10 200 Td (Stage) Tj ET\n"
            "10 300 m 10 350 60 350 60 300 c S\n";
        const QByteArray form = "0 0 m 0 40 l 40 40 l 40 0 l h S";
        QByteArray pdf = "%PDF-1.5\n";
        auto obj = [&](int n, const QByteArray &body) { pdf += QByteArray::number(n) + " 0 obj\n" + body + "\nendobj\n"; };
        obj(1, "<< /Type /Catalog /Pages 2 0 R /OCProperties << /OCGs [6 0 R 7 0 R] /D << /OFF [7 0 R] >> >> >>");
        obj(2, "<< /Type /Pages /Kids [3 0 R] /Count 1 /MediaBox [0 0 400 400] >>");
        obj(3, "<< /Type /Page /Parent 2 0 R /Contents 4 0 R /Resources << /Properties << /L1 6 0 R /L2 7 0 R >> /XObject << /F 5 0 R >> >> >>");
        obj(4, "<< /Length " + QByteArray::number(content.size()) + " >>\nstream\n" + content + "\nendstream");
        obj(5, "<< /Type /XObject /Subtype /Form /BBox [0 0 50 50] /Length " + QByteArray::number(form.size()) + " >>\nstream\n" + form + "\nendstream");
        obj(6, "<< /Type /OCG /Name (Pipes) >>");
        obj(7, "<< /Type /OCG /Name <FEFF00570061006C006C0073> >>"); // "Walls", UTF-16
        pdf += "trailer\n<< /Root 1 0 R >>\n%%EOF\n";
        CadDrawing d;
        QString error;
        QVERIFY2(Cad::readPdf(pdf, &d, &error), qPrintable(error));
        QStringList names;
        for (const auto &l : d.layers)
            names << l.name + (l.off ? " off" : "");
        QCOMPARE(names, QStringList({"Pipes", "Walls off", "0"}));
        QCOMPARE(d.paths.size(), 5);
        // The form twice, 100 and 200 points over, closed.
        QList<double> lefts;
        for (const auto &p : d.paths)
            if (p.closed)
                lefts << p.bounds.left();
        std::sort(lefts.begin(), lefts.end());
        QCOMPARE(lefts, QList<double>({100, 200}));
        // CMYK cyan is cyan.
        QCOMPARE(QColor(d.colorOf(d.paths[1])).name(), QString("#00ffff"));
        QVERIFY(d.skipped.contains("text 1"));
        // A protected file is said to be so.
        QVERIFY(!Cad::readPdf(QByteArray(pdf).replace("<< /Root 1 0 R >>", "<< /Root 1 0 R /Encrypt 9 0 R >>"), &d, &error));
        QCOMPARE(error, QString("encrypted"));
    }

    void drawingLiesUnderThePlan() {
        Fixture_ f;
        CadDrawing d;
        QString error;
        QVERIFY(Cad::readDxf(sampleDxf(), &d, &error));
        const QString uuid = f.plan.addUnderlay(d, "Venue");
        QCOMPARE(f.plan.underlays().size(), 1);
        QCOMPARE(f.plan.underlays().first().unitMm, 10.0);
        {
            // A file saying millimetres for a venue drawn in metres: the guess wins.
            Fixture_ g;
            CadDrawing m = d;
            m.unitMm = 1;
            m.bounds = QRectF(0, 0, 110, 30);
            g.plan.addUnderlay(m, "Section");
            QCOMPARE(g.plan.underlays().first().unitMm, 1000.0);
        }
        // What the file turned off stays off.
        QCOMPARE(f.plan.underlays().first().hiddenLayers, QStringList({"HIDDEN"}));
        // An empty plan's extent is the drawing's.
        QVERIFY(f.plan.extent().contains(QRectF(0, 0, 10000, 5000)));
        // The magnet holds on its corners.
        QCOMPARE(f.plan.objectSnap(9950, 4960, 100).value("x").toDouble(), 10000.0);
        QCOMPARE(f.plan.objectSnap(9950, 4960, 100).value("y").toDouble(), 5000.0);
        // Its 0 moved to a corner of the room, and back.
        f.plan.setUnderlayZero(uuid, 10000, 5000);
        QCOMPARE(f.plan.underlays().first().offset, QPointF(-10000, -5000));
        f.plan.undo();
        QCOMPARE(f.plan.underlays().first().offset, QPointF(0, 0));
        // The plan's own 0 moved takes the drawing along.
        f.plan.setOrigin(1000, 0);
        QCOMPARE(f.plan.underlays().first().offset, QPointF(-1000, 0));
        f.plan.undo();
        // Turned and in metres it lies elsewhere.
        f.plan.setUnderlay(uuid, "rotation", 90);
        QCOMPARE(qRound(f.plan.objectSnap(-5000, 10000, 100).value("x").toDouble()), -5000);
        f.plan.undo();
        // The room stood up as a stage: a plain box, what stands in it on its top.
        const QString deck = f.plan.extrudeOutlineAt(5000, 2500, 50, 1000, true);
        QVERIFY(!deck.isEmpty());
        const Tape *box = nullptr;
        for (const Tape &t : f.plan.tapes())
            if (t.uuid == deck)
                box = &t;
        QVERIFY(box && box->isBox() && box->points.isEmpty());
        QCOMPARE(qRound(f.plan.floorAt(QPointF(5000, 2500))), 1000);
        // The L-shaped riser: a box of its outline, its notch empty.
        const QString riser = f.plan.extrudeOutlineAt(22000, 28000, 50, 400, true);
        QVERIFY(!riser.isEmpty());
        const Tape &l = f.plan.tapes().last();
        QCOMPARE(l.points.size(), 6);
        QCOMPARE(qRound(f.plan.floorAt(QPointF(22000, 28000))), 400);
        QCOMPARE(qRound(f.plan.floorAt(QPointF(28000, 28000))), 0);
        QCOMPARE(f.plan.boxes(0).last().toMap().value("points").toList().size(), 6);
        // A gallery: the same outline 4 m up, half a metre thick.
        const QString gallery = f.plan.extrudeOutlineAt(22000, 28000, 50, 500, false, 4000);
        QVERIFY(!gallery.isEmpty());
        QCOMPARE(f.plan.tapes().last().base, 4000.0);
        QCOMPARE(f.plan.tapes().last().tall, 500.0);
        // Nothing closed there.
        QVERIFY(f.plan.extrudeOutlineAt(50000, 50000, 50, 400).isEmpty());
        // A layer turned off leaves its lines out of the magnet and the 3D floor.
        const qsizetype lines = f.plan.underlayLines().size();
        f.plan.setUnderlayLayer(uuid, "SEATS", false);
        QVERIFY(f.plan.underlayLines().size() < lines);
        // Saved and opened again, all of it is there.
        const QString path = f.dir.path() + "/venue.lxplot";
        QVERIFY(f.plan.save(path));
        Plan again(&f.library);
        QVERIFY(again.load(path));
        QCOMPARE(again.underlays().size(), 1);
        QCOMPARE(again.underlays().first().hiddenLayers, QStringList({"HIDDEN", "SEATS"}));
        const auto drawing = again.underlayDrawing(again.underlays().first().data);
        QVERIFY(drawing);
        QCOMPARE(drawing->paths.size(), d.paths.size());
        QCOMPARE(again.tapes().last().points.size(), 6);
        // Drawn on the plan without trouble, and taken away.
        QImage image(400, 300, QImage::Format_ARGB32_Premultiplied);
        QPainter painter(&image);
        PlanRenderer::paint(painter, again, PlanRenderer::transform(QRectF(0, 0, 400, 300), QPointF(5000, 2500), 30),
                            QRectF(0, 0, 400, 300), PlanStyle());
        painter.end();
        again.removeUnderlay(again.underlays().first().uuid);
        QVERIFY(again.underlays().isEmpty());
    }

    void outlinesAreFilledWithTriangles() {
        const QPolygonF l{{0, 0}, {10, 0}, {10, 5}, {5, 5}, {5, 10}, {0, 10}};
        for (const QPolygonF &outline : {l, QPolygonF(QList<QPointF>(l.crbegin(), l.crend()))}) {
            const QList<int> tris = PrismGeometry::triangulate(outline);
            QCOMPARE(tris.size(), 12);
            double area = 0;
            for (int i = 0; i < tris.size(); i += 3) {
                const QPointF a = outline[tris[i]], b = outline[tris[i + 1]], c = outline[tris[i + 2]];
                const double twice = (b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x());
                QVERIFY(twice > 0); // anticlockwise
                area += twice / 2;
            }
            QCOMPARE(area, 75.0);
        }
    }

    void stagesRaiseWhatStandsOnThem() {
        Fixture_ f;
        const QString deck = f.plan.addShape("box", -2000, -1000, 2000, 1000);
        f.plan.addFixture("Acme@Probe@1.gdtf", "", 0, 0);
        const QString stand = f.plan.addStand(1000, 0, 2000);
        f.plan.addFixture("Acme@Probe@1.gdtf", "", 1000, 0);
        QCOMPARE(qRound(f.plan.fixtures().first().z), 0);
        // Made a stage 1 m high: the fixture and the stand go up onto it.
        f.plan.select(deck);
        f.plan.setSelected("tall", 1000);
        f.plan.setSelected("stage", true);
        QCOMPARE(qRound(f.plan.floorAt(QPointF(0, 0))), 1000);
        QCOMPARE(qRound(f.plan.fixtures().first().z), 1000);
        QCOMPARE(qRound(f.plan.pipe(stand)->standTop()), 3000);
        QCOMPARE(qRound(f.plan.fixtures().last().z), 3000);
        // Its top still 1.25 to 2.5 m above the stage.
        f.plan.select(stand);
        f.plan.setSelected("standTop", 1500);
        QCOMPARE(qRound(f.plan.pipe(stand)->standTop()), 2250);
        // Higher still, they follow.
        f.plan.select(deck);
        f.plan.setSelected("tall", 1200);
        QCOMPARE(qRound(f.plan.fixtures().first().z), 1200);
        QCOMPARE(qRound(f.plan.pipe(stand)->standTop()), 2450);
        // Moved off it, a fixture is back on the floor.
        f.plan.select(f.plan.fixtures().first().uuid);
        f.plan.setSelected("x", 5000);
        QCOMPARE(qRound(f.plan.fixtures().first().z), 0);
        // Undone, it is back on the stage.
        f.plan.undo();
        QCOMPARE(qRound(f.plan.fixtures().first().z), 1200);
    }

    void fixturesSnapToPipesAndUndo() {
        Fixture_ f;
        const QString pipe = f.plan.addPipe(-5000, 3000, 5000, 3000, 7000, "LX1");
        const QString id = f.plan.addFixture("Acme@Probe@1.gdtf", "", 1234, 3300);
        QCOMPARE(f.plan.fixtureCount(), 1);
        const Fixture &fx = f.plan.fixtures().first();
        QCOMPARE(fx.pipe, pipe);
        QCOMPARE(fx.pos, QPointF(1234, 3000));
        // Under the 48 mm pipe, on its clamp.
        QCOMPARE(fx.z, 7000.0 - 24 - Plan::kClampDrop);
        QCOMPARE(fx.mode, QString("Basic"));
        QVERIFY(f.plan.dirty());

        // Far from any pipe, it stands free on the floor.
        f.plan.addFixture("Acme@Probe@1.gdtf", "Pixels", 0, -2000);
        QVERIFY(f.plan.fixtures().last().pipe.isEmpty());
        QCOMPARE(f.plan.fixtures().last().mode, QString("Pixels"));

        f.plan.undo();
        QCOMPARE(f.plan.fixtureCount(), 1);
        f.plan.redo();
        QCOMPARE(f.plan.fixtureCount(), 2);

        // Moving the pipe takes its fixtures along, as one undo step.
        f.plan.select(pipe);
        f.plan.nudgeSelection(0, 1000);
        QCOMPARE(f.plan.fixtures().first().pos, QPointF(1234, 4000));
        f.plan.undo();
        QCOMPARE(f.plan.fixtures().first().pos, QPointF(1234, 3000));

        // A fixture dragged off its pipe comes loose.
        f.plan.select(id);
        f.plan.beginMove();
        f.plan.moveSelectionBy(0, -3000);
        f.plan.endMove();
        QVERIFY(f.plan.fixtures().first().pipe.isEmpty());

        // Unknown types are refused, not added.
        QSignalSpy failed(&f.plan, &Plan::failed);
        QVERIFY(f.plan.addFixture("Nope.gdtf", "", 0, 0).isEmpty());
        QCOMPARE(failed.count(), 1);
    }

    void numberingGoesDownstageFirstThenLeftToRight() {
        Fixture_ f;
        f.plan.addPipe(-5000, 6000, 5000, 6000, 7000, "Upstage");
        f.plan.addPipe(-5000, 2000, 5000, 2000, 7000, "Downstage");
        const QString up = f.plan.addFixture("Acme@Probe@1.gdtf", "", -1000, 6000);
        const QString downRight = f.plan.addFixture("Acme@Probe@1.gdtf", "", 2000, 2000);
        const QString downLeft = f.plan.addFixture("Acme@Probe@1.gdtf", "", -2000, 2000);
        f.plan.clearSelection();
        f.plan.autoNumber(101);
        auto idOf = [&](const QString &uuid) {
            for (const Fixture &x : f.plan.fixtures())
                if (x.uuid == uuid)
                    return QPair<int, int>(x.fixtureId, x.unit);
            return QPair<int, int>();
        };
        QCOMPARE(idOf(downLeft), qMakePair(101, 1));
        QCOMPARE(idOf(downRight), qMakePair(102, 2));
        QCOMPARE(idOf(up), qMakePair(103, 1));
    }

    void patchingSkipsTakenAddressesAndUniverseEnds() {
        Fixture_ f;
        // Something already at 1.005-1.007 that keeps its patch.
        const QString kept = f.plan.addFixture("Acme@Probe@1.gdtf", "", 0, 0);
        f.plan.setSelected("address", 5);
        QStringList others;
        for (int i = 0; i < 3; ++i)
            others << f.plan.addFixture("Acme@Probe@1.gdtf", "Pixels", i * 1000, 0);
        f.plan.select(others[0]);
        f.plan.select(others[1], true);
        f.plan.select(others[2], true);
        f.plan.autoNumber(1);
        f.plan.autoPatch(1, 1);
        QMap<int, QPair<int, int>> byId;
        for (const Fixture &x : f.plan.fixtures())
            if (x.uuid != kept)
                byId.insert(x.fixtureId, {x.universe, x.address});
        // 14 channels at 1 would run into 5, so the first goes after the kept one.
        QCOMPARE(byId.value(1), qMakePair(1, 8));
        QCOMPARE(byId.value(2), qMakePair(1, 22));
        QCOMPARE(f.plan.conflictCount(), 0);

        // Near the end of a universe, the next fixture starts the next one.
        f.plan.autoPatch(1, 500);
        byId.clear();
        for (const Fixture &x : f.plan.fixtures())
            if (x.uuid != kept)
                byId.insert(x.fixtureId, {x.universe, x.address});
        QCOMPARE(byId.value(1), qMakePair(2, 1));
    }

    void conflictsAreFound() {
        Fixture_ f;
        const QString a = f.plan.addFixture("Acme@Probe@1.gdtf", "", 0, 0);
        f.plan.setSelected("address", 1);
        f.plan.setSelected("fixtureId", 7);
        f.plan.addFixture("Acme@Probe@1.gdtf", "", 1000, 0);
        f.plan.setSelected("address", 3); // overlaps 1..3
        QCOMPARE(f.plan.conflictCount(), 2);
        f.plan.setSelected("address", 4);
        QCOMPARE(f.plan.conflictCount(), 0);
        f.plan.setSelected("fixtureId", 7); // the same ID twice
        QCOMPARE(f.plan.conflictCount(), 2);
        Q_UNUSED(a);
    }

    void savesAndOpensWithoutLosingAnything() {
        Fixture_ f;
        f.plan.setTitle("Test show");
        f.plan.addPipe(-3000, 4000, 3000, 4000, 6500, "LX2");
        f.plan.addFixture("Acme@Probe@1.gdtf", "Pixels", 500, 4000);
        f.plan.setSelected("gel", "L201");
        f.plan.setSelected("rotation", 45);
        f.plan.setSelected("color", "#E5484D");
        QCOMPARE(f.plan.selectionInfo().value("color").toString(), QString("#e5484d"));
        f.plan.setSelected("color", "not a color");
        QCOMPARE(f.plan.selectionInfo().value("color").toString(), QString());
        f.plan.setSelected("color", "#0090ff");
        const QString path = f.dir.path() + "/show.lxplot";
        QVERIFY(f.plan.save(path));
        QVERIFY(!f.plan.dirty());

        Plan other(&f.library);
        QVERIFY(other.load(path));
        QCOMPARE(other.toJson(), f.plan.toJson());
        QCOMPARE(other.fixtures().first().color, QString("#0090ff"));
        QCOMPARE(other.displayName(), QString("show"));
        QVERIFY(!other.dirty());
        // Undoing back to what was saved is clean again.
        other.setTitle("Changed");
        QVERIFY(other.dirty());
        other.undo();
        QVERIFY(!other.dirty());

        QSignalSpy failed(&other, &Plan::failed);
        QVERIFY(!other.load(f.dir.path() + "/missing.lxplot"));
        QCOMPARE(failed.count(), 1);
    }

    void layersHoldFixtures() {
        Fixture_ f;
        QCOMPARE(f.plan.layerList().size(), 1);
        const QString first = f.plan.currentLayer();
        const QString a = f.plan.addFixture("Acme@Probe@1.gdtf", "", 0, 0);
        const QString spots = f.plan.addLayer();
        QCOMPARE(f.plan.layerList().at(1).name, QString("Layer 2"));
        QCOMPARE(f.plan.currentLayer(), spots);
        const QString b = f.plan.addFixture("Acme@Probe@1.gdtf", "", 2000, 0);
        QCOMPARE(f.plan.fixtures().at(0).layer, first);
        QCOMPARE(f.plan.fixtures().at(1).layer, spots);

        // Pipes go in layers too: the current one when drawn, any other when chosen.
        const QString truss = f.plan.addPipe(-3000, 6000, 3000, 6000, 7000, "Truss");
        QCOMPARE(f.plan.pipes().first().layer, spots);
        f.plan.setSelected("layer", first);
        QCOMPARE(f.plan.pipes().first().layer, first);
        QCOMPARE(f.plan.selectionInfo().value("layer").toString(), first);
        f.plan.setLayerVisible(first, false);
        QVERIFY(f.plan.selection().isEmpty());
        QVERIFY(f.plan.itemAt(0, 6000, 100).isEmpty());
        QVERIFY(!f.plan.pipeAt(0, 0).value("visible").toBool());
        QVERIFY(f.plan.snapToPipe(QPointF(0, 6100), 600, nullptr).isEmpty()); // nothing hangs on it hidden
        f.plan.setLayerVisible(first, true);
        f.plan.selectLayer(first);
        QCOMPARE(f.plan.selection(), (QStringList{a, truss}));
        f.plan.setSelected("layer", spots);
        f.plan.setSelected("layer", first);
        f.plan.clearSelection();

        // A hidden layer can't be clicked, boxed or selected, and drops out of the selection.
        f.plan.selectAll();
        f.plan.setLayerVisible(spots, false);
        QCOMPARE(f.plan.selection(), (QStringList{a, truss}));
        QVERIFY(f.plan.itemAt(2000, 0, 100).isEmpty());
        f.plan.selectIn(-5000, -5000, 5000, 5000);
        QCOMPARE(f.plan.selection(), QStringList{a});
        QCOMPARE(f.plan.fixtureAt(1, 0).value("visible").toBool(), false);
        f.plan.undo();
        QVERIFY(f.plan.layerList().at(1).visible);

        // Alone, then everything again.
        f.plan.soloLayer(spots);
        QVERIFY(!f.plan.layerList().at(0).visible);
        f.plan.soloLayer(spots);
        QVERIFY(f.plan.layerList().at(0).visible);

        // A fixture with no color of its own takes its layer's.
        f.plan.setLayerColor(spots, "#46A758");
        QCOMPARE(f.plan.colorOf(f.plan.fixtures().at(1)), QString("#46a758"));
        QCOMPARE(f.plan.fixtureAt(1, 0).value("color").toString(), QString("#46a758"));
        f.plan.select(b);
        f.plan.setSelected("color", "#e5484d");
        QCOMPARE(f.plan.colorOf(f.plan.fixtures().at(1)), QString("#e5484d"));
        QCOMPARE(f.plan.colorOf(f.plan.fixtures().at(0)), QString());
        QVERIFY(f.plan.exportPdf(f.dir.path() + "/layers.pdf"));
        f.plan.setPaper("A4");
        QCOMPARE(f.plan.paperSize(), QSizeF(297, 210));
        QVERIFY(f.plan.exportPdf(f.dir.path() + "/layers-a4.pdf"));
        f.plan.setPaper("Letter"); // anything else is A3
        QCOMPARE(f.plan.paper(), QString("A3"));
        f.plan.undo();
        QCOMPARE(f.plan.paper(), QString("A4"));
        f.plan.renameLayer(spots, "Spots");
        f.plan.moveLayer(spots, -1);
        QCOMPARE(f.plan.layerList().at(0).name, QString("Spots"));
        const QString path = f.dir.path() + "/layers.lxplot";
        QVERIFY(f.plan.save(path));
        Plan other(&f.library);
        QVERIFY(other.load(path));
        QCOMPARE(other.toJson(), f.plan.toJson());

        // Deleting a layer keeps its fixtures in the next one.
        f.plan.deleteLayer(spots);
        QCOMPARE(f.plan.layerList().size(), 1);
        QCOMPARE(f.plan.fixtures().at(1).layer, first);
        QCOMPARE(f.plan.pipes().first().layer, first);
        QCOMPARE(f.plan.currentLayer(), first);
        f.plan.deleteLayer(first); // never the last one
        QCOMPARE(f.plan.layerList().size(), 1);
    }

    void copiesCutsAndPastes() {
        Fixture_ f;
        const QString pipe = f.plan.addPipe(-2000, 3000, 2000, 3000, 6000, "LX1");
        f.plan.addFixture("Acme@Probe@1.gdtf", "", -1000, 3000);
        f.plan.addFixture("Acme@Probe@1.gdtf", "", 1000, 3000);
        f.plan.autoNumber(1);
        f.plan.autoPatch(1, 1);
        const QString other = f.plan.addLayer("Other");

        // A pipe takes its fixtures along; copies are unnumbered, unpatched, in the current layer.
        f.plan.select(pipe);
        QVERIFY(f.plan.copySelection());
        QVERIFY(f.plan.paste());
        QCOMPARE(f.plan.pipeCount(), 2);
        QCOMPARE(f.plan.fixtureCount(), 4);
        QCOMPARE(f.plan.selection().size(), 3);
        const Fixture &copy = f.plan.fixtures().at(2);
        QCOMPARE(copy.fixtureId, 0);
        QCOMPARE(copy.address, 0);
        QCOMPARE(copy.layer, other);
        QCOMPARE(copy.pipe, f.plan.pipes().at(1).uuid);
        QCOMPARE(copy.pos, QPointF(-500, 2500));
        QCOMPARE(f.plan.pipes().at(1).name, QString("LX1 copy"));
        QCOMPARE(f.plan.conflictCount(), 0);

        // At a point: the group is centered on it.
        QVERIFY(f.plan.paste(QPointF(0, 8000)));
        QCOMPARE(f.plan.pipes().at(2).center(), QPointF(0, 8000));

        // Cut, then paste back in place.
        f.plan.select(f.plan.fixtures().at(0).uuid);
        QVERIFY(f.plan.cutSelection());
        QCOMPARE(f.plan.fixtureCount(), 5);
        QVERIFY(f.plan.paste());
        QCOMPARE(f.plan.fixtures().last().pos, QPointF(-1000, 3000));
        QCOMPARE(f.plan.fixtures().last().pipe, pipe);

        f.plan.clearSelection();
        QVERIFY(!f.plan.copySelection());
        QGuiApplication::clipboard()->setText("not a plan");
        QVERIFY(!f.plan.paste());
    }

    void groupsTypesByBrand() {
        QCOMPARE(Library::brand("Robe Lighting"), QString("Robe"));
        QCOMPARE(Library::brand("Robe"), QString("Robe"));
        QCOMPARE(Library::brand("Chauvet Professional"), QString("Chauvet"));
        QCOMPARE(Library::brand("Martin Professional"), QString("Martin"));
        QCOMPARE(Library::brand("robe"), QString("Robe"));
        QCOMPARE(Library::brand("Ayrton"), QString("Ayrton"));
        QCOMPARE(Library::brand("Lighting"), QString("Lighting")); // never down to nothing
        QVERIFY(!Library::brand("").isEmpty());
    }

    void tapesMeasure() {
        Fixture_ f;
        const QString tape = f.plan.addTape(-4000, 0, 4000, 0);
        QCOMPARE(f.plan.tapeCount(), 1);
        QCOMPARE(f.plan.selectionInfo().value("kind").toString(), QString("tape"));
        QCOMPARE(f.plan.selectionInfo().value("length").toInt(), 8000);
        QCOMPARE(f.plan.tapes().first().layer, f.plan.currentLayer());
        // Longer from the same start.
        f.plan.setSelected("length", 10000);
        QCOMPARE(f.plan.tapes().first().b, QPointF(6000, 0));
        // Zero in the middle: a new length keeps the middle where it is.
        f.plan.setSelected("centered", true);
        QCOMPARE(f.plan.selectionInfo().value("centered").toBool(), true);
        f.plan.setSelected("length", 8000);
        QCOMPARE(f.plan.tapes().first().a, QPointF(-3000, 0));
        QCOMPARE(f.plan.tapes().first().b, QPointF(5000, 0));
        f.plan.setSelected("length", 10000);
        f.plan.setSelected("centered", false);
        QCOMPARE(f.plan.tapes().first().a, QPointF(-4000, 0));
        f.plan.setSelected("centered", true);
        // Turned about its 0: the middle here, then the start.
        f.plan.rotateSelection(90);
        QCOMPARE(f.plan.tapes().first().zero(), QPointF(1000, 0));
        QVERIFY(qAbs(f.plan.tapes().first().angle() - 90) < 1e-6);
        QVERIFY(QLineF(f.plan.tapes().first().a, QPointF(1000, -5000)).length() < 1e-6);
        f.plan.setSelected("angle", 0);
        QVERIFY(QLineF(f.plan.tapes().first().a, QPointF(-4000, 0)).length() < 1e-6);
        f.plan.setSelected("centered", false);
        f.plan.setSelected("angle", 180);
        QVERIFY(QLineF(f.plan.tapes().first().a, QPointF(-4000, 0)).length() < 1e-6);
        QVERIFY(QLineF(f.plan.tapes().first().b, QPointF(-14000, 0)).length() < 1e-6);
        QCOMPARE(f.plan.selectionInfo().value("angle").toDouble(), 180.0);
        f.plan.setSelected("angle", 0);
        f.plan.setSelected("centered", true);
        // Picked, boxed, moved, copied, deleted like the rest.
        f.plan.clearSelection();
        QCOMPARE(f.plan.itemAt(1000, 50, 100), tape);
        f.plan.selectIn(-5000, -100, 7000, 100);
        QCOMPARE(f.plan.selection(), QStringList{tape});
        f.plan.nudgeSelection(0, 500);
        QCOMPARE(f.plan.tapes().first().a, QPointF(-4000, 500));
        QVERIFY(f.plan.copySelection());
        QVERIFY(f.plan.paste(QPointF(0, 3000)));
        QCOMPARE(f.plan.tapeCount(), 2);
        QCOMPARE(f.plan.tapes().at(1).a, QPointF(-5000, 3000));
        // Saved, printed, and hidden with its layer.
        const QString path = f.dir.path() + "/tape.lxplot";
        QVERIFY(f.plan.save(path));
        Plan other(&f.library);
        QVERIFY(other.load(path));
        QCOMPARE(other.toJson(), f.plan.toJson());
        QVERIFY(f.plan.exportPdf(f.dir.path() + "/tape.pdf"));
        f.plan.setLayerVisible(f.plan.currentLayer(), false);
        QVERIFY(f.plan.selection().isEmpty());
        QVERIFY(f.plan.itemAt(1000, 550, 100).isEmpty());
        f.plan.setLayerVisible(f.plan.currentLayer(), true);
        f.plan.select(tape);
        f.plan.deleteSelection();
        QCOMPARE(f.plan.tapeCount(), 1);
    }

    void trussIsBuiltFromLengths() {
        // ASD SZ 290: 3 m, 2 m, 1 m, 0.5 m… are sold; 8.5 m is 3 + 3 + 2 + 0.5.
        const TrussModel *sz = TrussModel::find("asd-sz290");
        QVERIFY(sz);
        QCOMPARE(sz->width, 289.0); // 239 between ø 50 chords
        QList<double> lengths;
        for (const TrussModel::Section &s : sz->split(8500))
            lengths.append(s.length);
        QCOMPARE(lengths, (QList<double>{4000, 4000, 500}));
        // A few millimetres off still builds; far off does not.
        QCOMPARE(sz->split(8503).size(), 3);
        double built = 0;
        QVERIFY(sz->split(130, &built).isEmpty());
        QCOMPARE(built, 0.0);
        QCOMPARE(sz->chords().size(), 4);
        QCOMPARE(TrussModel::find("asd-sx290")->chords().size(), 3);
        QVERIFY(!TrussModel::find("nope"));
        QVERIFY(TrussModel::catalogue().size() >= 18);

        Fixture_ f;
        const QString pipe = f.plan.addPipe(-4250, 5000, 4250, 5000, 7000, "Front");
        f.plan.select(pipe);
        QCOMPARE(f.plan.selectionInfo().value("truss").toString(), QString());
        f.plan.setSelected("truss", "asd-sz290");
        QCOMPARE(f.plan.pipes().first().truss, QString("asd-sz290"));
        const QVariantMap info = f.plan.selectionInfo();
        QCOMPARE(info.value("truss").toString(), QString("asd-sz290"));
        QCOMPARE(info.value("trussWeight").toDouble(), 19.8 * 2 + 3.6);
        QVERIFY(info.value("trussParts").toString().contains("2"));
        // Picked across its whole width.
        f.plan.clearSelection();
        QCOMPARE(f.plan.itemAt(0, 5000 + 140, 10), pipe);
        QVERIFY(f.plan.pipeAt(0, 0).value("chords").toList().size() == 4);
        QCOMPARE(f.plan.pipeAt(0, 0).value("legs").toList().size(), 1);
        QCOMPARE(f.plan.pipeAt(0, 0).value("legs").toList().first().toMap().value("length").toDouble(), 8500.0);
        // In 3D: its 4 chords, crossed faces, rungs, frames and couplers.
        QVERIFY(sz->bars(8500).size() > 200);
        QCOMPARE(TrussModel::find("asd-ex50")->bars(3000).size(), 5); // a tube, its hub halves at both ends and a pin across each
        QCOMPARE(sz->joints(8500), (QList<double>{0, 4000, 8000, 8500}));
        // A fixture hangs from a bottom chord, the nearer one, under its clamp.
        const QString hung = f.plan.addFixture("Acme@Probe@1.gdtf", "", 1000, 5000 - 200);
        const Fixture &onChord = f.plan.fixtures().last();
        QCOMPARE(onChord.pipe, pipe);
        QCOMPARE(onChord.pos, QPointF(1000, 5000 - 119.5)); // 239 / 2 off the middle
        QCOMPARE(onChord.z, 7000.0 - Plan::kClampDrop);
        // Raised with the truss; back on the pipe's axis when the truss is a pipe again.
        f.plan.select(pipe);
        f.plan.setSelected("height", 8000);
        QCOMPARE(f.plan.fixtures().last().z, 8000.0 - Plan::kClampDrop);
        f.plan.setSelected("truss", "");
        QCOMPARE(f.plan.fixtures().last().pos, QPointF(1000, 5000));
        f.plan.setSelected("truss", "asd-sz290");
        f.plan.setSelected("height", 7000);
        f.plan.select(hung);
        f.plan.deleteSelection();
        f.plan.select(pipe);
        // Unknown ids are refused.
        f.plan.select(pipe);
        f.plan.setSelected("truss", "nope");
        QCOMPARE(f.plan.pipes().first().truss, QString());
        f.plan.setSelected("truss", "asd-sz290");

        // Saved, printed, and back from MVR with its series and trim.
        const QString path = f.dir.path() + "/truss.lxplot";
        QVERIFY(f.plan.save(path));
        Plan other(&f.library);
        QVERIFY(other.load(path));
        QCOMPARE(other.pipes().first().truss, QString("asd-sz290"));
        QVERIFY(f.plan.exportPdf(f.dir.path() + "/truss.pdf"));
        const QString mvr = f.dir.path() + "/truss.mvr";
        QVERIFY(f.plan.exportMvr(mvr));
        QVERIFY(!Zip::list(mvr).filter(QRegularExpression("^asd-sz290_8500mm_[0-9a-f]{8}\\.glb$")).isEmpty());
        Plan back(&f.library);
        QVERIFY(back.importMvr(mvr));
        QCOMPARE(back.pipes().size(), 1);
        QCOMPARE(back.pipes().first().truss, QString("asd-sz290"));
        QCOMPARE(qRound(back.pipes().first().height), 7000);
        QVERIFY(qAbs(back.pipes().first().length() - 8500) < 1);
    }

    void trussIsAssembled() {
        Fixture_ f;
        // A free 3 m section, centred on the pointer.
        QVariantMap s = f.plan.trussSnap(0, 0, "asd-sz290", 3000, 0, 300);
        QCOMPARE(s.value("pipe").toString(), QString());
        QCOMPARE(s.value("x1").toDouble(), -1500.0);
        const QString first = f.plan.addTrussSection(s.value("x1").toDouble(), 0, s.value("x2").toDouble(), 0, "asd-sz290");
        QCOMPARE(f.plan.pipes().first().parts, (QList<double>{3000}));
        // Near its end, the next one bolts on and carries on its line.
        s = f.plan.trussSnap(2900, 120, "asd-sz290", 2000, 90, 300);
        QCOMPARE(s.value("pipe").toString(), first);
        QCOMPARE(s.value("end").toString(), QString("b"));
        QCOMPARE(QPointF(s.value("x2").toDouble(), s.value("y2").toDouble()), QPointF(3500, 0));
        QCOMPARE(f.plan.addTrussSection(s.value("x1").toDouble(), s.value("y1").toDouble(), s.value("x2").toDouble(),
                                        s.value("y2").toDouble(), "asd-sz290", first, "b"), first);
        // And at the other end, in front.
        s = f.plan.trussSnap(-1800, 0, "asd-sz290", 500, 0, 300);
        QCOMPARE(s.value("end").toString(), QString("a"));
        f.plan.addTrussSection(s.value("x1").toDouble(), s.value("y1").toDouble(), s.value("x2").toDouble(),
                               s.value("y2").toDouble(), "asd-sz290", first, "a");
        QCOMPARE(f.plan.pipeCount(), 1);
        const Pipe &p = f.plan.pipes().first();
        QCOMPARE(p.a, QPointF(-2000, 0));
        QCOMPARE(p.b, QPointF(3500, 0));
        QCOMPARE(p.parts, (QList<double>{500, 3000, 2000}));
        // Built from what was laid, not the fewest pieces.
        f.plan.select(first);
        QCOMPARE(f.plan.selectionInfo().value("trussWeight").toDouble(), 3.6 + 18.5 + 10);
        QCOMPARE(TrussModel::find("asd-sz290")->joints(p.length(), p.parts), (QList<double>{0, 500, 3500, 5500}));
        // Another series doesn't bolt on; neither does it from afar.
        QCOMPARE(f.plan.trussSnap(3600, 0, "asd-sx290", 1000, 0, 300).value("pipe").toString(), QString());
        QCOMPARE(f.plan.trussSnap(3600, 2000, "asd-sz290", 1000, 0, 300).value("pipe").toString(), QString());
        // Kept when saved and undone a section at a time.
        const QString path = f.dir.path() + "/laid.lxplot";
        QVERIFY(f.plan.save(path));
        Plan other(&f.library);
        QVERIFY(other.load(path));
        QCOMPARE(other.pipes().first().parts, p.parts);
        f.plan.undo();
        QCOMPARE(f.plan.pipes().first().parts, (QList<double>{3000, 2000}));
        // A new length works it out again.
        f.plan.select(first);
        f.plan.setSelected("length", 8500);
        QVERIFY(f.plan.pipes().first().parts.isEmpty());
    }

    void asdMatchesItsSheets() {
        // alusd.com fiche_<series>.pdf: outer section, chord and lacing tubes.
        struct Row {
            const char *id;
            double width, height, chord, brace, corner90, cross;
        };
        const Row rows[] = {
            {"asd-sd150", 150, 133, 20, 10, 175, 175},     {"asd-sc150", 150, 150, 20, 10, 175, 175},
            {"asd-sd250", 253, 226, 50, 16, 273.5, 273.5},   {"asd-sc250", 253, 253, 50, 16, 373.5, 373.5},
            {"asd-sx290", 289, 257, 50, 16, 355.5, 355.5},   {"asd-sz290", 289, 289, 50, 16, 355.5, 355.5},
            {"asd-sc300", 289, 289, 50, 16, 355.5, 355.5},   {"asd-sx390", 389, 344, 50, 20, 405.5, 405.5},
            {"asd-sc390", 389, 389, 50, 20, 405.5, 405.5},   {"asd-sr5030", 289, 539, 50, 30, 355.5, 355.5},
            {"asd-ex290", 289, 50, 50, 16, 355.5, 355.5},    {"asd-ex50", 50, 50, 50, 22.5, 225, 225},
        };
        for (const Row &r : rows) {
            const TrussModel *t = TrussModel::find(r.id);
            QVERIFY2(t, r.id);
            QCOMPARE(t->width, r.width);
            QCOMPARE(t->height, r.height);
            QCOMPARE(t->chord, r.chord);
            QCOMPARE(t->braceDiameter(), r.brace);
            QCOMPARE(t->corner(90, 2)->leg, r.corner90);
            QCOMPARE(t->corner(90, 4)->leg, r.cross);
        }
        // Stacco's section and corners under ASD's name; SC 500 has only its lifting cross.
        const TrussModel *st = TrussModel::find("asd-st500");
        QCOMPARE(st->width, 547.0);
        QVERIFY(st->openBottom);
        QCOMPARE(st->corner(90, 2)->leg, 322.5);
        const TrussModel *sc = TrussModel::find("asd-sc500");
        QCOMPARE(sc->corners.size(), 1);
        QCOMPARE(sc->corner(90, 4)->weight, 56.0);
        // A T is the flat one (ASD's 3D corner turning down is not), and SD 150 has none.
        QCOMPARE(TrussModel::find("asd-sx290")->corner(90, 3)->weight, 5.7);
        QVERIFY(!TrussModel::find("asd-sd150")->corner(90, 3));
    }

    void stacco500MatchesItsSheet() {
        // Stacco 500 triangle (poutre-serie-500.pdf): 497 between chords, ø 50,
        // ø 30 diagonals on the sloping faces, ø 50 cross tubes on the bottom.
        const TrussModel *t = TrussModel::find("stacco-500");
        QCOMPARE(t->width, 547.0);
        QCOMPARE(t->height, 480.0);
        QCOMPARE(t->braceDiameter(), 30.0);
        QCOMPARE(t->rungDiameter(), 50.0);
        QCOMPARE(t->corner(90, 2)->leg, 322.5);
        // A 2.80 m length: a V every 700 mm on each sloping face (8 diagonals),
        // none on the bottom, and 4 cross tubes there, its two ends included.
        int braces = 0, traverses = 0;
        for (const TrussModel::Bar &bar : t->bars(2800, {2800}, true)) {
            if (qFuzzyCompare(bar.diameter, 30.f) && bar.a.z() != bar.b.z())
                ++braces;
            if (qFuzzyCompare(bar.diameter, 50.f) && bar.a.x() == bar.b.x() && bar.a.z() < 30 && bar.b.z() < 30)
                ++traverses;
        }
        QCOMPARE(braces, 2 * 8 + 2 * 2); // the faces, then the sloping bars of the two end frames
        QCOMPARE(traverses, 4);
        QCOMPARE(t->traversesIn(2100).size(), 1);
        // The faces start from the top chord, at the end frame just inside the forks.
        const TrussModel::Bar first = t->bars(700, {700}, true).at(3);
        QVERIFY(first.a.x() == float(t->coupling.sleeve) && first.a.z() > 400);

        // Two 90° corners on 3 × 2.80 m: 9.59 m outside to outside.
        Fixture_ f;
        f.plan.addTrussSection(0, 0, 2800, 0, "stacco-500", QString(), QString(), 6000);
        for (double x : {4200.0, 7000.0}) {
            const QVariantMap s = f.plan.trussSnap(x, 0, "stacco-500", 2800, 0, 400);
            QVERIFY(s.value("snapped").toBool());
            f.plan.addTrussSection(s.value("x1").toDouble(), s.value("y1").toDouble(), s.value("x2").toDouble(),
                                   s.value("y2").toDouble(), "stacco-500", s.value("pipe").toString(),
                                   s.value("end").toString(), 6000);
        }
        QCOMPARE(f.plan.pipeCount(), 1);
        QCOMPARE(f.plan.pipes().first().length(), 8400.0);
        for (double x : {8600.0, -200.0}) {
            const QVariantMap c = f.plan.cornerSnap(x, 300, "stacco-500", 90, 2, 0, 400);
            QVERIFY(c.value("snapped").toBool());
            QVERIFY(!f.plan.addTrussCorner(c.value("x1").toDouble(), c.value("y1").toDouble(), c.value("x2").toDouble(),
                                           c.value("y2").toDouble(), "stacco-500", c.value("corner").toDouble(), 2,
                                           c.value("height").toDouble())
                         .isEmpty());
        }
        double lo = 1e9, hi = -1e9;
        for (const Pipe &p : f.plan.pipes())
            if (p.isCorner()) {
                lo = std::min(lo, p.a.x() - t->width / 2);
                hi = std::max(hi, p.a.x() + t->width / 2);
            }
        QCOMPARE(hi - lo, 8400 + 2 * (322.5 + 273.5));
        // Joined by a fork and pin on each chord: two joints in the run, one at each corner.
        f.plan.selectAll();
        const QVariantMap info = f.plan.selectionInfo();
        QCOMPARE(info.value("trussJoints").toInt(), 4);
        QCOMPARE(info.value("trussKit").toString(), QString("3 PG0/070 pins"));
        QCOMPARE(qRound(info.value("outsideLength").toDouble()), 9592);
        // ASD's square series: a kit a joint, 1 kg each.
        Fixture_ g;
        g.plan.addTrussSection(0, 0, 4000, 0, "asd-sz290", QString(), QString(), 6000);
        {
            const QVariantMap e = g.plan.trussSnap(5000, 0, "asd-sz290", 4000, 0, 400);
            QVERIFY(e.value("snapped").toBool());
            g.plan.addTrussSection(e.value("x1").toDouble(), e.value("y1").toDouble(), e.value("x2").toDouble(),
                                   e.value("y2").toDouble(), "asd-sz290", e.value("pipe").toString(),
                                   e.value("end").toString(), 6000);
        }
        g.plan.selectAll();
        QCOMPARE(g.plan.selectionInfo().value("trussJoints").toInt(), 1); // 2 × 4 m
        QCOMPARE(g.plan.selectionInfo().value("trussKitWeight").toDouble(), 1.0);
        QCOMPARE(TrussModel::find("prolyte-h30v")->coupling.weight, 0.95); // 4 × (0.148 + 2 × 0.042 + 2 × 0.003)
        if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOTS")) {
            f.plan.save(qEnvironmentVariable("LXPLOT_SHOTS") + "/stacco500.lxplot");
            g.plan.save(qEnvironmentVariable("LXPLOT_SHOTS") + "/sz290.lxplot");
        }
    }

    void aSelectionTurnsToAnAngleOnItsAxis() {
        // Two pipes and a fixture: the slope read on the longer pipe, as each view shows it.
        Fixture_ f;
        const QString a = f.plan.addPipe(0, 0, 4000, 0, 5000);
        const QString b = f.plan.addPipe(0, 1000, 1000, 2000, 5000);
        f.plan.selectAll();
        const auto angle = [&](const char *view) { return f.plan.selectionInfo().value("axisAngles").toMap().value(view); };
        QCOMPARE(f.plan.selectionInfo().value("axisPipes").toMap().value("top").toString(), a);
        QCOMPARE(angle("top").toDouble(), 0.0);
        QCOMPARE(angle("front").toDouble(), 0.0);
        QCOMPARE(f.plan.selectionInfo().value("axisChoices").toList().size(), 2);
        f.plan.setAxisAngle(30);
        QCOMPARE(angle("top").toDouble(), 30.0);
        QVERIFY(qAbs(QLineF(f.plan.pipe(b)->a, f.plan.pipe(b)->b).length() - std::sqrt(2e6)) < 0.01);
        // Read on the other one instead: turned as one, still 45° from the first.
        f.plan.setAxisPipe(b);
        QCOMPARE(qRound(angle("top").toDouble()), 75);
        f.plan.setAxisAngle(0);
        QCOMPARE(qRound(angle("top").toDouble()), 0);
        // From the front: tilted 20° up from X, all of it.
        f.plan.setAxisPipe(a);
        f.plan.setAxisAngle(0);
        f.plan.setAxisAngle(20, "front");
        QCOMPARE(qRound(angle("front").toDouble()), 20);
        const Pipe *pa = f.plan.pipe(a);
        QVERIFY(qAbs(std::abs(pa->rise) - 4000 * std::sin(qDegreesToRadians(20.0))) < 1);
        // Seen end on from the side, a run along X has no slope there.
        f.plan.select(a);
        f.plan.setAxisAngle(0, "front");
        QVERIFY(!angle("side").isValid());
    }

    // A beam cut in `pieces` along X, on supports at the given stations.
    static Structure::Result beam(double length, int pieces, const Structure::Section &section, double load,
                                  const QList<double> &supports, const QList<QPair<double, double>> &points = {}) {
        QList<Structure::Node> nodes;
        for (int i = 0; i <= pieces; ++i) {
            Structure::Node node;
            node.at = QVector3D(float(length * i / pieces), 0, 6000);
            for (double s : supports)
                node.support = node.support || std::abs(s - node.at.x()) < 1;
            for (const auto &[at, n] : points)
                if (std::abs(at - node.at.x()) < 1)
                    node.load += n;
            nodes.append(node);
        }
        QList<Structure::Element> elements;
        for (int i = 0; i < pieces; ++i)
            elements.append({i, i + 1, section, QVector3D(0, 0, 1), load});
        return Structure::solve(nodes, elements);
    }

    void theStructureSolverMatchesTheBooks() {
        Structure::Section stiff = Structure::sectionOf(TrussModel::find("prolyte-h30v"));
        stiff.GAy = stiff.GAz = 1e15; // no shear give: the textbook's beams
        // Two supports, 6 m, 0.2 N/mm and 1000 N in the middle: half each.
        Structure::Result r = beam(6000, 12, stiff, 0.2, {0, 6000}, {{3000, 1000}});
        QVERIFY2(r.ok, qPrintable(QString::number(int(r.problem))));
        QVERIFY(std::abs(r.reactions.first() - 1100) < 1);
        QVERIFY(std::abs(r.reactions.last() - 1100) < 1);
        // Its largest moment, PL/4 + wL²/8, in the middle.
        double most = 0;
        for (double m : r.moment) most = std::max(most, m);
        QVERIFY2(std::abs(most - (1000 * 6000 / 4.0 + 0.2 * 6000.0 * 6000 / 8)) < 0.02 * most, qPrintable(QString::number(most)));
        // Two equal spans under a uniform load: 3/8, 10/8, 3/8 of a span's.
        r = beam(8000, 16, stiff, 0.5, {0, 4000, 8000});
        QVERIFY(r.ok);
        const double span = 0.5 * 4000;
        QVERIFY2(std::abs(r.reactions[8] - 1.25 * span) < 0.01 * span, qPrintable(QString::number(r.reactions[8])));
        QVERIFY(std::abs(r.reactions[0] - 0.375 * span) < 0.01 * span);
        // A load near one end of three: the far hoist would have to pull the
        // truss down, so it goes slack and the other two take it, half each.
        r = beam(6000, 12, stiff, 0, {0, 3000, 6000}, {{1500, 2000}});
        QVERIFY(r.ok);
        QVERIFY(r.slack[12]);
        QCOMPARE(r.reactions[12], 0.0);
        QVERIFY(std::abs(r.reactions[0] - 1000) < 1);
        QVERIFY(std::abs(r.reactions[6] - 1000) < 1);
        // A real lattice gives in shear: the middle takes a little less.
        r = beam(8000, 16, Structure::sectionOf(TrussModel::find("prolyte-h30v")), 0.5, {0, 4000, 8000});
        QVERIFY(r.ok);
        QVERIFY(r.reactions[8] < 1.25 * span && r.reactions[8] > 1.1 * span);
        // A truss's own weight from its published lengths.
        QVERIFY(std::abs(Structure::sectionOf(TrussModel::find("prolyte-h30v")).kgPerMeter - 6.2) < 0.6);
        // Every Prolyte and ASD series has its maker's limits; Stacco publishes none.
        for (const TrussModel &t : TrussModel::catalogue()) {
            const bool published = t.maker != QLatin1String("Stacco");
            QVERIFY2((t.allowMoment > 0 && t.allowShear > 0) == published, qPrintable(t.id));
        }
        // On one hoist it cannot be worked out.
        QVERIFY(!beam(6000, 6, stiff, 0.2, {0}).ok);
        // Level for 3 m, then up 30° for 3 m more, hung at both ends, 1000 N
        // 1.5 m in: the lever rule seen from above, 3/4 and 1/4. Chains only
        // hang: held sideways too, the bent truss would push them apart and
        // shift the share.
        {
            QList<Structure::Node> nodes;
            QList<Structure::Element> elements;
            const QVector3D up(float(std::cos(qDegreesToRadians(30.0))), 0, float(std::sin(qDegreesToRadians(30.0))));
            for (int i = 0; i <= 12; ++i) {
                const QVector3D at = i <= 6 ? QVector3D(500.0f * i, 0, 0) : QVector3D(3000, 0, 0) + up * float(500.0 * (i - 6) / up.x());
                nodes.append(Structure::Node{at, i == 0 || i == 12, i == 3 ? 1000.0 : 0.0, {}});
            }
            for (int i = 0; i < 12; ++i)
                elements.append(Structure::Element{i, i + 1, Structure::sectionOf(TrussModel::find("prolyte-h30v")), QVector3D(0, 0, 1), 0});
            const Structure::Result bent = Structure::solve(nodes, elements);
            QVERIFY(bent.ok);
            QVERIFY2(std::abs(bent.reactions[0] - 750) < 1, qPrintable(QString::number(bent.reactions[0])));
            QVERIFY(std::abs(bent.reactions[12] - 250) < 1);
        }
        // Level, 1000 N in the middle, its two chains hung 30° out from plumb:
        // each pulls 500 / cos 30° along itself, and between them the truss is
        // pulled apart by 500 · tan 30°.
        {
            QList<Structure::Node> nodes;
            QList<Structure::Element> elements;
            const float s30 = 0.5f, c30 = float(std::cos(qDegreesToRadians(30.0)));
            for (int i = 0; i <= 12; ++i)
                nodes.append(Structure::Node{QVector3D(500.0f * i, 0, 0), i == 0 || i == 12, i == 6 ? 1000.0 : 0.0,
                                             i == 0 ? QVector3D(-s30, 0, c30) : i == 12 ? QVector3D(s30, 0, c30) : QVector3D()});
            for (int i = 0; i < 12; ++i)
                elements.append(Structure::Element{i, i + 1, Structure::sectionOf(TrussModel::find("prolyte-h30v")), QVector3D(0, 0, 1), 0});
            const Structure::Result leaning = Structure::solve(nodes, elements);
            QVERIFY(leaning.ok);
            const double pull = 500 / std::cos(qDegreesToRadians(30.0));
            QVERIFY2(std::abs(leaning.reactions[0] - pull) < 1, qPrintable(QString::number(leaning.reactions[0])));
            QVERIFY(std::abs(leaning.vertical[12] - 500) < 1);
            QVERIFY2(std::abs(leaning.axial[3] - 500 * std::tan(qDegreesToRadians(30.0))) < 2, qPrintable(QString::number(leaning.axial[3])));
        }
    }

    void hoistsHoldTheRigAndSayWhat() {
        // An 8 m H30V at 6 m, a 12.5 kg fixture a quarter in from each end.
        Fixture_ f;
        const QString run = f.plan.addTrussSection(0, 0, 4000, 0, "prolyte-h30v", QString(), QString(), 6000);
        f.plan.addTrussSection(4000, 0, 8000, 0, "prolyte-h30v", run, "b");
        QCOMPARE(f.plan.pipeCount(), 1);
        f.plan.addFixture("Acme@Probe@1.gdtf", "", 2000, 0);
        f.plan.addFixture("Acme@Probe@1.gdtf", "", 6000, 0);
        // Nothing to say until it hangs on hoists.
        QVERIFY(f.plan.structureLoads().isEmpty());
        const QString left = f.plan.addHoist(0, 50);
        QVERIFY(!left.isEmpty());
        QCOMPARE(f.plan.selectionInfo().value("kind").toString(), QString("hoist"));
        QCOMPARE(f.plan.selectionInfo().value("structureError").toString(), QString("One hoist cannot hold it level."));
        const QString right = f.plan.addHoist(8000, -50);
        QCOMPARE(f.plan.hoist(right)->at, 8000.0);
        // The plan's 0 moved: the hoist's point in the ceiling stays over it.
        const QVector3D anchorWas = f.plan.hoist(right)->anchor;
        f.plan.setOrigin(4000, 0);
        QCOMPARE(f.plan.hoist(right)->anchor, anchorWas - QVector3D(4000, 0, 0));
        f.plan.undo();
        QCOMPARE(f.plan.hoist(right)->anchor, anchorWas);
        QCOMPARE(f.plan.structureLoads().size(), 1);
        Plan::StructureLoad s = f.plan.structureLoads().first();
        QVERIFY(s.ok);
        // Two lengths, a kit between them and half one at each end, two fixtures.
        const double kit = TrussModel::find("prolyte-h30v")->coupling.weight;
        QVERIFY2(std::abs(s.kg - (2 * 24.6 + 2 * 12.5 + 2 * kit)) < 0.1, qPrintable(QString::number(s.kg)));
        QVERIFY(std::abs(s.hoists[0].kg - s.kg / 2) < 0.1 && std::abs(s.hoists[1].kg - s.kg / 2) < 0.1);
        QVERIFY(s.momentRatio > 0 && s.momentRatio < 0.2); // far within what H30V allows
        QVERIFY(s.sag > 0 && s.sag < 20);
        // A third in the middle takes the most: more than either end.
        const QString middle = f.plan.addHoist(4000, 0);
        s = f.plan.structureLoads().first();
        QVERIFY(s.ok);
        QVERIFY(s.hoists[2].kg > s.hoists[0].kg && s.hoists[2].kg > s.hoists[1].kg);
        QVERIFY(std::abs(s.hoists[0].kg + s.hoists[1].kg + s.hoists[2].kg - s.kg) < 0.1);
        // Its capacity and its place along, from the inspector.
        f.plan.select(middle);
        f.plan.setSelected("capacity", 250);
        f.plan.setSelected("at", 3000);
        QCOMPARE(f.plan.hoist(middle)->capacity, 250.0);
        QCOMPARE(f.plan.hoist(middle)->at, 3000.0);
        QVERIFY(f.plan.selectionInfo().value("load").toDouble() > 0);
        // Saved and read back.
        const QJsonObject saved = f.plan.toJson();
        Fixture_ g;
        QVERIFY(g.plan.fromJson(saved));
        QCOMPARE(g.plan.hoists().size(), 3);
        QCOMPARE(g.plan.hoist(middle)->capacity, 250.0);
        QVERIFY(std::abs(g.plan.structureLoads().first().hoists[2].kg - f.plan.structureLoads().first().hoists[2].kg) < 0.01);
        // Its truss deleted, its hoists go with it.
        f.plan.select(run);
        f.plan.deleteSelection();
        QVERIFY(f.plan.hoists().isEmpty());
        f.plan.undo();
        QCOMPARE(f.plan.hoists().size(), 3);
    }

    void aSquareFrameShareesItsLoadOnFourHoists() {
        // A 4 × 4 m H30V frame on its corners: a quarter each.
        Fixture_ f;
        const QString a = f.plan.addTrussSection(0, 0, 4000, 0, "prolyte-h30v", QString(), QString(), 6000);
        Q_UNUSED(a)
        f.plan.addTrussSection(4000, 0, 4000, 4000, "prolyte-h30v", QString(), QString(), 6000);
        f.plan.addTrussSection(4000, 4000, 0, 4000, "prolyte-h30v", QString(), QString(), 6000);
        f.plan.addTrussSection(0, 4000, 0, 0, "prolyte-h30v", QString(), QString(), 6000);
        for (const QPointF &c : {QPointF(0, 0), QPointF(4000, 0), QPointF(4000, 4000), QPointF(0, 4000)})
            QVERIFY(!f.plan.addHoist(c.x(), c.y()).isEmpty());
        f.plan.addFixture("Acme@Probe@1.gdtf", "", 2000, 0);
        QVERIFY(!f.plan.structureLoads().isEmpty());
        double total = 0, held = 0;
        for (const Plan::StructureLoad &s : f.plan.structureLoads()) {
            QVERIFY2(s.ok, qPrintable(s.error));
            total += s.kg;
            for (const Plan::HoistLoad &h : s.hoists)
                held += h.kg;
        }
        QVERIFY(std::abs(total - held) < 0.1);
        // Its load calculation, a page in the PDF: the frame drawn, its sums.
        const Plan::StructureLoad &s = f.plan.structureLoads().first();
        QVERIFY(s.segments.size() > 8);
        QVERIFY(std::abs(s.trussKg + s.cornerKg + s.couplingKg + s.fixtureKg - s.kg) < 0.5);
        QCOMPARE(s.fixtures, 1);
        f.plan.setSheetPage("loads", true);
        QVERIFY(f.plan.sheetPageList().contains("loads"));
        QCOMPARE(f.plan.sheetPageList().count("loads"), 2); // its results, its method
        // Again in French: both, then both again.
        f.plan.setLoadsInFrench(true);
        QCOMPARE(f.plan.sheetPageList().count("loads"), 4);
        QImage page(1200, 850, QImage::Format_RGB32);
        page.fill(Qt::white);
        QPainter painter(&page);
        f.plan.paintSheetPage(painter, QRectF(0, 0, 1200, 850), 1200 / 400.0, "loads", 0);
        painter.end();
        int ink = 0;
        for (int y = 0; y < page.height(); y += 4)
            for (int x = 0; x < page.width(); x += 4)
                ink += page.pixel(x, y) != qRgb(255, 255, 255);
        QVERIFY(ink > 500);
        // The copy differs from the page: its words are French.
        QImage copy(1200, 850, QImage::Format_RGB32);
        copy.fill(Qt::white);
        QPainter copyPainter(&copy);
        f.plan.paintSheetPage(copyPainter, QRectF(0, 0, 1200, 850), 1200 / 400.0, "loads", 2);
        copyPainter.end();
        QVERIFY(copy != page);
        QCOMPARE(QLocale().decimalPoint(), QLocale(QLocale::English).decimalPoint()); // the app's numbers as they were
    }

    void aGroupComesInItsIdsOrder() {
        // Placed 1, 3, 5, 2, 4 (as a duplicate may leave them): picked by a
        // click on the group, or by a lasso, they come 1 to 5.
        Fixture_ f;
        QStringList ids;
        for (int n : {1, 3, 5, 2, 4}) {
            ids << f.plan.addFixture("Acme@Probe@1.gdtf", "Standard", n * 1000, 0);
            f.plan.select(ids.last());
            f.plan.setSelected("fixtureId", 100 + n);
        }
        const auto order = [&] {
            QList<int> out;
            for (const QString &u : f.plan.selection())
                for (const Fixture &x : f.plan.fixtures())
                    if (x.uuid == u) out << x.fixtureId;
            return out;
        };
        const QList<int> wanted{101, 102, 103, 104, 105};
        f.plan.selectFixtures(ids);
        QVERIFY(f.plan.groupSelection());
        f.plan.select(ids[2]);
        QCOMPARE(order(), wanted);
        f.plan.clearSelection();
        f.plan.selectIn(-500, -500, 6000, 500);
        QCOMPARE(order(), wanted);
        f.plan.clearSelection();
        f.plan.selectFixturesIn(-500, -500, 6000, 500);
        QCOMPARE(order(), wanted);
        // Their list in the inspector too.
        f.plan.select(ids[0]);
        f.plan.stepGroup(false);
        QList<int> listed;
        for (const QVariant &m : f.plan.selectionInfo().value("groupMembers").toList())
            for (const Fixture &x : f.plan.fixtures())
                if (x.uuid == m.toMap().value("id").toString()) listed << x.fixtureId;
        QCOMPARE(listed, wanted);
    }

    void aLegendEntryWrittenByHand() {
        // A type standing in for one GDTF Share does not have: its legend
        // entry and report say the one meant.
        Fixture_ f;
        const QString id = f.plan.addFixture("Acme@Probe@1.gdtf", "Standard", 0, 0);
        const QString key = f.plan.legendKeys().first();
        QVERIFY(!f.plan.legendText(key).value("ownName").toString().isEmpty());
        QTemporaryDir dir;
        QVERIFY(f.plan.exportPdf(dir.filePath("before.pdf")));
        f.plan.setLegendText(key, {{"name", "Ayrton Zonda 9"}, {"mode", "Mode 3"}, {"channels", "46"}, {"beam", "4.5°"},
                                   {"note", "Stand-in"}});
        QCOMPARE(f.plan.legendText(key).value("name").toString(), QString("Ayrton Zonda 9"));
        QVERIFY(f.plan.exportPdf(dir.filePath("after.pdf")));
        QVERIFY(QFileInfo(dir.filePath("after.pdf")).size() != QFileInfo(dir.filePath("before.pdf")).size());
        // Kept in the file; one undo; emptied, the type's own again.
        Plan again(&f.library);
        QVERIFY(again.fromJson(f.plan.toJson()));
        QCOMPARE(again.legendText(key).value("beam").toString(), QString("4.5°"));
        f.plan.undo();
        QVERIFY(f.plan.legendText(key).value("name").toString().isEmpty());
        f.plan.redo();
        f.plan.setLegendText(key, {{"name", ""}});
        QVERIFY(f.plan.legendText(key).value("name").toString().isEmpty());
        QCOMPARE(f.plan.legendText(key).value("mode").toString(), QString("Mode 3"));
        f.plan.resetLegendText(key);
        QVERIFY(f.plan.legendText(key).value("mode").toString().isEmpty());
        Q_UNUSED(id);
    }

    void letItHangOnItsChains() {
        // Two hoists hung plumb over a truss; the truss drawn 600 mm upstage,
        // its anchors staying: both chains lean the same way, it would swing back.
        Fixture_ f;
        const QString a = f.plan.addTrussSection(0, 0, 6000, 0, "prolyte-h30v", QString(), QString(), 6000);
        QVERIFY(!f.plan.addHoist(300, 0, 100).isEmpty());
        QVERIFY(!f.plan.addHoist(5700, 0, 100).isEmpty());
        const QString fixture = f.plan.addFixture("Acme@Probe@1.gdtf", "Standard", 3000, 0);
        f.plan.select(a);
        f.plan.nudgeSelection(0, 600);
        QVERIFY(f.plan.structureLoads().first().settle > 400);
        QVERIFY(f.plan.selectionInfo().value("hangSettle").toInt() > 400);
        const auto fixturePos = [&] {
            for (const Fixture &x : f.plan.fixtures()) if (x.uuid == fixture) return x.pos;
            return QPointF();
        };
        const QPointF fixtureWas = fixturePos();
        QVERIFY(f.plan.letHang());
        // Where it hangs still: back under its anchors, its chains plumb, what hangs on it with it.
        QVERIFY2(f.plan.structureLoads().first().settle < 10, qPrintable(QString::number(f.plan.structureLoads().first().settle)));
        QVERIFY(std::abs(f.plan.pipe(a)->a.y()) < 20);
        QVERIFY(std::abs(fixturePos().y() - (fixtureWas.y() - 600)) < 20);
        QCOMPARE(f.plan.hoists().first().anchor.y(), 0.0f);
        for (const Plan::HoistLoad &h : f.plan.structureLoads().first().hoists)
            QVERIFY(h.angle < 0.5);
        // One undo puts it back.
        f.plan.undo();
        QVERIFY(std::abs(f.plan.pipe(a)->a.y() - 600) < 1);
        // Kept hanging: ticked, it goes there, and stays there whatever moves it;
        // kept in the file.
        f.plan.select(a);
        QVERIFY(f.plan.selectionInfo().value("canHang").toBool());
        QVERIFY(!f.plan.selectionInfo().value("hangs").toBool());
        f.plan.setHangs(true);
        QVERIFY(f.plan.selectionInfo().value("hangs").toBool());
        QVERIFY(std::abs(f.plan.pipe(a)->a.y()) < 20);
        f.plan.nudgeSelection(0, 400);
        QVERIFY(std::abs(f.plan.pipe(a)->a.y()) < 20);
        QVERIFY(f.plan.structureLoads().first().settle < 10);
        {
            Plan again(&f.library);
            QVERIFY(again.fromJson(f.plan.toJson()));
            QVERIFY(again.pipe(a)->hangs);
        }
        f.plan.setHangs(false);
        f.plan.nudgeSelection(0, 400);
        QVERIFY(std::abs(f.plan.pipe(a)->a.y() - 400) < 20);
    }

    void anAnchorStaysWhereTheTrussMoves() {
        // A hoist hangs from 10 m straight over it; moved 2 m sideways under
        // it, the truss leaves its chain leaning, which then pulls more.
        Fixture_ f;
        const QString a = f.plan.addTrussSection(0, 0, 6000, 0, "prolyte-h30v", QString(), QString(), 6000);
        QVERIFY(!f.plan.addHoist(300, 0, 100).isEmpty());
        QVERIFY(!f.plan.addHoist(5700, 0, 100).isEmpty());
        const Hoist first = f.plan.hoists().first();
        QCOMPARE(first.anchor.z(), 10000.0f);
        QVERIFY(std::abs(first.anchor.x() - 300) < 1);
        const double plumb = f.plan.structureLoads().first().hoists.first().kg;
        // Saved and read back, the anchor stays.
        Fixture_ g;
        g.plan.fromJson(f.plan.toJson());
        QVERIFY((g.plan.hoists().first().anchor - first.anchor).length() < 0.5f);
        // Its body under where it is hung unless it climbs; kept as set.
        QVERIFY(!first.climbing);
        QCOMPARE(first.weight, Hoist::estimatedWeight(500));
        {
            // Hung, its anchor takes what it holds, its chain and itself; the truss none of it.
            const Plan::StructureLoad &s = f.plan.structureLoads().first();
            const Plan::HoistLoad &h = s.hoists.first();
            QVERIFY(h.chainKg > 0);
            QVERIFY(std::abs(h.anchorKg - (h.kg + h.chainKg + first.weight)) < 0.01);
            QCOMPARE(s.hoistKg, 0.0);
        }
        const double hungKg = f.plan.structureLoads().first().kg;
        f.plan.select(first.uuid);
        f.plan.setSelected("climbing", true);
        QCOMPARE(f.plan.selectionInfo().value("climbing").toBool(), true);
        {
            // Climbing, its body weighs on the truss, and its anchor takes it through its chain.
            const Plan::StructureLoad &s = f.plan.structureLoads().first();
            const Plan::HoistLoad &h = s.hoists.first();
            QVERIFY(std::abs(s.kg - hungKg - first.weight) < 0.1);
            QCOMPARE(s.climbing, 1);
            QVERIFY(std::abs(h.anchorKg - (h.kg + h.chainKg)) < 0.01);
        }
        {
            Plan again(&f.library);
            QVERIFY(again.fromJson(f.plan.toJson()));
            QVERIFY(again.hoists().first().climbing);
        }
        f.plan.setSelected("climbing", false);
        // The truss 2 m upstage, its anchors where they were: both chains lean
        // the same way, nothing holds it there, it would swing.
        f.plan.select(a);
        f.plan.nudgeSelection(0, 2000);
        QVERIFY(!f.plan.structureLoads().first().ok);
        f.plan.nudgeSelection(0, -2000);
        // Its anchors 2 m out past each end: the chains lean against each
        // other, pull more than they hold up, and pull the truss apart.
        f.plan.select(f.plan.hoists().first().uuid);
        f.plan.setSelected("anchorX", -1700);
        f.plan.select(f.plan.hoists().last().uuid);
        f.plan.setSelected("anchorX", 7700);
        const Plan::StructureLoad &s = f.plan.structureLoads().first();
        QVERIFY2(s.ok, qPrintable(s.error));
        QVERIFY2(s.hoists.first().angle > 20, qPrintable(QString::number(s.hoists.first().angle)));
        QVERIFY(s.hoists.first().kg > plumb * 1.05);
        QVERIFY(s.axial > 0);
        // Hanging still: their pulls up make its weight, sideways they cancel.
        double up = 0;
        for (const Plan::HoistLoad &h : s.hoists)
            up += h.kg * std::cos(qDegreesToRadians(h.angle));
        QVERIFY2(std::abs(up - s.kg) < 0.01 * s.kg, qPrintable(QString("%1 / %2").arg(up).arg(s.kg)));
        QVERIFY(std::abs(s.hoists.first().sideKg - s.hoists.last().sideKg) < 0.01 * s.kg);
        // Its anchors: down they take it all, chains and hoists with it; sideways each its chain's pull.
        {
            double down = 0, extra = 0;
            for (const Plan::HoistLoad &h : s.hoists) {
                down += h.anchorDownKg;
                extra += h.chainKg + f.plan.hoist(h.uuid)->weight;
                QVERIFY(std::abs(h.anchorSideKg - h.sideKg) < 0.01);
                QVERIFY(std::abs(h.anchorKg - std::hypot(h.anchorDownKg, h.anchorSideKg)) < 0.01);
            }
            QVERIFY2(std::abs(down - s.kg - extra) < 0.01 * s.kg, qPrintable(QString("%1 %2 %3").arg(down).arg(s.kg).arg(extra)));
        }
        // Their names and loads shown unless hidden, on the sheet as on the plan.
        {
            QVERIFY(!f.plan.sheetLabelShown("front", "hoistsHidden"));
            QImage shown(800, 566, QImage::Format_ARGB32_Premultiplied), hidden(shown.size(), shown.format());
            for (QImage *image : {&shown, &hidden}) {
                f.plan.setSheetLabelShown("front", "hoistsHidden", image == &hidden);
                image->fill(Qt::white);
                QPainter painter(image);
                f.plan.paintSheetPage(painter, QRectF(0, 0, 800, 566), 800 / 420.0, "front", 0);
            }
            QVERIFY(shown != hidden);
            Plan again(&f.library);
            QVERIFY(again.fromJson(f.plan.toJson()));
            QVERIFY(again.sheetLabelShown("front", "hoistsHidden"));
            f.plan.setSheetLabelShown("front", "hoistsHidden", false);
        }
        // Where it hangs still, kept for the views: not where it is drawn.
        QCOMPARE(s.hungNodes.size(), s.drawnNodes.size());
        QCOMPARE(s.bend.size(), s.drawnNodes.size());
        {
            const QTransform t = PlanRenderer::transform(QRectF(0, 0, 800, 600), QPointF(3000, 0), 60);
            QImage drawn(800, 600, QImage::Format_ARGB32_Premultiplied), hung(drawn.size(), drawn.format());
            PlanStyle style;
            for (QImage *image : {&drawn, &hung}) {
                image->fill(Qt::white);
                QPainter painter(image);
                style.showHanging = image == &hung;
                PlanRenderer::paint(painter, f.plan, t, QRectF(0, 0, 800, 600), style);
            }
            QVERIFY(drawn != hung);
        }
        // Hung plumb again: as before.
        f.plan.select(f.plan.hoists().first().uuid);
        f.plan.setSelected("plumb", true);
        f.plan.select(f.plan.hoists().last().uuid);
        f.plan.setSelected("plumb", true);
        QVERIFY(std::abs(f.plan.structureLoads().first().hoists.first().kg - plumb) < 0.5);
    }

    void aTrussLaidAcrossAFrameHangsOnItsHoists() {
        // A 4 × 4 m H30V frame on its corners, an H30V laid across it, on top of
        // it and grouped with it: it bears on the frame mid-span, no end meets.
        Fixture_ f;
        f.plan.addTrussSection(0, 0, 4000, 0, "prolyte-h30v", QString(), QString(), 6000);
        f.plan.addTrussSection(4000, 0, 4000, 4000, "prolyte-h30v", QString(), QString(), 6000);
        f.plan.addTrussSection(4000, 4000, 0, 4000, "prolyte-h30v", QString(), QString(), 6000);
        f.plan.addTrussSection(0, 4000, 0, 0, "prolyte-h30v", QString(), QString(), 6000);
        const double over = 6000 + TrussModel::find("prolyte-h30v")->height;
        f.plan.addTrussSection(2000, -200, 2000, 4200, "prolyte-h30v", QString(), QString(), over);
        f.plan.selectAll();
        QVERIFY(f.plan.groupSelection());
        for (const QPointF &c : {QPointF(0, 0), QPointF(4000, 0), QPointF(4000, 4000), QPointF(0, 4000)})
            QVERIFY(!f.plan.addHoist(c.x(), c.y(), 100).isEmpty());
        QCOMPARE(f.plan.structureLoads().size(), 1);
        const Plan::StructureLoad &s = f.plan.structureLoads().first();
        QVERIFY2(s.ok, qPrintable(s.error));
        double held = 0;
        for (const Plan::HoistLoad &h : s.hoists) {
            QVERIFY(!h.slack);
            held += h.kg;
        }
        QVERIFY(std::abs(s.kg - held) < 0.1);
        // Symmetric: a quarter each.
        for (const Plan::HoistLoad &h : s.hoists)
            QVERIFY2(std::abs(h.kg - held / 4) < held * 0.02, qPrintable(QString::number(h.kg)));
        // A piece grouped with it but 2 m off it: said by its name.
        const QString off = f.plan.addTrussSection(7000, 0, 7000, 4000, "prolyte-h30v", QString(), QString(), 6000);
        f.plan.selectAll();
        QVERIFY(f.plan.groupSelection());
        const Pipe *offPipe = f.plan.pipe(off);
        QVERIFY(offPipe);
        QCOMPARE(f.plan.structureLoads().size(), 1);
        QVERIFY(!f.plan.structureLoads().first().ok);
        QVERIFY2(f.plan.structureLoads().first().error.contains(offPipe->name), qPrintable(f.plan.structureLoads().first().error));
    }

    void aTrussSaysHowLowAndHighItReaches() {
        // A level SZ 290 trimmed at 6 m: its underside there, 289 mm tall outside.
        Fixture_ f;
        f.plan.addTrussSection(0, 0, 4000, 0, "asd-sz290", QString(), QString(), 6000);
        f.plan.selectAll();
        const TrussModel *t = TrussModel::find("asd-sz290");
        QCOMPARE(f.plan.selectionInfo().value("low").toInt(), 6000);
        QCOMPARE(f.plan.selectionInfo().value("high").toInt(), qRound(6000 + t->height));
        QVERIFY(!f.plan.selectionInfo().contains("stageTop")); // no stage: from the floor
        // Over a stage 1 m high: measured from it too.
        const QString deck = f.plan.addShape("box", -1000, -2000, 5000, 2000);
        f.plan.select(deck);
        f.plan.setSelected("tall", 1000);
        f.plan.setSelected("stage", true);
        f.plan.selectAll();
        f.plan.select(f.plan.pipes().first().uuid);
        QCOMPARE(f.plan.selectionInfo().value("stageTop").toInt(), 1000);
        QCOMPARE(f.plan.selectionInfo().value("low").toInt(), 6000); // from the floor still
        QCOMPARE(f.plan.selectionInfo().value("height").toInt(), 6000);
        // In the front view, by its name: from the stage, 1 m under it.
        {
            const QList<ElevationItem> items = f.plan.elevation("front");
            const auto head = std::find_if(items.cbegin(), items.cend(), [](const ElevationItem &i) { return !i.heights.isEmpty(); });
            QVERIFY(head != items.cend());
            QVERIFY2(head->heights.contains(QLocale().toString(5.0, 'f', 2)), qPrintable(head->heights));
        }
        // Sloped 20° from the front: it reaches lower and higher.
        f.plan.setAxisAngle(20, "front");
        QVERIFY(f.plan.selectionInfo().value("high").toInt() - f.plan.selectionInfo().value("low").toInt()
                > 4000 * std::sin(qDegreesToRadians(20.0)));
    }

    void piecesStayApartAtTheirJoints() {
        // Every maker's series: two pieces meet at 2 m, each with its own chords,
        // end frame and half coupling, so where one ends and the other begins shows.
        for (const TrussModel &t : TrussModel::catalogue()) {
            if (t.shape == TrussModel::Tube)
                continue;
            const QList<TrussModel::Bar> bars = t.bars(4000, {2000, 2000}, true);
            int across = 0;
            for (const TrussModel::Bar &b : bars) {
                // Nothing runs through the joint but the spigots joining the couplings.
                if (b.a.x() < 1990 && b.b.x() > 2010)
                    QVERIFY2(b.diameter < t.chord, qPrintable(t.id));
                // An end frame each side of it, apart.
                if (b.a.x() == b.b.x() && std::abs(b.a.x() - 2000) > 5 && std::abs(b.a.x() - 2000) <= t.coupling.sleeve + 1)
                    ++across;
            }
            QVERIFY2(across >= 2, qPrintable(t.id));
        }
    }

    void staccoCornersMatchTheirSheets() {
        // A 2D corner's sheet size runs from a leg's end to the outside chord's
        // axis: its leg from the node is half an entraxe less, as long as the
        // cross's (half its end-to-end size).
        const struct { const char *id; double sheet2d, entraxe, cross; } rows[] = {
            {"stacco-150", 195, 140, 250},   {"stacco-300u", 500, 239, 761}, {"stacco-300uc", 500, 239, 761},
            {"stacco-300e", 370, 239, 500},  {"stacco-300", 420, 273, 570},  {"stacco-400u", 465, 330, 600},
        };
        for (const auto &r : rows) {
            const TrussModel *t = TrussModel::find(r.id);
            QVERIFY2(t, r.id);
            QVERIFY2(std::abs(t->corner(90, 2)->leg - (r.sheet2d - r.entraxe / 2)) <= 2, r.id); // the 300's sheet: 420 and 570, 1.5 mm apart
            QVERIFY2(std::abs(t->corner(90, 4)->leg - r.cross / 2) <= 1, r.id);
        }
        QVERIFY(TrussModel::find("stacco-300")->openBottom);
        QCOMPARE(TrussModel::find("stacco-300")->coupling.kind, TrussModel::Coupling::Fork);
        QCOMPARE(TrussModel::find("stacco-300u")->braceDiameter(), 16.0);
    }

    void trussTurnsCorners() {
        Fixture_ f;
        const TrussModel *sz = TrussModel::find("asd-sz290");
        QVERIFY(sz->corner(90, 2) && sz->corner(45, 2) && sz->corner(90, 3) && sz->corner(90, 4));
        // The sheet's 500 and 1000 run along the outside edge: the legs from the node are shorter.
        QCOMPARE(sz->corner(90, 2)->leg, 355.5);  // 500 - 289 / 2
        QCOMPARE(qRound(sz->corner(60, 2)->leg), 750); // 1000 - 144.5 / tan 30°
        QCOMPARE(sz->corner(90, 4)->leg, 355.5);  // ASZ 41: 710 end to end
        QCOMPARE(sz->corner(90, 3)->weight, 6.3); // ASZ 33, flat (ASZ 31 turns down)
        QVERIFY(TrussModel::find("asd-sc250")->corner(90, 4));
        const double L = sz->corner(90, 2)->leg, node = 3000 + L;
        // A 3 m run along x, at 7 m.
        const QString run = f.plan.addTrussSection(0, 0, 3000, 0, "asd-sz290", QString(), QString(), 7000);
        // A 90° corner near its right end, the pointer above: its first leg back onto
        // the end, its second turning up, at the run's trim.
        QVariantMap c = f.plan.cornerSnap(3400, 300, "asd-sz290", 90, 2, 0, 300);
        QVERIFY(c.value("snapped").toBool());
        QCOMPARE(QPointF(c.value("x1").toDouble(), c.value("y1").toDouble()), QPointF(node, 0));
        QCOMPARE(QPointF(c.value("x2").toDouble(), c.value("y2").toDouble()), QPointF(3000, 0));
        QCOMPARE(c.value("height").toDouble(), 7000.0);
        const double turn = c.value("corner").toDouble();
        QCOMPARE(qAbs(turn), 90.0);
        const QString corner = f.plan.addTrussCorner(c.value("x1").toDouble(), c.value("y1").toDouble(), c.value("x2").toDouble(),
                                                     c.value("y2").toDouble(), "asd-sz290", turn, 2, c.value("height").toDouble());
        QVERIFY(!corner.isEmpty());
        const Pipe cp = f.plan.pipes().last();
        QVERIFY(cp.isCorner());
        QCOMPARE(cp.height, 7000.0);
        const QList<QPointF> legs = cp.legEnds();
        QCOMPARE(legs.size(), 2);
        QVERIFY(QLineF(legs[1], QPointF(node, L)).length() < 1e-6);
        // With the pointer below, it turns down instead.
        QVERIFY(f.plan.cornerSnap(-400, -300, "asd-sz290", 90, 2, 0, 300).value("y2").toDouble() == 0);
        // A section off its second leg starts a new run up from there.
        QVariantMap s = f.plan.trussSnap(node, L + 900, "asd-sz290", 2000, 0, 300);
        QVERIFY(s.value("snapped").toBool());
        QCOMPARE(s.value("pipe").toString(), QString());
        QCOMPARE(QPointF(s.value("x1").toDouble(), s.value("y1").toDouble()), QPointF(node, L));
        QCOMPARE(QPointF(s.value("x2").toDouble(), s.value("y2").toDouble()), QPointF(node, L + 2000));
        f.plan.addTrussSection(s.value("x1").toDouble(), s.value("y1").toDouble(), s.value("x2").toDouble(),
                               s.value("y2").toDouble(), "asd-sz290", QString(), QString(), s.value("height").toDouble());
        QCOMPARE(f.plan.pipeCount(), 3);
        QCOMPARE(f.plan.pipes().last().height, 7000.0);
        // Picked on its legs; it takes no fixtures and keeps its legs when asked for a length.
        f.plan.clearSelection();
        QCOMPARE(f.plan.itemAt(node, L - 100, 10), corner);
        f.plan.select(corner);
        QCOMPARE(f.plan.selectionInfo().value("corner").toBool(), true);
        f.plan.setSelected("length", 9000);
        QCOMPARE(f.plan.pipes().at(1).length(), L);
        QVERIFY(f.plan.snapToPipe(QPointF(node, L - 100), 50, nullptr).isEmpty());
        // Counted with the rest.
        f.plan.selectAll();
        QCOMPARE(f.plan.selectionInfo().value("trussWeight").toDouble(), 18.5 + 4.7 + 10);
        QVERIFY(f.plan.selectionInfo().value("trussParts").toString().contains("90"));
        QCOMPARE(f.plan.pipeAt(1, 0).value("legs").toList().size(), 2);
        // Saved, printed, and back from MVR as the same corner.
        const QString path = f.dir.path() + "/corner.lxplot";
        QVERIFY(f.plan.save(path));
        Plan other(&f.library);
        QVERIFY(other.load(path));
        QCOMPARE(other.toJson(), f.plan.toJson());
        QVERIFY(f.plan.exportPdf(f.dir.path() + "/corner.pdf"));
        const QString mvr = f.dir.path() + "/corner.mvr";
        QVERIFY(f.plan.exportMvr(mvr));
        Plan back(&f.library);
        QVERIFY(back.importMvr(mvr));
        QCOMPARE(back.pipeCount(), 3);
        const auto found = std::find_if(back.pipes().cbegin(), back.pipes().cend(), [](const Pipe &p) { return p.isCorner(); });
        QVERIFY(found != back.pipes().cend());
        QCOMPARE(found->ways, 2);
        QCOMPARE(found->corner, turn);
        QVERIFY(QLineF(found->a, QPointF(node, 0)).length() < 1);
        QVERIFY(QLineF(found->legEnds()[1], QPointF(node, L)).length() < 1);
        QCOMPARE(qRound(found->height), 7000);
    }

    void shapesAreDrawnSavedAndTurned() {
        Fixture_ f;
        const QString pipe = f.plan.addPipe(-3000, 4000, 3000, 4000, 5500);
        const QString rect = f.plan.addShape("rect", -2000, -1000, 2000, 1000);
        QCOMPARE(f.plan.selectionInfo().value("kind").toString(), QString("shape"));
        QCOMPARE(f.plan.selectionInfo().value("width").toInt(), 4000);
        QCOMPARE(f.plan.selectionInfo().value("height").toInt(), 2000);
        f.plan.setSelected("rotation", 90);
        QCOMPARE(f.plan.selectionInfo().value("width").toInt(), 4000);
        f.plan.setSelected("width", 3000);
        QCOMPARE(f.plan.selectionInfo().value("width").toInt(), 3000);
        QCOMPARE(f.plan.selectionInfo().value("height").toInt(), 2000);
        // Picked on its outline, not inside unless filled.
        QCOMPARE(f.plan.itemAt(1000, 0, 50), rect);
        QVERIFY(f.plan.itemAt(0, 300, 50).isEmpty());
        f.plan.setSelected("filled", true);
        QCOMPARE(f.plan.itemAt(0, 300, 50), rect);
        // A drape drawn along a pipe hangs from it; a box stands on the floor.
        const QString drape = f.plan.addShape("drape", -2000, 4000, 2000, 4000);
        QCOMPARE(f.plan.selectionInfo().value("tall").toInt(), 5500);
        f.plan.addShape("box", 3000, 0, 5000, 1000);
        f.plan.setSelected("tall", 400);
        const QVariantList boxes = f.plan.boxes(0);
        QCOMPARE(boxes.size(), 2);
        QVERIFY(!f.plan.addShape("star", 0, 0, 1, 1).size());
        // Saved and read back as they were.
        const QJsonObject json = f.plan.toJson();
        Plan again(&f.library);
        QVERIFY(again.fromJson(json));
        QCOMPARE(again.tapes().size(), 3);
        QCOMPARE(again.tapes()[0].kind, QString("rect"));
        QCOMPARE(again.tapes()[0].rotation, 90.0);
        QVERIFY(again.tapes()[0].filled);
        QCOMPARE(again.tapes()[2].tall, 400.0);
        QCOMPARE(again.tapeCount(), 3);
        Q_UNUSED(pipe);
        Q_UNUSED(drape);
    }

    void notesAndDimensionsAreWrittenOnThePlan() {
        Fixture_ f;
        // A note points at its first click and is written at its second.
        const QString note = f.plan.addShape("note", 1000, 1000, 3000, 2000);
        QCOMPARE(f.plan.selectionInfo().value("shape").toString(), QString("note"));
        QCOMPARE(f.plan.selectionInfo().value("arrow").toBool(), true);
        QCOMPARE(f.plan.selectionInfo().value("x").toInt(), 3000);
        f.plan.setSelected("text", "Smoke machine\nDMX 2.001");
        f.plan.setSelected("textSize", 1.5);
        const QString dim = f.plan.addShape("dimension", 0, 0, 6000, 0);
        QCOMPARE(f.plan.selectionInfo().value("length").toInt(), 6000);
        f.plan.setSelected("offset", -800);
        f.plan.setSelected("text", "Opening");
        // Picked on its own line, drawn aside of the points measured.
        QCOMPARE(f.plan.itemAt(3000, -800, 50), dim);
        QVERIFY(f.plan.itemAt(3000, 0, 50).isEmpty());

        // Drawn on top, their text where it can be grabbed.
        QImage scratch(1, 1, QImage::Format_ARGB32_Premultiplied);
        QPainter painter(&scratch);
        const QTransform t = PlanRenderer::transform(QRectF(0, 0, 800, 600), QPointF(), 60);
        QList<PlanRenderer::LabelBox> labels;
        PlanRenderer::paint(painter, f.plan, t, QRectF(0, 0, 800, 600), PlanStyle(), &labels);
        QRectF noteBox, dimBox;
        for (const auto &l : labels) {
            if (l.uuid == note && l.part == "note") noteBox = l.rect;
            if (l.uuid == dim && l.part == "dimension") dimBox = l.rect;
        }
        QVERIFY(noteBox.contains(t.map(QPointF(3000, 2000))));
        QVERIFY(noteBox.height() > 30); // two lines, half as big again
        // The distance sits on the outer side of its line: below it, downstage.
        QVERIFY(dimBox.center().y() > t.map(QPointF(3000, -800)).y());
        QVERIFY(std::abs(dimBox.center().x() - t.map(QPointF(3000, 0)).x()) < 1);
        QCOMPARE(PlanRenderer::dimensionText(f.plan.tapes()[1]), QString("Opening ") + QLocale().toString(6.0, 'f', 2) + " m");

        // Dragging the note's text leaves its arrow pointing where it did.
        f.plan.beginLabelMove(note, "note");
        f.plan.moveLabelBy(500, 500);
        f.plan.endLabelMove();
        QCOMPARE(f.plan.tapes()[0].a, QPointF(3500, 2500));
        QCOMPARE(f.plan.tapes()[0].b, QPointF(1000, 1000));
        // Dragging the distance pulls the line aside.
        f.plan.beginLabelMove(dim, "dimension");
        f.plan.moveLabelBy(200, -400);
        f.plan.endLabelMove();
        QCOMPARE(f.plan.tapes()[1].offset, -1200.0);
        f.plan.undo();
        QCOMPARE(f.plan.tapes()[1].offset, -800.0);
        // No arrow: the note is just its text.
        f.plan.select(note);
        f.plan.setSelected("arrow", false);
        QCOMPARE(f.plan.tapes()[0].b, f.plan.tapes()[0].a);

        // Its text bigger, as a note's.
        f.plan.select(dim);
        f.plan.setSelected("textSize", 2);
        QCOMPARE(f.plan.selectionInfo().value("textSize").toDouble(), 2.0);
        f.plan.scaleLabel(dim, "dimension", 0.8);
        QCOMPARE(f.plan.tapes()[1].textSize, 1.6);

        // Ends held on what is near: a pipe's end, a fixture, else along a pipe.
        f.plan.addPipe(-3000, 5000, 3000, 5000, 6000);
        QCOMPARE(f.plan.objectSnap(-2950, 5080, 200).value("x").toDouble(), -3000.0);
        QCOMPARE(f.plan.objectSnap(-2950, 5080, 200).value("y").toDouble(), 5000.0);
        QCOMPARE(f.plan.objectSnap(1500, 5120, 200).value("x").toDouble(), 1500.0);
        QCOMPARE(f.plan.objectSnap(1500, 5120, 200).value("y").toDouble(), 5000.0);
        QCOMPARE(f.plan.objectSnap(5950, 30, 200).value("x").toDouble(), 6000.0); // the other dimension's end
        QVERIFY(f.plan.objectSnap(9000, 9000, 200).isEmpty());
        // Moved, a thing holds on another: the dimension's end onto the pipe's end.
        f.plan.select(dim);
        f.plan.beginMove();
        const QVariantMap held = f.plan.moveSnap(-3050, 4900, 200);
        QCOMPARE(held.value("dx").toDouble(), -3000.0);
        QCOMPARE(held.value("dy").toDouble(), 5000.0); // its start, the point it measures from
        f.plan.moveSelectionBy(held.value("dx").toDouble(), held.value("dy").toDouble());
        f.plan.endMove();
        QVERIFY(f.plan.moveSnap(10, 10, 200).value("x").isNull()); // not moving: as given
        f.plan.undo();

        // Saved and read back; nothing of them goes into an MVR scene.
        Plan again(&f.library);
        QVERIFY(again.fromJson(f.plan.toJson()));
        QCOMPARE(again.tapes()[0].text, QString("Smoke machine\nDMX 2.001"));
        QCOMPARE(again.tapes()[0].textSize, 1.5);
        QCOMPARE(again.tapes()[1].kind, QString("dimension"));
        QCOMPARE(again.tapes()[1].offset, -800.0);
        QCOMPARE(again.tapes()[1].text, QString("Opening"));
        QCOMPARE(again.tapes()[1].textSize, 1.6);
    }

    void shapesAreDrawnInEveryView() {
        Fixture_ f;
        // Every elevation is square on: across and up, the viewer on its side.
        const QVector3D p(1000, 2000, 3000);
        QCOMPARE(Plan::project("front", p), QPointF(1000, 3000));
        QCOMPARE(Plan::project("back", p), QPointF(-1000, 3000));
        QCOMPARE(Plan::project("side", p), QPointF(2000, 3000));
        QCOMPARE(Plan::project("sideLeft", p), QPointF(-2000, 3000));
        QCOMPARE(Plan::project("top", p), QPointF(1000, 2000));
        f.plan.addPipe(-3000, 4000, 3000, 4000, 6000);
        QVERIFY(!f.plan.itemInView("back", 0, 6000, 100).isEmpty());
        QVERIFY(!f.plan.itemInView("sideLeft", -4000, 6000, 100).isEmpty());

        // A box drawn from the back: across as drawn (mirrored), a metre deep, up as drawn.
        f.plan.addShapeInView("back", "box", 1000, 0, 3000, 600);
        const Tape box = f.plan.tapes().last();
        QVERIFY(box.onPlan());
        QCOMPARE(box.base, 0.0);
        QCOMPARE(box.tall, 600.0);
        QCOMPARE(box.outline().boundingRect().normalized(), QRectF(-3000, -500, 2000, 1000));
        // A drape from the side, top to hem.
        f.plan.addShapeInView("side", "drape", -2000, 7000, 2000, 1000);
        QCOMPARE(f.plan.tapes().last().a, QPointF(0, -2000));
        QCOMPARE(f.plan.tapes().last().base, 1000.0);
        QCOMPARE(f.plan.tapes().last().tall, 6000.0);
        // A stand where clicked, as high as the click.
        const QString stand = f.plan.addShapeInView("front", "stand", 2500, 1800, 2500, 1800);
        QVERIFY(f.plan.pipe(stand));
        QCOMPARE(f.plan.pipe(stand)->a, QPointF(2500, 0));

        // A pipe drawn from the side: across and up as drawn, a tower when upright.
        const QString lx = f.plan.addPipeInView("side", -2000, 5000, 2000, 5000);
        QCOMPARE(f.plan.pipe(lx)->a, QPointF(0, -2000));
        QCOMPARE(f.plan.pipe(lx)->b, QPointF(0, 2000));
        QCOMPARE(f.plan.pipe(lx)->height, 5000.0);
        const QString tower = f.plan.addPipeInView("front", -5000, 0, -5000, 4000, "asd-sz290");
        QCOMPARE(f.plan.pipe(tower)->rise, 4000.0);
        QCOMPARE(f.plan.pipe(tower)->truss, QString("asd-sz290"));
        f.plan.undo();
        f.plan.undo();

        // A dimension of the trim, from the floor to the pipe: it belongs to the front.
        const QVariantMap floor = f.plan.objectSnapInView("front", 1000, 80, 100);
        QCOMPARE(floor.value("y").toDouble(), 0.0);
        const QVariantMap pipe = f.plan.objectSnapInView("front", 1000, 5950, 100);
        QVERIFY(std::abs(pipe.value("y").toDouble() - 6000) < 60);
        const QString dim = f.plan.addShapeInView("front", "dimension", 1000, 0, 1000, 6000);
        QCOMPARE(f.plan.selectionInfo().value("view").toString(), QString("front"));
        QCOMPARE(f.plan.selectionInfo().value("length").toInt(), 6000);
        QCOMPARE(f.plan.itemInView("front", 1000, 3000, 50), dim);
        QVERIFY(f.plan.itemInView("side", 1000, 3000, 50) != dim);
        QVERIFY(f.plan.itemAt(1000, 3000, 50) != dim);
        // Moved in its view, not on the plan.
        f.plan.nudgeSelectionInView("front", 500, 0);
        QCOMPARE(f.plan.tapes().last().a, QPointF(1500, 0));
        f.plan.nudgeSelection(1000, 1000);
        QCOMPARE(f.plan.tapes().last().a, QPointF(1500, 0));
        // A note drawn in a view, saved and read back with it.
        f.plan.addShapeInView("sideLeft", "note", 0, 6000, 1500, 7500);
        Plan again(&f.library);
        QVERIFY(again.fromJson(f.plan.toJson()));
        QCOMPARE(again.tapes().last().view, QString("sideLeft"));
        QCOMPARE(again.tapes().last().a, QPointF(1500, 7500));
        QCOMPARE(again.tapes()[again.tapes().size() - 2].view, QString("front"));
        // Its text is where it can be grabbed in its view.
        QImage scratch(1, 1, QImage::Format_ARGB32_Premultiplied);
        QPainter painter(&scratch);
        const QTransform t = PlanRenderer::transform(QRectF(0, 0, 800, 600), QPointF(0, 4000), 60);
        QList<PlanRenderer::LabelBox> labels;
        PlanRenderer::paintElevation(painter, f.plan, t, QRectF(0, 0, 800, 600), PlanStyle(), "sideLeft", {}, &labels);
        QVERIFY(std::any_of(labels.cbegin(), labels.cend(), [&](const auto &l) {
            return l.part == "note" && l.rect.contains(t.map(QPointF(1500, 7500)));
        }));
    }

    void fixturesRiseAndShowTheirConnectors() {
        Fixture_ f;
        f.plan.addPipe(-3000, 0, 3000, 0, 6000);
        const QString uuid = f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 0, 0);
        QVERIFY(f.plan.isFixture(uuid));
        QVERIFY(!f.plan.fixtures().first().pipe.isEmpty());
        f.plan.select(uuid);
        f.plan.beginMove();
        f.plan.liftSelectionBy(-1500);
        f.plan.endMove();
        // Off the pipe, where it was put, and undoable.
        QVERIFY(f.plan.fixtures().first().pipe.isEmpty());
        QCOMPARE(f.plan.fixtures().first().z, 6000 - 24 - Plan::kClampDrop - 1500);
        f.plan.undo();
        QVERIFY(!f.plan.fixtures().first().pipe.isEmpty());
        QCOMPARE(f.library.info("Acme@Probe@1.gdtf").value("connectors").toStringList(),
                 QStringList({"Power in: PowerconTRUE1", "DMX In: XLR5"}));
    }

    void fixturesTurnOnEveryAxis() {
        // The angles read back from any orientation.
        Fixture f;
        for (const bool standing : {false, true})
            for (double yaw : {0.0, 37.0, 200.0})
                for (double tilt : {-60.0, 0.0, 45.0})
                    for (double roll : {-120.0, 0.0, 30.0}) {
                        f.standing = standing;
                        f.rotation = yaw;
                        f.tilt = tilt;
                        f.roll = roll;
                        const QQuaternion q = f.orientation();
                        Fixture g;
                        g.standing = standing;
                        g.setOrientation(q);
                        const QVector3D x = g.orientation().rotatedVector({1, 0, 0}), z = g.orientation().rotatedVector({0, 0, 1});
                        QVERIFY((x - q.rotatedVector({1, 0, 0})).length() < 1e-4f);
                        QVERIFY((z - q.rotatedVector({0, 0, 1})).length() < 1e-4f);
                    }
        // Standing: beam up, front still to the audience.
        f = Fixture();
        f.standing = true;
        QVERIFY((f.orientation().rotatedVector({0, 0, -1}) - QVector3D(0, 0, 1)).length() < 1e-5f);
        QVERIFY((f.orientation().rotatedVector({0, -1, 0}) - QVector3D(0, -1, 0)).length() < 1e-5f);

        Fixture_ t;
        const QString a = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 0, 0);
        QVERIFY(t.plan.fixtures().first().standing); // off any pipe, on the floor
        const QString b = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 2000, 0);
        // Loose fixtures turn each where it is.
        t.plan.select(a);
        t.plan.select(b, true);
        t.plan.rotateSelection(90);
        QCOMPARE(t.plan.fixtures()[0].pos, QPointF(0, 0));
        QCOMPARE(t.plan.fixtures()[1].rotation, 90.0);
        // In the front view, a quarter turn counter-clockwise sends the beam stage right (+X)...
        t.plan.undo();
        t.plan.select(a);
        t.plan.setSelected("standing", false);
        t.plan.rotateSelection(90, "front");
        const QVector3D beam = t.plan.fixtures()[0].orientation().rotatedVector({0, 0, -1});
        QVERIFY2((beam - QVector3D(1, 0, 0)).length() < 1e-4f, qPrintable(QString("%1 %2 %3").arg(beam.x()).arg(beam.y()).arg(beam.z())));
        // Tipped so, the plan shows it from above: its beam going stage right across the plan.
        QVERIFY(Plan::isTipped(t.plan.fixtures()[0]));
        QVERIFY(!Plan::isTipped(t.plan.fixtures()[1]));
        QLineF seen;
        QVERIFY(!t.plan.fixtureOutline(t.plan.fixtures()[0], "top", &seen).isEmpty());
        QVERIFY(seen.dx() > 1000 && std::abs(seen.dy()) < 1);
        // ...in the side view, toward the audience (-Y): counter-clockwise from stage left.
        t.plan.undo();
        t.plan.rotateSelection(90, "side");
        const QVector3D side = t.plan.fixtures()[0].orientation().rotatedVector({0, 0, -1});
        QVERIFY((side - QVector3D(0, 1, 0)).length() < 1e-4f);
        // Grouped, they turn as one about their middle.
        t.plan.undo();
        t.plan.select(a);
        t.plan.select(b, true);
        QVERIFY(t.plan.groupSelection());
        t.plan.rotateSelection(90);
        QVERIFY(QLineF(t.plan.fixtures()[0].pos, QPointF(1000, -1000)).length() < 1e-6);
        QVERIFY(QLineF(t.plan.fixtures()[1].pos, QPointF(1000, 1000)).length() < 1e-6);
        // Saved and read back.
        t.plan.select(a, false, true);
        t.plan.setSelected("tilt", 30);
        t.plan.setSelected("fixedAim", true);
        Plan again(&t.library);
        QVERIFY(again.fromJson(t.plan.toJson()));
        QCOMPARE(again.fixtures()[0].tilt, 30.0);
        QVERIFY(again.fixtures()[0].fixedAim);
        QVERIFY(!again.fixtures()[0].standing);
        QVERIFY(again.fixtures()[1].standing);
    }

    void aTiltedTrussLiesFlatFromAbove() {
        // A truss sloped 60°: from above, laid level as it is put together on
        // the ground, its fixture and its hoist along it at their true places.
        Fixture_ t;
        const QString truss = t.plan.addPipe(-3000, 0, 3000, 0, 6000);
        t.plan.select(truss);
        t.plan.setSelected("truss", "asd-sz290");
        const QString lamp = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 2000, -145);
        QCOMPARE(t.plan.fixtures().first().pipe, truss);
        QVERIFY(!t.plan.addHoist(-2500, 0, 100).isEmpty());
        QVERIFY(!t.plan.hasTilted());
        QCOMPARE(&t.plan.laidFlat(), &t.plan);
        t.plan.select(truss);
        t.plan.rotateSelection(60, "front");
        QVERIFY(t.plan.hasTilted());
        const Plan &flat = t.plan.laidFlat();
        QVERIFY(&flat != &t.plan);
        // Level, its whole length seen from above; the plan itself untouched.
        QVERIFY(std::abs(flat.pipes().first().rise) < 1);
        QVERIFY2(std::abs(flat.pipes().first().length() - 6000) < 2, qPrintable(QString::number(flat.pipes().first().length())));
        QVERIFY(t.plan.pipes().first().length() < 3100);
        const Fixture real = t.plan.fixtures().first(), laid = flat.fixtures().first();
        QVERIFY2(std::abs(laid.pos.x() - flat.pipes().first().center().x()) > 1800, qPrintable(QString::number(laid.pos.x())));
        QCOMPARE(flat.hoists().first().anchor.x(), float(flat.hoistPoint(flat.hoists().first()).x()));
        // Picked where it shows, and pointed back to where it really is.
        QCOMPARE(t.plan.flatItemAt(laid.pos.x(), laid.pos.y(), 100), lamp);
        const QPointF back = t.plan.unflatten(laid.pos.x(), laid.pos.y());
        QVERIFY2(QLineF(back, real.pos).length() < 400, qPrintable(QString("%1 %2").arg(back.x()).arg(real.pos.x())));
        const QPointF end = t.plan.unflatten(flat.pipes().first().a.x(), flat.pipes().first().a.y());
        QVERIFY2(QLineF(end, t.plan.pipes().first().a).length() < 200, qPrintable(QString("%1").arg(end.x())));
        // A band drawn round it there picks it.
        t.plan.clearSelection();
        t.plan.selectInFlat(laid.pos.x() - 200, laid.pos.y() - 400, laid.pos.x() + 200, laid.pos.y() + 400, false);
        QVERIFY(t.plan.selection().contains(lamp));
        // In the PDF, a page of its own after the plan, saying what it is.
        t.plan.setSheetPage("flat", true);
        QCOMPARE(t.plan.sheetPageList().count("flat"), 1);
        QVERIFY(t.plan.sheetPageList().indexOf("flat") == t.plan.sheetPageList().indexOf("top") + 1);
        {
            QImage plot(800, 566, QImage::Format_ARGB32_Premultiplied), laidOut(plot.size(), plot.format());
            for (QImage *image : {&plot, &laidOut}) {
                image->fill(Qt::white);
                QPainter painter(image);
                t.plan.paintSheetPage(painter, QRectF(0, 0, 800, 566), 800 / 420.0, image == &plot ? "top" : "flat", 0);
            }
            QVERIFY(plot != laidOut);
        }
        // Level again: nothing to lay flat, and no such page.
        t.plan.select(truss);
        t.plan.rotateSelection(-60, "front");
        QVERIFY(!t.plan.hasTilted());
        QCOMPARE(t.plan.sheetPageList().count("flat"), 0);
    }

    void laidFlatAFixtureHangsOnEitherLowerChord() {
        // A square truss rolled 60°: as it hangs one chord is lowest, but laid
        // flat, as on the ground, two are; each takes a fixture, and keeps it up.
        Fixture_ t;
        const QString truss = t.plan.addPipe(-3000, 0, 3000, 0, 6000);
        t.plan.select(truss);
        t.plan.setSelected("truss", "asd-sz290");
        t.plan.rotateSelection(60, "side");
        QCOMPARE(t.plan.railsOf(truss).size(), 1);
        const Plan &flat = t.plan.laidFlat();
        QVERIFY(&flat != &t.plan);
        QCOMPARE(flat.railsOf(truss).size(), 2);
        const QPointF mid = flat.pipes().first().center();
        const QString near = t.plan.addFixtureFlat("Acme@Probe@1.gdtf", "Basic", mid.x(), mid.y() - 145);
        const QString far = t.plan.addFixtureFlat("Acme@Probe@1.gdtf", "Basic", mid.x(), mid.y() + 145);
        QVector3D at[2];
        for (const Fixture &f : t.plan.fixtures()) {
            QCOMPARE(f.pipe, truss);
            at[f.uuid == far] = QVector3D(float(f.pos.x()), float(f.pos.y()), float(f.z));
        }
        // A chord apart (290 mm across, 240 from axis to axis), in 3D, as hung.
        QVERIFY2(std::abs((at[0] - at[1]).length() - 240) < 20, qPrintable(QString::number((at[0] - at[1]).length())));
        // Laid flat again, each on its side.
        double ys[2] = {};
        for (const Fixture &f : t.plan.laidFlat().fixtures())
            ys[f.uuid == far] = f.pos.y() - mid.y();
        QVERIFY2(ys[0] < -100 && ys[1] > 100, qPrintable(QString("%1 %2").arg(ys[0]).arg(ys[1])));
        // Hung untilted, whatever the truss's tilt.
        for (const Fixture &f : t.plan.fixtures())
            QVERIFY(f.tilt == 0 && f.roll == 0);
        Q_UNUSED(near)
        // Dragged across, laid flat: onto the other chord.
        t.plan.select(near);
        t.plan.beginMove();
        t.plan.moveSelectionFlatBy(mid.x(), mid.y() - 145, mid.x() + 500, mid.y() + 145);
        t.plan.endMove();
        for (const Fixture &f : t.plan.laidFlat().fixtures())
            if (f.uuid == near)
                QVERIFY2(f.pos.y() - mid.y() > 100 && std::abs(f.pos.x() - mid.x() - 500) < 30,
                         qPrintable(QString("%1 %2").arg(f.pos.x() - mid.x()).arg(f.pos.y() - mid.y())));
    }

    void laidFlatAFixtureHangsOnATrianglesTopChord() {
        // A triangle, two chords down and one up, tilted: laid flat, the one up
        // takes a fixture too, clicked between the other two.
        Fixture_ t;
        const QString truss = t.plan.addPipe(-3000, 0, 3000, 0, 6000);
        t.plan.select(truss);
        t.plan.setSelected("truss", "asd-sx290");
        t.plan.rotateSelection(30, "side");
        const Plan &flat = t.plan.laidFlat();
        QVERIFY(&flat != &t.plan);
        QCOMPARE(Plan::rails(flat.pipes().first(), true).size(), 3);
        const QPointF mid = flat.pipes().first().center();
        double lowest = 1e9;
        for (const double z : flat.railsOf(truss))
            lowest = std::min(lowest, z);
        const QString lamp = t.plan.addFixtureFlat("Acme@Probe@1.gdtf", "Basic", mid.x(), mid.y());
        for (const Fixture &f : t.plan.laidFlat().fixtures())
            if (f.uuid == lamp) {
                QCOMPARE(f.pipe, truss);
                QVERIFY2(f.z > lowest + 150, qPrintable(QString("%1 %2").arg(f.z).arg(lowest)));
            }
    }

    void altHangsAFixtureOnATopChord() {
        // A level square truss: a click on a chord's line hangs a fixture on the
        // lower one; with Alt, on the one straight over it.
        Fixture_ t;
        const QString truss = t.plan.addPipe(-3000, 0, 3000, 0, 6000);
        t.plan.select(truss);
        t.plan.setSelected("truss", "asd-sz290");
        const QString low = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 0, -120);
        const QString high = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 500, -120, true);
        double z[2] = {};
        for (const Fixture &f : t.plan.fixtures()) {
            QCOMPARE(f.pipe, truss);
            z[f.uuid == high] = f.z;
            // On the top chord it stands on it, the beam up, as on the floor.
            QCOMPARE(f.standing, f.uuid == high);
        }
        // From under the bottom chord's clamp to the top of the top one: 240 apart, a chord, the clamp.
        const TrussModel *model = TrussModel::find("asd-sz290");
        QVERIFY2(std::abs(z[1] - z[0] - (240 + model->chord + Plan::kClampDrop)) < 20, qPrintable(QString("%1 %2").arg(z[0]).arg(z[1])));
        // Dropped with Alt: up there too; without, back down.
        t.plan.select(low);
        t.plan.beginMove();
        t.plan.moveSelectionBy(-500, 0);
        t.plan.endMove(true);
        QVERIFY(std::abs(t.plan.fixtures().first().z - z[1]) < 1);
        QVERIFY(t.plan.fixtures().first().standing);
        // Its truss raised: still standing on its top.
        t.plan.select(truss);
        t.plan.setSelected("height", 7000);
        QVERIFY(t.plan.fixtures().first().standing);
        QVERIFY2(std::abs(t.plan.fixtures().first().z - z[1] - 1000) < 1, qPrintable(QString::number(t.plan.fixtures().first().z)));
        t.plan.setSelected("height", 6000);
        t.plan.select(low);
        t.plan.beginMove();
        t.plan.moveSelectionBy(-500, 0);
        t.plan.endMove();
        QVERIFY(std::abs(t.plan.fixtures().first().z - z[0]) < 1);
        QVERIFY(!t.plan.fixtures().first().standing);
    }

    void aTiltedTrianglesBackChordStillHangs() {
        // A triangle tilted 20° on its length: its back chord is higher than its
        // front one, yet a lower chord; only its top one takes a fixture standing.
        // (At 30° its top chord is straight over its back one from above.)
        Fixture_ t;
        const QString truss = t.plan.addPipe(-3000, 0, 3000, 0, 6000);
        t.plan.select(truss);
        t.plan.setSelected("truss", "asd-sx290");
        t.plan.rotateSelection(20, "side");
        const QList<Plan::Rail> rails = Plan::rails(t.plan.pipes().first(), true);
        QCOMPARE(rails.size(), 3);
        int uppers = 0;
        double x = -2000;
        for (const Plan::Rail &r : rails) {
            uppers += r.upper;
            const QPointF at = (r.a + r.b) / 2 + QPointF(x - (r.a + r.b).x() / 2, 0);
            const QString lamp = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", at.x(), at.y(), true);
            for (const Fixture &f : t.plan.fixtures())
                if (f.uuid == lamp) {
                    QCOMPARE(f.pipe, truss);
                    QCOMPARE(f.standing, r.upper);
                }
            x += 2000;
        }
        QCOMPARE(uppers, 1);
    }

    void aShapelessFixtureStillHasABody() {
        // Its DMX alone, no size, no 3D file: drawn as a small moving head, and said so.
        QTemporaryDir dir;
        const QString path = dir.path() + "/Acme@Bare@1.gdtf";
        Zip::write(path, {{QStringLiteral("description.xml"), QByteArray(kShapeless)}});
        QString error;
        const GdtfType t = Gdtf::load(path, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(t.sizeGuessed);
        QVERIFY(!t.parts.isEmpty());
        QVERIFY(!t.outline.isEmpty());
        QVERIFY2(t.outline.first().width() > 0.2 && t.outline.first().height() > 0.2, // metres
                 qPrintable(QString("%1 x %2").arg(t.outline.first().width()).arg(t.outline.first().height())));
    }

    void aModelDrawnInMillimetresIsBroughtToMetres() {
        // A 30 cm cube said 0.3 m in the description, its .glb drawn 300 across
        // (millimetres, as some makers' are): taken a thousandth; one in metres kept.
        QTemporaryDir dir;
        Glb::Mesh cube;
        for (int i = 0; i < 8; ++i)
            cube.points.append(QVector3D(i & 1 ? 150 : -150, i & 2 ? 150 : -150, i & 4 ? 150 : -150));
        cube.triangles = {0, 1, 2, 1, 3, 2, 4, 6, 5, 5, 6, 7, 0, 4, 1, 1, 4, 5, 2, 3, 6, 3, 7, 6, 0, 2, 4, 2, 6, 4, 1, 5, 3, 3, 5, 7};
        QCOMPARE(Glb::unitScale(cube, QVector3D(0.3f, 0.3f, 0.3f)), 0.001);
        Glb::Mesh metres = cube;
        for (QVector3D &p : metres.points)
            p /= 1000;
        QCOMPARE(Glb::unitScale(metres, QVector3D(0.3f, 0.3f, 0.3f)), 1.0);
        // A little off is kept; more, made the size said.
        QCOMPARE(Glb::unitScale(metres, QVector3D(0.33f, 0.33f, 0.33f)), 1.0);
        QVERIFY(qAbs(Glb::unitScale(metres, QVector3D(0.5f, 0.5f, 0.5f)) - 0.5 / 0.3) < 1e-4);
        // In millimetres and too large too (685 for 410): to 410.
        QVERIFY(qAbs(Glb::unitScale(cube, QVector3D(0.18f, 0.18f, 0.18f)) - 0.18 / 300) < 1e-7);
        // Drawn in no unit: 300 across for 0.0175 m (17 times its size even in mm), made that size.
        QVERIFY(qAbs(Glb::unitScale(cube, QVector3D(0.0175f, 0.0175f, 0.0175f)) - 0.0175 / 300) < 1e-9);
        const QByteArray xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<GDTF DataVersion="1.1"><FixtureType Name="Cube" ShortName="Cube" LongName="Cube" Manufacturer="Acme" FixtureTypeID="00000000-0000-0000-0000-000000000002">
<Models><Model Name="Body" File="Cube" Length="0.3" Width="0.3" Height="0.3"/></Models>
<Geometries><Geometry Model="Body" Name="Body" Position="{1,0,0,0}{0,1,0,0}{0,0,1,0}{0,0,0,1}"/></Geometries>
<DMXModes><DMXMode Name="Basic" Geometry="Body"><DMXChannels/></DMXMode></DMXModes>
</FixtureType></GDTF>)";
        const QString path = dir.path() + "/Acme@Cube@1.gdtf";
        Zip::write(path, {{QStringLiteral("description.xml"), xml}, {QStringLiteral("models/gltf/Cube.glb"), Glb::write(cube, Qt::gray)}});
        QString error;
        const GdtfType t = Gdtf::load(path, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(t.parts.size(), 1);
        QCOMPARE(t.parts.first().modelScale, 0.001);
        // Its outline from above as large as said, not a thousand times.
        QVERIFY(!t.silhouette.isEmpty());
        const QRectF r = t.silhouette.first().boundingRect();
        QVERIFY2(r.width() > 0.2 && r.width() < 0.4, qPrintable(QString::number(r.width())));
    }

    void aHoistsChainWeighsWhatIsSet() {
        Fixture_ f;
        f.plan.addTrussSection(0, 0, 4000, 0, "prolyte-h30v", QString(), QString(), 6000);
        f.plan.addTrussSection(4000, 0, 4000, 4000, "prolyte-h30v", QString(), QString(), 6000);
        f.plan.addTrussSection(4000, 4000, 0, 4000, "prolyte-h30v", QString(), QString(), 6000);
        f.plan.addTrussSection(0, 4000, 0, 0, "prolyte-h30v", QString(), QString(), 6000);
        const QString h = f.plan.addHoist(0, 0);
        QVERIFY(!h.isEmpty());
        f.plan.addHoist(4000, 0);
        f.plan.addHoist(4000, 4000);
        f.plan.addHoist(0, 4000);
        f.plan.select(h);
        // Estimated from its limit: 0.55 kg/m for 500 kg.
        QVERIFY(qAbs(f.plan.selectionInfo().value("chainKgPerMeter").toDouble() - 0.55) < 1e-6);
        const double length = f.plan.selectionInfo().value("chainLength").toDouble();
        QVERIFY(length > 1000);
        const double down = f.plan.selectionInfo().value("anchorDownKg").toDouble();
        f.plan.setSelected("chainKgPerMeter", 2.0);
        QVERIFY(qAbs(f.plan.selectionInfo().value("chainKg").toDouble() - 2.0 * length / 1000) < 1e-6);
        // Its anchor takes the heavier chain.
        QVERIFY(qAbs(f.plan.selectionInfo().value("anchorDownKg").toDouble() - (down + 1.45 * length / 1000)) < 0.05);
        // Set in all, it is so much a metre; kept in the file.
        f.plan.setSelected("chainKg", 10.0);
        QVERIFY(qAbs(f.plan.selectionInfo().value("chainKgPerMeter").toDouble() - 10.0 / (length / 1000)) < 1e-6);
        Fixture_ g;
        g.plan.fromJson(f.plan.toJson());
        g.plan.select(h);
        QVERIFY(qAbs(g.plan.selectionInfo().value("chainKg").toDouble() - 10.0) < 1e-3);
    }

    void aPipesWeightAsGiven() {
        // Pipes laid on a hung truss, 2 kg for 2.5 m: 0.8 kg/m, a thinner wall, its weight no estimate.
        QCOMPARE(Structure::pipeWall(0), 4.0);
        const double wall = Structure::pipeWall(0.8);
        QVERIFY2(wall > 1.8 && wall < 2.2, qPrintable(QString::number(wall)));
        QVERIFY(qAbs(Structure::sectionOf(nullptr, 0.8).kgPerMeter - 0.8) < 1e-6);
        Fixture_ f;
        const QString pipe = f.plan.addPipe(0, 0, 2500, 0, 6000);
        QVERIFY(!pipe.isEmpty());
        f.plan.select(pipe);
        QVERIFY(qAbs(f.plan.selectionInfo().value("pipeLength").toDouble() - 2500) < 1);
        QCOMPARE(f.plan.selectionInfo().value("pipeKgGiven").toBool(), false);
        f.plan.setSelected("pipeKg", 2.0);
        QVERIFY(qAbs(f.plan.selectionInfo().value("pipeKgPerMeter").toDouble() - 0.8) < 1e-6);
        QCOMPARE(f.plan.selectionInfo().value("pipeKgGiven").toBool(), true);
        Fixture_ g;
        g.plan.fromJson(f.plan.toJson());
        g.plan.select(pipe);
        QVERIFY(qAbs(g.plan.selectionInfo().value("pipeKg").toDouble() - 2.0) < 1e-6);
    }

    void aPdfOfTheLightingOrTheStructureAlone() {
        Fixture_ f;
        Plan &plan = f.plan;
        plan.setSheetPage("positions", true);
        plan.setSheetPage("front", true);
        const QStringList lighting = plan.sheetPageList("lighting"), structure = plan.sheetPageList("structure");
        QVERIFY(lighting.contains("top") && lighting.contains("front"));
        QVERIFY(!lighting.contains("positions"));
        QVERIFY(!structure.isEmpty());
        for (const QString &k : structure)
            QCOMPARE(Plan::sheetPartOf(k), QString("structure"));
        // Nothing of the lighting chosen: its plan all the same.
        plan.setSheetPage("top", false);
        plan.setSheetPage("front", false);
        plan.setSheetPage("report", false);
        QVERIFY(plan.sheetPageList("lighting").contains("top"));
        QTemporaryDir dir;
        QVERIFY(plan.exportPdf(dir.filePath("s.pdf"), "structure"));
        QVERIFY(plan.exportPdf(dir.filePath("l.pdf"), "lighting"));
    }

    void trussesRollAndTheirFixturesFollowOrNot() {
        Fixture_ t;
        const QString truss = t.plan.addPipe(-3000, 0, 3000, 0, 6000);
        t.plan.select(truss);
        t.plan.setSelected("truss", "asd-sz290");
        const QString a = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", -1000, -145);
        const QString b = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 1000, -145);
        QCOMPARE(t.plan.fixtures()[0].pipe, truss);
        QVERIFY(!t.plan.fixtures()[0].standing);
        const QPointF start = t.plan.fixtures()[0].pos;
        t.plan.select(b);
        t.plan.setSelected("fixedAim", true);
        const QVector3D down(0, 0, -1);
        // The truss turned on its length by the side view: one fixture turns with it, one keeps pointing down.
        t.plan.select(truss);
        t.plan.rotateSelection(45, "side");
        const Pipe p = t.plan.pipes().first();
        QCOMPARE(p.roll, 45.0);
        QCOMPARE(p.height, 6000.0);
        const Fixture fa = t.plan.fixtures()[0], fb = t.plan.fixtures()[1];
        QVERIFY((fa.orientation().rotatedVector(down) - QVector3D(0, std::sin(qDegreesToRadians(45.f)), -std::cos(qDegreesToRadians(45.f)))).length() < 1e-4f);
        QVERIFY((fb.orientation().rotatedVector(down) - down).length() < 1e-5f);
        // Both went round the truss's middle: closer under it than hung from a side chord.
        QCOMPARE(fa.pipe, truss);
        QVERIFY(fa.pos.y() > start.y() && fa.z < 6000);
        // On its edge, a square truss hangs from its one lowest chord, lower down.
        const auto rails = t.plan.railsOf(truss);
        QCOMPARE(rails.size(), 1);
        QVERIFY(rails.first() < 6000 - 80);
        // Set in the inspector, back flat, the fixtures come back.
        t.plan.select(truss);
        t.plan.setSelected("roll", 0);
        QVERIFY(QLineF(t.plan.fixtures()[0].pos, start).length() < 0.01);
        QVERIFY(std::abs(t.plan.fixtures()[0].orientation().rotatedVector(down).z() + 1) < 1e-4f);
        // Raised from the front view: its fixtures go up with it, still on it.
        t.plan.select(truss);
        t.plan.beginMove();
        t.plan.moveSelection3d(500, 0, 1000);
        t.plan.endMove();
        QCOMPARE(t.plan.pipes().first().height, 7000.0);
        QCOMPARE(t.plan.fixtures()[0].pipe, truss);
        QCOMPARE(t.plan.fixtures()[0].pos.x(), -500.0);
        // A floor fixture dragged under the truss stays on the floor.
        const QString floor = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 0, -4000);
        t.plan.select(floor);
        t.plan.beginMove();
        t.plan.moveSelectionBy(0, 3855);
        t.plan.endMove();
        QVERIFY(t.plan.fixtures().last().pipe.isEmpty());
        QCOMPARE(t.plan.fixtures().last().z, 0.0);
        // Hung back up when it no longer stands.
        t.plan.setSelected("standing", false);
        QCOMPARE(t.plan.fixtures().last().pipe, truss);

        // MVR keeps the truss's roll and each fixture's whole orientation.
        t.plan.select(truss);
        t.plan.setSelected("roll", 30);
        t.plan.select(a);
        t.plan.setSelected("tilt", 20);
        const QString mvr = t.dir.path() + "/roll.mvr";
        QVERIFY(t.plan.exportMvr(mvr));
        Plan back(&t.library);
        QVERIFY(back.importMvr(mvr));
        const auto pipe = std::find_if(back.pipes().cbegin(), back.pipes().cend(), [&](const Pipe &q) { return q.uuid == truss; });
        QVERIFY(pipe != back.pipes().cend());
        QVERIFY(std::abs(pipe->roll - 30) < 0.01);
        QVERIFY(std::abs(pipe->height - 7000) < 0.5);
        for (const Fixture &f : t.plan.fixtures()) {
            const auto g = std::find_if(back.fixtures().cbegin(), back.fixtures().cend(), [&](const Fixture &h) { return h.uuid == f.uuid; });
            QVERIFY(g != back.fixtures().cend());
            QCOMPARE(g->standing, f.standing);
            QVERIFY((g->orientation().rotatedVector(down) - f.orientation().rotatedVector(down)).length() < 1e-4f);
            QVERIFY((g->orientation().rotatedVector({1, 0, 0}) - f.orientation().rotatedVector({1, 0, 0})).length() < 1e-4f);
        }
    }

    void fixturesSpreadAndLineUp() {
        Fixture_ t;
        const QString pipe = t.plan.addPipe(-4000, 0, 4000, 0, 6000);
        QStringList ids;
        for (double x : {500.0, -2000.0, 1500.0, -500.0})
            ids.append(t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", x, 0));
        t.plan.clearSelection();
        for (const QString &id : ids)
            t.plan.select(id, true);
        // Along the pipe, from -3 m to +3 m: evenly, in the order they were in, still on it.
        t.plan.spreadSelection(-3000, 0, 3000, 0);
        auto at = [&](const QString &id) {
            return *std::find_if(t.plan.fixtures().cbegin(), t.plan.fixtures().cend(), [&](const Fixture &f) { return f.uuid == id; });
        };
        QCOMPARE(at(ids[1]).pos.x(), -3000.0);
        QCOMPARE(at(ids[3]).pos.x(), -1000.0);
        QCOMPARE(at(ids[0]).pos.x(), 1000.0);
        QCOMPARE(at(ids[2]).pos.x(), 3000.0);
        QCOMPARE(at(ids[2]).pipe, pipe);
        // In the front view: a ramp of heights, off the pipe, depth kept.
        t.plan.spreadSelection(-3000, 2000, 3000, 5000, "front");
        QCOMPARE(at(ids[1]).z, 2000.0);
        QCOMPARE(at(ids[2]).z, 5000.0);
        QCOMPARE(at(ids[3]).z, 3000.0);
        QVERIFY(at(ids[3]).pipe.isEmpty());
        QCOMPARE(at(ids[3]).pos.y(), 0.0);
        // Lined up in height, on the middle of the spread.
        t.plan.alignSelection("z");
        for (const QString &id : ids)
            QCOMPARE(at(id).z, 3500.0);
        // Two floor fixtures lined up across; one step to undo.
        const QString a = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", -1000, -3000);
        const QString b = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 1000, -2000);
        t.plan.select(a);
        t.plan.select(b, true);
        t.plan.alignSelection("y");
        QCOMPARE(at(a).pos.y(), -2500.0);
        QCOMPARE(at(b).pos.y(), -2500.0);
        QVERIFY(at(a).standing);
        t.plan.undo();
        QCOMPARE(at(a).pos.y(), -3000.0);
        // A pipe lined up takes its fixtures with it.
        const QString other = t.plan.addPipe(-2000, 3000, 2000, 3000, 5000);
        t.plan.select(pipe);
        t.plan.select(other, true);
        t.plan.alignSelection("z");
        QCOMPARE(t.plan.pipes()[0].height, 5500.0);
        QCOMPARE(t.plan.pipes()[1].height, 5500.0);
        // One alone is not spread.
        t.plan.select(a);
        t.plan.spreadSelection(0, 0, 1000, 0);
        QCOMPARE(at(a).pos.x(), -1000.0);
    }

    void aFrameOfTrussesTurnsWhole() {
        Fixture_ t;
        // A frame: a run across, a 90° corner at its right end, a run upstage from it, and fixtures on both runs.
        const QString front = t.plan.addTrussSection(0, 0, 3000, 0, "asd-sz290", QString(), QString(), 6000);
        QVariantMap c = t.plan.cornerSnap(3400, 300, "asd-sz290", 90, 2, 0, 300);
        const QString corner = t.plan.addTrussCorner(c.value("x1").toDouble(), c.value("y1").toDouble(), c.value("x2").toDouble(),
                                                     c.value("y2").toDouble(), "asd-sz290", c.value("corner").toDouble(), 2, 6000);
        const double node = c.value("x1").toDouble(), leg = TrussModel::find("asd-sz290")->corner(90, 2)->leg;
        const QString side = t.plan.addTrussSection(node, leg, node, leg + 3000, "asd-sz290", QString(), QString(), 6000);
        const QString f1 = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 1500, -120);
        const QString f2 = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", node - 120, 2000);
        QCOMPARE(t.plan.fixtures()[0].pipe, front);
        QCOMPARE(t.plan.fixtures()[1].pipe, side);
        for (const QString &u : {front, corner, side, f1, f2})
            t.plan.select(u, true, true);
        QVERIFY(t.plan.groupSelection());
        const QJsonObject before = t.plan.toJson();
        // Every point that matters, in 3D: the ends of the runs, the corner's legs, the fixtures.
        auto points = [&] {
            QList<QVector3D> out;
            for (const Pipe &p : t.plan.pipes())
                for (const QVector3D &e : p.isCorner() ? p.legEnds3d() << p.a3() : QList<QVector3D>{p.a3(), p.b3()})
                    out.append(e + QVector3D(0, 0, float(p.halfSection()))); // the middle of its section
            for (const Fixture &f : t.plan.fixtures())
                out.append(QVector3D(float(f.pos.x()), float(f.pos.y()), float(f.z)));
            return out;
        };
        const QList<QVector3D> was = points();
        // Turned a quarter in the side view: the run going upstage stands up, and nothing comes apart.
        t.plan.select(front);
        t.plan.rotateSelection(90, "side");
        const QList<QVector3D> now = points();
        QCOMPARE(now.size(), was.size());
        for (int i = 0; i < was.size(); ++i)
            for (int j = i + 1; j < was.size(); ++j)
                QVERIFY2(std::abs((was[i] - was[j]).length() - (now[i] - now[j]).length()) < 0.5f, qPrintable(QString("%1 %2").arg(i).arg(j)));
        const Pipe up = *std::find_if(t.plan.pipes().cbegin(), t.plan.pipes().cend(), [&](const Pipe &p) { return p.uuid == side; });
        QVERIFY(QLineF(up.a, up.b).length() < 1);
        QVERIFY(std::abs(std::abs(up.rise) - 3000) < 0.5);
        QCOMPARE(t.plan.fixtures()[1].pipe, side);
        // The fixtures turned with it: the one on the standing run now points along the stage.
        QVERIFY(std::abs(t.plan.fixtures()[1].orientation().rotatedVector({0, 0, -1}).z()) < 1e-3f);
        // Saved, through MVR too, it stays a frame.
        Plan again(&t.library);
        QVERIFY(again.fromJson(t.plan.toJson()));
        QCOMPARE(again.pipes().size(), 3);
        const QString mvr = t.dir.path() + "/frame.mvr";
        QVERIFY(t.plan.exportMvr(mvr));
        Plan back(&t.library);
        QVERIFY(back.importMvr(mvr));
        for (const Pipe &p : t.plan.pipes()) {
            const auto q = std::find_if(back.pipes().cbegin(), back.pipes().cend(), [&](const Pipe &r) { return r.uuid == p.uuid; });
            QVERIFY(q != back.pipes().cend());
            QVERIFY2((q->a3() - p.a3()).length() < 1 && (q->b3() - p.b3()).length() < 1,
                     qPrintable(QString("%1: %2 %3 %4 vs %5 %6 %7").arg(p.name).arg(q->a3().x()).arg(q->a3().y()).arg(q->a3().z())
                                    .arg(p.a3().x()).arg(p.a3().y()).arg(p.a3().z())));
            QVERIFY(std::abs(std::remainder(q->roll - p.roll, 360.0)) < 0.1);
        }
        // Turned back, it is where it was.
        t.plan.rotateSelection(-90, "side");
        const QList<QVector3D> back2 = points();
        for (int i = 0; i < was.size(); ++i)
            QVERIFY((back2[i] - was[i]).length() < 0.01f);
        for (const Pipe &p : t.plan.pipes()) {
            QVERIFY(std::abs(p.rise) < 0.01);
            QVERIFY(std::abs(std::remainder(p.roll, 360.0)) < 0.01);
        }
        Q_UNUSED(before);
    }

    void theSheetZoomsToAnArea() {
        Fixture_ t;
        t.plan.addPipe(-6000, 0, 6000, 0, 6000);
        t.plan.addPipe(-6000, 8000, 6000, 8000, 6000);
        const QRectF page(0, 0, 420, 297);
        int whole = 0, zoomed = 0;
        t.plan.sheetTransform(page, 1, &whole);
        QVERIFY(!t.plan.hasSheetArea());
        // A box round a corner of the rig: printed bigger, centred on it.
        t.plan.setSheetArea(-6500, -800, -2500, 1200);
        QVERIFY(t.plan.hasSheetArea());
        const QTransform tr = t.plan.sheetTransform(page, 1, &zoomed);
        QVERIFY2(zoomed < whole, qPrintable(QString("%1 vs %2").arg(zoomed).arg(whole)));
        QRectF drawing;
        t.plan.sheetTransform(page, 1, nullptr, &drawing);
        QVERIFY((tr.map(QPointF(-4500, 200)) - drawing.center()).manhattanLength() < 1);
        // Saved with the plan; undone; a box too small is the whole plan again.
        Plan copy(&t.library);
        QVERIFY(copy.fromJson(t.plan.toJson()));
        QVERIFY(copy.hasSheetArea());
        t.plan.undo();
        QVERIFY(!t.plan.hasSheetArea());
        t.plan.setSheetArea(-6500, -800, -2500, 1200);
        t.plan.setSheetArea(0, 0, 0, 0);
        QVERIFY(!t.plan.hasSheetArea());
    }

    void conventionalFixturesComeWithIt() {
        QTemporaryDir dir;
        Library library(dir.path() + "/library");
        library.addMissing(":/conventional");
        const QStringList files = QDir(library.folder()).entryList({"*.gdtf"});
        QCOMPARE(files.size(), 11);
        for (const QString &name : files) {
            if (!name.startsWith("Generic@"))
                continue; // the LED ones, below
            library.loadNow(library.folder() + "/" + name);
            const GdtfType *t = library.type(name);
            QVERIFY2(t, qPrintable(name));
            QCOMPARE(t->manufacturer, QString("Generic"));
            QCOMPARE(t->modes.size(), 1);
            QCOMPARE(t->modes.first().footprint, 1);
            QVERIFY(t->beamAngle > 5 && t->power >= 1000 && t->weight > 1);
            QVERIFY(!t->thumbnail.isEmpty());
            // Real 3D models, so the plan draws their shape: yoke, body and lens.
            QCOMPARE(t->silhouette.size(), 3);
            for (const GdtfPart &part : t->parts)
                QVERIFY(!part.gltfEntry.isEmpty());
            // Longer front to back than across, on the plan; a blinder the other way.
            if (name.contains("Blinder"))
                QVERIFY2(t->bounds().width() > t->bounds().height(), qPrintable(name));
            else
                QVERIFY2(t->bounds().height() > t->bounds().width(), qPrintable(name));
        }
        // A profile is longer than a PAR.
        const GdtfType *profile = library.type("Generic@Profile_714@Rig_Plan_1.gdtf");
        QVERIFY(profile->bounds().height() > library.type("Generic@PAR_64_CP62@Rig_Plan_1.gdtf")->bounds().height());
        // The plan draws it level, its whole length, though it hangs tipped 45 degrees:
        // its body and lens, 0.42 + 0.52 m tipped, are near a metre long from above.
        QVERIFY2(profile->bounds().height() > 0.85, qPrintable(QString::number(profile->bounds().height())));
        // Set straight about its pivot, on the knobs' axis: the body where the yoke
        // holds it, as from it, only not tipped.
        QVERIFY(profile->tiltJoint > 0);
        const QMatrix4x4 pivot = profile->joints[profile->tiltJoint].rest;
        const QVector3D held = pivot.map(QVector3D()) + (pivot.inverted() * profile->parts[1].world).map(QVector3D());
        QVERIFY((profile->parts[1].plan.map(QVector3D()) - held).length() < 1e-4f);
        QVERIFY(!qFuzzyCompare(profile->parts[2].world.mapVector(QVector3D(0, 1, 0)).z() + 1, 1.0f));
        QVERIFY(qFuzzyCompare(profile->parts[2].plan.mapVector(QVector3D(0, 1, 0)).z() + 1, 1.0f));
        // A level body's lens faces the front: no lens circle from above.
        QVERIFY(profile->emitters.isEmpty());
        // Its outline holds the yoke's and the body's real shapes: not just boxes.
        QVERIFY(profile->silhouette[1].elementCount() > 8);
        // A blinder: a beam out of each lamp, all on its one dimmer channel.
        QCOMPARE(library.type("Generic@Blinder_2-lite_DWE@Rig_Plan_1.gdtf")->beams.size(), 2);
        QCOMPARE(library.type("Generic@Blinder_4-lite_DWE@Rig_Plan_1.gdtf")->beams.size(), 4);
        // The Oxo ColorZoom 180 W: its three modes, RGBW with a zoom, on its bracket.
        library.loadNow(library.folder() + "/Oxo@ColorZoom_180_W@LXCAD_1.gdtf");
        const GdtfType *zoom = library.type("Oxo@ColorZoom_180_W@LXCAD_1.gdtf");
        QVERIFY(zoom);
        QCOMPARE(zoom->manufacturer, QString("Oxo"));
        QCOMPARE(zoom->modes.size(), 3);
        QCOMPARE(zoom->modes[0].footprint, 6);
        QCOMPARE(zoom->modes[1].footprint, 9);
        QCOMPARE(zoom->modes[2].footprint, 14);
        QCOMPARE(zoom->silhouette.size(), 3);
        QCOMPARE(zoom->beamAngle, 10.0);
        // Its legend gives the zoom's reach, not one angle; a PAR its one beam.
        QVERIFY(zoom->hasZoom());
        QCOMPARE(zoom->beamText(), QString("10") + QChar(0x2013) + "53");
        QVERIFY(!library.type("Generic@PAR_64_CP62@Rig_Plan_1.gdtf")->hasZoom());
        QVERIFY(!library.type("Generic@PAR_64_CP62@Rig_Plan_1.gdtf")->beamText().contains(QChar(0x2013)));
        // A zoom turned by hand: its reach from a virtual channel, which takes
        // no DMX address.
        for (const auto &[file, reach] : {std::pair{"Generic@Profile_614@Rig_Plan_1.gdtf", "16\u201335"},
                                          std::pair{"Generic@Profile_714@Rig_Plan_1.gdtf", "15\u201340"},
                                          std::pair{"Generic@PC_1_kW@Rig_Plan_1.gdtf", "8\u201360"},
                                          std::pair{"Generic@PC_2_kW@Rig_Plan_1.gdtf", "7\u201355"}}) {
            const GdtfType *hand = library.type(file);
            QVERIFY2(hand->hasZoom(), file);
            QCOMPARE(hand->beamText(), QString::fromUtf8(reach));
            QCOMPARE(hand->modes.size(), 1);
            QCOMPARE(hand->modes[0].footprint, 1);
            QCOMPARE(hand->modes[0].channels.size(), 1);
        }
        QVERIFY(!zoom->thumbnail.isEmpty());
        // The Cameo Flat Pro Flood IP65 Tri: its four modes, a wide RGB flood
        // on its bracket, tipped about the knobs 133 mm under the foot.
        const QString flood = "Cameo@Flat_Pro_Flood_IP65_Tri@LXCAD_1.gdtf";
        library.loadNow(library.folder() + "/" + flood);
        const GdtfType *wide = library.type(flood);
        QVERIFY(wide);
        QCOMPARE(wide->manufacturer, QString("Cameo"));
        QCOMPARE(wide->modes.size(), 4);
        for (const auto &[i, footprint] : {std::pair{0, 2}, std::pair{1, 3}, std::pair{2, 3}, std::pair{3, 6}})
            QCOMPARE(wide->modes[i].footprint, footprint);
        QCOMPARE(wide->beamAngle, 80.0);
        QCOMPARE(wide->fieldAngle, 130.5);
        QVERIFY(!wide->hasZoom());
        QCOMPARE(wide->power, 75.0);
        QCOMPARE(wide->connectors.size(), 4);
        QVERIFY(wide->tiltJoint > 0);
        QVERIFY((wide->joints[wide->tiltJoint].rest.map(QVector3D()) - QVector3D(0, 0, -0.157f)).length() < 1e-4f);
        // 202 mm over the knobs, on the plan.
        QVERIFY2(std::abs(wide->bounds().width() - 0.202) < 0.002, qPrintable(QString::number(wide->bounds().width())));
        QVERIFY(!wide->thumbnail.isEmpty());
        // One already there (changed, or taken from GDTF Share) is left as it is.
        QFile mine(library.folder() + "/Generic@PC_1_kW@Rig_Plan_1.gdtf");
        QVERIFY(mine.open(QIODevice::WriteOnly | QIODevice::Truncate));
        mine.write("mine");
        mine.close();
        library.addMissing(":/conventional");
        QVERIFY(mine.open(QIODevice::ReadOnly));
        QCOMPARE(mine.readAll(), QByteArray("mine"));
    }

    void aHandTiltsTheBodyOnItsYoke() {
        QTemporaryDir dir;
        Library library(dir.path() + "/library");
        library.addMissing(":/conventional");
        // Every fixture it comes with has no pan or tilt of its own: a body on a yoke.
        for (const QString &name : QDir(library.folder()).entryList({"*.gdtf"})) {
            library.loadNow(library.folder() + "/" + name);
            QVERIFY2(library.type(name)->tiltJoint > 0, qPrintable(name));
        }
        Plan plan(&library);
        const QString file = "Oxo@ColorZoom_180_W@LXCAD_1.gdtf";
        const GdtfType *t = library.type(file);
        const QString id = plan.addFixture(file, "6 CH", 0, 0);
        plan.select(id);
        plan.setSelected("tilt", 30);
        const Fixture &f = plan.fixtures().first();
        QCOMPARE(f.tilt, 30.0);
        const Plan::FixturePose pose = Plan::poseOf(f, t);
        // The yoke still hangs as it did untilted.
        Fixture untilted = f;
        untilted.tilt = 0;
        QVERIFY(qFuzzyCompare(pose.frame, untilted.orientation()));
        for (const GdtfPart &part : t->parts)
            if (part.joint != t->tiltJoint)
                QVERIFY(pose.of(part.joint).isIdentity());
        // The body turns about its pivot, on the knobs' axis 202 mm under the
        // pipe, where the bracket holds it...
        QCOMPARE(t->joints[t->tiltJoint].geometry, QString("Pivot"));
        const QVector3D pivot = t->joints[t->tiltJoint].rest.map(QVector3D());
        QVERIFY2((pivot - QVector3D(0, 0, -0.202f)).length() < 1e-4f, qPrintable(QString("%1 %2 %3").arg(pivot.x()).arg(pivot.y()).arg(pivot.z())));
        QVERIFY((pose.body.map(pivot) - pivot).length() < 1e-5f);
        // ...and its beam with it, 30 degrees.
        const GdtfBeam &beam = t->beams.first();
        QCOMPARE(beam.joint, t->tiltJoint);
        const QVector3D before = beam.world.mapVector(QVector3D(0, 0, -1)).normalized();
        const QVector3D after = (pose.of(beam.joint) * beam.world).mapVector(QVector3D(0, 0, -1)).normalized();
        QVERIFY(std::abs(qRadiansToDegrees(std::acos(double(QVector3D::dotProduct(before, after)))) - 30) < 0.01);
        // Turned on the pipe, the whole of it turns.
        const QQuaternion was = pose.frame;
        plan.setSelected("rotation", plan.fixtures().first().rotation + 90);
        QVERIFY(!qFuzzyCompare(Plan::poseOf(plan.fixtures().first(), t).frame, was));
    }

    // What a desk makes of a scene: each fixture's own turn, then its beam's in
    // the file it comes with, the axes of both in rows.
    void aDeskAimsAsThePlan() {
        QTemporaryDir dir;
        Library library(dir.path() + "/library");
        library.addMissing(":/conventional");
        const QVector3D down(0, 0, -1);
        const QStringList files = {"Oxo@ColorZoom_180_W@LXCAD_1.gdtf", "Cameo@Flat_Pro_Flood_IP65_Tri@LXCAD_1.gdtf",
                                   "Generic@Profile_714@Rig_Plan_1.gdtf"};
        // The files it comes with have their axes in rows; as made up to 6.0.2, in columns.
        const QString old = library.folder() + "/Old@ColorZoom@LXCAD_1.gdtf";
        {
            const QString now = library.folder() + "/" + files[0];
            QList<QPair<QString, QByteArray>> entries;
            for (const QString &name : Zip::list(now))
                entries.append({name, name == "description.xml" ? Gdtf::axesInRows(Zip::read(now, name)) : Zip::read(now, name)});
            QVERIFY(Zip::write(old, entries));
        }
        Plan plan(&library);
        for (const QString &file : files + QStringList{"Old@ColorZoom@LXCAD_1.gdtf"}) {
            library.loadNow(library.folder() + "/" + file);
            const GdtfType *t = library.type(file);
            QVERIFY2(t, qPrintable(file));
            QCOMPARE(t->axesInColumns, file.startsWith("Old"));
            // Hung untouched, it faces the audience, down.
            const QVector3D beam = t->beams.first().world.mapVector(down);
            QVERIFY(beam.y() < -0.5f && beam.z() < -0.5f);
            for (const bool standing : {false, true})
                for (const double tilt : {0.0, 25.0, 119.0}) {
                    const QString id = plan.addFixture(file, t->modes.first().name, 0, 0);
                    plan.select(id);
                    plan.setSelected("standing", standing);
                    plan.setSelected("rotation", 90);
                    plan.setSelected("tilt", tilt);
                    if (tilt == 25)
                        plan.setSelected("roll", 10);
                }
        }
        // Their shutters are open where they say so, in a scene from an old file too.
        const auto shutters = [](const QByteArray &xml) {
            QStringList found;
            QDomDocument d;
            if (d.setContent(xml)) {
                const QDomNodeList functions = d.elementsByTagName("ChannelFunction");
                for (int i = 0; i < functions.size(); ++i) {
                    const QDomElement e = functions.at(i).toElement();
                    if (e.attribute("Attribute") == "Shutter1")
                        found << e.attribute("Name").section(' ', 0, 0) + e.attribute("PhysicalFrom") + e.attribute("PhysicalTo");
                }
            }
            found.removeDuplicates();
            return found;
        };
        QCOMPARE(shutters(Zip::read(library.folder() + "/" + files[1], "description.xml")), QStringList{"No11"});
        QCOMPARE(shutters(Zip::read(library.folder() + "/" + files[0], "description.xml")), (QStringList{"Closed00", "Open11"}));
        QByteArray before = Zip::read(old, "description.xml");
        before.replace("PhysicalFrom=\"1\" PhysicalTo=\"1\"", "PhysicalFrom=\"0\" PhysicalTo=\"1\"");
        before.replace("PhysicalFrom=\"0\" PhysicalTo=\"0\"", "PhysicalFrom=\"0\" PhysicalTo=\"1\"");
        QCOMPARE(shutters(before), (QStringList{"Closed01", "Open01"}));
        QCOMPARE(shutters(Gdtf::shuttersOpen(before)), (QStringList{"Closed00", "Open11"}));
        const auto aim = [&](const Fixture &f) {
            const GdtfType *t = library.type(f.type);
            const Plan::FixturePose pose = Plan::poseOf(f, t);
            const GdtfBeam &b = t->beams.first();
            return pose.frame.rotatedVector((pose.of(b.joint) * b.world).mapVector(down));
        };
        const QString mvr = dir.path() + "/aims.mvr";
        QVERIFY(plan.exportMvr(mvr));
        // The scene's fixtures' axes, by uuid.
        QDomDocument scene;
        QVERIFY(scene.setContent(Zip::read(mvr, "GeneralSceneDescription.xml")));
        QHash<QString, QMatrix4x4> turns;
        const auto rows = [](const QString &text) {
            QList<float> v;
            static const QRegularExpression number("[-+0-9.eE]+");
            for (auto it = number.globalMatch(text); it.hasNext();)
                v.append(it.next().captured().toFloat());
            return v;
        };
        const QDomNodeList hung = scene.elementsByTagName("Fixture");
        for (int i = 0; i < hung.size(); ++i) {
            const QDomElement e = hung.at(i).toElement();
            const QList<float> v = rows(e.firstChildElement("Matrix").text());
            turns.insert(e.attribute("uuid"), QMatrix4x4(v[0], v[3], v[6], 0, v[1], v[4], v[7], 0, v[2], v[5], v[8], 0, 0, 0, 0, 1));
        }
        QCOMPARE(turns.size(), 24);
        for (const Fixture &f : plan.fixtures()) {
            // The beam in the .gdtf the scene embeds, down its geometries.
            const QString inside = dir.path() + "/inside.gdtf";
            QFile out(inside);
            QVERIFY(out.open(QIODevice::WriteOnly | QIODevice::Truncate));
            out.write(Zip::read(mvr, f.type));
            out.close();
            QDomDocument d;
            QVERIFY(d.setContent(Zip::read(inside, "description.xml")));
            QMatrix4x4 world;
            for (QDomElement g = d.elementsByTagName("Beam").at(0).toElement(); g.hasAttribute("Position"); g = g.parentNode().toElement()) {
                const QList<float> v = rows(g.attribute("Position"));
                world = QMatrix4x4(v[0], v[4], v[8], 0, v[1], v[5], v[9], 0, v[2], v[6], v[10], 0, 0, 0, 0, 1) * world;
            }
            const QVector3D desk = turns.value(f.uuid).mapVector(world.mapVector(down));
            QVERIFY2((desk - aim(f)).length() < 1e-3f, qPrintable(QString("%1 %2 %3").arg(f.type).arg(f.standing).arg(f.tilt)));
        }
        // And read back, they aim the same.
        Plan back(&library);
        QVERIFY(back.importMvr(mvr));
        for (const Fixture &f : back.fixtures()) {
            const auto was = std::find_if(plan.fixtures().cbegin(), plan.fixtures().cend(), [&](const Fixture &o) { return o.uuid == f.uuid; });
            QVERIFY(was != plan.fixtures().cend());
            QVERIFY2((aim(f) - aim(*was)).length() < 1e-3f, qPrintable(QString("%1 %2 %3").arg(f.type).arg(f.standing).arg(f.tilt)));
        }
    }

    void theStageMiddleCanBeTheZero() {
        Fixture_ t;
        const QString deck = t.plan.addShape("box", -5000, 4000, 5000, 10000);
        const QString hung = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 1000, 1500);
        t.plan.addPipe(-3000, 1500, 3000, 1500, 6000);
        t.plan.select(deck);
        const QVariantMap info = t.plan.selectionInfo();
        t.plan.setOrigin(info.value("x").toDouble(), info.value("y").toDouble());
        // The deck's middle is 0 now; everything moved with it, heights kept.
        t.plan.select(deck);
        QCOMPARE(t.plan.selectionInfo().value("x").toInt(), 0);
        QCOMPARE(t.plan.selectionInfo().value("y").toInt(), 0);
        const Fixture &f = *std::find_if(t.plan.fixtures().begin(), t.plan.fixtures().end(), [&](const Fixture &x) { return x.uuid == hung; });
        QCOMPARE(f.pos, QPointF(1000, -5500));
        QCOMPARE(t.plan.pipes().first().a, QPointF(-3000, -5500));
        t.plan.undo();
        QCOMPARE(t.plan.pipes().first().a, QPointF(-3000, 1500));
    }

    void numbersAndPatchesFollowTheClicks() {
        Fixture_ t;
        const QString a = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 0, 0);
        const QString b = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 1000, 0);
        const QString c = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 2000, 0);
        auto find = [&](const QString &u) {
            return *std::find_if(t.plan.fixtures().begin(), t.plan.fixtures().end(), [&](const Fixture &f) { return f.uuid == u; });
        };
        // Clicked c, then a, then b: numbered and patched in that order.
        t.plan.select(c);
        t.plan.select(a, true);
        t.plan.select(b, true);
        t.plan.autoNumber(101);
        QCOMPARE(find(c).fixtureId, 101);
        QCOMPARE(find(a).fixtureId, 102);
        QCOMPARE(find(b).fixtureId, 103);
        t.plan.autoNumber(1); // ids now 1 c, 2 a, 3 b; patch b first by clicking it first
        t.plan.select(b);
        t.plan.select(c, true);
        t.plan.select(a, true);
        t.plan.autoPatch(1, 1);
        QVERIFY(find(b).address < find(c).address);
        QVERIFY(find(c).address < find(a).address);
        // Picked with a band: left to right, as before.
        t.plan.selectIn(-500, -500, 2500, 500);
        t.plan.autoNumber(1);
        QCOMPARE(find(a).fixtureId, 1);
        QCOMPARE(find(b).fixtureId, 2);
        QCOMPARE(find(c).fixtureId, 3);
    }

    void theLegendKeepsItsOrderAndTapesPickOnTheirTicks() {
        Fixture_ t;
        t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 0, 0);
        const QString red = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 1000, 0);
        t.plan.select(red);
        t.plan.setSelected("color", "#ff0000");
        const QStringList before = t.plan.legendKeys();
        QCOMPARE(before.size(), 2);
        // The second one up: first now, saved with the plan, undone.
        t.plan.moveLegendEntry(before[1], -1);
        QCOMPARE(t.plan.legendKeys(), (QStringList{before[1], before[0]}));
        t.plan.moveLegendEntry(before[1], -1); // already first: nothing
        QCOMPARE(t.plan.legendKeys().first(), before[1]);
        Plan copy(&t.library);
        QVERIFY(copy.fromJson(t.plan.toJson()));
        QCOMPARE(copy.legendKeys(), (QStringList{before[1], before[0]}));
        t.plan.undo();
        QCOMPARE(t.plan.legendKeys(), before);
        // A tape is picked on its line, and on the ticks and numbers upstage of it, not downstage.
        const QString tape = t.plan.addTape(-4000, 3000, 4000, 3000);
        QCOMPARE(t.plan.itemAt(0, 3005, 20), tape);
        QCOMPARE(t.plan.itemAt(500, 3060, 20), tape);
        QVERIFY(t.plan.itemAt(500, 2900, 20) != tape);
    }

    void elevationsShowAndPick() {
        Fixture_ t;
        const QString pipe = t.plan.addPipe(-3000, 0, 3000, 0, 6000);
        const QString hung = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 1000, 0);
        const QString floor = t.plan.addFixture("Acme@Probe@1.gdtf", "Basic", -2000, -3000);
        const QString box = t.plan.addShape("box", -4000, 1000, -2000, 2000);
        // From the front: the pipe across at 6 m, the fixture under it, its beam down; the floor one's up.
        QCOMPARE(t.plan.itemInView("front", 1000, t.plan.fixtures()[0].z - 100, 20), hung);
        QCOMPARE(t.plan.itemInView("front", -1000, 6000, 20), pipe);
        QCOMPARE(t.plan.itemInView("front", -2000, 50, 20), floor);
        QCOMPARE(t.plan.itemInView("front", -3000, 500, 20), box);
        QVERIFY(t.plan.itemInView("front", 0, 3000, 20).isEmpty());
        for (const ElevationItem &item : t.plan.elevation("front")) {
            if (item.uuid == hung)
                QVERIFY(item.beam.p2().y() < item.beam.p1().y());
            if (item.uuid == floor)
                QVERIFY(item.beam.p2().y() > item.beam.p1().y());
        }
        // From the side, the pipe is its section; the box spans its depth.
        QCOMPARE(t.plan.itemInView("side", 0, 6000, 20), pipe);
        QCOMPARE(t.plan.itemInView("side", 1500, 500, 20), box);
        // A Fixture ID's bubble, drawn just above the fixture, picks it too.
        t.plan.select(floor);
        t.plan.setSelected("fixtureId", 7);
        QRectF floorBounds;
        for (const ElevationItem &item : t.plan.elevation("front"))
            if (item.uuid == floor)
                floorBounds = item.bounds();
        QCOMPARE(t.plan.itemInView("front", floorBounds.center().x(), floorBounds.bottom() + 25, 20), floor);
        // A triangle truss seen end on, from the side, is a triangle, not its square box.
        t.plan.select(pipe);
        t.plan.setSelected("truss", "asd-sd250");
        const Pipe &tri = *std::find_if(t.plan.pipes().begin(), t.plan.pipes().end(), [&](const Pipe &p) { return p.uuid == pipe; });
        const QList<QPolygonF> section = Plan::pipeOutline(tri, "side");
        QVERIFY(!section.isEmpty());
        double area = 0;
        for (int i = 0; i < section[0].size(); ++i) {
            const QPointF a = section[0][i], b = section[0][(i + 1) % section[0].size()];
            area += a.x() * b.y() - b.x() * a.y();
        }
        QVERIFY2(std::abs(area) / 2 < 0.75 * 250 * 217, qPrintable(QString::number(std::abs(area) / 2)));
        // A band in the front view takes what is inside it.
        t.plan.selectInView("front", -3500, -100, 3500, 300);
        QCOMPARE(t.plan.selection(), QStringList{floor});
        QVERIFY(t.plan.extentInView("side").contains(QPointF(0, 6000)));

        // It draws.
        QImage img(600, 400, QImage::Format_ARGB32_Premultiplied);
        QPainter painter(&img);
        PlanStyle style;
        PlanRenderer::paintElevation(painter, t.plan, PlanRenderer::transform(QRectF(0, 0, 600, 400), QPointF(0, 3000), 50),
                                     QRectF(0, 0, 600, 400), style, "side");
    }

    void groupsArePickedAndMovedTogether() {
        Fixture_ f;
        const QString pipe = f.plan.addPipe(-3000, 0, 3000, 0, 6000);
        const QString a = f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", -5000, 3000);
        const QString b = f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", -4000, 3000);
        const QString box = f.plan.addShape("box", -6000, 2000, -3000, 4000);
        f.plan.select(a);
        f.plan.select(b, true);
        f.plan.select(box, true);
        QVERIFY(f.plan.selectionInfo().value("canGroup").toBool());
        QVERIFY(f.plan.groupSelection());
        QVERIFY(f.plan.selectionInfo().value("grouped").toBool());
        // One click picks it all; Alt picks one; a band touching one takes the lot.
        f.plan.clearSelection();
        f.plan.select(b);
        QCOMPARE(f.plan.selection().size(), 3);
        f.plan.select(b, false, true);
        QCOMPARE(f.plan.selection(), QStringList{b});
        f.plan.selectIn(-4200, 2800, -3800, 3200);
        QCOMPARE(f.plan.selection().size(), 3);
        f.plan.select(pipe);
        QCOMPARE(f.plan.selection(), QStringList{pipe});
        // Moved together.
        f.plan.select(a);
        f.plan.beginMove();
        f.plan.moveSelectionBy(1000, 0);
        f.plan.endMove();
        QCOMPARE(f.plan.fixtures()[1].pos, QPointF(-3000, 3000));
        // A duplicate is a group of its own; saved and read back.
        f.plan.duplicateSelection();
        QCOMPARE(f.plan.selection().size(), 3);
        const QString copyGroup = f.plan.groupId(f.plan.selection().first());
        QVERIFY(!copyGroup.isEmpty() && copyGroup != f.plan.groupId(a));
        Plan again(&f.library);
        QVERIFY(again.fromJson(f.plan.toJson()));
        again.select(a);
        QCOMPARE(again.selection().size(), 3);
        // Taken apart, a click picks one again.
        f.plan.select(a);
        QVERIFY(f.plan.ungroupSelection());
        f.plan.select(a);
        QCOMPARE(f.plan.selection(), QStringList{a});
        QVERIFY(!f.plan.ungroupSelection());
    }

    void theSheetHasItsOwnLabelsAndAReport() {
        Fixture_ f;
        f.plan.addPipe(-3000, 0, 3000, 0, 6000);
        const QString second = f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 1000, 0);
        f.plan.select(second);
        f.plan.setSelected("fixtureId", 9);
        const QString uuid = f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", -1000, 0);
        f.plan.select(uuid);
        f.plan.setSelected("fixtureId", 3);
        // Moved on the sheet, the label stays put on the plan; saved; put back.
        f.plan.beginLabelMove(uuid, "id", true);
        f.plan.moveLabelBy(6, -4); // paper mm
        f.plan.endLabelMove();
        const auto find = [&](const Plan &plan) {
            for (const Fixture &x : plan.fixtures())
                if (x.uuid == uuid) return x;
            return Fixture();
        };
        QCOMPARE(find(f.plan).sheetIdOffset, QPointF(6, -4));
        QVERIFY(find(f.plan).idOffset.isNull());
        Plan copy(&f.library);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QCOMPARE(find(copy).sheetIdOffset, QPointF(6, -4));
        // An older file's, in the plan's mm at the sheet's scale then, read as the paper's.
        QJsonObject old = f.plan.toJson();
        old.remove("sheetLabelUnits");
        int scale = 0;
        f.plan.sheetTransform(QRectF(0, 0, 400, 277), 1, &scale);
        QVERIFY(copy.fromJson(old));
        QCOMPARE(find(copy).sheetIdOffset, QPointF(6, -4) / scale);
        // The sheet draws it there, the plan view where it was.
        QImage scratch(1, 1, QImage::Format_ARGB32_Premultiplied);
        QPainter painter(&scratch);
        const QTransform t = PlanRenderer::transform(QRectF(0, 0, 800, 600), QPointF(), 60);
        QList<PlanRenderer::LabelBox> onSheet, onPlan;
        PlanStyle sheet = PlanRenderer::sheetStyle(3);
        sheet.labelPx = 12;
        PlanStyle plain;
        PlanRenderer::paint(painter, f.plan, t, QRectF(0, 0, 800, 600), sheet, &onSheet);
        PlanRenderer::paint(painter, f.plan, t, QRectF(0, 0, 800, 600), plain, &onPlan);
        auto idBox = [&](const QList<PlanRenderer::LabelBox> &all) {
            for (const auto &l : all)
                if (l.uuid == uuid && l.part == "id") return l.rect;
            return QRectF();
        };
        // 6 mm right and 4 mm down the paper, at 3 pixels a millimetre, whatever the plan's scale.
        QCOMPARE(idBox(onSheet).center() - idBox(onPlan).center(), QPointF(18, 12));
        f.plan.select(uuid);
        f.plan.resetLabels();
        QVERIFY(find(f.plan).sheetIdOffset.isNull());
        // A label's text made bigger on the sheet, saved, back to its size; the plan view's stays.
        f.plan.scaleLabel(uuid, "patch", 1.25);
        f.plan.scaleLabel(uuid, "patch", 1.25);
        QVERIFY(qFuzzyCompare(find(f.plan).sheetPatchSize, 1.5625));
        QVERIFY(qFuzzyCompare(find(f.plan).sheetIdSize, 1.0));
        Plan sized(&f.library);
        QVERIFY(sized.fromJson(f.plan.toJson()));
        QVERIFY(qFuzzyCompare(find(sized).sheetPatchSize, 1.5625));
        f.plan.scaleLabel(uuid, "patch", 0);
        QVERIFY(qFuzzyCompare(find(f.plan).sheetPatchSize, 1.0));
        // The report: one page, in Fixture ID order.
        QCOMPARE(f.plan.reportPageCount(), 1);
        QCOMPARE(f.plan.reportFixtures().size(), 2);
        QCOMPARE(f.plan.reportFixtures().first()->fixtureId, 3);
        QCOMPARE(Plan::typeLabel("Robe_Lighting@Robin_600@v2.gdtf"), QString("Robe Lighting Robin 600"));
        QImage page(800, 560, QImage::Format_RGB32);
        page.fill(Qt::white);
        QPainter report(&page);
        f.plan.paintReport(report, QRectF(0, 0, 800, 560), 800 / 277.0, 0);
    }

    void theReportKeepsEachTypeTogether() {
        Fixture_ f;
        for (const char *name : {"Acme@Other@1.gdtf", "Acme@Third@1.gdtf"})
            f.library.loadNow(writeGdtf(f.library.folder(), name));
        // Probe 1 and 12, Third 2 to 10, Other 11 and 13.
        const auto add = [&](const QString &type, int id) {
            f.plan.select(f.plan.addFixture(type, "Basic", id * 500, 0));
            f.plan.setSelected("fixtureId", id);
        };
        for (int id = 1; id <= 13; ++id)
            add(id == 1 || id == 12 ? "Acme@Probe@1.gdtf" : id <= 10 ? "Acme@Third@1.gdtf" : "Acme@Other@1.gdtf", id);
        QList<int> ids;
        for (const Fixture *x : f.plan.reportFixtures())
            ids.append(x->fixtureId);
        QCOMPARE(ids, QList<int>({1, 12, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 13}));
        const auto lines = [](int n) { return 24 + 8 + 5.2 * n + 0.1; }; // a page with room for n lines
        // Plenty of room: one page, a blank line between types.
        QCOMPARE(f.plan.reportLayout(lines(30)),
                 QList<QList<int>>({{0, 1, -1, 2, 3, 4, 5, 6, 7, 8, 9, 10, -1, 11, 12}}));
        // Eight: Third, longer than a page, begun after Probe and run on; Other after it.
        QCOMPARE(f.plan.reportLayout(lines(8)),
                 QList<QList<int>>({{0, 1, -1, 2, 3, 4, 5, 6}, {7, 8, 9, 10, -1, 11, 12}}));
        // Five: too little room left for Third, nor for Other, after the others.
        QCOMPARE(f.plan.reportLayout(lines(5)),
                 QList<QList<int>>({{0, 1}, {2, 3, 4, 5, 6}, {7, 8, 9, 10}, {11, 12}}));
        QCOMPARE(f.plan.reportPageCount(), 1);
        // Columns moved: before the one at a slot, or last.
        QCOMPARE(f.plan.reportColumns(), QStringList({"id", "type", "mode", "channels", "patch", "x", "y", "z"}));
        f.plan.moveReportColumn("patch", 1);
        QCOMPARE(f.plan.reportColumns(), QStringList({"id", "patch", "type", "mode", "channels", "x", "y", "z"}));
        f.plan.moveReportColumn("id", 8);
        QCOMPARE(f.plan.reportColumns(), QStringList({"patch", "type", "mode", "channels", "x", "y", "z", "id"}));
        // One put back goes after the one before it among all of them (type after id, wherever id is).
        f.plan.setReportColumn("type", false);
        f.plan.setReportColumn("layer", true);
        f.plan.setReportColumn("type", true);
        QCOMPARE(f.plan.reportColumns(), QStringList({"patch", "mode", "channels", "x", "y", "z", "layer", "id", "type"}));
        Plan copy(&f.library);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QCOMPARE(copy.reportColumns(), f.plan.reportColumns());
        f.plan.undo();
        f.plan.undo();
        f.plan.undo();
        f.plan.undo();
        QCOMPARE(f.plan.reportColumns(), QStringList({"id", "patch", "type", "mode", "channels", "x", "y", "z"}));
    }

    void structuresAreOnePositionAndWeighed() {
        Fixture_ f;
        // Two runs of truss meeting at an end, one apart; two plain pipes grouped; a stand.
        const QString a = f.plan.addTrussSection(0, 0, 3000, 0, "asd-sz290", {}, {}, 7000);
        const QString b = f.plan.addTrussSection(3000, 0, 3000, 3000, "asd-sz290", {}, {}, 7000);
        const QString c = f.plan.addTrussSection(10000, 0, 13000, 0, "asd-sz290", {}, {}, 6000);
        const QString p1 = f.plan.addPipe(0, 8000, 4000, 8000, 5000);
        const QString p2 = f.plan.addPipe(5000, 8000, 9000, 8000, 5000);
        f.plan.select(p1);
        f.plan.select(p2, true);
        QVERIFY(f.plan.groupSelection());
        const QString stand = f.plan.addStand(0, -5000);
        const auto byUuid = [&](const QString &uuid) { return *f.plan.pipe(uuid); };
        QCOMPARE(f.plan.positionName(byUuid(b)), byUuid(a).name);
        QVERIFY(f.plan.positionName(byUuid(c)) != byUuid(a).name);
        QCOMPARE(f.plan.positionName(byUuid(p2)), byUuid(p1).name);
        QCOMPARE(f.plan.structureOf(b).size(), 2);
        // Renamed from any piece, the structure is.
        f.plan.select(b);
        f.plan.setSelected("name", "US");
        QCOMPARE(f.plan.positionName(byUuid(a)), QString("US"));
        QCOMPARE(f.plan.selectionInfo().value("structureSize").toInt(), 2);
        // A piece named on its own, from the structure's name; the rest keeps it.
        f.plan.setSelected("ownName", true);
        QCOMPARE(f.plan.positionName(byUuid(b)), QString("US"));
        f.plan.setSelected("name", "SR");
        QCOMPARE(f.plan.positionName(byUuid(b)), QString("SR"));
        QCOMPARE(f.plan.positionName(byUuid(a)), QString("US"));
        QCOMPARE(f.plan.selectionInfo().value("structureName").toString(), QString("US"));
        // The first run named on its own too: the other keeps the name.
        f.plan.setSelected("ownName", false);
        f.plan.select(a);
        f.plan.setSelected("ownName", true);
        f.plan.setSelected("name", "DS");
        QCOMPARE(f.plan.positionName(byUuid(b)), QString("US"));
        f.plan.setSelected("ownName", false);
        f.plan.setSelected("name", "US");
        // Saved and read back.
        f.plan.select(b);
        f.plan.setSelected("ownName", true);
        f.plan.setSelected("name", "SR");
        Plan copy(&f.library);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QCOMPARE(copy.positionName(*copy.pipe(b)), QString("SR"));
        QCOMPARE(copy.positionName(*copy.pipe(a)), QString("US"));

        // A group of pipes picked whole: one position, renamed from all of them,
        // the fixtures picked with them keeping their names.
        {
            Fixture_ g;
            QStringList group;
            for (int i = 0; i < 14; ++i)
                group.append(g.plan.addPipe(i * 1000, 20000, i * 1000 + 800, 20000, 5000));
            const QString hung = g.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 400, 20000);
            g.plan.select(group.first());
            for (const QString &uuid : group.mid(1))
                g.plan.select(uuid, true);
            QVERIFY(g.plan.groupSelection());
            QCOMPARE(g.plan.selectionInfo().value("pipes").toInt(), 14);
            QVERIFY(g.plan.selectionInfo().contains("position"));
            g.plan.setSelected("position", "Ladders");
            for (const QString &uuid : group)
                QCOMPARE(g.plan.positionName(*g.plan.pipe(uuid)), QString("Ladders"));
            QCOMPARE(g.plan.selectionInfo().value("position").toString(), QString("Ladders"));
            g.plan.select(hung, true);
            QCOMPARE(g.plan.selectionInfo().value("kind").toString(), QString("mixed"));
            const QString fixtureName = g.plan.fixtures().first().name;
            g.plan.setSelected("position", "Side ladders");
            QCOMPARE(g.plan.positionName(*g.plan.pipe(group.last())), QString("Side ladders"));
            QCOMPARE(g.plan.fixtures().first().name, fixtureName);
            // Pipes of two positions: no one name to give them.
            const QString apart = g.plan.addPipe(0, 30000, 4000, 30000, 5000);
            g.plan.select(apart);
            g.plan.select(group.first(), true);
            QVERIFY(!g.plan.selectionInfo().contains("position"));
        }

        // Fixtures on US, one on the stand, one on the floor.
        f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 1000, 0);
        f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 2000, 0);
        QCOMPARE(f.plan.fixtures().last().pipe, a);
        f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 0, -5000);
        QCOMPARE(f.plan.fixtures().last().pipe, stand);
        f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", -20000, -20000);
        QVERIFY(f.plan.fixtures().last().pipe.isEmpty());
        const QList<Plan::Position> all = f.plan.positions();
        QStringList names;
        for (const Plan::Position &p : all)
            names.append(p.name);
        QCOMPARE(names, QStringList({byUuid(c).name, byUuid(p1).name, "SR", "US", "Floor"}));
        const Plan::Position us = all[3];
        QCOMPARE(us.trim, QString("+7.00 m"));
        QVERIFY2(us.reach.contains(QLocale().toString(7.0, 'f', 2)), qPrintable(us.reach));
        QCOMPARE(us.fixtures.size(), 1);
        QCOMPARE(us.fixtures.first().count, 2);
        QCOMPARE(us.fixtureWeight, 25.0);
        QVERIFY(us.structureWeight > 0);
        QVERIFY(!us.unknown);
        // Plain pipes have no weight to give.
        QVERIFY(all[1].unknown);
        QCOMPARE(all[1].structure.first().count, 2);
        const Plan::Position floor = all.last();
        QVERIFY(floor.floor && floor.trim.isEmpty());
        QCOMPARE(floor.fixtures.first().count, 2);
        QVERIFY(floor.structureWeight > 0); // the stand's base
        // The report: a block a position and the totals; drawn.
        const QList<QList<Plan::PositionLine>> blocks = f.plan.positionBlocks();
        QCOMPARE(blocks.size(), 6);
        QCOMPARE(blocks[3].first().kind, Plan::PositionLine::Heading);
        QVERIFY(blocks[3].first().texts.first().startsWith("US"));
        QCOMPARE(blocks.last().size(), 2);
        QCOMPARE(f.plan.positionReportPageCount(), 1);
        QVERIFY(f.plan.sheetPageList().contains("positions"));
        QImage page(800, 560, QImage::Format_RGB32);
        page.fill(Qt::white);
        QPainter painter(&page);
        f.plan.paintPositionReport(painter, QRectF(0, 0, 800, 560), 800 / 277.0, 0);
    }

    void theSheetHasSeveralViewsIn3d() {
        Fixture_ f;
        f.plan.addPipe(-3000, 0, 3000, 0, 6000);
        f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 0, 0);
        QCOMPARE(f.plan.sketchViewCount(), 1);
        // The drawn 3D page, as older plans have it.
        f.plan.setSheetPage("3d", true);
        QCOMPARE(f.plan.sheetPageList().count("3d"), 1);
        // A second from the side, a third from the house: a page each.
        QCOMPARE(f.plan.addSketchView(QVector3D(20000, 0, 3000), QVector3D(-1, 0, 0)), 1);
        QCOMPARE(f.plan.addSketchView({}, {}), 2);
        QCOMPARE(f.plan.sheetPageList().count("3d"), 3);
        QVERIFY(f.plan.hasSketchCamera(1) && !f.plan.hasSketchCamera(2) && !f.plan.hasSketchCamera(0));
        QCOMPARE(f.plan.sketchCamera(1).value("eye").value<QVector3D>(), QVector3D(20000, 0, 3000));
        // Each moved on its own.
        f.plan.moveSketchCamera(QVector3D(0, -20000, 3000), QVector3D(0, 1, 0), 2);
        QCOMPARE(f.plan.sketchCamera(1).value("eye").value<QVector3D>(), QVector3D(20000, 0, 3000));
        QCOMPARE(f.plan.sketchCamera(2).value("eye").value<QVector3D>(), QVector3D(0, -20000, 3000));
        // Saved and read back; an older file has the one.
        Plan copy(&f.library);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QCOMPARE(copy.sketchViewCount(), 3);
        QCOMPARE(copy.sketchCamera(1).value("look").value<QVector3D>(), QVector3D(-1, 0, 0));
        QVERIFY(!copy.hasSketchCamera(0));
        QJsonObject old = f.plan.toJson();
        old.remove("sketchViews");
        QVERIFY(copy.fromJson(old));
        QCOMPARE(copy.sketchViewCount(), 1);
        // The origin moved, they move with the rig.
        f.plan.setOrigin(1000, 0);
        QCOMPARE(f.plan.sketchCamera(1).value("eye").value<QVector3D>(), QVector3D(19000, 0, 3000));
        // Taken away, the first one stays; undone, it is back.
        f.plan.removeSketchView(1);
        QCOMPARE(f.plan.sketchViewCount(), 2);
        QCOMPARE(f.plan.sketchCamera(1).value("eye").value<QVector3D>(), QVector3D(-1000, -20000, 3000));
        f.plan.removeSketchView(1);
        f.plan.removeSketchView(0);
        QCOMPARE(f.plan.sketchViewCount(), 1);
        f.plan.undo();
        QCOMPARE(f.plan.sketchViewCount(), 2);
        // The PDF has a page for each.
        QTemporaryDir dir;
        QVERIFY(f.plan.exportPdf(dir.path() + "/views.pdf"));
        QFile pdf(dir.path() + "/views.pdf");
        QVERIFY(pdf.open(QIODevice::ReadOnly));
        QCOMPARE(int(pdf.readAll().count("/Type /Page\n")), int(f.plan.sheetPageList().size()));
        QCOMPARE(f.plan.sheetPageList().count("3d"), 2);
    }

    void anythingTakesAColorOfItsOwn() {
        Fixture_ f;
        const QString pipe = f.plan.addPipe(-3000, 0, 3000, 0, 6000);
        const QString box = f.plan.addShape("box", -2000, -1000, 2000, 1000);
        QVERIFY(!pipe.isEmpty() && !box.isEmpty());
        // Picked together: one color for both, over their layer's.
        f.plan.select(pipe);
        f.plan.select(box, true);
        f.plan.setSelected("color", "#FF8800");
        QCOMPARE(f.plan.colorOf(f.plan.pipes().first()), QString("#ff8800"));
        QCOMPARE(f.plan.colorOf(f.plan.tapes().first()), QString("#ff8800"));
        QCOMPARE(f.plan.selectionInfo().value("color").toString(), QString("#ff8800"));
        // In the 3D view, the box wears it.
        QCOMPARE(f.plan.boxes(f.plan.revision()).first().toMap().value("ownColor").toString(), QString("#ff8800"));
        // Kept through a save.
        Plan copy(&f.library);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QCOMPARE(copy.pipes().first().color, QString("#ff8800"));
        QCOMPARE(copy.tapes().first().color, QString("#ff8800"));
        // Taken off the box alone: its layer's again; the two differ now.
        f.plan.select(box);
        f.plan.setSelected("color", "");
        QVERIFY(f.plan.tapes().first().color.isEmpty());
        f.plan.select(pipe);
        f.plan.select(box, true);
        QVERIFY(!f.plan.selectionInfo().value("color").isValid());
        f.plan.undo();
        QCOMPARE(f.plan.tapes().first().color, QString("#ff8800"));
    }

    void shotsOfThe3dViewArePages() {
        Fixture_ f;
        f.plan.addPipe(-3000, 0, 3000, 0, 6000);
        f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 0, 0);
        // A sketch and a lit view, taken from the 3D view: a page each, before the reports.
        QImage sketch(420, 297, QImage::Format_RGB32);
        sketch.fill(QColor("#f4f1ea"));
        QImage lit(420, 297, QImage::Format_RGB32);
        lit.fill(QColor("#2b2d33"));
        QCOMPARE(f.plan.addShot(sketch, "sketch", 3, QVector3D(0, -20000, 3000), QVector3D(0, 1, 0)), 0);
        QCOMPARE(f.plan.addShot(lit, "normal", 1), 1);
        QCOMPARE(f.plan.sheetPageList(), QStringList({"top", "shot", "shot", "report", "positions"}));
        QCOMPARE(f.plan.shotStyle(0), QString("sketch"));
        QCOMPARE(f.plan.shotImage(1).size(), QSize(420, 297));
        // On its page, filling it, under the title.
        QImage page(840, 594, QImage::Format_RGB32);
        page.fill(Qt::white);
        {
            QPainter painter(&page);
            f.plan.paintSheetPage(painter, QRectF(0, 0, 840, 594), 2, "shot", 1);
        }
        QVERIFY(qGray(page.pixel(100, 100)) < 80);
        // The undo steps carry no picture; the file does, and gives it back.
        QVERIFY(!f.plan.toJson().contains("shotImages"));
        QCOMPARE(f.plan.toFile().value("shotImages").toObject().size(), 2);
        Plan copy(&f.library);
        QVERIFY(copy.fromJson(f.plan.toFile()));
        QCOMPARE(copy.shotCount(), 2);
        QCOMPARE(copy.sheetPageList(), f.plan.sheetPageList());
        QCOMPARE(copy.shotImage(0).pixel(10, 10), QColor("#f4f1ea").rgb());
        // Moved and taken out with their pages; undone, back with the picture.
        f.plan.moveSheetPage(2, 1);
        QCOMPARE(f.plan.shotStyle(0), QString("normal"));
        f.plan.removeSheetPage(1);
        QCOMPARE(f.plan.shotCount(), 1);
        QCOMPARE(f.plan.shotStyle(0), QString("sketch"));
        f.plan.undo();
        QCOMPARE(f.plan.shotCount(), 2);
        QVERIFY(!f.plan.shotImage(0).isNull());
        // The PDF has their pages.
        QTemporaryDir dir;
        QVERIFY(f.plan.exportPdf(dir.path() + "/shots.pdf"));
        QFile pdf(dir.path() + "/shots.pdf");
        QVERIFY(pdf.open(QIODevice::ReadOnly));
        QCOMPARE(int(pdf.readAll().count("/Type /Page\n")), int(f.plan.sheetPageList().size()));
    }

    void thePatchIsTypedInTheList() {
        const auto read = [](const QString &t, int u = 1) {
            const QVariantMap m = Plan::readPatch(t, u);
            return m.isEmpty() ? QString("bad") : QString("%1.%2").arg(m.value("universe").toInt()).arg(m.value("address").toInt());
        };
        QCOMPARE(read("2.101"), QString("2.101"));
        QCOMPARE(read("2/7"), QString("2.7"));
        QCOMPARE(read(" 3 : 12 "), QString("3.12"));
        QCOMPARE(read("101", 4), QString("4.101"));
        QCOMPARE(read("1025"), QString("3.1"));
        QCOMPARE(read("512"), QString("1.512"));
        QCOMPARE(read(""), QString("1.0"));
        QCOMPARE(read("-", 5), QString("5.0"));
        QCOMPARE(read("1.513"), QString("bad"));
        QCOMPARE(read("abc"), QString("bad"));
        QCOMPARE(read("0.1"), QString("bad"));

        Fixture_ f;
        const QString uuid = f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 0, 0);
        QVERIFY(f.plan.setFixtureValue(uuid, "patch", "2.101"));
        QCOMPARE(f.plan.fixtures().first().universe, 2);
        QCOMPARE(f.plan.fixtures().first().address, 101);
        QVERIFY(!f.plan.setFixtureValue(uuid, "patch", "nope"));
        QCOMPARE(f.plan.fixtures().first().address, 101);
        QVERIFY(f.plan.setFixtureValue(uuid, "patch", "7"));
        QCOMPARE(f.plan.fixtures().first().universe, 2);
        QCOMPARE(f.plan.fixtures().first().address, 7);
        QVERIFY(f.plan.setFixtureValue(uuid, "fixtureId", "301"));
        QVERIFY(f.plan.setFixtureValue(uuid, "unit", "4"));
        QVERIFY(!f.plan.setFixtureValue(uuid, "unit", "x"));
        QVERIFY(f.plan.setFixtureValue(uuid, "name", " Spot SR "));
        QVERIFY(f.plan.setFixtureValue(uuid, "gel", "L201"));
        const Fixture got = f.plan.fixtures().first();
        QCOMPARE(got.fixtureId, 301);
        QCOMPARE(got.unit, 4);
        QCOMPARE(got.name, QString("Spot SR"));
        QCOMPARE(got.gel, QString("L201"));
        // Each an undo step; the same value again none.
        QVERIFY(f.plan.setFixtureValue(uuid, "gel", "L201"));
        f.plan.undo();
        QVERIFY(f.plan.fixtures().first().gel.isEmpty());
        QVERIFY(f.plan.setFixtureValue(uuid, "patch", ""));
        QCOMPARE(f.plan.fixtures().first().address, 0);
        QVERIFY(!f.plan.setFixtureValue("no such", "patch", "1.1"));

        // Several picked on the patch list's plan: the fixtures only, not the pipe they hang on.
        f.plan.addPipe(-5000, 3000, 5000, 3000, 6000);
        const QString b = f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", -1000, 3000);
        const QString c = f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 1000, 3000);
        f.plan.selectFixturesIn(-6000, 2000, 6000, 4000);
        QCOMPARE(f.plan.selectionInfo().value("kind").toString(), QString("fixture"));
        QCOMPARE(f.plan.selection(), QStringList({b, c}));
        f.plan.selectFixturesIn(-100, -100, 100, 100, true);
        QCOMPARE(f.plan.selection().size(), 3);
        f.plan.selectFixtures({uuid, "no such"});
        QCOMPARE(f.plan.selection(), QStringList({uuid}));
        QCOMPARE(f.plan.patchFrom("2.101").value("universe").toInt(), 2);
        QCOMPARE(f.plan.patchFrom("1025").value("address").toInt(), 1);
        QVERIFY(f.plan.patchFrom("").isEmpty());
        QVERIFY(f.plan.patchFrom("x").isEmpty());
    }

    void sheetPagesAreOrderedAndTakenOut() {
        Fixture_ f;
        f.plan.addPipe(-3000, 0, 3000, 0, 6000);
        f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 0, 0);
        f.plan.setSheetPage("3d", true); // the drawn 3D page, as older plans have it
        QCOMPARE(f.plan.sheetPageList(), QStringList({"top", "3d", "report", "positions"}));
        // Two more 3D views: their pages after the first.
        f.plan.addSketchView(QVector3D(20000, 0, 3000), QVector3D(-1, 0, 0));
        f.plan.addSketchView(QVector3D(0, -20000, 3000), QVector3D(0, 1, 0));
        QCOMPARE(f.plan.sheetPageList(), QStringList({"top", "3d", "3d", "3d", "report", "positions"}));
        // The report first; the last 3D view after it, its view last-but-none no more.
        f.plan.moveSheetPage(4, 0);
        QCOMPARE(f.plan.sheetPageList(), QStringList({"report", "top", "3d", "3d", "3d", "positions"}));
        f.plan.moveSheetPage(4, 6);
        QCOMPARE(f.plan.sheetPageList(), QStringList({"report", "top", "3d", "3d", "positions", "3d"}));
        // Still the last of them: the views in the same order.
        QCOMPARE(f.plan.sketchCamera(1).value("look").value<QVector3D>(), QVector3D(-1, 0, 0));
        QCOMPARE(f.plan.sketchCamera(2).value("look").value<QVector3D>(), QVector3D(0, 1, 0));
        // The second 3D page before the first: the views go in their pages' order.
        f.plan.moveSheetPage(3, 2);
        QCOMPARE(f.plan.sketchCamera(0).value("look").value<QVector3D>(), QVector3D(-1, 0, 0));
        QVERIFY(!f.plan.hasSketchCamera(1));
        // Saved and read back as it is.
        Plan copy(&f.library);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QCOMPARE(copy.sheetPageList(), f.plan.sheetPageList());
        QCOMPARE(copy.sketchCamera(0).value("look").value<QVector3D>(), QVector3D(-1, 0, 0));
        // Taken out: a 3D page with its view; the report whole.
        f.plan.removeSheetPage(5);
        QCOMPARE(f.plan.sketchViewCount(), 2);
        QCOMPARE(f.plan.sheetPageList(), QStringList({"report", "top", "3d", "3d", "positions"}));
        f.plan.removeSheetPage(0);
        QCOMPARE(f.plan.sheetPageList(), QStringList({"top", "3d", "3d", "positions"}));
        // The 3D ones off and on: back together, where they go.
        f.plan.setSheetPage("3d", false);
        QCOMPARE(f.plan.sheetPageList(), QStringList({"top", "positions"}));
        f.plan.setSheetPage("3d", true);
        QCOMPARE(f.plan.sheetPageList(), QStringList({"top", "3d", "3d", "positions"}));
        // The last page stays.
        f.plan.setSheetPage("3d", false);
        f.plan.removeSheetPage(1);
        f.plan.removeSheetPage(0);
        QCOMPARE(f.plan.sheetPageList(), QStringList({"top"}));
        f.plan.undo();
        QCOMPARE(f.plan.sheetPageList(), QStringList({"top", "positions"}));
    }

    void selectedFixturesTakeAnotherType() {
        Fixture_ f;
        f.library.loadNow(writeGdtf(f.library.folder(), "Acme@Other@1.gdtf"));
        f.plan.addPipe(-5000, 0, 5000, 0, 6000);
        const QString a = f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", -1000, 0);
        const QString b = f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 1000, 0);
        const QString c = f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 3000, 0);
        QVERIFY(f.plan.setFixtureValue(a, "fixtureId", "11"));
        QVERIFY(f.plan.setFixtureValue(a, "patch", "2.1"));
        QVERIFY(f.plan.setFixtureValue(b, "name", "Spot SR"));
        f.plan.select(a);
        f.plan.select(b, true);
        const auto find = [&](const QString &uuid) {
            for (const Fixture &x : f.plan.fixtures())
                if (x.uuid == uuid) return x;
            return Fixture();
        };
        const Fixture before = find(a);
        QCOMPARE(f.plan.replaceSelectedType("Acme@Other@1.gdtf", "Pixels"), 2);
        const Fixture after = find(a);
        QCOMPARE(after.type, QString("Acme@Other@1.gdtf"));
        QCOMPARE(after.mode, QString("Pixels"));
        QCOMPARE(after.fixtureId, 11);
        QCOMPARE(after.universe, 2);
        QCOMPARE(after.address, 1);
        QCOMPARE(after.pos, before.pos);
        QCOMPARE(after.pipe, before.pipe);
        QCOMPARE(find(b).name, QString("Spot SR"));
        QCOMPARE(find(c).type, QString("Acme@Probe@1.gdtf"));
        // Again: nothing to do. A mode it hasn't: its first. Not in the library: nothing.
        QCOMPARE(f.plan.replaceSelectedType("Acme@Other@1.gdtf", "Pixels"), 0);
        QCOMPARE(f.plan.replaceSelectedType("Acme@Probe@1.gdtf", "Nope"), 2);
        QCOMPARE(find(a).mode, QString("Basic"));
        QCOMPARE(f.plan.replaceSelectedType("Nobody@None@1.gdtf", "Basic"), 0);
        f.plan.undo();
        f.plan.undo();
        QCOMPARE(find(a).type, QString("Acme@Probe@1.gdtf"));
        QCOMPARE(find(a).mode, QString("Basic"));
    }

    void theSheetDrawsTheRigIn3d() {
        // A glb with one triangle, under a node moved 1 m up.
        QByteArray bin;
        for (float v : {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f})
            bin.append(reinterpret_cast<const char *>(&v), 4);
        for (quint16 i : {quint16(0), quint16(1), quint16(2), quint16(0)})
            bin.append(reinterpret_cast<const char *>(&i), 2);
        QByteArray json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
            "nodes":[{"mesh":0,"translation":[0,1,0]}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],
            "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},
                         {"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}],
            "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":6}],
            "buffers":[{"byteLength":44}]})";
        while (json.size() % 4) json.append(' ');
        QByteArray glb;
        auto u32 = [&](quint32 v) { glb.append(reinterpret_cast<const char *>(&v), 4); };
        u32(0x46546C67); u32(2); u32(quint32(12 + 8 + json.size() + 8 + bin.size()));
        u32(quint32(json.size())); u32(0x4E4F534A); glb.append(json);
        u32(quint32(bin.size())); u32(0x004E4942); glb.append(bin);
        const Glb::Mesh mesh = Glb::parse(glb);
        QCOMPARE(mesh.triangles.size(), 3);
        QCOMPARE(mesh.points.size(), 3);
        QCOMPARE(mesh.points[2], QVector3D(0, 2, 0));

        Fixture_ f;
        f.plan.addPipe(-3000, 0, 3000, 0, 6000);
        f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 0, 0);
        // The camera taken from the 3D view is saved with the plan, and given back.
        QVERIFY(!f.plan.hasSketchCamera());
        f.plan.setSketchCamera(QVector3D(0, -10000, 3000), QVector3D(0, 1, 0.25f));
        QVERIFY(f.plan.hasSketchCamera());
        Plan copy(&f.library);
        QVERIFY(copy.fromJson(f.plan.toJson()));
        QVERIFY(copy.hasSketchCamera());
        // It draws something on the page, from there and from the house.
        for (bool house : {false, true}) {
            if (house)
                f.plan.setSketchCamera({}, {});
            QImage page(600, 420, QImage::Format_RGB32);
            page.fill(Qt::white);
            QPainter painter(&page);
            f.plan.paintSketch3d(painter, QRectF(0, 0, 600, 420), 2);
            painter.end();
            int inked = 0;
            for (int y = 0; y < page.height(); y += 3)
                for (int x = 0; x < page.width(); x += 3)
                    inked += page.pixel(x, y) != qRgb(255, 255, 255);
            QVERIFY2(inked > 10, qPrintable(QString::number(inked)));
        }
        QVERIFY(!f.plan.hasSketchCamera());
        // Moved live (as the preview drags it), one undo for the whole drag.
        f.plan.beginSketchMove();
        f.plan.moveSketchCamera(QVector3D(1000, -8000, 4000), QVector3D(0, 1, -0.3f));
        f.plan.moveSketchCamera(QVector3D(2000, -8000, 4000), QVector3D(0, 1, -0.3f));
        f.plan.endSketchMove();
        QCOMPARE(f.plan.sketchCamera().value("eye").value<QVector3D>(), QVector3D(2000, -8000, 4000));
        f.plan.undo();
        QVERIFY(!f.plan.hasSketchCamera());

        // A 90° corner's legs are cut on their shared plane: each tube ends
        // where it meets the other leg's, none beyond.
        Pipe corner;
        corner.a = QPointF(0, 0);
        corner.b = QPointF(1000, 0);
        corner.height = 5000;
        corner.ways = 2;
        corner.corner = 90;
        double slope = 0, past = 0;
        QVector3D along, across, up;
        corner.frame(&along, &across, &up);
        QVERIFY(corner.mitre(0, QVector3D::crossProduct(up, QVector3D(1, 0, 0)), 250, &slope, &past));
        QVERIFY(qFuzzyCompare(std::abs(slope), 1.0));
        QVERIFY(qFuzzyCompare(past, 250.0));
        const QList<TrussModel::Bar> cut = TrussModel::clipped({{{0, -200, 0}, {1000, -200, 0}, 50}, {{0, 0, 400}, {1000, 0, 400}, 50},
                                                                 {{0, 200, 0}, {1000, 200, 0}, 50}}, 250, slope);
        QCOMPARE(cut.size(), 3);
        // The middle (top) chord starts at the node; the two sides 200 mm before or after it.
        QVERIFY(qFuzzyCompare(cut[1].a.x(), 250.f));
        QVERIFY(qFuzzyCompare(std::abs(cut[0].a.x() - 250.f), 200.f));
        QVERIFY(qFuzzyCompare(cut[0].a.x() + cut[2].a.x(), 500.f));
    }

    void labelsAreMovedAndHidden() {
        Fixture_ f;
        const QString pipe = f.plan.addPipe(-3000, 0, 3000, 0, 6000);
        const QString uuid = f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 0, 0);
        f.plan.select(uuid);
        f.plan.setSelected("fixtureId", 7);
        f.plan.setSelected("address", 1);
        // Where each label is drawn, found by what the view would pick.
        auto boxes = [&] {
            QImage img(800, 600, QImage::Format_ARGB32_Premultiplied);
            QPainter painter(&img);
            QList<PlanRenderer::LabelBox> out;
            PlanStyle style;
            PlanRenderer::paint(painter, f.plan, PlanRenderer::transform(QRectF(0, 0, 800, 600), QPointF(), 60), QRectF(0, 0, 800, 600),
                                style, &out);
            QHash<QString, QRectF> by;
            for (const auto &l : out)
                by.insert(l.uuid + "/" + l.part, l.rect);
            return by;
        };
        const auto before = boxes();
        QVERIFY(before.contains(uuid + "/id"));
        QVERIFY(before.contains(uuid + "/patch"));
        QVERIFY(before.contains(pipe + "/name"));
        // 1 m right is 60 px right; 1 m upstage is 60 px up.
        f.plan.beginLabelMove(uuid, "id");
        f.plan.moveLabelBy(1000, 1000);
        f.plan.endLabelMove();
        QCOMPARE(f.plan.fixtures().first().idOffset, QPointF(1000, 1000));
        const auto after = boxes();
        QCOMPARE(after.value(uuid + "/id").center() - before.value(uuid + "/id").center(), QPointF(60, -60));
        QCOMPARE(after.value(uuid + "/patch"), before.value(uuid + "/patch"));
        // It goes with the fixture; undo, reset.
        f.plan.beginMove();
        f.plan.moveSelectionBy(0, 0);
        f.plan.endMove();
        QVERIFY(f.plan.selectionInfo().value("labelsMoved").toBool());
        f.plan.resetLabels();
        QVERIFY(f.plan.fixtures().first().idOffset.isNull());
        f.plan.undo();
        QCOMPARE(f.plan.fixtures().first().idOffset, QPointF(1000, 1000));
        // A pipe's name: moved, saved, hidden.
        f.plan.select(pipe);
        f.plan.beginLabelMove(pipe, "name");
        f.plan.moveLabelBy(0, -500);
        f.plan.endLabelMove();
        Plan again(&f.library);
        QVERIFY(again.fromJson(f.plan.toJson()));
        QCOMPARE(again.pipes().first().labelOffset, QPointF(0, -500));
        QCOMPARE(again.fixtures().first().idOffset, QPointF(1000, 1000));
        f.plan.setSelected("labelHidden", true);
        QVERIFY(!boxes().contains(pipe + "/name"));
        QVERIFY(f.plan.selectionInfo().value("labelHidden").toBool());
        // Nothing moves a label that is not one.
        f.plan.beginLabelMove(pipe, "id");
        f.plan.moveLabelBy(100, 100);
        f.plan.endLabelMove();
        QCOMPARE(f.plan.fixtures().first().idOffset, QPointF(1000, 1000));
    }

    void libraryTakesNewerRevisions() {
        Fixture_ f;
        // Revision 2 of the probe next to revision 1, as a download would leave them.
        QVERIFY(QFile::copy(f.library.folder() + "/Acme@Probe@1.gdtf", f.library.folder() + "/Acme@Probe@2.gdtf"));
        QVERIFY(f.library.loadNow(f.library.folder() + "/Acme@Probe@2.gdtf"));
        QVERIFY(QFile::copy(f.library.folder() + "/Acme@Probe@1.gdtf", f.library.folder() + "/mine.gdtf"));
        QVERIFY(f.library.loadNow(f.library.folder() + "/mine.gdtf"));
        f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 0, 0);
        GdtfShare share(&f.library);
        auto entry = [](int rid, const char *revision, qint64 modified, const char *uploader) {
            return QJsonObject{{"rid", rid}, {"manufacturer", "Acme"}, {"fixture", "Probe"}, {"revision", revision},
                               {"uuid", "11111111-2222-3333-4444-555555555555"}, {"lastModified", modified},
                               {"uploader", uploader}};
        };
        // The maker's 2 is the one to have, not a user's later 3.
        share.setList(QJsonArray{entry(990001, "1", 100, "Manuf."), entry(990002, "2", 200, "Manuf."),
                                 entry(990003, "3 tweaked", 300, "User")});
        share.checkUpdates();
        QCOMPARE(share.updates().size(), 1);
        QCOMPARE(share.updates().first().toMap().value("fileName").toString(), QString("Acme@Probe@1.gdtf"));
        QCOMPARE(share.updates().first().toMap().value("to").toString(), QString("2"));
        QVariantMap replaced;
        connect(&share, &GdtfShare::libraryUpdated, this, [&](const QVariantMap &r) { replaced = r; });
        share.updateLibrary();
        QTRY_COMPARE(replaced.value("Acme@Probe@1.gdtf").toString(), QString("Acme@Probe@2.gdtf"));
        // The old one is set aside; its name still finds the new one; plans follow.
        QVERIFY(QFile::exists(f.library.folder() + "/old/Acme@Probe@1.gdtf"));
        QVERIFY(!QFile::exists(f.library.folder() + "/Acme@Probe@1.gdtf"));
        QCOMPARE(f.library.type("Acme@Probe@1.gdtf")->fileName, QString("Acme@Probe@2.gdtf"));
        QCOMPARE(f.plan.relinkTypes(), 1);
        QCOMPARE(f.plan.fixtures().first().type, QString("Acme@Probe@2.gdtf"));
        // Remembered, and up to date now; someone's own file is never touched.
        Library again(f.library.folder());
        QCOMPARE(again.current("Acme@Probe@1.gdtf"), QString("Acme@Probe@2.gdtf"));
        share.checkUpdates();
        QVERIFY(share.updates().isEmpty());
        QVERIFY(f.library.type("mine.gdtf"));
    }

    void mvrCarriesGroups() {
        Fixture_ f;
        const QString first = f.plan.currentLayer();
        const QString floor = f.plan.addLayer("Floor");
        f.plan.setCurrentLayer(first);
        const QString pipe = f.plan.addPipe(-3000, 0, 3000, 0, 6000);
        const QString a = f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", -1000, 0);
        const QString b = f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", -1000, 5000);
        const QString loose = f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 2000, 0);
        f.plan.select(b);
        f.plan.setSelected("layer", floor);
        f.plan.select(pipe, false, true);
        f.plan.select(a, true, true);
        f.plan.select(b, true, true);
        QVERIFY(f.plan.groupSelection());
        const QString mvr = f.dir.path() + "/groups.mvr";
        QVERIFY(f.plan.exportMvr(mvr));
        const QString xml = QString::fromUtf8(Zip::read(mvr, "GeneralSceneDescription.xml"));
        // One GroupObject a layer, under one name.
        QCOMPARE(xml.count("<GroupObject "), 2);
        QCOMPARE(xml.count("name=\"Group 1\""), 2);
        // Read back, the two make one group again; the loose fixture stays loose.
        Plan back(&f.library);
        QVERIFY(back.importMvr(mvr));
        back.select(b);
        QCOMPARE(back.selection().size(), 3);
        QVERIFY(back.selection().contains(pipe) && back.selection().contains(a));
        QVERIFY(back.groupId(loose).isEmpty());

        // Another program's scene: a group inside a group is one group; two
        // groups that only share a name stay apart.
        const QByteArray other = R"(<?xml version="1.0" encoding="UTF-8"?>
<GeneralSceneDescription verMajor="1" verMinor="6" provider="other">
  <Scene><Layers>
    <Layer uuid="11111111-0000-0000-0000-000000000001" name="L1"><ChildList>
      <GroupObject uuid="22222222-0000-0000-0000-000000000001" name="Side"><ChildList>
        <Fixture uuid="33333333-0000-0000-0000-000000000001" name="A"><GDTFSpec>Acme@Probe@1.gdtf</GDTFSpec><GDTFMode>Basic</GDTFMode></Fixture>
        <GroupObject uuid="22222222-0000-0000-0000-000000000002" name="Inner"><ChildList>
          <Fixture uuid="33333333-0000-0000-0000-000000000002" name="B"><GDTFSpec>Acme@Probe@1.gdtf</GDTFSpec><GDTFMode>Basic</GDTFMode></Fixture>
        </ChildList></GroupObject>
      </ChildList></GroupObject>
      <GroupObject uuid="22222222-0000-0000-0000-000000000003" name="Side"><ChildList>
        <Fixture uuid="33333333-0000-0000-0000-000000000003" name="C"><GDTFSpec>Acme@Probe@1.gdtf</GDTFSpec><GDTFMode>Basic</GDTFMode></Fixture>
      </ChildList></GroupObject>
    </ChildList></Layer>
  </Layers></Scene>
</GeneralSceneDescription>)";
        const QString otherPath = f.dir.path() + "/other.mvr";
        QVERIFY(Zip::write(otherPath, {{"GeneralSceneDescription.xml", other}}));
        Plan third(&f.library);
        QVERIFY(third.importMvr(otherPath));
        QCOMPARE(third.groupId("33333333-0000-0000-0000-000000000001"), QString("22222222-0000-0000-0000-000000000001"));
        QCOMPARE(third.groupId("33333333-0000-0000-0000-000000000002"), QString("22222222-0000-0000-0000-000000000001"));
        QCOMPARE(third.groupId("33333333-0000-0000-0000-000000000003"), QString("22222222-0000-0000-0000-000000000003"));
        // The group inside stays a group, in it, with the names.
        QCOMPARE(third.groupChain("22222222-0000-0000-0000-000000000002"),
                 QStringList({"22222222-0000-0000-0000-000000000002", "22222222-0000-0000-0000-000000000001"}));
        QCOMPARE(third.groupName("22222222-0000-0000-0000-000000000002"), QString("Inner"));
        QCOMPARE(third.groupName("22222222-0000-0000-0000-000000000001"), QString("Side"));

        // LXPlot's own groups of groups, out and back: the same nesting and names,
        // across layers; its unnamed groups unnamed again.
        Fixture_ g;
        const QString l1 = g.plan.currentLayer();
        const QString l2 = g.plan.addLayer("Floor");
        g.plan.setCurrentLayer(l1);
        QStringList ids;
        for (int i = 0; i < 5; ++i)
            ids << g.plan.addFixture("Acme@Probe@1.gdtf", "Basic", i * 1000, 0);
        g.plan.select(ids[1]);
        g.plan.setSelected("layer", l2);
        g.plan.selectFixtures({ids[0], ids[1]});
        QVERIFY(g.plan.groupSelection());
        QVERIFY(g.plan.setGroupName("Left"));
        g.plan.selectFixtures({ids[2], ids[3]});
        QVERIFY(g.plan.groupSelection()); // unnamed
        g.plan.selectFixtures(ids);
        QVERIFY(g.plan.groupSelection());
        QVERIFY(g.plan.setGroupName("All"));
        const QString nested = g.dir.path() + "/nested.mvr";
        QVERIFY(g.plan.exportMvr(nested));
        const QString nxml = QString::fromUtf8(Zip::read(nested, "GeneralSceneDescription.xml"));
        QVERIFY(nxml.contains("name=\"Left\""));
        QVERIFY(nxml.indexOf("name=\"All\"") < nxml.indexOf("name=\"Left\""));
        Plan nb(&g.library);
        QVERIFY(nb.importMvr(nested));
        nb.select(ids[0]);
        QCOMPARE(nb.selection().size(), 5);
        QCOMPARE(nb.groupName(nb.groupId(ids[0])), QString("All"));
        nb.select(ids[0]);
        QVERIFY(nb.ungroupSelection());
        nb.select(ids[0]);
        QCOMPARE(nb.selection().size(), 2); // Left, from both layers
        QCOMPARE(nb.groupName(nb.groupId(ids[0])), QString("Left"));
        nb.select(ids[2]);
        QCOMPARE(nb.selection().size(), 2);
        QCOMPARE(nb.groupName(nb.groupId(ids[2])), QString());
        nb.select(ids[4]);
        QCOMPARE(nb.selection().size(), 1);
    }

    void mvrRoundTrips() {
        Fixture_ f;
        f.plan.addPipe(-4000, 5000, 4000, 5000, 7200, "LX3");
        f.plan.addFixture("Acme@Probe@1.gdtf", "Pixels", -1000, 5000);
        f.plan.addFixture("Acme@Probe@1.gdtf", "Basic", 1000, 5000);
        f.plan.setSelected("rotation", 90);
        const QString washes = f.plan.addLayer("Washes");
        f.plan.setSelected("layer", washes);
        f.plan.addPipe(-4000, 8000, 4000, 8000, 7200, "LX4");
        f.plan.clearSelection();
        f.plan.autoNumber(201);
        f.plan.autoPatch(3, 101);
        const QString path = f.dir.path() + "/scene.mvr";
        QVERIFY(f.plan.exportMvr(path));
        const QStringList entries = Zip::list(path);
        QVERIFY(entries.contains("GeneralSceneDescription.xml"));
        QVERIFY(entries.contains("Acme@Probe@1.gdtf"));
        QVERIFY(!entries.filter(QRegularExpression("^pipe_8000mm_[0-9a-f]{8}\\.glb$")).isEmpty());

        // Read back with an empty library: the scene carries its own types.
        QTemporaryDir other;
        Library library(other.path());
        Plan plan(&library);
        QVERIFY(plan.importMvr(path));
        QCOMPARE(library.count(), 1);
        QCOMPARE(plan.fixtureCount(), 2);
        QCOMPARE(plan.pipeCount(), 2); // in different layers, so never merged
        QCOMPARE(plan.pipes().at(1).name, QString("LX4"));
        QVERIFY(qAbs(plan.pipes().first().length() - 8000) < 1);
        QVERIFY(qAbs(plan.pipes().first().height - 7224) < 30); // the top of the 48 mm tube
        QMap<int, Fixture> byId;
        for (const Fixture &x : plan.fixtures())
            byId.insert(x.fixtureId, x);
        QCOMPARE(byId.value(201).universe, 3);
        QCOMPARE(byId.value(201).address, 101);
        QCOMPARE(byId.value(201).mode, QString("Pixels"));
        QCOMPARE(byId.value(202).address, 115);
        QVERIFY(qAbs(byId.value(202).rotation - 90) < 0.01);
        QCOMPARE(byId.value(202).pipe, plan.pipes().first().uuid);
        // Each layer comes back with its own fixtures and pipes.
        QCOMPARE(plan.layerList().size(), 2);
        QCOMPARE(plan.pipes().at(1).layer, plan.layerList().at(1).uuid);
        QCOMPARE(plan.pipes().at(0).layer, plan.layerList().at(0).uuid);
        QCOMPARE(plan.layerList().at(1).name, QString("Washes"));
        QCOMPARE(byId.value(202).layer, plan.layerList().at(1).uuid);
        QCOMPARE(byId.value(201).layer, plan.layerList().at(0).uuid);
        QVERIFY(plan.dirty()); // an imported scene isn't saved as a plan yet
    }

    void mvrCarriesStagesDrapesAndBuiltTruss() {
        Fixture_ f;
        f.plan.addPipe(-4000, 3000, 4000, 3000, 7000, "LX1");
        f.plan.setSelected("truss", "asd-sz290");
        f.plan.select(f.plan.addShape("box", -3000, -1000, 3000, 1000));
        f.plan.setSelected("stage", true);
        f.plan.setSelected("tall", 600);
        f.plan.setSelected("rotation", 30);
        f.plan.select(f.plan.addShape("drape", -5000, 6000, 5000, 6000));
        f.plan.setSelected("tall", 7000);
        f.plan.setSelected("base", 500);
        const QString path = f.dir.path() + "/shapes.mvr";
        QVERIFY(f.plan.exportMvr(path));
        const QStringList entries = Zip::list(path);
        // Each named for what it is and a mark of its shape: a desk that keeps the models of
        // a scene it read by their names takes a changed shape as a new one.
        QVERIFY(!entries.filter(QRegularExpression("^lxplot_box_6000x2000x600_stage_[0-9a-f]{8}\\.glb$")).isEmpty());
        QVERIFY(!entries.filter(QRegularExpression("^lxplot_drape_10000x7000_[0-9a-f]{8}\\.glb$")).isEmpty());
        // The truss as built: many more triangles than a box's twelve, inside its outline.
        const Glb::Mesh truss = Glb::parse(Zip::read(path, entries.filter(QRegularExpression("^asd-sz290_8000mm_")).value(0)));
        QVERIFY(truss.triangles.size() / 3 > 500);
        const QString xml = QString::fromUtf8(Zip::read(path, "GeneralSceneDescription.xml"));
        QCOMPARE(xml.count("<SceneObject "), 2);

        Plan plan(&f.library);
        QVERIFY(plan.importMvr(path));
        QCOMPARE(plan.pipeCount(), 1);
        QVERIFY(qAbs(plan.pipes().first().length() - 8000) < 1);
        QVERIFY(qAbs(plan.pipes().first().height - 7000) < 1);
        QCOMPARE(plan.tapes().size(), qsizetype(2));
        const Tape &stage = plan.tapes().at(0).isBox() ? plan.tapes().at(0) : plan.tapes().at(1);
        const Tape &drape = plan.tapes().at(0).isBox() ? plan.tapes().at(1) : plan.tapes().at(0);
        QVERIFY(stage.stage);
        QCOMPARE(stage.tall, 600.0);
        QVERIFY(qAbs(stage.rotation - 30) < 0.01);
        QVERIFY(qAbs(stage.size().width() - 6000) < 1);
        QVERIFY(qAbs(stage.size().height() - 2000) < 1);
        QVERIFY(QLineF(stage.middle(), QPointF(0, 0)).length() < 1);
        QVERIFY(drape.isDrape());
        QCOMPARE(drape.tall, 7000.0);
        QCOMPARE(drape.base, 500.0);
        QVERIFY(qAbs(drape.length() - 10000) < 1);
        QVERIFY(QLineF(drape.middle(), QPointF(0, 6000)).length() < 1);
    }

    void threeDsModelsAreDrawnAndGoToScenesAsGltf() {
        // A base drawn in inches, as some makers do: a box 0.4 x 0.3 x 0.1 m under its origin.
        QByteArray mesh;
        const auto u16 = [](QByteArray &b, quint16 v) { b.append(char(v & 0xff)).append(char(v >> 8)); };
        const auto u32 = [](QByteArray &b, quint32 v) { for (int i = 0; i < 4; ++i) b.append(char((v >> (8 * i)) & 0xff)); };
        const auto chunk = [&](quint16 id, const QByteArray &body) { QByteArray c; u16(c, id); u32(c, quint32(body.size() + 6)); return c + body; };
        QByteArray points, faces;
        const float in = 1 / 0.0254f;
        u16(points, 8);
        for (int i = 0; i < 8; ++i) {
            const float p[3] = {(i & 1 ? 0.2f : -0.2f) * in, (i & 2 ? 0.15f : -0.15f) * in, (i & 4 ? 0.f : -0.1f) * in};
            points.append(reinterpret_cast<const char *>(p), sizeof p);
        }
        const quint16 tris[12][3] = {{0, 2, 1}, {1, 2, 3}, {4, 5, 6}, {5, 7, 6}, {0, 1, 4}, {1, 5, 4},
                                     {2, 6, 3}, {3, 6, 7}, {0, 4, 2}, {2, 4, 6}, {1, 3, 5}, {3, 7, 5}};
        u16(faces, 12);
        for (const auto &t : tris) { u16(faces, t[0]); u16(faces, t[1]); u16(faces, t[2]); u16(faces, 0); }
        mesh = chunk(0x4D4D, chunk(0x3D3D, chunk(0x4000, QByteArray("box", 4) + chunk(0x4100, chunk(0x4110, points) + chunk(0x4120, faces)))));
        QByteArray description(kDescription);
        description.replace(R"(<Model Name="Base" Length="0.4")", R"(<Model Name="Base" File="base" Length="0.4")");
        Fixture_ f;
        const QString gdtf = f.library.folder() + "/Acme@Boxy@1.gdtf";
        QVERIFY(Zip::write(gdtf, {{"description.xml", description}, {"models/3ds/base.3ds", mesh}}));
        f.library.loadNow(gdtf);
        // Drawn: the app makes it a glTF model, in metres.
        const QUrl model = f.library.scene3d("Acme@Boxy@1.gdtf").value("parts").toList().value(0).toMap().value("model").toUrl();
        QVERIFY(model.isLocalFile());
        const Glb::Mesh drawn = Glb::load(model.toLocalFile());
        QCOMPARE(drawn.triangles.size(), qsizetype(36));
        // In a scene: the .3ds as glTF, fitted, and the .3ds left out.
        f.plan.addFixture("Acme@Boxy@1.gdtf", "Basic", 0, 0);
        const QString path = f.dir.path() + "/boxy.mvr";
        QVERIFY(f.plan.exportMvr(path));
        const QString inner = f.dir.path() + "/inner.gdtf";
        QFile out(inner);
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write(Zip::read(path, "Acme@Boxy@1.gdtf"));
        out.close();
        const QStringList entries = Zip::list(inner);
        QVERIFY(entries.contains("description.xml"));
        QVERIFY(entries.contains("models/gltf/base.glb"));
        QVERIFY(!entries.contains("models/3ds/base.3ds"));
        const Glb::Mesh glb = Glb::parse(Zip::read(inner, "models/gltf/base.glb"));
        QVector3D lo(1e9f, 1e9f, 1e9f), hi(-1e9f, -1e9f, -1e9f);
        for (const QVector3D &p : glb.points) {
            lo = QVector3D(std::min(lo.x(), p.x()), std::min(lo.y(), p.y()), std::min(lo.z(), p.z()));
            hi = QVector3D(std::max(hi.x(), p.x()), std::max(hi.y(), p.y()), std::max(hi.z(), p.z()));
        }
        // glTF's Y up: 0.4 long, 0.1 high under its origin, 0.3 wide.
        QVERIFY(qAbs(hi.x() - lo.x() - 0.4f) < 0.001f);
        QVERIFY(qAbs(hi.y() - lo.y() - 0.1f) < 0.001f && qAbs(hi.y()) < 0.001f);
        QVERIFY(qAbs(hi.z() - lo.z() - 0.3f) < 0.001f);
    }

    void mvrCornersAreWholeAndStandsKeepTheirBase() {
        Fixture_ f;
        QVERIFY(!f.plan.addTrussCorner(0, 0, 1000, 0, "stacco-500", 90, 2, 6000).isEmpty());
        QVERIFY(!f.plan.addStand(-6000, 2000).isEmpty());
        const auto corner = std::find_if(f.plan.pipes().cbegin(), f.plan.pipes().cend(), [](const Pipe &p) { return p.isCorner(); });
        const auto stand = std::find_if(f.plan.pipes().cbegin(), f.plan.pipes().cend(), [](const Pipe &p) { return p.isStand(); });
        QVERIFY(stand != f.plan.pipes().cend());
        const QString path = f.dir.path() + "/corner.mvr";
        QVERIFY(f.plan.exportMvr(path));
        const QString xml = QString::fromUtf8(Zip::read(path, "GeneralSceneDescription.xml"));
        QVERIFY(corner != f.plan.pipes().cend());
        {
            // One mesh, nothing for a reader to place inside the object.
            const int at = xml.indexOf(corner->uuid);
            const QString object = xml.mid(at, xml.indexOf("</Truss>", at) - at);
            QCOMPARE(object.count("<Geometry3D "), 1);
            QVERIFY(object.contains(QRegularExpression("_corner90x2_hub_[0-9a-f]{8}\\.glb\"/>")));
        }
        QVERIFY(std::any_of(Zip::list(path).cbegin(), Zip::list(path).cend(), [](const QString &n) { return n.startsWith("lxplot_base_"); }));
        Plan plan(&f.library);
        QVERIFY(plan.importMvr(path));
        QCOMPARE(plan.pipeCount(), f.plan.pipeCount());
        const auto back = std::find_if(plan.pipes().cbegin(), plan.pipes().cend(), [](const Pipe &p) { return p.isStand(); });
        QVERIFY(back != plan.pipes().cend());
        QCOMPARE(back->base, stand->base);
        QVERIFY(QLineF(back->a, stand->a).length() < 1);
        QVERIFY(qAbs(back->height - stand->height) < 1);
        QVERIFY(qAbs(back->trueLength() - stand->trueLength()) < 1);
    }

    void exportsCsvAndPdf() {
        Fixture_ f;
        f.plan.addFixture("Acme@Probe@1.gdtf", "", 0, 0);
        f.plan.setSelected("name", "Spot, \"left\"");
        const QString csv = f.dir.path() + "/patch.csv";
        QVERIFY(f.plan.exportCsv(csv));
        QFile file(csv);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QList<QByteArray> lines = file.readAll().split('\n');
        QVERIFY(lines[0].startsWith("Fixture ID,"));
        QVERIFY(lines[1].contains("\"Spot, \"\"left\"\"\""));
        const QString pdf = f.dir.path() + "/plan.pdf";
        QVERIFY(f.plan.exportPdf(pdf));
        QFile out(pdf);
        QVERIFY(out.open(QIODevice::ReadOnly));
        QVERIFY(out.read(5) == "%PDF-");
    }

    void shareShowsTheLatestRevisionOfEachFixture() {
        QTemporaryDir dir;
        Library library(dir.path());
        GdtfShare share(&library);
        auto entry = [](int rid, const char *fixture, const char *revision, qint64 modified, const char *uploader) {
            return QJsonObject{{"rid", rid}, {"manufacturer", "Acme"}, {"fixture", fixture}, {"revision", revision},
                               {"lastModified", modified}, {"uploader", uploader}, {"uuid", QString(fixture) + "-uuid"},
                               {"modes", QJsonArray{QJsonObject{{"name", "Std"}, {"dmxfootprint", 12}}}}};
        };
        share.setList({entry(1, "Spot", "old", 100, "User"), entry(2, "Spot", "new", 200, "Manuf."),
                       entry(3, "Wash", "only", 150, "User")});
        QCOMPARE(share.matches(), 2);
        const QVariantMap spot = share.results().first().toMap();
        QCOMPARE(spot.value("rid").toInt(), 2);
        QVERIFY(spot.value("byManufacturer").toBool());
        QCOMPARE(spot.value("modes").toString(), QString("Std (12)"));
        share.setQuery("wash");
        QCOMPARE(share.matches(), 1);
        share.setQuery("acme zzz");
        QCOMPARE(share.matches(), 0);

        // Who made the file: users' files hidden, then the manufacturer's.
        share.setQuery("");
        share.setShowUser(false);
        QCOMPARE(share.matches(), 1);
        QCOMPARE(share.results().first().toMap().value("rid").toInt(), 2);
        share.setShowUser(true);
        share.setShowManufacturer(false);
        QCOMPARE(share.matches(), 2); // the Spot falls back on the user's older file
        QCOMPARE(share.results().first().toMap().value("rid").toInt(), 1);
        share.setShowUser(false);
        QCOMPARE(share.matches(), 0);
    }

    void shareTicksEveryMatchForOneBatch() {
        QTemporaryDir dir;
        Library library(dir.path());
        GdtfShare share(&library);
        auto entry = [](int rid, const char *maker, const char *fixture, qint64 modified, double size) {
            return QJsonObject{{"rid", rid}, {"manufacturer", maker}, {"fixture", fixture}, {"revision", "r"},
                               {"lastModified", modified}, {"uploader", "Manuf."}, {"uuid", QString(fixture) + "-uuid"},
                               {"filesize", size}, {"modes", QJsonArray{}}};
        };
        share.setList({entry(1, "Acme", "Spot", 100, 1000), entry(2, "Acme", "Spot", 200, 3000),
                       entry(3, "Acme", "Wash", 150, 5000), entry(4, "Other", "Beam", 150, 7000)});
        share.setQuery("acme");
        QCOMPARE(share.checkableMatches(), 2);
        // Every match, latest revisions only; the other maker stays out.
        share.checkAll(true);
        QCOMPARE(share.checkedCount(), 2);
        QCOMPARE(share.checkedSize(), 8000.0);
        QVERIFY(share.results().first().toMap().value("checked").toBool());
        // A tick stays when the search moves on.
        share.setQuery("beam");
        share.setChecked(4, true);
        QCOMPARE(share.checkedCount(), 3);
        share.setChecked(2, false);
        QCOMPARE(share.checkedCount(), 2);
        share.checkAll(false);
        QCOMPARE(share.checkedCount(), 0);
        // Signed out, a batch goes nowhere.
        share.setChecked(3, true);
        share.downloadChecked();
        QCOMPARE(share.queueTotal(), 0);
        QCOMPARE(share.checkedCount(), 1);
    }

    void shareTicksTheManufacturersLatest() {
        QTemporaryDir dir;
        Library library(dir.path());
        GdtfShare share(&library);
        auto entry = [](int rid, const char *fixture, qint64 modified, const char *uploader, double size) {
            return QJsonObject{{"rid", rid}, {"manufacturer", "Acme"}, {"fixture", fixture}, {"revision", "r"},
                               {"lastModified", modified}, {"uploader", uploader}, {"uuid", QString(fixture) + "-uuid"},
                               {"filesize", size}, {"modes", QJsonArray{}}};
        };
        // Spot: two by the maker and a later one by a user; Wash: a user's only.
        share.setList({entry(1, "Spot", 100, "Manuf.", 1000), entry(2, "Spot", 200, "Manuf.", 3000),
                       entry(3, "Spot", 300, "User", 9000), entry(4, "Wash", 150, "User", 5000),
                       entry(5, "Beam", 120, "Manuf.", 2000)});
        // Whatever the search.
        share.setQuery("wash");
        const QVariantMap latest = share.manufacturersLatest();
        QCOMPARE(latest.value("count").toInt(), 2);
        QCOMPARE(latest.value("size").toDouble(), 5000.0);
        share.checkManufacturersLatest();
        QCOMPARE(share.checkedCount(), 2);
        QCOMPARE(share.checkedSize(), 5000.0);
    }

    void anExternalLibraryIsLookedAtAndCopiedFrom() {
        QTemporaryDir dir;
        auto *picker = new FakePicker;
        auto *library = new Library(dir.path() + "/library");
        Backend backend(picker, library);
        library->loadNow(writeGdtf(library->folder()));
        // A folder of a whole catalogue: one type with a size, one without.
        QDir().mkpath(dir.path() + "/catalogue");
        writeGdtf(dir.path() + "/catalogue", "Acme@Probe@1.gdtf");
        writeGdtf(dir.path() + "/catalogue", "Acme@Spot@2.gdtf");
        Zip::write(dir.path() + "/catalogue/Acme@Bare@1.gdtf", {{QStringLiteral("description.xml"), QByteArray(kShapeless)}});
        picker->nextOpen = {QUrl::fromLocalFile(dir.path() + "/catalogue")};
        backend.chooseExternalFolder();
        QCOMPARE(picker->asked.last(), QString("externalFolder"));
        QVERIFY(backend.externalLibrary());
        QCOMPARE(backend.externalFolder(), dir.path() + "/catalogue");
        QTRY_COMPARE(backend.externalLibrary()->count(), 3);
        // A folded brand keeps one row, for its heading; opened, all of them.
        QCOMPARE(backend.externalFilter()->rowCount(), 1);
        backend.externalFilter()->setOpenBrands({QStringLiteral("Acme")});
        // Leaving out those with no 3D shape.
        QCOMPARE(backend.externalFilter()->rowCount(), 3);
        backend.externalFilter()->setHideShapeless(true);
        QCOMPARE(backend.externalFilter()->rowCount(), 2);
        // Never written to; a type is copied into the library to be used.
        const int before = int(QDir(dir.path() + "/catalogue").entryList(QDir::Files).size());
        QVERIFY(!library->type("Acme@Spot@2.gdtf"));
        QVERIFY(backend.copyToLibrary("Acme@Spot@2.gdtf"));
        QVERIFY(library->type("Acme@Spot@2.gdtf"));
        QVERIFY(QFile::exists(library->folder() + "/Acme@Spot@2.gdtf"));
        QCOMPARE(int(QDir(dir.path() + "/catalogue").entryList(QDir::Files).size()), before);
        QVERIFY(backend.copyToLibrary("Acme@Probe@1.gdtf"));
        QVERIFY(!backend.copyToLibrary("Acme@Nothing@1.gdtf"));
        // The library's own folder can't be its external one; closing it.
        backend.setExternalFolder(library->folder());
        QCOMPARE(backend.externalFolder(), dir.path() + "/catalogue");
        backend.setExternalFolder(QString());
        QVERIFY(!backend.externalLibrary());
        // Opened again, the catalogue is read from what was kept of it, and a
        // file changed since is read again.
        Zip::write(dir.path() + "/catalogue/Acme@Bare@1.gdtf",
                   {{QStringLiteral("description.xml"), QByteArray(kShapeless).replace("Bare", "Naked")}});
        QFile::remove(dir.path() + "/catalogue/Acme@Probe@1.gdtf");
        backend.setExternalFolder(dir.path() + "/catalogue");
        QCOMPARE(backend.externalLibrary()->count(), 1);
        QTRY_COMPARE(backend.externalLibrary()->count(), 2);
        QVERIFY(!backend.externalLibrary()->loading());
        QVERIFY(backend.externalLibrary()->type("Acme@Spot@2.gdtf"));
        QCOMPARE(backend.externalLibrary()->type("Acme@Bare@1.gdtf")->name, QString("Naked"));
    }

    void libraryMovesToAChosenFolder() {
        QTemporaryDir dir;
        auto *picker = new FakePicker;
        auto *library = new Library(dir.path() + "/first");
        Backend backend(picker, library);
        library->loadNow(writeGdtf(library->folder()));
        QCOMPARE(library->count(), 1);
        // An empty folder gets what the library holds.
        picker->nextOpen = {QUrl::fromLocalFile(dir.path() + "/second")};
        backend.chooseLibraryFolder();
        QCOMPARE(picker->asked.last(), QString("libraryFolder"));
        QCOMPARE(library->folder(), dir.path() + "/second");
        QVERIFY(QFile::exists(dir.path() + "/second/Acme@Probe@1.gdtf"));
        QTRY_VERIFY(library->type("Acme@Probe@1.gdtf"));
        QVERIFY(library->folderChosen());
        QCOMPARE(Library::chosenFolder(), dir.path() + "/second");
        QCOMPARE(Library::defaultFolder(), dir.path() + "/second");
        // A folder with types of its own keeps just those, and the conventional ones.
        QDir().mkpath(dir.path() + "/third");
        writeGdtf(dir.path() + "/third", "Other@Thing@1.gdtf");
        picker->nextOpen = {QUrl::fromLocalFile(dir.path() + "/third")};
        backend.chooseLibraryFolder();
        QVERIFY(!QFile::exists(dir.path() + "/third/Acme@Probe@1.gdtf"));
        QTRY_VERIFY(!library->loading());
        QVERIFY(!library->type("Acme@Probe@1.gdtf"));
        Library::setChosenFolder(QString());
        QCOMPARE(Library::defaultFolder(), Library::standardFolder());
    }

    void backendSavesWhereThePickerSays() {
        QTemporaryDir dir;
        auto *picker = new FakePicker;
        auto *library = new Library(dir.path() + "/library");
        Backend backend(picker, library);
        library->loadNow(writeGdtf(library->folder()));
        backend.plan()->addFixture("Acme@Probe@1.gdtf", "", 0, 0);
        QSignalSpy saved(&backend, &Backend::saved);
        picker->nextSave = dir.path() + "/first"; // the extension is added
        backend.save("quit");
        QCOMPARE(saved.count(), 1);
        QCOMPARE(saved.first().first().toString(), QString("quit"));
        QVERIFY(QFile::exists(dir.path() + "/first.lxplot"));
        QVERIFY(!backend.plan()->dirty());
        // Now it has a file, saving asks nothing.
        backend.save();
        QCOMPARE(picker->asked, QStringList({"save"}));

        picker->nextSave = dir.path() + "/scene";
        backend.chooseExport("mvr");
        QVERIFY(QFile::exists(dir.path() + "/scene.mvr"));
        QVERIFY(backend.message().contains("scene.mvr"));
        QVERIFY(!backend.messageIsError());

        picker->nextOpen = {QUrl::fromLocalFile(dir.path() + "/scene.mvr")};
        backend.chooseOpen();
        QCOMPARE(backend.plan()->fixtureCount(), 1);
    }

    void unsavedWorkIsRecoveredAfterACrash() {
        QTemporaryDir dir;
        const QString folder = dir.path() + "/recovery";
        Fixture_ f;
        QString left;
        {
            Recovery recovery(&f.plan, folder);
            recovery.setDelay(0);
            QVERIFY(recovery.left().isEmpty());
            // Nothing to keep while the plan is as it was.
            recovery.writeNow();
            QVERIFY(!QFile::exists(recovery.ownFile()));
            f.plan.addFixture("Acme@Probe@1.gdtf", "", 0, 0);
            QTRY_VERIFY(QFile::exists(recovery.ownFile()));
            left = recovery.ownFile();
            // Another run sees it as in use while this one holds it.
            Recovery other(&f.plan, folder);
            QVERIFY(other.left().isEmpty());
            // A crash: the copy stays, its lock goes with the process.
            QFile::copy(left, left + ".kept");
        }
        QVERIFY(!QFile::exists(left)); // a normal quit leaves nothing
        QFile::rename(left + ".kept", left);

        Plan after(&f.library);
        Recovery recovery(&after, folder);
        QCOMPARE(recovery.left().size(), 1);
        const QVariantMap entry = recovery.left().first().toMap();
        QCOMPARE(entry.value("fixtures").toInt(), 1);
        QVERIFY(recovery.recover(entry.value("file").toString()));
        QCOMPARE(after.fixtureCount(), 1);
        QVERIFY(after.dirty());
        QVERIFY(recovery.left().isEmpty());
        QVERIFY(!QFile::exists(left));
        QVERIFY(QFile::exists(recovery.ownFile())); // kept again until saved
        QVERIFY(after.save(dir.path() + "/saved.lxplot"));
        QVERIFY(!QFile::exists(recovery.ownFile()));
    }

    void recentFilesListTheLatestFirst() {
        QTemporaryDir dir;
        auto *picker = new FakePicker;
        auto *library = new Library(dir.path() + "/library");
        Backend backend(picker, library);
        backend.forgetRecentFiles();
        library->loadNow(writeGdtf(library->folder()));
        backend.plan()->addFixture("Acme@Probe@1.gdtf", "", 0, 0);
        QVERIFY(backend.plan()->save(dir.path() + "/a.lxplot"));
        QVERIFY(backend.plan()->save(dir.path() + "/b.lxplot"));
        QCOMPARE(backend.recentFiles(), QStringList({dir.path() + "/b.lxplot", dir.path() + "/a.lxplot"}));
        QVERIFY(backend.openPath(dir.path() + "/a.lxplot"));
        QCOMPARE(backend.recentFiles().first(), dir.path() + "/a.lxplot");
        // A file gone since is said so, and dropped from the list.
        QFile::remove(dir.path() + "/b.lxplot");
        QVERIFY(!backend.openPath(dir.path() + "/b.lxplot"));
        QVERIFY(backend.messageIsError());
        QCOMPARE(backend.recentFiles(), QStringList({dir.path() + "/a.lxplot"}));
        // And it is still there for the next start.
        Backend next(new FakePicker, new Library(dir.path() + "/library"));
        QCOMPARE(next.recentFiles(), QStringList({dir.path() + "/a.lxplot"}));
        // Offered at the start: the last one still there.
        QCOMPARE(next.lastFile(), dir.path() + "/a.lxplot");
        QFile::remove(dir.path() + "/a.lxplot");
        QVERIFY(next.lastFile().isEmpty());
        backend.forgetRecentFiles();
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    // Needs a GPU-backed window (picking in 3D does), so it skips offscreen.
    // A 3D picture of a plan, for looking at by hand: LXPLOT_PLAN_SHOT=plan.lxplot and LXPLOT_SHOTS=folder.
    void stageShotOfAPlan() {
        if (qEnvironmentVariableIsEmpty("LXPLOT_PLAN_SHOT") || qEnvironmentVariableIsEmpty("LXPLOT_SHOTS"))
            QSKIP("LXPLOT_PLAN_SHOT and LXPLOT_SHOTS not set");
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        auto *library = new Library(dir.path() + "/library");
        // The fixtures it comes with, as the app has them.
        library->addMissing(":/conventional");
        // And those of a library of your own, LXPLOT_SHOT_LIBRARY=folder.
        if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOT_LIBRARY"))
            library->addMissing(qEnvironmentVariable("LXPLOT_SHOT_LIBRARY"));
        for (const QString &name : QDir(library->folder()).entryList({"*.gdtf"}))
            library->loadNow(library->folder() + "/" + name);
        Backend backend(new FakePicker, library);
        qmlRegisterType<PlanView>("Lxplot", 1, 0, "PlanView");
        qmlRegisterType<SheetView>("Lxplot", 1, 0, "SheetView");
        qmlRegisterType<TrussGeometry>("Lxplot", 1, 0, "TrussGeometry");
        qmlRegisterType<DrapeGeometry>("Lxplot", 1, 0, "DrapeGeometry");
        qmlRegisterType<PrismGeometry>("Lxplot", 1, 0, "PrismGeometry");
        qmlRegisterType<DetailGeometry>("Lxplot", 1, 0, "DetailGeometry");
        qmlRegisterType<PropLook>("Lxplot", 1, 0, "PropLook");
        qmlRegisterType<UnderlayGeometry>("Lxplot", 1, 0, "UnderlayGeometry");
        qmlRegisterUncreatableType<Plan>("Lxplot", 1, 0, "Plan", "owned by the backend");
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gobo", new GoboImages(library));
        engine.load(QUrl("qrc:/Main.qml"));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        if (!QSGRendererInterface::isApiRhiBased(window->rendererInterface()->graphicsApi()))
            QSKIP("no GPU-backed window here: run it with a display");
        Plan *plan = backend.plan();
        if (qEnvironmentVariable("LXPLOT_PLAN_SHOT") == "arrays") {
            // Two line arrays under a pipe, before a long wall built in pieces.
            plan->addPipe(-7000, 0, 7000, 0, 10300, "PA");
            plan->addLineArray("la-k2", 12, -4500, 0, 0, 10000);
            plan->addLineArray("db-v8", 8, 4500, 0, 0, 10000);
            auto line = [](double x1, double y1, double x2, double y2) {
                return QVariantMap{{"points", QVariantList{QPointF(x1, y1), QPointF(x2, y2)}}, {"closed", false}};
            };
            plan->addWalls({line(-12000, 6000, -4000, 6000), line(-4000, 6000, 4000, 6000), line(4000, 6000, 12000, 6000)}, 200, 9000, "wall", 0);
            const QString subs = plan->addSubs("la-ks28", 4, 2, -3500, -1500, 0);
            plan->setSubs(subs, "cardioid", true);
            plan->addSubs("db-sl-sub", 2, 1, 3500, -1500, 0);
            plan->addWalls({line(-8000, -3500, 8000, -3500)}, 1100, 1200, "barrier", 0);
            // A black drape behind, to tell the arrays from in a sketch.
            plan->addShape("drape", -9000, 2000, 9000, 2000);
            plan->clearSelection();
        } else if (qEnvironmentVariable("LXPLOT_PLAN_SHOT") == "gobo") {
            // Three spots in haze through a gobo, simulated (LXPLOT_SHOT_TYPE=a library file).
            const QString type = qEnvironmentVariable("LXPLOT_SHOT_TYPE");
            plan->addPipe(-4000, 0, 4000, 0, qEnvironmentVariable("LXPLOT_SHOT_HEIGHT", "7000").toDouble(), "LX1");
            // Something to fall on besides the floor: a drape behind, a riser on the right.
            plan->addShape("drape", -8000, 4000, 8000, 4000);
            if (qEnvironmentVariableIsEmpty("LXPLOT_SHOT_STAGE")) {
                plan->addShape("box", 1500, -3000, 4500, -500);
            } else {
                // A stage in two levels, the back one higher, beside the rig.
                for (const auto &[y0, y1, tall] : {std::tuple{-6000.0, -2000.0, 800.0}, std::tuple{-2000.0, 1000.0, 1400.0}}) {
                    const QString box = plan->addShape("box", -9000, y0, -2000, y1);
                    plan->select(box);
                    plan->setSelected("tall", tall);
                }
                plan->clearSelection();
            }
            // Something in the beam: LXPLOT_SHOT_BOX=x0,y0,x1,y1,tall (mm).
            if (const QStringList b = qEnvironmentVariable("LXPLOT_SHOT_BOX").split(','); b.size() == 5) {
                const QString box = plan->addShape("box", b[0].toDouble(), b[1].toDouble(), b[2].toDouble(), b[3].toDouble());
                plan->select(box);
                plan->setSelected("tall", b[4].toDouble());
                plan->clearSelection();
            }
            // Models standing in the light: LXPLOT_SHOT_PROPS=1.
            if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOT_PROPS")) {
                const QStringList models{"person", "guitarist", "drummer", "singer", "keyboardist", "lectern", "chair", "person-seated",
                                         "table", "round-table", "high-table", "music-stand", "armchair", "stool", "person-mic"};
                for (int i = 0; i < models.size(); ++i)
                    plan->addProp(models[i], (i % 5 - 2) * 1800.0, -1500.0 - (i / 5) * 1800.0, 0);
                plan->clearSelection();
            }
            // A model from a file, in the middle: LXPLOT_SHOT_MODEL=<path>.
            if (const QString file = qEnvironmentVariable("LXPLOT_SHOT_MODEL"); !file.isEmpty()) {
                const QString id = plan->importModel(file);
                QVERIFY2(!id.isEmpty(), qPrintable(file));
                const QVector3D size = Props::size(id);
                qInfo("MODEL %s %.0f x %.0f x %.0f mm", qPrintable(id), size.x(), size.y(), size.z());
                plan->addProp(id, 0, -1500, 0);
                plan->clearSelection();
            }
            QStringList spots;
            const int count = std::max(1, qEnvironmentVariableIntValue("LXPLOT_SHOT_COUNT") ?: 3);
            for (int i = 0; i < count; ++i) {
                const QString uuid = plan->addFixture(type, QString(), (i - (count - 1) / 2.0) * (count > 3 ? 7000.0 / (count - 1) : 3000), 0);
                QVERIFY2(!uuid.isEmpty(), qPrintable(type));
                spots << uuid;
            }
            window->setProperty("mode", 2);
            backend.simulator()->setActive(true);
            plan->clearSelection(); // the last one added is selected, and a click with Shift would take it out
            for (const QString &uuid : spots)
                plan->select(uuid, true);
            backend.simulator()->set("dimmer", 1.0);
            backend.simulator()->set("tilt", qEnvironmentVariable("LXPLOT_SHOT_TILT", "25").toDouble());
            backend.simulator()->set("gobo", qEnvironmentVariableIntValue("LXPLOT_SHOT_GOBO") ?: 3);
            if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOT_ZOOM"))
                backend.simulator()->set("zoom", qEnvironmentVariable("LXPLOT_SHOT_ZOOM").toDouble());
            // Aimed at a point of the scene, LXPLOT_SHOT_AIM=x,y,z (centimetres, Y up).
            if (const QStringList aim = qEnvironmentVariable("LXPLOT_SHOT_AIM").split(','); aim.size() == 3)
                QVERIFY(backend.simulator()->aimAt(QVector3D(aim[0].toFloat(), aim[1].toFloat(), aim[2].toFloat())));
            plan->clearSelection();
        } else {
            QVERIFY(plan->load(qEnvironmentVariable("LXPLOT_PLAN_SHOT")));
        }
        window->setProperty("mode", 2);
        QTest::qWait(1500);
        // How fast it draws, simulated: LXPLOT_SHOT_PERF=part of a type's name,
        // those fixtures lit through a gobo, the camera turning; frames a second
        // with LXPLOT_SHOT_SHADOWS beams shadowed (16 unless set).
        if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOT_PERF")) {
            QStringList lit;
            for (const Fixture &f : plan->fixtures())
                if (f.type.contains(qEnvironmentVariable("LXPLOT_SHOT_PERF"), Qt::CaseInsensitive))
                    lit << f.uuid;
            backend.simulator()->setActive(true);
            plan->selectFixtures(lit);
            backend.simulator()->set("dimmer", 1.0);
            backend.simulator()->set("gobo", qEnvironmentVariableIntValue("LXPLOT_SHOT_GOBO") ?: 3);
            plan->clearSelection();
            if (auto *atlas = window->findChild<QObject *>("shadowAtlas"); atlas && qEnvironmentVariableIsSet("LXPLOT_SHOT_SHADOWS"))
                atlas->setProperty("most", qEnvironmentVariableIntValue("LXPLOT_SHOT_SHADOWS"));
            QTest::qWait(1500);
            auto *camera = window->findChild<QObject *>("camera3d");
            QVERIFY(camera);
            int frames = 0;
            QObject::connect(window, &QQuickWindow::frameSwapped, window, [&] { ++frames; });
            QElapsedTimer clock;
            clock.start();
            const QVector3D turn = camera->property("eulerRotation").value<QVector3D>();
            for (int i = 0; i < 120; ++i) {
                camera->setProperty("eulerRotation", QVariant::fromValue(turn + QVector3D(0, (i % 2) * 0.05f, 0)));
                const int before = frames;
                window->update();
                QTest::qWaitFor([&] { return frames > before; }, 2000);
            }
            qDebug("PERF %d fixtures lit, %d frames in %lld ms: %.1f fps", int(lit.size()), frames, clock.elapsed(),
                   frames * 1000.0 / std::max<qint64>(1, clock.elapsed()));
            window->grabWindow().save(qEnvironmentVariable("LXPLOT_SHOTS") + "/perf.png");
            return;
        }
        window->grabWindow().save(qEnvironmentVariable("LXPLOT_SHOTS") + "/plan3d.png");
        window->setProperty("sketch3d", true);
        // In black and white: LXPLOT_SHOT_MONO=1.
        if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOT_MONO"))
            window->setProperty("sketchMono", true);
        // By hand: LXPLOT_SHOT_HAND=0 to 2.
        if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOT_HAND"))
            window->setProperty("sketchHand", qEnvironmentVariable("LXPLOT_SHOT_HAND").toDouble());
        // Hatched: LXPLOT_SHOT_HATCH=0 to 1.
        if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOT_HATCH"))
            window->setProperty("sketchHatch", qEnvironmentVariable("LXPLOT_SHOT_HATCH").toDouble());
        QTest::qWait(800);
        window->grabWindow().save(qEnvironmentVariable("LXPLOT_SHOTS") + "/plan3d-sketch.png");
        // Nearer: LXPLOT_SHOT_AT=x,y,z (scene units, 10 mm) looked at from LXPLOT_SHOT_FROM=pitch,yaw,distance.
        if (const QStringList at = qEnvironmentVariable("LXPLOT_SHOT_AT").split(','), from = qEnvironmentVariable("LXPLOT_SHOT_FROM").split(',');
            at.size() == 3 && from.size() == 3) {
            QObject *orbit = window->findChild<QObject *>("orbit"), *camera = window->findChild<QObject *>("camera3d");
            QVERIFY(orbit && camera);
            orbit->setProperty("position", QVector3D(at[0].toFloat(), at[1].toFloat(), at[2].toFloat()));
            orbit->setProperty("eulerRotation", QVector3D(from[0].toFloat(), from[1].toFloat(), 0));
            camera->setProperty("position", QVector3D(0, 0, from[2].toFloat()));
            QTest::qWait(600);
            window->grabWindow().save(qEnvironmentVariable("LXPLOT_SHOTS") + "/plan3d-near-sketch.png");
            // And as a page of the PDF: LXPLOT_SHOT_PDF=1.
            if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOT_PDF")) {
                QObject *add = window->findChild<QObject *>("shotAdd");
                QVERIFY(add);
                QVERIFY(QMetaObject::invokeMethod(add, "clicked"));
                QTest::qWait(3000);
                QVERIFY(plan->exportPdf(qEnvironmentVariable("LXPLOT_SHOTS") + "/plan.pdf"));
            }
            window->setProperty("sketch3d", false);
            QTest::qWait(600);
            if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOT_FLIP"))
                if (QObject *view3d = window->findChild<QObject *>("view3d"))
                    view3d->parent()->setProperty("shadowFlip", qEnvironmentVariable("LXPLOT_SHOT_FLIP").toDouble());
            window->grabWindow().save(qEnvironmentVariable("LXPLOT_SHOTS") + "/plan3d-window.png");
            // The plan too, from above: LXPLOT_SHOT_PLAN=1.
            if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOT_PLAN")) {
                window->setProperty("mode", 0);
                QTest::qWait(800);
                window->grabWindow().save(qEnvironmentVariable("LXPLOT_SHOTS") + "/plan2d.png");
                window->setProperty("mode", 2);
                QTest::qWait(800);
            }
            // The 3D view alone, the programmer out of the way.
            if (QObject *panel = window->findChild<QObject *>("simPanel"))
                panel->setProperty("visible", false);
            QTest::qWait(300);
            {
                auto *view3d = window->findChild<QQuickItem *>("view3d");
                const QRectF r = view3d ? view3d->mapRectToScene(view3d->boundingRect()) : QRectF();
                const qreal dpr = window->devicePixelRatio();
                window->grabWindow().copy(QRectF(r.topLeft() * dpr, r.size() * dpr).toRect())
                    .save(qEnvironmentVariable("LXPLOT_SHOTS") + "/plan3d-near.png");
            }
        }
        plan->clearSelection();
    }

    void stageDragsFixtures() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        auto *library = new Library(dir.path() + "/library");
        Backend backend(new FakePicker, library);
        library->loadNow(writeGdtf(library->folder()));
        qmlRegisterType<PlanView>("Lxplot", 1, 0, "PlanView");
        qmlRegisterType<SheetView>("Lxplot", 1, 0, "SheetView");
        qmlRegisterType<TrussGeometry>("Lxplot", 1, 0, "TrussGeometry");
        qmlRegisterType<DrapeGeometry>("Lxplot", 1, 0, "DrapeGeometry");
        qmlRegisterType<PrismGeometry>("Lxplot", 1, 0, "PrismGeometry");
        qmlRegisterType<DetailGeometry>("Lxplot", 1, 0, "DetailGeometry");
        qmlRegisterType<PropLook>("Lxplot", 1, 0, "PropLook");
        qmlRegisterType<UnderlayGeometry>("Lxplot", 1, 0, "UnderlayGeometry");
        qmlRegisterUncreatableType<Plan>("Lxplot", 1, 0, "Plan", "owned by the backend");
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        if (!QSGRendererInterface::isApiRhiBased(window->rendererInterface()->graphicsApi()))
            QSKIP("no GPU-backed window here: run it with a display");
        Plan *plan = backend.plan();
        plan->addPipe(-3000, 0, 3000, 0, 6000);
        const QString uuid = plan->addFixture("Acme@Probe@1.gdtf", "Basic", 0, 0);
        plan->clearSelection();
        window->setProperty("mode", 2);
        auto *view3d = item(window->contentItem(), "view3d");
        QTRY_VERIFY(view3d && view3d->isVisible());
        QTest::qWait(500);
        // Picking works on what was last rendered.
        window->grabWindow();
        const Fixture hung = plan->fixtures().first();
        auto screenOf = [&](const QVector3D &p) {
            QVector3D v;
            QMetaObject::invokeMethod(view3d, "mapFrom3DScene", Q_RETURN_ARG(QVector3D, v), Q_ARG(QVector3D, p));
            return view3d->mapToScene(QPointF(v.x(), v.y())).toPoint();
        };
        // Grabbed by its body, a little under where it hangs from.
        const QPoint grabAt = screenOf(QVector3D(hung.pos.x() / 10, hung.z / 10 - 12, -hung.pos.y() / 10));
        QTest::mousePress(window, Qt::LeftButton, {}, grabAt);
        for (int i = 1; i <= 8; ++i)
            QTest::mouseMove(window, grabAt + QPoint(i * 10, 0));
        QTest::mouseRelease(window, Qt::LeftButton, {}, grabAt + QPoint(80, 0));
        const Fixture moved = plan->fixtures().first();
        QVERIFY2(moved.pos.x() > hung.pos.x() + 100, qPrintable(QString::number(moved.pos.x() - hung.pos.x())));
        QCOMPARE(moved.pipe, hung.pipe);
        QCOMPARE(plan->selection(), QStringList{uuid});
        // Shift raises it off the pipe, and it stays up there (picked where it is drawn now).
        QTest::qWait(200);
        window->grabWindow();
        const QPoint again = screenOf(QVector3D(moved.pos.x() / 10, moved.z / 10 - 12, -moved.pos.y() / 10));
        QTest::mousePress(window, Qt::LeftButton, Qt::ShiftModifier, again);
        for (int i = 1; i <= 8; ++i)
            QTest::mouseMove(window, again + QPoint(0, i * 10));
        QTest::mouseRelease(window, Qt::LeftButton, Qt::ShiftModifier, again + QPoint(0, 80));
        QVERIFY2(plan->fixtures().first().z < moved.z - 100, qPrintable(QString::number(plan->fixtures().first().z)));
        QVERIFY(plan->fixtures().first().pipe.isEmpty());
    }

    // The programmer floats over the 3D view: a click on it, on a color or
    // between its controls, is its own and does not go on to the view under
    // it, where a click on nothing clears the selection.
    void simulatorPanelKeepsTheSelection() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        auto *library = new Library(dir.path() + "/library");
        Backend backend(new FakePicker, library);
        library->addMissing(":/conventional");
        const QString zoom = "Oxo@ColorZoom_180_W@LXCAD_1.gdtf";
        library->loadNow(library->folder() + "/" + zoom);
        qmlRegisterType<PlanView>("Lxplot", 1, 0, "PlanView");
        qmlRegisterType<SheetView>("Lxplot", 1, 0, "SheetView");
        qmlRegisterType<TrussGeometry>("Lxplot", 1, 0, "TrussGeometry");
        qmlRegisterType<DrapeGeometry>("Lxplot", 1, 0, "DrapeGeometry");
        qmlRegisterType<PrismGeometry>("Lxplot", 1, 0, "PrismGeometry");
        qmlRegisterType<DetailGeometry>("Lxplot", 1, 0, "DetailGeometry");
        qmlRegisterType<PropLook>("Lxplot", 1, 0, "PropLook");
        qmlRegisterType<UnderlayGeometry>("Lxplot", 1, 0, "UnderlayGeometry");
        qmlRegisterUncreatableType<Plan>("Lxplot", 1, 0, "Plan", "owned by the backend");
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        if (!QSGRendererInterface::isApiRhiBased(window->rendererInterface()->graphicsApi()))
            QSKIP("no GPU-backed window here: run it with a display");
        Plan *plan = backend.plan();
        plan->addPipe(-3000, 0, 3000, 0, 6000);
        const QString uuid = plan->addFixture(zoom, "6 CH", 0, 0);
        window->setProperty("mode", 2);
        backend.simulator()->setActive(true);
        plan->select(uuid);
        QQuickItem *red = nullptr;
        QTRY_VERIFY((red = item(window->contentItem(), "simColor_2")) && red->isVisible());
        QTest::qWait(300);
        window->grabWindow();
        QTest::mouseClick(window, Qt::LeftButton, {}, red->mapToScene(QPointF(red->width() / 2, red->height() / 2)).toPoint());
        QCOMPARE(plan->selection(), QStringList{uuid});
        QCOMPARE(backend.simulator()->values().value("color").toString(), QString("#ff0000"));
        // Between two colors, on the panel itself.
        auto *orange = item(window->contentItem(), "simColor_3");
        QVERIFY(orange);
        const QPointF a = red->mapToScene(QPointF(red->width(), red->height() / 2));
        const QPointF b = orange->mapToScene(QPointF(0, orange->height() / 2));
        QTest::mouseClick(window, Qt::LeftButton, {}, ((a + b) / 2).toPoint());
        QCOMPARE(plan->selection(), QStringList{uuid});
        QCOMPARE(backend.simulator()->values().value("color").toString(), QString("#ff0000"));
        QTest::mouseClick(window, Qt::LeftButton, {}, orange->mapToScene(QPointF(orange->width() / 2, orange->height() / 2)).toPoint());
        QCOMPARE(plan->selection(), QStringList{uuid});
        QCOMPARE(backend.simulator()->values().value("color").toString(), QString("#ff7a00"));
        backend.simulator()->setActive(false);
    }

    // A line array selected: the inspector shows its cabinets, angles and weight; the plan draws them.
    void windowShowsALineArray() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        auto *library = new Library(dir.path() + "/library");
        Backend backend(new FakePicker, library);
        qmlRegisterType<PlanView>("Lxplot", 1, 0, "PlanView");
        qmlRegisterType<SheetView>("Lxplot", 1, 0, "SheetView");
        qmlRegisterType<TrussGeometry>("Lxplot", 1, 0, "TrussGeometry");
        qmlRegisterType<DrapeGeometry>("Lxplot", 1, 0, "DrapeGeometry");
        qmlRegisterType<PrismGeometry>("Lxplot", 1, 0, "PrismGeometry");
        qmlRegisterType<DetailGeometry>("Lxplot", 1, 0, "DetailGeometry");
        qmlRegisterType<PropLook>("Lxplot", 1, 0, "PropLook");
        qmlRegisterType<UnderlayGeometry>("Lxplot", 1, 0, "UnderlayGeometry");
        qmlRegisterUncreatableType<Plan>("Lxplot", 1, 0, "Plan", "owned by the backend");
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        window->setProperty("mode", 0);
        window->setProperty("plotView", "top");
        Plan *plan = backend.plan();
        plan->addPipe(-6000, 0, 6000, 0, 10200, "Front");
        const QString left = plan->addLineArray("la-k2", 12, -4000, 0, 0, 10000);
        plan->addLineArray("db-v8", 8, 4000, 0, 0, 10000);
        auto *planView = item(window->contentItem(), "planView");
        QVERIFY(planView);
        planView->setProperty("pxPerMeter", 45.0);
        planView->setProperty("centerX", 0.0);
        planView->setProperty("centerY", 0.0);
        plan->select(left);
        QTRY_VERIFY(item(window->contentItem(), "lineArraySection") && item(window->contentItem(), "lineArraySection")->isVisible());
        QVERIFY(item(window->contentItem(), "arraySplay0") && item(window->contentItem(), "arraySplay0")->isVisible());
        QVERIFY(!item(window->contentItem(), "shapeWidth")->isVisible());
        if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOTS")) {
            QTest::qWait(300);
            window->grabWindow().save(qEnvironmentVariable("LXPLOT_SHOTS") + "/linearray-top.png");
            window->setProperty("plotView", "side");
            QTest::qWait(300);
            window->grabWindow().save(qEnvironmentVariable("LXPLOT_SHOTS") + "/linearray-side.png");
            window->setProperty("plotView", "front");
            QTest::qWait(300);
            window->grabWindow().save(qEnvironmentVariable("LXPLOT_SHOTS") + "/linearray-front.png");
        }
        // Subs flown and put back by their box in the inspector, which shows each as it is.
        const QString subs = plan->addSubs("la-ks28", 4, 2, 0, 0, 0);
        QTRY_VERIFY(item(window->contentItem(), "subFlown") && item(window->contentItem(), "subFlown")->isVisible());
        auto toggle = [&](const char *name) {
            auto *box = item(window->contentItem(), name);
            QMetaObject::invokeMethod(box, "toggle");
            QMetaObject::invokeMethod(box, "toggled");
        };
        for (int round = 0; round < 2; ++round) {
            QVERIFY(!item(window->contentItem(), "subFlown")->property("checked").toBool());
            toggle("subFlown");
            QCOMPARE(plan->lineArrayInfo(subs, 0).value("count").toInt(), 8);
            QTRY_VERIFY(item(window->contentItem(), "arrayFlown")->isVisible());
            QVERIFY(item(window->contentItem(), "arrayFlown")->property("checked").toBool());
            if (round == 0 && !qEnvironmentVariableIsEmpty("LXPLOT_SHOTS")) {
                plan->setLineArray(subs, "cardioid", true);
                for (const char *view : {"top", "side", "front"}) {
                    window->setProperty("plotView", view);
                    QTest::qWait(300);
                    window->grabWindow().save(qEnvironmentVariable("LXPLOT_SHOTS") + "/flownsubs-" + view + ".png");
                }
            }
            toggle("arrayFlown");
            QTRY_VERIFY(item(window->contentItem(), "subFlown")->isVisible());
        }
        QCOMPARE(plan->subInfo(subs, 0).value("cabinets").toInt(), 8);
        for (const QString &w : std::as_const(warnings))
            QVERIFY2(!w.contains("Inspector.qml") && !w.contains("Main.qml"), qPrintable(w));
    }

    // A line array: a maker's cabinets hung in a J from their frame, its weight on the truss it hangs from.
    void previewSideShowsALineArrayCurve() {
        QTemporaryDir dir;
        Library library(dir.path());
        Plan plan(&library);
        const QString uuid = plan.addLineArray("la-k2", 12, 0, 0, 0, 10000);
        // From the side, how far across its cabinets reach on the page.
        auto reach = [&](double splay) {
            for (int i = 0; i < 11; ++i)
                plan.setArraySplay(uuid, i, splay);
            QImage page(800, 800, QImage::Format_RGB32);
            page.fill(Qt::white);
            QPainter painter(&page);
            // Elevation mm (across, up) to the page: 1:20, up the page, the floor near its foot.
            plan.paintSketch3d(painter, QRectF(0, 0, 800, 800), 1, "side", QTransform(0.05, 0, 0, -0.05, 400, 750), 0);
            painter.end();
            if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOTS"))
                page.save(qEnvironmentVariable("LXPLOT_SHOTS") + QString("/preview-side-%1.png").arg(splay));
            int left = 800, right = -1;
            for (int y = 0; y < 800; ++y)
                for (int x = 0; x < 800; ++x)
                    if (qGray(page.pixel(x, y)) < 200) {
                        left = std::min(left, x);
                        right = std::max(right, x);
                    }
            return right - left;
        };
        const int straight = reach(0), curved = reach(5);
        QVERIFY(straight > 0);
        // Its J reaches back as far again as it is deep, and more.
        QVERIFY2(curved > straight * 1.5, qPrintable(QString("%1 vs %2").arg(curved).arg(straight)));
    }

    void propsStandAndTravel() {
        QTemporaryDir dir;
        Library library(dir.path());
        Plan plan(&library);
        // A 1 m stage; someone on it, a chair beside it.
        const QString deck = plan.addShape("box", -3000, -2000, 3000, 2000);
        plan.select(deck);
        plan.setSelected("stage", true);
        const QString someone = plan.addProp("person", 0, 0, 0);
        const QString chair = plan.addProp("chair", 5000, -4000, 90);
        QVERIFY(!someone.isEmpty() && !chair.isEmpty());
        QVERIFY(plan.addProp("nothing", 0, 0).isEmpty());
        const auto find = [&](const Plan &p, const QString &uuid) {
            return *std::find_if(p.tapes().cbegin(), p.tapes().cend(), [&](const Tape &t) { return t.uuid == uuid; });
        };
        const Tape person = find(plan, someone);
        QVERIFY(person.isProp() && person.isDetailed());
        QCOMPARE(person.base, 1000.0);
        QVERIFY(person.tall > 1650 && person.tall < 1850);
        QVERIFY(std::abs(find(plan, chair).rotation - 90) < 0.01);
        // Picked anywhere on it from above, not on its box's unseen edge alone, over a pipe above it too.
        const QString over = plan.addPipe(-2000, 0, 2000, 0, 6000);
        QCOMPARE(plan.itemAt(0, 0, 20), someone);
        QCOMPARE(plan.itemAt(50, 40, 20), someone);
        QCOMPARE(plan.itemAt(1500, 0, 20), over);
        // And in a front elevation.
        QCOMPARE(plan.itemInView("front", 0, 1900, 20), someone);
        // Every model has a shape, the right way up, facing the audience.
        QVERIFY(plan.propModels().size() >= PropModel::all().size());
        for (const PropModel &m : PropModel::all()) {
            const PropShape &s = Props::shape(m.id);
            qsizetype triangles = 0;
            for (const PropShape::Mesh &part : s.parts) {
                triangles += part.triangles.size();
                QCOMPARE(part.normals.size(), part.points.size());
            }
            QVERIFY2(triangles > 0 && !s.plan.isEmpty(), qPrintable(m.id));
            QVERIFY2(s.size.x() > 100 && s.size.y() > 100 && s.size.z() > 300, qPrintable(m.id));
        }
        // In the 3D view in detail, with its colors.
        const QVariantList detailed = plan.detailed(plan.revision());
        QCOMPARE(detailed.size(), 2);
        QCOMPARE(detailed.first().toMap().value("kind").toString(), QString("prop"));
        QVERIFY(detailed.first().toMap().value("parts").toList().size() >= 3);
        // Another model: its own size, where it stood.
        plan.setPropModel(someone, "drummer");
        QVERIFY(find(plan, someone).size().width() > 1200);
        QVERIFY(find(plan, someone).middle().manhattanLength() < 1);
        // Kept in the file and in MVR, the same model, size, place and turn.
        QVERIFY(plan.save(dir.path() + "/props.lxplot"));
        Plan again(&library);
        QVERIFY(again.load(dir.path() + "/props.lxplot"));
        QCOMPARE(find(again, someone).propModel, QString("drummer"));
        const QString mvr = dir.path() + "/props.mvr";
        QVERIFY(plan.exportMvr(mvr));
        Plan back(&library);
        QVERIFY(back.importMvr(mvr));
        for (const QString &uuid : {someone, chair}) {
            const Tape a = find(plan, uuid), b = find(back, uuid);
            QCOMPARE(b.propModel, a.propModel);
            QVERIFY(std::abs(b.size().width() - a.size().width()) < 1.5);
            QVERIFY(std::abs(b.tall - a.tall) < 1.5);
            QVERIFY(std::abs(b.base - a.base) < 1);
            QVERIFY(QLineF(b.middle(), a.middle()).length() < 1);
            QVERIFY(std::abs(std::remainder(b.rotation - a.rotation, 360.0)) < 0.1);
        }
        // Drawn on the plan and in a sketch without fault.
        QImage image(800, 600, QImage::Format_ARGB32);
        image.fill(Qt::white);
        QPainter painter(&image);
        plan.paintSketch3d(painter, QRectF(0, 0, 800, 600), 4);
        painter.end();
        // A 3D page in black and white: no colour left, kept in the file, undone.
        plan.setSketchMono(true);
        QImage mono(800, 600, QImage::Format_ARGB32);
        mono.fill(Qt::white);
        QPainter monoPainter(&mono);
        plan.paintSketch3d(monoPainter, QRectF(0, 0, 800, 600), 4);
        monoPainter.end();
        const auto coloured = [](const QImage &picture) {
            int n = 0;
            for (int y = 0; y < picture.height(); y += 3)
                for (int x = 0; x < picture.width(); x += 3) {
                    const QColor c = picture.pixelColor(x, y);
                    n += std::max({c.red(), c.green(), c.blue()}) - std::min({c.red(), c.green(), c.blue()}) > 12;
                }
            return n;
        };
        QVERIFY(coloured(image) > 0);
        QCOMPARE(coloured(mono), 0);
        QVERIFY(plan.save(dir.path() + "/mono.lxplot"));
        Plan monoAgain(&library);
        QVERIFY(monoAgain.load(dir.path() + "/mono.lxplot"));
        QVERIFY(monoAgain.sketchMono());
        plan.undo();
        QVERIFY(!plan.sketchMono());
    }

    void modelsImportFromFiles() {
        QTemporaryDir dir;
        Library library(dir.path());
        Plan plan(&library);
        const auto write = [&](const QString &name, const QByteArray &data) {
            QFile f(dir.path() + "/" + name);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(data);
        };
        const auto find = [](const Plan &p, const QString &uuid) {
            return *std::find_if(p.tapes().cbegin(), p.tapes().cend(), [&](const Tape &t) { return t.uuid == uuid; });
        };
        const auto sizeOf = [](const QString &id) { return Props::size(id); };
        // A 0.5 × 0.4 m table 0.75 m high in OBJ, metres and Y up, two objects.
        write("table.obj",
              "o top\nv -0.25 0.70 -0.2\nv 0.25 0.70 -0.2\nv 0.25 0.75 -0.2\nv -0.25 0.75 -0.2\n"
              "v -0.25 0.70 0.2\nv 0.25 0.70 0.2\nv 0.25 0.75 0.2\nv -0.25 0.75 0.2\n"
              "f 1 2 3 4\nf 5 8 7 6\nf 1 5 6 2\nf 2 6 7 3\nf 3 7 8 4\nf 4 8 5 1\n"
              "o leg\nv -0.02 0 -0.02\nv 0.02 0 -0.02\nv 0 0.7 0.02\nf 9/1 10/1 11/1\n");
        const QString obj = plan.importModel(dir.path() + "/table.obj");
        QVERIFY(!obj.isEmpty());
        QVERIFY(std::abs(sizeOf(obj).x() - 500) < 1 && std::abs(sizeOf(obj).y() - 400) < 1 && std::abs(sizeOf(obj).z() - 750) < 1);
        QCOMPARE(Props::name(obj), QString("table"));
        QVERIFY(Props::shape(obj).plan.size() == 2);
        // The same, imported twice: one model.
        QCOMPARE(plan.importModel(dir.path() + "/table.obj"), obj);
        // Binary STL, in mm, Z up: one triangle standing 900 high.
        {
            QByteArray stl(80, '\0');
            const quint32 n = 1;
            stl.append(reinterpret_cast<const char *>(&n), 4);
            const float v[12] = {0, 0, 1, 0, 0, 0, 500, 0, 0, 100, 0, 900};
            stl.append(reinterpret_cast<const char *>(v), 48);
            stl.append(2, '\0');
            write("tri.stl", stl);
        }
        const QString stl = plan.importModel(dir.path() + "/tri.stl");
        QVERIFY(!stl.isEmpty());
        QVERIFY(std::abs(sizeOf(stl).x() - 500) < 1 && std::abs(sizeOf(stl).z() - 900) < 1);
        // Collada as SketchUp writes it: inches, Z up, a node moving its geometry.
        write("chair.dae",
              "<?xml version=\"1.0\"?>\n"
              "<COLLADA xmlns=\"http://www.collada.org/2005/11/COLLADASchema\" version=\"1.4.1\">\n"
              " <asset><unit meter=\"0.0254\" name=\"inch\"/><up_axis>Z_UP</up_axis></asset>\n"
              " <library_geometries><geometry id=\"g\"><mesh>\n"
              "  <source id=\"g-pos\"><float_array id=\"g-arr\" count=\"12\">0 0 0 10 0 0 10 10 0 0 0 30</float_array>\n"
              "   <technique_common><accessor source=\"#g-arr\" count=\"4\" stride=\"3\"/></technique_common></source>\n"
              "  <vertices id=\"g-v\"><input semantic=\"POSITION\" source=\"#g-pos\"/></vertices>\n"
              "  <triangles count=\"2\"><input semantic=\"VERTEX\" source=\"#g-v\" offset=\"0\"/><input semantic=\"NORMAL\" source=\"#g-v\" offset=\"1\"/><p>0 0 1 1 2 2 0 0 1 1 3 3</p></triangles>\n"
              " </mesh></geometry></library_geometries>\n"
              " <library_visual_scenes><visual_scene id=\"s\"><node><translate>5 0 0</translate><instance_geometry url=\"#g\"/></node></visual_scene></library_visual_scenes>\n"
              " <scene><instance_visual_scene url=\"#s\"/></scene>\n"
              "</COLLADA>\n");
        const QString dae = plan.importModel(dir.path() + "/chair.dae");
        QVERIFY(!dae.isEmpty());
        QVERIFY(std::abs(sizeOf(dae).x() - 254) < 1 && std::abs(sizeOf(dae).y() - 254) < 1 && std::abs(sizeOf(dae).z() - 762) < 1);
        // glTF binary, metres, Y up.
        {
            Glb::Mesh m;
            m.points = {QVector3D(0, 0, 0), QVector3D(1, 0, 0), QVector3D(0, 2, 0)};
            m.triangles = {0, 1, 2};
            write("thing.glb", Glb::write(m, Qt::gray));
        }
        const QString glb = plan.importModel(dir.path() + "/thing.glb");
        QVERIFY(!glb.isEmpty());
        QVERIFY(std::abs(sizeOf(glb).x() - 1000) < 1 && std::abs(sizeOf(glb).z() - 2000) < 1);
        // What can't be read, said.
        write("model.skp", "SketchUp");
        QSignalSpy failed(&plan, &Plan::failed);
        QVERIFY(plan.importModel(dir.path() + "/model.skp").isEmpty());
        QVERIFY(failed.count() == 1 && failed.first().first().toString().contains("Collada"));
        // Listed with the others, put down, kept in the file and in MVR.
        const QVariantList models = plan.propModels();
        QVERIFY(std::any_of(models.cbegin(), models.cend(), [&](const QVariant &v) { return v.toMap().value("id") == obj; }));
        const QString uuid = plan.addProp(obj, 2000, 1000, 0);
        QVERIFY(!uuid.isEmpty());
        QVERIFY(std::abs(find(plan, uuid).tall - 750) < 1);
        QVERIFY(plan.save(dir.path() + "/imported.lxplot"));
        QFile saved(dir.path() + "/imported.lxplot");
        QVERIFY(saved.open(QIODevice::ReadOnly));
        const QJsonObject meshes = QJsonDocument::fromJson(saved.readAll()).object().value("propMeshes").toObject();
        QCOMPARE(meshes.keys(), QStringList{obj});
        // Its data makes the same shape again under another id.
        QVERIFY(Props::addImportedData("imported-again", "again", Props::importedData(obj)));
        QVERIFY((Props::size("imported-again") - sizeOf(obj)).length() < 0.5f);
        Plan again(&library);
        QVERIFY(again.load(dir.path() + "/imported.lxplot"));
        QCOMPARE(find(again, uuid).propModel, obj);
        QVERIFY(plan.exportMvr(dir.path() + "/imported.mvr"));
        Plan back(&library);
        QVERIFY(back.importMvr(dir.path() + "/imported.mvr"));
        QCOMPARE(find(back, uuid).propModel, obj);
        QVERIFY(std::abs(find(back, uuid).tall - 750) < 1.5);
        QCOMPARE(plan.detailed(plan.revision()).first().toMap().value("kind").toString(), QString("prop"));
        // Materials: an OBJ's .mtl, a colour and a picture on its places.
        {
            QImage picture(64, 64, QImage::Format_RGB32);
            picture.fill(Qt::red);
            QVERIFY(picture.save(dir.path() + "/oak.png"));
        }
        write("crate.mtl", "newmtl oak\nKd 1 1 1\nmap_Kd oak.png\nnewmtl paint\nKd 0 0 1\n");
        write("crate.obj", "mtllib crate.mtl\nv 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nv 0 0 1\nvt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\n"
                           "usemtl oak\nf 1/1 2/2 3/3 4/4\nusemtl paint\nf 1 2 5\n");
        const QString crate = plan.importModel(dir.path() + "/crate.obj");
        QVERIFY(!crate.isEmpty());
        const PropShape &looks = Props::shape(crate);
        QCOMPARE(looks.looks.size(), 3); // oak, paint, and plain for what has none
        QVERIFY(!looks.looks[0].image.isEmpty() && looks.looks[1].image.isEmpty());
        QCOMPARE(looks.looks[1].color, QColor(0, 0, 255));
        QVERIFY(looks.looks[0].average.red() > 200 && looks.looks[0].average.blue() < 60);
        QCOMPARE(looks.surfaces[0].triangles.size(), 6);
        QCOMPARE(looks.surfaces[0].uvs.size(), 6);
        // In the 3D view: one part a look, the picture's on its own.
        const QString crateProp = plan.addProp(crate, -3000, 0, 0);
        QVariantList parts;
        for (const QVariant &d : plan.detailed(plan.revision()))
            if (d.toMap().value("uuid") == crateProp)
                parts = d.toMap().value("parts").toList();
        QCOMPARE(parts.size(), 2);
        QVERIFY(parts[0].toMap().value("pictured").toBool() && !parts[1].toMap().value("pictured").toBool());
        // In a sketch: the picture's average colour, the plain one's own.
        QVERIFY(QColor(parts[0].toMap().value("average").toString()).red() > 200);
        QCOMPARE(QColor(parts[1].toMap().value("average").toString()), QColor(0, 0, 255));
        const QColor oak = Props::lookImage(crate, 0).pixelColor(10, 10);
        QVERIFY(oak.red() > 240 && oak.green() < 15 && oak.blue() < 15); // a JPEG now
        // Kept with them, and read back from MVR with them.
        QVERIFY(Props::addImportedData("imported-crate-again", "crate", Props::importedData(crate)));
        QCOMPARE(Props::shape("imported-crate-again").looks.size(), 3);
        QVERIFY(!Props::shape("imported-crate-again").looks[0].image.isEmpty());
        QVERIFY(plan.exportMvr(dir.path() + "/crate.mvr"));
        {
            const QByteArray glb = Zip::read(dir.path() + "/crate.mvr", [&] {
                for (const QString &name : Zip::list(dir.path() + "/crate.mvr"))
                    if (name.startsWith("lxplot_prop_" + crate))
                        return name;
                return QString();
            }());
            const Glb::Mesh mesh = Glb::parse(glb);
            QVERIFY(mesh.materials.size() >= 2);
            QVERIFY(std::any_of(mesh.materials.cbegin(), mesh.materials.cend(), [](const Glb::Material &m) { return !m.image.isEmpty(); }));
            QCOMPARE(mesh.uvs.size(), mesh.points.size());
        }
        // Collada's material by its effect: a diffuse colour, a picture by sampler and surface.
        write("box.dae", "<?xml version=\"1.0\"?>\n"
              "<COLLADA xmlns=\"http://www.collada.org/2005/11/COLLADASchema\" version=\"1.4.1\">\n"
              " <asset><unit meter=\"1\"/><up_axis>Z_UP</up_axis></asset>\n"
              " <library_images><image id=\"img\"><init_from>oak.png</init_from></image></library_images>\n"
              " <library_effects>\n"
              "  <effect id=\"fx-wood\"><profile_COMMON><newparam sid=\"surf\"><surface type=\"2D\"><init_from>img</init_from></surface></newparam>"
              "<newparam sid=\"samp\"><sampler2D><source>surf</source></sampler2D></newparam>"
              "<technique sid=\"c\"><lambert><diffuse><texture texture=\"samp\" texcoord=\"UV\"/></diffuse></lambert></technique></profile_COMMON></effect>\n"
              "  <effect id=\"fx-green\"><profile_COMMON><technique sid=\"c\"><phong><diffuse><color>0 1 0 1</color></diffuse></phong></technique></profile_COMMON></effect>\n"
              " </library_effects>\n"
              " <library_materials><material id=\"wood\"><instance_effect url=\"#fx-wood\"/></material>"
              "<material id=\"green\"><instance_effect url=\"#fx-green\"/></material></library_materials>\n"
              " <library_geometries><geometry id=\"g\"><mesh>\n"
              "  <source id=\"p\"><float_array id=\"pa\" count=\"12\">0 0 0 1 0 0 1 0 1 0 0 1</float_array>"
              "<technique_common><accessor source=\"#pa\" count=\"4\" stride=\"3\"/></technique_common></source>\n"
              "  <source id=\"t\"><float_array id=\"ta\" count=\"8\">0 0 1 0 1 1 0 1</float_array>"
              "<technique_common><accessor source=\"#ta\" count=\"4\" stride=\"2\"/></technique_common></source>\n"
              "  <vertices id=\"v\"><input semantic=\"POSITION\" source=\"#p\"/></vertices>\n"
              "  <triangles count=\"1\" material=\"m1\"><input semantic=\"VERTEX\" source=\"#v\" offset=\"0\"/>"
              "<input semantic=\"TEXCOORD\" source=\"#t\" offset=\"1\" set=\"0\"/><p>0 0 1 1 2 2</p></triangles>\n"
              "  <triangles count=\"1\" material=\"m2\"><input semantic=\"VERTEX\" source=\"#v\" offset=\"0\"/>"
              "<input semantic=\"TEXCOORD\" source=\"#t\" offset=\"1\" set=\"0\"/><p>0 0 2 2 3 3</p></triangles>\n"
              " </mesh></geometry></library_geometries>\n"
              " <library_visual_scenes><visual_scene id=\"s\"><node><instance_geometry url=\"#g\"><bind_material><technique_common>"
              "<instance_material symbol=\"m1\" target=\"#wood\"/><instance_material symbol=\"m2\" target=\"#green\"/>"
              "</technique_common></bind_material></instance_geometry></node></visual_scene></library_visual_scenes>\n"
              " <scene><instance_visual_scene url=\"#s\"/></scene>\n"
              "</COLLADA>\n");
        const QString box = plan.importModel(dir.path() + "/box.dae");
        QVERIFY(!box.isEmpty());
        const PropShape &boxLooks = Props::shape(box);
        QCOMPARE(boxLooks.looks.size(), 3);
        QVERIFY(!boxLooks.looks[0].image.isEmpty());
        QCOMPARE(boxLooks.looks[1].color, QColor(0, 255, 0));
        QCOMPARE(boxLooks.surfaces[0].triangles.size(), 3);
        QCOMPARE(boxLooks.surfaces[1].triangles.size(), 3);
        // Upside down as glTF has its places: the corner at v 1 is at the picture's top.
        QVERIFY(std::abs(boxLooks.surfaces[0].uvs[2].y()) < 1e-4f);
        // A plan saved by 5.1, its model's triangles alone, still opens.
        {
            QByteArray raw;
            QDataStream out(&raw, QIODevice::WriteOnly);
            out.setFloatingPointPrecision(QDataStream::SinglePrecision);
            out << QList<QVector3D>{{0, 0, 0}, {500, 0, 0}, {0, 0, 800}} << QList<quint32>{0, 1, 2} << QList<qint64>{0};
            QVERIFY(Props::addImportedData("imported-from-51", "old", qCompress(raw)));
            QVERIFY(std::abs(Props::size("imported-from-51").z() - 800) < 0.5f);
        }
    }

    void subsStandAndWeigh() {
        QTemporaryDir dir;
        Library library(dir.path());
        Plan plan(&library);
        // Four KS28 side by side, two high, facing the audience.
        const QString uuid = plan.addSubs("la-ks28", 4, 2, 1000, -2000, 0);
        QVERIFY(!uuid.isEmpty());
        const Tape &t = plan.tapes().first();
        QVERIFY(t.isSubBlock() && t.isDetailed());
        QCOMPARE(qRound(t.size().width()), 4 * 1340);
        QCOMPARE(qRound(t.size().height()), 719);
        QCOMPARE(qRound(t.tall), 2 * 550);
        QVariantMap info = plan.subInfo(uuid, 0);
        QCOMPARE(info.value("cabinets").toInt(), 8);
        QCOMPARE(qRound(info.value("kg").toDouble()), 8 * 79);
        // Facing -Y: every front toward the audience.
        for (const SubShape::Cabinet &c : Subwoofer::shape(plan.tapes().first()).cabinets)
            QVERIFY(c.box[0].y() < c.box[4].y());
        // Cardioid: the second of each stack turned back, its front upstage.
        plan.setSubs(uuid, "cardioid", true);
        QCOMPARE(plan.subInfo(uuid, 0).value("turned").toInt(), 4);
        for (const SubShape::Cabinet &c : Subwoofer::shape(plan.tapes().first()).cabinets)
            QCOMPARE(c.box[0].y() > c.box[4].y(), c.turned);
        // A d&b cardioid sub turns none back, its own driver does.
        plan.setSubs(uuid, "model", "db-sl-sub");
        QCOMPARE(plan.subInfo(uuid, 0).value("turned").toInt(), 0);
        QVERIFY(plan.subInfo(uuid, 0).value("cardioidBuiltIn").toBool());
        QCOMPARE(qRound(plan.tapes().first().size().width()), 4 * 1300);
        // Saved and read back as it was; drawn in detail in 3D, not as a box.
        Plan copy(&library);
        QVERIFY(copy.fromJson(plan.toJson()));
        const Tape &after = copy.tapes().first();
        QCOMPARE(after.subModel, QString("db-sl-sub"));
        QCOMPARE(after.subCount, 4);
        QCOMPARE(after.subStack, 2);
        QVERIFY(after.subCardioid);
        QCOMPARE(copy.detailed(0).size(), 1);
        QCOMPARE(copy.boxes(0).size(), 0);
        // No longer a sub: a plain box.
        plan.setSelected("role", "");
        QVERIFY(plan.tapes().first().subModel.isEmpty());

        // Over picks: those that touch are one block, filled with as many as fit; apart, a block each.
        Plan picked(&library);
        auto rect = [](double x0, double x1) {
            return QVariant(QVariantList{QPointF(x0, 0), QPointF(x1, 0), QPointF(x1, 700), QPointF(x0, 700)});
        };
        const QStringList made = picked.addSubsOver({rect(0, 1340), rect(1340, 2680), rect(2680, 4020), rect(9000, 10340)}, "la-ks28", 1);
        QCOMPARE(made.size(), 2);
        QList<int> counts;
        for (const Tape &s : picked.tapes())
            counts << s.subCount;
        std::sort(counts.begin(), counts.end());
        QCOMPARE(counts, (QList<int>{1, 3}));
        for (const Tape &s : picked.tapes())
            QVERIFY(std::abs(std::remainder(s.rotation, 360.0)) < 0.01);
    }

    void subsFlyAsALineArray() {
        QTemporaryDir dir;
        Library library(dir.path());
        Plan plan(&library);
        const QString uuid = plan.addSubs("la-ks28", 4, 2, 1000, -2000, 0);
        QVERIFY(plan.subInfo(uuid, 0).value("flyable").toBool());
        plan.setSubs(uuid, "cardioid", true);
        QCOMPARE(plan.flySubs(uuid, true), 0);
        const Tape &t = plan.tapes().first();
        QVERIFY(t.isLineArray() && !t.isSubBlock() && t.isDetailed());
        QCOMPARE(t.arrayCount, 8);
        QVERIFY(QLineF(LineArray::hangPoint(t), QPointF(1000, -2000)).length() < 1);
        for (double a : t.arraySplays)
            QCOMPARE(a, 0.0);
        QVariantMap info = plan.lineArrayInfo(uuid, 0);
        QVERIFY(info.value("sub").toBool());
        QCOMPARE(info.value("most").toInt(), 16);
        QCOMPARE(qRound(info.value("kg").toDouble() * 10), qRound((8 * 79 + 15.5) * 10));
        QCOMPARE(qRound(info.value("length").toDouble()), 8 * 550 + 150);
        // Cardioid: the third of every four has its front upstage, in the same place.
        const ArrayShape s = LineArray::shape(t);
        for (int i = 0; i < 8; ++i) {
            QCOMPARE(s.cabinets[i][0].y() > s.cabinets[i][4].y(), i % 4 == 2);
            QVERIFY(s.cabinets[i][0].z() > s.cabinets[i][3].z());
        }
        // Saved and read back as it was.
        Plan copy(&library);
        QVERIFY(copy.fromJson(plan.toJson()));
        QCOMPARE(copy.tapes().first().arrayModel, QString("la-ks28"));
        QVERIFY(copy.tapes().first().subCardioid);
        // Its weight in the structure over it.
        plan.addPipe(-4000, -2000, 6000, -2000, 9200, "Subs");
        QVERIFY(!plan.addHoist(-3500, -2000).isEmpty());
        QVERIFY(!plan.addHoist(5500, -2000).isEmpty());
        QCOMPARE(qRound(plan.structureLoads().first().arrayKg * 10), 6475);
        // Back on the floor, where it hung; no cabinet lost.
        plan.flySubs(uuid, false);
        QVERIFY(plan.tapes().first().isSubBlock());
        QCOMPARE(plan.subInfo(uuid, 0).value("cabinets").toInt(), 8);
        QCOMPARE(plan.tapes().first().base, 0.0);
        QVERIFY(QLineF(plan.tapes().first().middle(), QPointF(1000, -2000)).length() < 1);
        // More than its frame takes: says how many are left; clear of the floor.
        plan.setSubs(uuid, "count", 10);
        plan.setSubs(uuid, "stack", 2);
        QCOMPARE(plan.flySubs(uuid, true), 4);
        QVERIFY(plan.tapes().first().base > 0);
        // Tops changed for subs hang straight.
        const QString la = plan.addLineArray("la-k2", 12, 0, 5000, 0, 10000);
        plan.setLineArray(la, "model", "db-sl-sub");
        for (double a : plan.tapes().last().arraySplays)
            QCOMPARE(a, 0.0);
        // A B22 stands only.
        const QString b22 = plan.addSubs("db-b22-sub", 2, 1, 0, 0, 0);
        QVERIFY(!plan.subInfo(b22, 0).value("flyable").toBool());
        plan.flySubs(b22, true);
        QVERIFY(plan.tapes().last().isSubBlock());
    }

    void doorJoinsAreSeamlessIn3d() {
        QTemporaryDir dir;
        Library library(dir.path());
        // Straight and at a slant: a sliver across each side of the lintel, where the walls either side are.
        for (const double turn : {0.0, 30.0}) {
            Plan plan(&library);
            const QTransform r = QTransform().rotate(turn);
            const QPointF a = r.map(QPointF(-4000, 0)), b = r.map(QPointF(4000, 0));
            const QVariantMap line{{"points", QVariantList{a, b}}, {"closed", false}};
            QCOMPARE(plan.addWalls({line}, 200, 3000, "wall", 0).size(), 1);
            const QPointF d1 = r.map(QPointF(-500, 0)), d2 = r.map(QPointF(500, 0));
            QVERIFY(!plan.addDoor(d1.x(), d1.y(), d2.x(), d2.y(), 2100, false).isEmpty());
            // In 3D its pieces are one closed skin: every edge of their triangles
            // shared by two, none ending halfway along another's (a seam on screen).
            const QVariantList boxes = plan.boxes(0);
            QCOMPARE(boxes.size(), 3);
            QMap<std::tuple<int, int, int, int, int, int>, int> edges;
            for (const QVariant &v : boxes) {
                QVERIFY(v.toMap().value("wall").toBool());
                DetailGeometry g;
                g.setPart("wall");
                g.setUuid(v.toMap().value("uuid").toString());
                g.setRevision(1);
                g.setPlan(&plan);
                const QByteArray data = g.vertexData();
                const float *f = reinterpret_cast<const float *>(data.constData());
                const qsizetype n = data.size() / qsizetype(6 * sizeof(float));
                QVERIFY(n > 0 && n % 3 == 0);
                auto key = [&](qsizetype i) { return std::tuple(qRound(f[i * 6] * 10), qRound(f[i * 6 + 1] * 10), qRound(f[i * 6 + 2] * 10)); };
                for (qsizetype t = 0; t < n; t += 3)
                    for (int k = 0; k < 3; ++k) {
                        auto a = key(t + k), b = key(t + (k + 1) % 3);
                        if (b < a)
                            std::swap(a, b);
                        if (std::get<1>(a) != 0 || std::get<1>(b) != 0) // open on the floor, no underside there
                            ++edges[std::tuple_cat(a, b)];
                    }
            }
            for (auto it = edges.cbegin(); it != edges.cend(); ++it)
                QCOMPARE(it.value(), 2);
            // From the front, one wall with its opening, not three pieces.
            if (turn == 0.0) {
                QList<ElevationItem> walls;
                for (const ElevationItem &e : plan.elevation("front"))
                    if (e.kind == "box")
                        walls << e;
                QCOMPARE(walls.size(), 1);
                QCOMPARE(walls.first().shapes.size(), 1);
                QVERIFY(walls.first().shapes.first().size() >= 8);
                QVERIFY(!walls.first().shapes.first().containsPoint(QPointF(0, 1000), Qt::OddEvenFill));
                QVERIFY(walls.first().shapes.first().containsPoint(QPointF(0, 2500), Qt::OddEvenFill));
            }
        }
    }

    void elevationPageDrawsAWallWithDoorsAsOne() {
        QTemporaryDir dir;
        Library library(dir.path());
        Plan plan(&library);
        const QVariantMap line{{"points", QVariantList{QPointF(-6000, 0), QPointF(6000, 0)}}, {"closed", false}};
        QCOMPARE(plan.addWalls({line}, 200, 8000, "wall", 0).size(), 1);
        for (const double x : {-3000.0, 1000.0})
            QVERIFY(!plan.addDoor(x, 0, x + 900, 0, 2100, false).isEmpty());
        // From the front at 1:50: in the band from 3 to 7 m up, over the doors, no line from side to side but the wall's ends.
        QImage page(1000, 600, QImage::Format_RGB32);
        page.fill(Qt::white);
        QPainter painter(&page);
        const QTransform t(0.02, 0, 0, -0.02, 500, 550);
        plan.paintSketch3d(painter, QRectF(0, 0, 1000, 600), 1, "front", t, 0);
        painter.end();
        if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOTS")) {
            page.save(qEnvironmentVariable("LXPLOT_SHOTS") + "/wall-front.png");
            QVERIFY(plan.save(qEnvironmentVariable("LXPLOT_SHOTS") + "/wall-doors.lxplot"));
        }
        const int top = qRound(t.map(QPointF(0, 7000)).y()), bottom = qRound(t.map(QPointF(0, 3000)).y());
        const int left = qRound(t.map(QPointF(-6000, 0)).x()), right = qRound(t.map(QPointF(6000, 0)).x());
        QList<int> lines;
        for (int x = left + 4; x < right - 4; ++x) {
            int dark = 0;
            for (int y = top; y <= bottom; ++y)
                dark += qGray(page.pixel(x, y)) < 60 ? 1 : 0;
            if (dark > (bottom - top) / 2)
                lines << x;
        }
        // A plan of one's own, from the side, for a look (LXPLOT_WALL_PLAN, LXPLOT_SHOTS).
        if (const QString own = qEnvironmentVariable("LXPLOT_WALL_PLAN"); !own.isEmpty()) {
            Plan other(&library);
            QVERIFY(other.load(own));
            QImage side(3000, 900, QImage::Format_RGB32);
            side.fill(Qt::white);
            QPainter p(&side);
            other.paintSketch3d(p, QRectF(0, 0, 3000, 900), 1, "side", QTransform(0.075, 0, 0, -0.075, 1500, 850), 0);
            p.end();
            side.save(qEnvironmentVariable("LXPLOT_SHOTS") + "/own-side.png");
        }
        QVERIFY2(lines.isEmpty(), qPrintable(QString("lines at %1").arg([&] { QStringList l; for (int x : lines) l << QString::number(x); return l.join(' '); }())));
    }

    void barrierFacesItsAudience() {
        QTemporaryDir dir;
        Library library(dir.path());
        Plan plan(&library);
        auto line = [](double x1, double y1, double x2, double y2) {
            return QVariantMap{{"points", QVariantList{QPointF(x1, y1), QPointF(x2, y2)}}, {"closed", false}};
        };
        // Drawn either way, its crowd is downstage (-Y), in sections of a metre.
        for (const QVariantMap &l : {line(-4000, -3000, 4000, -3000), line(4000, -3000, -4000, -3000)}) {
            Plan p(&library);
            QCOMPARE(p.addWalls({l}, 1100, 1200, "barrier", 0).size(), 1);
            const Tape &t = p.tapes().first();
            QVERIFY(t.isBarrier() && t.isDetailed());
            const Barrier::Layout b = Barrier::layout(t);
            QVERIFY(b.audience.y() < -0.99);
            QCOMPARE(b.sections, 8);
            QCOMPARE(p.boxes(0).size(), 0);
            QCOMPARE(p.detailed(0).size(), 1);
        }
        // Flipped, the other side; kept when saved.
        plan.addWalls({line(-4000, -3000, 4000, -3000)}, 1100, 1200, "barrier", 0);
        plan.setSelected("flip", true);
        QVERIFY(Barrier::layout(plan.tapes().first()).audience.y() > 0.99);
        Plan copy(&library);
        QVERIFY(copy.fromJson(plan.toJson()));
        QVERIFY(copy.tapes().first().flip);
    }

    void lineArrayHangsAndWeighs() {
        QTemporaryDir dir;
        Library library(dir.path());
        Plan plan(&library);
        // Twelve K2 facing the audience, the frame's top at 10 m.
        const QString uuid = plan.addLineArray("la-k2", 12, 0, 0, 0, 10000);
        QVERIFY(!uuid.isEmpty());
        const Tape *t = &plan.tapes().first();
        QVERIFY(t->isLineArray());
        QCOMPARE(t->arraySplays.size(), 11);
        // Every angle one its rigging has.
        const ArrayModel *k2 = ArrayModel::find("la-k2");
        for (double a : t->arraySplays)
            QVERIFY(k2->angles.contains(a));
        // All straight: as long as its cabinets and frame, all the weight there is.
        for (int i = 0; i < 11; ++i)
            plan.setArraySplay(uuid, i, 0);
        QVariantMap info = plan.lineArrayInfo(uuid, 0);
        QCOMPARE(qRound(info.value("length").toDouble()), qRound(12 * k2->height + k2->frameHeight));
        QCOMPARE(qRound(info.value("kg").toDouble()), qRound(12 * 56 + 98.0));
        QCOMPARE(qRound(plan.tapes().first().base), qRound(10000 - 12 * k2->height - k2->frameHeight));
        // Straight down, it reaches no farther forward than its depth.
        const ArrayShape straight = LineArray::shape(plan.tapes().first());
        QCOMPARE(straight.cabinets.size(), 12);
        QVERIFY(std::abs(straight.cabinets.last()[3].y() - straight.cabinets.first()[0].y()) < 1);
        // Curved: its lower cabinets aim down, their fronts turning back under it (toward the stage, +Y), as a J;
        // its bottom rises a little; it stays hung where it was.
        const QVector3D pickup = straight.pickup;
        for (int i = 0; i < 11; ++i)
            plan.setArraySplay(uuid, i, 5);
        const ArrayShape curved = LineArray::shape(plan.tapes().first());
        QVERIFY(curved.cabinets.last()[3].y() > straight.cabinets.last()[3].y() + 500);
        QVERIFY(curved.lowest > straight.lowest);
        QVERIFY((curved.pickup - pickup).length() < 1);
        // An angle its rigging has not is set to the nearest it has.
        plan.setArraySplay(uuid, 0, 6.2);
        QCOMPARE(plan.tapes().first().arraySplays.first(), 5.0);
        // Fewer cabinets; another maker's; it keeps hanging where it was.
        plan.setLineArray(uuid, "count", 8);
        QCOMPARE(plan.tapes().first().arraySplays.size(), 7);
        plan.setLineArray(uuid, "model", "db-v8");
        QCOMPARE(plan.tapes().first().arrayModel, QString("db-v8"));
        QVERIFY((LineArray::shape(plan.tapes().first()).pickup - pickup).length() < 1);
        info = plan.lineArrayInfo(uuid, 0);
        QCOMPARE(qRound(info.value("kg").toDouble() * 10), qRound((8 * 34 + 25.4) * 10));
        QVERIFY(!info.value("hungOn").toBool());
        // Saved and read back as it was.
        const Tape before = plan.tapes().first();
        Plan copy(&library);
        QVERIFY(copy.fromJson(plan.toJson()));
        const Tape &after = copy.tapes().first();
        QCOMPARE(after.arrayModel, before.arrayModel);
        QCOMPARE(after.arrayCount, 8);
        QCOMPARE(after.arraySplays, before.arraySplays);
        QCOMPARE(after.arrayTop, 10000.0);
        // Its frame and cabinets in 3D, each turned as it hangs.
        QCOMPARE(copy.arrayBoxes(0).size(), 9);
        // Undone: K2 again.
        plan.undo();
        QCOMPARE(plan.tapes().first().arrayModel, QString("la-k2"));
        plan.setLineArray(uuid, "model", "db-v8");

        // Under a pipe at 10.2 m with two hoists: its weight on that structure.
        const double y = LineArray::hangPoint(plan.tapes().first()).y();
        const QString pipe = plan.addPipe(-4000, y, 4000, y, 10200, "LA left");
        QVERIFY(!pipe.isEmpty());
        QCOMPARE(plan.arrayPipe(plan.tapes().first()), pipe);
        QVERIFY(plan.lineArrayInfo(uuid, 0).value("hungOn").toBool());
        QVERIFY(!plan.addHoist(-3500, y).isEmpty());
        QVERIFY(!plan.addHoist(3500, y).isEmpty());
        const auto &loads = plan.structureLoads();
        QCOMPARE(loads.size(), 1);
        QCOMPARE(loads.first().arrays, 1);
        QCOMPARE(qRound(loads.first().arrayKg * 10), qRound((8 * 34 + 25.4) * 10));
        QVERIFY(loads.first().kg > loads.first().arrayKg);

        // From a line drawn across the stage's left: across it, facing the audience.
        const QString over = plan.addLineArrayOver({QPointF(-8000, 1000), QPointF(-6000, 1000)}, "la-kara2", 10, 9000);
        const Tape &o = plan.tapes().last();
        QCOMPARE(o.uuid, over);
        QVERIFY(std::abs(o.rotation) < 0.01);
        const ArrayShape os = LineArray::shape(o);
        QVERIFY(os.cabinets.first()[0].y() < os.cabinets.first()[4].y()); // its front toward -Y
        // A role other than a line array's: a plain volume again.
        plan.select(over);
        plan.setSelected("role", "sub");
        QVERIFY(!plan.tapes().last().isLineArray());
    }

    // A plan's line drawn in pieces makes one wall, not pieces whose ends show in 3D; walls already there in pieces are joined.
    void wallsInLineAreOne() {
        QTemporaryDir dir;
        Library library(dir.path());
        Plan plan(&library);
        auto line = [](double x1, double y1, double x2, double y2) {
            return QVariantMap{{"points", QVariantList{QPointF(x1, y1), QPointF(x2, y2)}}, {"closed", false}};
        };
        auto walls = [&] {
            return std::count_if(plan.tapes().cbegin(), plan.tapes().cend(), [](const Tape &t) { return t.isWall(); });
        };
        // Three pieces end to end, one a hair off the line and a few mm short: one wall 9 m long.
        const QStringList made = plan.addWalls({line(0, 0, 3000, 0), line(3020, 2, 6000, 3), line(6000, 3, 9000, 0)}, 200, 4000, "wall", 0);
        QCOMPARE(made.size(), 1);
        QCOMPARE(walls(), 1);
        QVERIFY(std::abs(plan.tapes().first().size().width() - 9000) < 5);
        // A piece laid after it, in line: the wall grows, and is what is picked.
        const QStringList more = plan.addWalls({line(9000, 0, 12000, 0)}, 200, 4000, "wall", 0);
        QCOMPARE(walls(), 1);
        QCOMPARE(more, QStringList{plan.tapes().first().uuid});
        QVERIFY(std::abs(plan.tapes().first().size().width() - 12000) < 5);
        // A gap (a door's) keeps them apart.
        plan.addWalls({line(13000, 0, 16000, 0)}, 200, 4000, "wall", 0);
        QCOMPARE(walls(), 2);
        // A corner is still a corner: two walls, mitred.
        plan.addWalls({line(16000, 0, 16000, 5000)}, 200, 4000, "wall", 0);
        QCOMPARE(walls(), 3);
        // Walls from before, laid apart in line (as a file of before has them): joined, in one undo.
        Plan old(&library);
        auto box = [](const QString &uuid, double x1, double x2) {
            return QJsonObject{{"uuid", uuid}, {"kind", "box"}, {"role", "wall"}, {"x1", x1}, {"y1", -100}, {"x2", x2}, {"y2", 100},
                               {"base", 0}, {"tall", 4000}};
        };
        QJsonObject json = old.toJson();
        json.insert("tapes", QJsonArray{box("a", 0, 3000), box("b", 3000, 6000)});
        QVERIFY(old.fromJson(json));
        QCOMPARE(old.tapes().size(), 2);
        QCOMPARE(old.joinWalls({"a", "b"}), 1);
        QCOMPARE(old.tapes().size(), 1);
        QVERIFY(std::abs(old.tapes().first().size().width() - 6000) < 5);
        old.undo();
        QCOMPARE(old.tapes().size(), 2);
    }

    // A line drawn on the plan (over a PDF, say) made a pipe, then a wall, from the inspector.
    void windowTurnsALineIntoAPipeOrAWall() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        auto *library = new Library(dir.path() + "/library");
        Backend backend(new FakePicker, library);
        qmlRegisterType<PlanView>("Lxplot", 1, 0, "PlanView");
        qmlRegisterType<SheetView>("Lxplot", 1, 0, "SheetView");
        qmlRegisterType<TrussGeometry>("Lxplot", 1, 0, "TrussGeometry");
        qmlRegisterType<DrapeGeometry>("Lxplot", 1, 0, "DrapeGeometry");
        qmlRegisterType<PrismGeometry>("Lxplot", 1, 0, "PrismGeometry");
        qmlRegisterType<DetailGeometry>("Lxplot", 1, 0, "DetailGeometry");
        qmlRegisterType<PropLook>("Lxplot", 1, 0, "PropLook");
        qmlRegisterType<UnderlayGeometry>("Lxplot", 1, 0, "UnderlayGeometry");
        qmlRegisterUncreatableType<Plan>("Lxplot", 1, 0, "Plan", "owned by the backend");
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        window->setProperty("mode", 0);
        window->setProperty("plotView", "top");
        Plan *plan = backend.plan();
        const auto kinds = [&] {
            QVariant out;
            QMetaObject::invokeMethod(window, "selectionKinds", Q_RETURN_ARG(QVariant, out));
            return out.toStringList();
        };
        const auto turn = [&](const QString &kind) {
            QMetaObject::invokeMethod(window, "turnSelectionInto", Q_ARG(QVariant, kind));
        };
        const auto lines = [&] {
            return std::count_if(plan->tapes().cbegin(), plan->tapes().cend(), [](const Tape &t) { return t.kind == "line"; });
        };

        const QString line = plan->addShape("line", -3000, 1000, 3000, 1000);
        plan->select(line);
        QTRY_VERIFY(item(window->contentItem(), "shapeBecomes") && item(window->contentItem(), "shapeBecomes")->isVisible());
        QVERIFY(kinds().contains("pipe"));
        QVERIFY(kinds().contains("wall"));
        QVERIFY(!kinds().contains("volume")); // a line has no inside
        const int pipes = plan->pipes().size();
        turn("pipe");
        QCOMPARE(plan->pipes().size(), pipes + 1);
        QCOMPARE(lines(), 0);
        QCOMPARE(plan->pipes().last().a, QPointF(-3000, 1000));
        QCOMPARE(plan->pipes().last().b, QPointF(3000, 1000));
        // The pipe made is what is selected, the select tool still in hand.
        QCOMPARE(plan->selection(), QStringList{plan->pipes().last().uuid});
        QCOMPARE(window->property("tool").toString(), QString("select"));
        // In one undo: the line is back.
        plan->undo();
        QCOMPARE(plan->pipes().size(), pipes);
        QCOMPARE(lines(), 1);

        plan->select(line);
        turn("wall");
        QCOMPARE(lines(), 0);
        // A speaker's symbol drawn in many lines (a box 1.3 m across, 0.6 m deep, lines inside), all picked:
        // one line array over it, across it, facing the audience, the lines gone.
        QStringList symbol;
        symbol << plan->addShape("line", 2000, 5000, 3300, 5000) << plan->addShape("line", 3300, 5000, 3300, 5600)
               << plan->addShape("line", 3300, 5600, 2000, 5600) << plan->addShape("line", 2000, 5600, 2000, 5000);
        for (int i = 1; i < 6; ++i)
            symbol << plan->addShape("line", 2000 + i * 200, 5100, 2000 + i * 200, 5500);
        for (int i = 0; i < symbol.size(); ++i)
            plan->select(symbol[i], i > 0);
        QVERIFY(kinds().contains("array"));
        const auto arrays = [&] {
            return std::count_if(plan->tapes().cbegin(), plan->tapes().cend(), [](const Tape &t) { return t.isLineArray(); });
        };
        turn("array");
        QCOMPARE(arrays(), 1);
        QCOMPARE(lines(), 0);
        const Tape &la = *std::find_if(plan->tapes().cbegin(), plan->tapes().cend(), [](const Tape &t) { return t.isLineArray(); });
        QVERIFY(std::abs(la.rotation) < 0.5);
        QVERIFY(QLineF(LineArray::hangPoint(la), QPointF(2650, 5300)).length() < 400);
        QVERIFY(std::any_of(plan->tapes().cbegin(), plan->tapes().cend(), [](const Tape &t) { return t.role == "wall"; }));
        QCOMPARE(window->property("tool").toString(), QString("select"));
    }

    void windowPicksOnTheDrawing() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        auto *library = new Library(dir.path() + "/library");
        Backend backend(new FakePicker, library);
        qmlRegisterType<PlanView>("Lxplot", 1, 0, "PlanView");
        qmlRegisterType<SheetView>("Lxplot", 1, 0, "SheetView");
        qmlRegisterType<TrussGeometry>("Lxplot", 1, 0, "TrussGeometry");
        qmlRegisterType<DrapeGeometry>("Lxplot", 1, 0, "DrapeGeometry");
        qmlRegisterType<PrismGeometry>("Lxplot", 1, 0, "PrismGeometry");
        qmlRegisterType<DetailGeometry>("Lxplot", 1, 0, "DetailGeometry");
        qmlRegisterType<PropLook>("Lxplot", 1, 0, "PropLook");
        qmlRegisterType<UnderlayGeometry>("Lxplot", 1, 0, "UnderlayGeometry");
        qmlRegisterUncreatableType<Plan>("Lxplot", 1, 0, "Plan", "owned by the backend");
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // A drawing in metres: a line 8 m long, a sub's rectangle.
        CadDrawing d;
        d.layers.append({"0", 0xffffffff, false, false});
        CadDrawing::Block model;
        CadDrawing::Path line, box;
        line.points = QPolygonF({QPointF(-4, 0), QPointF(4, 0)});
        box.points = QPolygonF({QPointF(-1, 3), QPointF(1, 3), QPointF(1, 4), QPointF(-1, 4)});
        box.closed = true;
        model.paths << line << box;
        d.blocks.append(model);
        d.unitMm = 1000;
        d.flatten();
        Plan *plan = backend.plan();
        const QString uuid = plan->addUnderlay(d, "venue");
        // The view fits the drawing a moment after it is laid: let it, before the view is set here.
        QTest::qWait(600);
        window->setProperty("mode", 0);
        window->setProperty("plotView", "top");
        auto *planView = item(window->contentItem(), "planView");
        auto *planArea = item(window->contentItem(), "planArea");
        QVERIFY(planView && planArea);
        planView->setProperty("pxPerMeter", 40.0);
        planView->setProperty("centerX", 0.0);
        planView->setProperty("centerY", 2000.0);
        auto at = [&](double x, double y) {
            QPointF p;
            QMetaObject::invokeMethod(planView, "toView", Q_RETURN_ARG(QPointF, p), Q_ARG(double, x), Q_ARG(double, y));
            return planArea->mapToScene(p).toPoint();
        };
        // Clicks as a hand makes them: never two within a double click.
        const int apart = QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50;
        auto tap = [&](const QPoint &p) {
            QTest::qWait(apart);
            QTest::mouseClick(window, Qt::LeftButton, {}, p);
        };
        auto press = [&](const QString &name) {
            QTest::qWait(apart); // and the panel laid out again for what is picked
            auto *button = item(window->contentItem(), name);
            QVERIFY2(button && button->isVisible(), qPrintable(name));
            QTest::mouseClick(window, Qt::LeftButton, {}, button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint());
        };
        window->setProperty("drawingUuid", uuid);
        window->setProperty("tool", "drawingPick");
        QCoreApplication::processEvents();

        // The line picked: a wall of it.
        tap(at(1000, 40));
        QVERIFY(window->property("picked").toMap().value("straight").toBool());
        QVERIFY(item(window->contentItem(), "pickSub")->isVisible());
        if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOTS")) {
            QTest::qWait(100);
            window->grabWindow().save(qEnvironmentVariable("LXPLOT_SHOTS") + "/pick.png");
        }
        press("pickWall");
        QCOMPARE(plan->tapes().size(), 1);
        QVERIFY(plan->tapes().first().isWall());
        QCOMPARE(qRound(plan->tapes().first().size().width()), 8000);
        QVERIFY(window->property("picked").toMap().isEmpty());
        // The rectangle: a sub.
        tap(at(0, 3500));
        QVERIFY(window->property("picked").toMap().value("closed").toBool());
        press("pickSub");
        // The panel's model, one high, as many side by side as fill it.
        QVERIFY(plan->tapes().last().isSubBlock());
        QCOMPARE(plan->tapes().last().subModel, QString("la-ks28"));
        QCOMPARE(qRound(plan->tapes().last().tall), 550);
        // The line again: a pipe.
        tap(at(-2000, -40));
        press("pickPipe");
        QCOMPARE(plan->pipes().size(), 1);
        QCOMPARE(qRound(QLineF(plan->pipes().first().a, plan->pipes().first().b).length()), 8000);
        // Shift adds: the line and the rectangle, a pipe of the one that is straight.
        // The view a little lower, the rectangle clear of the panel, which grows with what is picked.
        planView->setProperty("centerY", -1000.0);
        tap(at(-2000, 40));
        QTest::qWait(apart);
        QTest::mouseClick(window, Qt::LeftButton, Qt::ShiftModifier, at(0, 3500));
        QCOMPARE(window->property("picks").toList().size(), 2);
        press("pickPipe");
        QCOMPARE(plan->pipes().size(), 2);
        // A band dragged round the line and the rectangle picks both; Shift and a band round nothing keeps them.
        QTest::qWait(apart);
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::qWait(apart);
        window->setProperty("tool", "drawingPick");
        QTest::mousePress(window, Qt::LeftButton, {}, at(-5000, -1500));
        QTest::mouseMove(window, at(0, 1000));
        QTest::mouseMove(window, at(5000, 5000));
        QTest::mouseRelease(window, Qt::LeftButton, {}, at(5000, 5000));
        QCOMPARE(window->property("picks").toList().size(), 2);
        QVERIFY(item(window->contentItem(), "pickSub")->isVisible());
        QTest::qWait(apart);
        QTest::mousePress(window, Qt::LeftButton, Qt::ShiftModifier, at(-5000, 6000));
        QTest::mouseMove(window, at(-4800, 6500));
        QTest::mouseMove(window, at(-4500, 7000));
        QTest::mouseRelease(window, Qt::LeftButton, Qt::ShiftModifier, at(-4500, 7000));
        QCOMPARE(window->property("picks").toList().size(), 2);
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::qWait(apart);
        window->setProperty("tool", "drawingPick");
        planView->setProperty("centerY", 2000.0);
        // Two lines drawn end to end, made one: one wall round the corner, both lines gone.
        const QString l1 = plan->addShape("line", -3000, 9000, 0, 9000), l2 = plan->addShape("line", 0, 9000, 0, 12000);
        tap(at(-1500, 9030));
        QTest::qWait(apart);
        QTest::mouseClick(window, Qt::LeftButton, Qt::ShiftModifier, at(30, 10500));
        QCOMPARE(window->property("picks").toList().size(), 2);
        press("pickJoin");
        QCOMPARE(window->property("picks").toList().size(), 1);
        auto wallsLaid = [&] { int n = 0; for (const Tape &t : plan->tapes()) n += t.isWall(); return n; };
        const int before = wallsLaid();
        press("pickWall");
        QCOMPARE(wallsLaid(), before + 2);
        for (const Tape &t : plan->tapes())
            QVERIFY(t.uuid != l1 && t.uuid != l2);
        // From the plan's menu, on a line drawn: picked.
        window->setProperty("tool", "select");
        const QString menuLine = plan->addShape("line", -3000, 15000, 3000, 15000);
        plan->select(QString(), false);
        QMetaObject::invokeMethod(window, "pickFromMenu", Q_ARG(QVariant, QVariant(QPointF(0, 15030))));
        QCOMPARE(window->property("tool").toString(), QString("drawingPick"));
        QCOMPARE(window->property("picked").toMap().value("source").toString(), menuLine);
        // A line drawn on the plan: a crash barrier in its place.
        const QString drawn = plan->addShape("line", -3000, 6000, 3000, 6000);
        // Clear of the panel, which a line picked makes taller.
        planView->setProperty("centerY", 1000.0);
        tap(at(0, 6030));
        QCOMPARE(window->property("picked").toMap().value("source").toString(), drawn);
        press("pickBarrier");
        QCOMPARE(plan->tapes().last().role, QString("barrier"));
        for (const Tape &t : plan->tapes())
            QVERIFY(t.uuid != drawn);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QTest::keyClick(window, Qt::Key_Escape);
        QCOMPARE(window->property("tool").toString(), QString("select"));

        // Scaled from a length: the line is really 10 m. (Its panel names the drawing, as the drawing's dialog does.)
        window->setProperty("drawingUuid", uuid);
        window->setProperty("tool", "measureDrawing");
        tap(at(-4000, 0));
        tap(at(4000, 0));
        QCOMPARE(window->property("measureStep").toInt(), 2);
        auto *length = item(window->contentItem(), "measureLength");
        QVERIFY(length && length->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_1);
        QTest::keyClick(window, Qt::Key_0);
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(qRound(plan->underlays().first().unitMm), 1250);
        QCOMPARE(window->property("tool").toString(), QString("select"));

        QStringList ours;
        for (const QString &w : std::as_const(warnings))
            if (w.contains("Main.qml") || w.contains("DrawingPanel.qml") || w.contains("Inspector.qml"))
                ours << w;
        QVERIFY2(ours.isEmpty(), qPrintable(ours.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        auto *library = new Library(dir.path() + "/library");
        Backend backend(new FakePicker, library);
        library->loadNow(writeGdtf(library->folder()));
        qmlRegisterType<PlanView>("Lxplot", 1, 0, "PlanView");
        qmlRegisterType<SheetView>("Lxplot", 1, 0, "SheetView");
        qmlRegisterType<TrussGeometry>("Lxplot", 1, 0, "TrussGeometry");
        qmlRegisterType<DrapeGeometry>("Lxplot", 1, 0, "DrapeGeometry");
        qmlRegisterType<PrismGeometry>("Lxplot", 1, 0, "PrismGeometry");
        qmlRegisterType<DetailGeometry>("Lxplot", 1, 0, "DetailGeometry");
        qmlRegisterType<PropLook>("Lxplot", 1, 0, "PropLook");
        qmlRegisterType<UnderlayGeometry>("Lxplot", 1, 0, "UnderlayGeometry");
        qmlRegisterUncreatableType<Plan>("Lxplot", 1, 0, "Plan", "owned by the backend");

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // P draws a pipe with two clicks on the plan, snapped straight.
        auto *area = item(window->contentItem(), "planArea");
        QVERIFY(area);
        QTest::keyClick(window, Qt::Key_P);
        QCOMPARE(window->property("tool").toString(), QString("pipe"));
        const QPoint origin = area->mapToScene(QPointF(0, 0)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, {}, origin + QPoint(100, 200));
        QTest::mouseMove(window, origin + QPoint(400, 205));
        QTest::mouseClick(window, Qt::LeftButton, {}, origin + QPoint(400, 205));
        QCOMPARE(backend.plan()->pipeCount(), 1);
        const Pipe pipe = backend.plan()->pipes().first();
        QCOMPARE(pipe.a.y(), pipe.b.y());
        QCOMPARE(window->property("tool").toString(), QString("select"));
        // Picked, the inspector says how low and how high it reaches.
        backend.plan()->select(pipe.uuid);
        QCoreApplication::processEvents();
        {
            auto *lowHigh = item(window->contentItem(), "lowHigh");
            QVERIFY(lowHigh);
            QVERIFY(lowHigh->isVisible());
        }
        // F fits every view of the plot, the elevations too; Shift+P puts them on paper.
        {
            window->setProperty("mode", 4);
            QCoreApplication::processEvents();
            auto *front = window->findChild<QObject *>("frontPane");
            QVERIFY(front);
            auto *elevation = front->property("elevation").value<QObject *>();
            QVERIFY(elevation);
            QTest::qWait(150);
            const double fitted = elevation->property("pxPerMeter").toDouble();
            elevation->setProperty("pxPerMeter", fitted * 7);
            QTest::keyClick(window, Qt::Key_F);
            QCOMPARE(elevation->property("pxPerMeter").toDouble(), fitted);
            QTest::keyClick(window, Qt::Key_P, Qt::ShiftModifier);
            QCOMPARE(window->property("paperView").toBool(), true);
            QCOMPARE(elevation->property("background").value<QColor>(), QColor(Qt::white));
            QTest::keyClick(window, Qt::Key_P, Qt::ShiftModifier);
            QCOMPARE(window->property("paperView").toBool(), false);
            window->setProperty("mode", 0);
            QCoreApplication::processEvents();
        }

        // Picking a library row and pressing Space hangs one under the pointer.
        auto *list = item(window->contentItem(), "libraryList");
        QVERIFY(list);
        QTRY_COMPARE(list->property("count").toInt(), 1);
        list->setProperty("currentIndex", 0);
        // Over the pipe's middle where the view shows it, once it has settled
        // (a slow machine moves the view on a later frame).
        QTest::qWait(150);
        auto *shown = item(window->contentItem(), "planView");
        QVERIFY(shown);
        QPointF middle;
        QMetaObject::invokeMethod(shown, "toView", Q_RETURN_ARG(QPointF, middle), Q_ARG(double, (pipe.a.x() + pipe.b.x()) / 2),
                                  Q_ARG(double, pipe.a.y()));
        QTest::mouseMove(window, shown->mapToScene(middle).toPoint());
        QTest::keyClick(window, Qt::Key_Space);
        QCOMPARE(backend.plan()->fixtureCount(), 1);
        QCOMPARE(backend.plan()->fixtures().first().pipe, pipe.uuid);

        // N numbers it, A patches it.
        auto *number = window->findChild<QObject *>("numberDialog");
        QTest::keyClick(window, Qt::Key_N);
        QTRY_VERIFY(number->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!number->property("visible").toBool());
        QCOMPARE(backend.plan()->fixtures().first().fixtureId, 101);
        auto *patch = window->findChild<QObject *>("patchDialog");
        QTest::keyClick(window, Qt::Key_A);
        QTRY_VERIFY(patch->property("opened").toBool());
        for (const char c : QByteArray("2.010"))
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!patch->property("visible").toBool());
        QCOMPARE(backend.plan()->fixtures().first().universe, 2);
        QCOMPARE(backend.plan()->fixtures().first().address, 10);

        // Typing in a dialog doesn't trigger single-key shortcuts: the N and A above went into the field.
        QCOMPARE(backend.plan()->pipeCount(), 1);

        // Ctrl+Z takes the patch back.
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(backend.plan()->fixtures().first().address, 0);
        // A universe and its dot typed: its first free address comes after it.
        QTest::keyClick(window, Qt::Key_A);
        QTRY_VERIFY(patch->property("opened").toBool());
        for (const char c : QByteArray("3."))
            QTest::keyClick(window, c);
        QCOMPARE(window->findChild<QObject *>("patchDialogFrom")->property("text").toString(), QString("3.001"));
        QVERIFY(window->findChild<QObject *>("patchDialogFree")->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!patch->property("visible").toBool());
        QCOMPARE(backend.plan()->fixtures().first().universe, 3);
        QCOMPARE(backend.plan()->fixtures().first().address, 1);
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(backend.plan()->fixtures().first().address, 0);

        // The arrows move it: 10 cm, 1 m with Shift, 1 cm with Alt; each one undo.
        {
            const QPointF was = backend.plan()->fixtures().first().pos;
            QTest::keyClick(window, Qt::Key_Right);
            QTest::keyClick(window, Qt::Key_Up, Qt::ShiftModifier);
            QTest::keyClick(window, Qt::Key_Left, Qt::AltModifier);
            const QPointF now = backend.plan()->fixtures().first().pos;
            QVERIFY2(std::abs(now.x() - was.x() - 90) < 0.5 && std::abs(now.y() - was.y() - 1000) < 0.5,
                     qPrintable(QString("%1 %2").arg(now.x() - was.x()).arg(now.y() - was.y())));
            for (int i = 0; i < 3; ++i)
                QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
            QCOMPARE(backend.plan()->fixtures().first().pos, was);
        }
        // Typing in the inspector's X, the arrows stay in the field; Enter leaves it and they move the fixture.
        {
            auto *position = window->findChild<QQuickItem *>("fixturePosition");
            QVERIFY(position);
            QQuickItem *field = nullptr;
            for (QQuickItem *item : position->findChildren<QQuickItem *>())
                if (item->property("cursorPosition").isValid()) { field = item; break; }
            QVERIFY(field);
            field->forceActiveFocus();
            QTRY_VERIFY(field->hasActiveFocus());
            const QPointF was = backend.plan()->fixtures().first().pos;
            QTest::keyClick(window, Qt::Key_Right);
            QCOMPARE(backend.plan()->fixtures().first().pos, was);
            // Up turns its number up a centimetre; two fingers on the trackpad too.
            QTest::keyClick(window, Qt::Key_Up);
            // From the centimetre it shows.
            const int shown = qRound(was.x() / 10) * 10;
            QTRY_COMPARE(qRound(backend.plan()->fixtures().first().pos.x()), shown + 10);
            // The inspector laid out again after that change, before the field is aimed at.
            QTest::qWait(200);
            {
                // Scrolled into view when it took the focus, it is under the pointer.
                const QPointF at = field->mapToScene(QPointF(field->width() / 2, field->height() / 2));
                QVERIFY(QRectF(QPointF(), window->size()).contains(at));
                QWheelEvent wheel(at, window->mapToGlobal(at.toPoint()), QPoint(0, 28), QPoint(0, 0), Qt::NoButton, Qt::NoModifier,
                                  Qt::NoScrollPhase, false);
                QCoreApplication::sendEvent(window, &wheel);
            }
            QTRY_COMPARE(qRound(backend.plan()->fixtures().first().pos.x()), shown + 30);
            // Each a step undone on its own, once out of the field.
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_VERIFY(!field->hasActiveFocus());
            QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
            QTRY_COMPARE(qRound(backend.plan()->fixtures().first().pos.x()), shown + 10);
            QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
            QTRY_COMPARE(backend.plan()->fixtures().first().pos, was);
            QTest::keyClick(window, Qt::Key_Right);
            QTRY_COMPARE(backend.plan()->fixtures().first().pos.x(), was.x() + 100);
            QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        }

        // R alone turns a quarter; held down, scrolling turns freely, undone in one go.
        {
            Plan *p = backend.plan();
            p->select(p->fixtures().first().uuid);
            const double start = p->fixtures().first().rotation;
            QTest::keyPress(window, Qt::Key_R);
            QVERIFY(backend.turning());
            QTest::keyRelease(window, Qt::Key_R);
            QVERIFY(!backend.turning());
            QCOMPARE(p->fixtures().first().rotation, std::fmod(start + 90, 360));
            auto *view = item(window->contentItem(), "planView");
            const QPointF at = view->mapToScene(QPointF(view->width() / 2, view->height() / 2));
            QTest::keyPress(window, Qt::Key_R);
            for (int i = 0; i < 3; ++i) {
                QWheelEvent wheel(at, window->mapToGlobal(at), QPoint(0, 20), QPoint(0, 0), Qt::NoButton, Qt::NoModifier,
                                  Qt::NoScrollPhase, false);
                QCoreApplication::sendEvent(window, &wheel);
            }
            QTest::keyRelease(window, Qt::Key_R);
            QCOMPARE(p->fixtures().first().rotation, std::fmod(start + 90 + 30, 360));
            // Alt and a trackpad do the same, ending when Alt comes up.
            for (int i = 0; i < 2; ++i) {
                QWheelEvent wheel(at, window->mapToGlobal(at), QPoint(0, 10), QPoint(0, 15), Qt::NoButton, Qt::AltModifier,
                                  Qt::ScrollUpdate, false);
                QCoreApplication::sendEvent(window, &wheel);
            }
            QTest::keyRelease(window, Qt::Key_Alt);
            QCOMPARE(p->fixtures().first().rotation, std::fmod(start + 90 + 30 + 10, 360));
            p->undo();
            p->undo();
            QCOMPARE(p->fixtures().first().rotation, std::fmod(start + 90, 360));
            p->undo();
            QCOMPARE(p->fixtures().first().rotation, start);
            p->clearSelection();
        }

        // Ctrl+C and Ctrl+V copy a pipe along with its fixture; Ctrl+Z takes the copy back.
        backend.plan()->selectAll();
        QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(backend.plan()->pipeCount(), 2);
        QCOMPARE(backend.plan()->fixtureCount(), 2);
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(backend.plan()->pipeCount(), 1);

        // The patch list; the help opens and closes.
        window->setProperty("mode", 1);
        auto *rows = item(window->contentItem(), "patchRows");
        QVERIFY(rows);
        QCOMPARE(rows->property("count").toInt(), 1);
        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        // Quitting with unsaved work asks first; Escape stays.
        auto *quit = window->findChild<QObject *>("quitDialog");
        QTest::keyClick(window, Qt::Key_Q);
        QTRY_VERIFY(quit->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!quit->property("visible").toBool());

        // 3 shows the rig in 3D, loaded on first use.
        auto *stage = item(window->contentItem(), "stageLoader");
        QVERIFY(stage);
        QVERIFY(!stage->property("item").value<QObject *>());
        QTest::keyClick(window, Qt::Key_3);
        QCOMPARE(window->property("mode").toInt(), 2);
        QTRY_VERIFY(stage->property("item").value<QObject *>());
        // The beams show only while simulating.
        QVERIFY(!window->property("showBeams").toBool());
        backend.simulator()->setActive(true);
        QVERIFY(window->property("showBeams").toBool());
        backend.simulator()->setActive(false);
        QTest::keyClick(window, Qt::Key_3);
        QCOMPARE(window->property("mode").toInt(), 0);

        // Tab goes through the tabs in their order: plan, 3D, four views, preview, patch list.
        QList<int> modes;
        for (int i = 0; i < 5; ++i) {
            QTest::keyClick(window, Qt::Key_Tab);
            modes.append(window->property("mode").toInt());
        }
        QCOMPARE(modes, (QList<int>{2, 4, 3, 1, 0}));
        // Shift+Tab, and a click on the Plot tab, go through the plot's views, then all four.
        const auto seen = [&] {
            return window->property("mode").toInt() == 4 ? QStringLiteral("all") : window->property("plotView").toString();
        };
        const QStringList round{"front", "back", "sideLeft", "side", "all", "top"};
        window->setProperty("plotView", "top");
        QStringList views;
        for (int i = 0; i < 6; ++i) {
            QTest::keyClick(window, Qt::Key_Backtab, Qt::ShiftModifier);
            views.append(seen());
        }
        QCOMPARE(views, round);
        auto *plotTab = item(window->contentItem(), "plotTab");
        QVERIFY(plotTab);
        views.clear();
        for (int i = 0; i < 6; ++i) {
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              plotTab->mapToScene(QPointF(plotTab->width() / 2, plotTab->height() / 2)).toPoint());
            views.append(seen());
        }
        QCOMPARE(views, round);
        // The preview has the sheet, and A4 switches the plan's paper.
        QVERIFY(item(window->contentItem(), "sheetView"));
        backend.plan()->setPaper("A4");
        QCOMPARE(backend.plan()->paperSize().width(), 297.0);
        // On the report, a column's heading dragged before another moves it there.
        {
            const QSize size = window->size();
            window->resize(1600, 1000);
            window->setProperty("mode", 3);
            auto *sheet = qobject_cast<SheetView *>(item(window->contentItem(), "sheetView"));
            QTRY_VERIFY(sheet->isVisible() && sheet->width() > 100 && sheet->height() > 300);
            sheet->show("report");
            QCOMPARE(sheet->kind(), QString("report"));
            // The options above it wrap anew for the report: where its headings are once they have.
            QTest::qWait(100);
            const QStringList was = backend.plan()->reportColumns();
            const QRectF patch = sheet->reportColumnRect("patch"), type = sheet->reportColumnRect("type");
            QVERIFY(!patch.isEmpty() && !type.isEmpty());
            QCOMPARE(sheet->reportColumnAt(patch.center().x(), patch.center().y()), QString("patch"));
            const QPoint from = sheet->mapToScene(patch.center()).toPoint();
            const QPoint to = sheet->mapToScene(QPointF(type.left() + 2, type.center().y())).toPoint();
            QTest::mousePress(window, Qt::LeftButton, {}, from);
            QTest::mouseMove(window, from + QPoint(-10, 0));
            QTest::mouseMove(window, to);
            QTest::mouseRelease(window, Qt::LeftButton, {}, to);
            QStringList moved = was;
            moved.move(moved.indexOf("patch"), moved.indexOf("type"));
            QCOMPARE(backend.plan()->reportColumns(), moved);
            backend.plan()->undo();
            QCOMPARE(backend.plan()->reportColumns(), was);
            // On the plan's page: a double click in the drawing, then a drag, moves the drawing in its
            // frame; the title block's inner edge dragged makes it smaller.
            sheet->show("top");
            QTest::qWait(100);
            const QPointF inside(sheet->width() * 0.3, sheet->height() * 0.5);
            QVERIFY(sheet->drawingAt(inside.x(), inside.y()));
            const QPoint in = sheet->mapToScene(inside).toPoint();
            QTest::mouseDClick(window, Qt::LeftButton, {}, in);
            QTRY_VERIFY(window->property("sheetMoving").toBool());
            QTest::mousePress(window, Qt::LeftButton, {}, in);
            QTest::mouseMove(window, in + QPoint(10, 0));
            QTest::mouseMove(window, in + QPoint(40, 0));
            QTest::mouseRelease(window, Qt::LeftButton, {}, in + QPoint(40, 0));
            QVERIFY(backend.plan()->hasSheetOffset());
            QVERIFY(backend.plan()->sheetOffset().x() > 0); // the drawing went right
            QTest::keyClick(window, Qt::Key_Escape);
            QVERIFY(!window->property("sheetMoving").toBool());
            backend.plan()->undo();
            QVERIFY(!backend.plan()->hasSheetOffset());
            {
                // Its side: its width alone.
                const double y = sheet->height() * 0.15;
                double x = 0;
                for (; x < sheet->width() && sheet->blockHandleAt(x, y) != "side"; x += 1) {}
                QVERIFY(x < sheet->width());
                const QPoint edge = sheet->mapToScene(QPointF(x, y)).toPoint();
                QTest::mousePress(window, Qt::LeftButton, {}, edge);
                QTest::mouseMove(window, edge + QPoint(10, 0));
                QTest::mouseMove(window, edge + QPoint(40, 0));
                QTest::mouseRelease(window, Qt::LeftButton, {}, edge + QPoint(40, 0));
                QVERIFY(backend.plan()->blockWidth() < 0.95);
                QCOMPARE(backend.plan()->blockSize(), 1.0);
                backend.plan()->undo();
                QCOMPARE(backend.plan()->blockWidth(), 1.0);
                // Its bottom: its height alone.
                const double bx = x + 30;
                double by = 0;
                for (; by < sheet->height() && sheet->blockHandleAt(bx, by) != "end"; by += 1) {}
                QVERIFY(by < sheet->height());
                const QPoint end = sheet->mapToScene(QPointF(bx, by)).toPoint();
                QTest::mousePress(window, Qt::LeftButton, {}, end);
                QTest::mouseMove(window, end + QPoint(0, 10));
                QTest::mouseMove(window, end + QPoint(0, 40));
                QTest::mouseRelease(window, Qt::LeftButton, {}, end + QPoint(0, 40));
                QVERIFY(backend.plan()->blockHeight() > 0);
                backend.plan()->undo();
                QCOMPARE(backend.plan()->blockHeight(), 0.0);
            }
            // F1 opens the guide, in English or French; its sections listed, searched.
            {
                QVERIFY(backend.guide("en").startsWith("# LXPlot user guide"));
                QVERIFY(backend.guide("fr").startsWith("# Guide d'utilisation"));
                QVERIFY(backend.guide("xx").startsWith("# LXPlot user guide"));
                QVERIFY(!backend.version().isEmpty());
                QTest::keyClick(window, Qt::Key_F1);
                QVERIFY(item(window->contentItem(), "gearButton"));
                auto *guide = item(window->contentItem(), "guideText");
                QTRY_VERIFY(guide && guide->isVisible());
                auto *sections = qobject_cast<QQuickItem *>(item(window->contentItem(), "guideSections"));
                QVERIFY(sections->property("count").toInt() >= 10);
                backend.setGuideLanguage("fr");
                QTRY_VERIFY(guide->property("text").toString().contains("Guide d'utilisation"));
                auto *search = item(window->contentItem(), "guideSearch");
                search->setProperty("text", "anchor");
                backend.setGuideLanguage("en");
                QTRY_VERIFY(sections->property("count").toInt() < 10);
                QTRY_VERIFY(guide->property("text").toString().contains("anchor"));
                search->setProperty("text", "");
                backend.setGuideLanguage("");
                QTest::keyClick(window, Qt::Key_F1);
                QTRY_VERIFY(!guide->isVisible());
            }
            // Alt+click on a layer's eye shows it alone; again, all of them.
            {
                Plan *plan = backend.plan();
                plan->addLayer("Solo test");
                QTRY_VERIFY(item(window->contentItem(), "layerEye_1"));
                auto *eye = item(window->contentItem(), "layerEye_0");
                QTRY_VERIFY(eye->isVisible());
                const QPoint at = eye->mapToScene(QPointF(eye->width() / 2, eye->height() / 2)).toPoint();
                QTest::mouseClick(window, Qt::LeftButton, Qt::AltModifier, at);
                QTRY_VERIFY(!plan->layerList()[1].visible);
                QVERIFY(plan->layerList()[0].visible);
                QTest::mouseClick(window, Qt::LeftButton, Qt::AltModifier, at);
                QTRY_VERIFY(plan->layerList()[1].visible);
                plan->undo();
                plan->undo();
                plan->undo();
            }
            // 3D pages come from the 3D view now: no box for the drawn one, no
            // adding one here; an older plan's still taken away.
            QVERIFY(!item(window->contentItem(), "pdfPage_3d"));
            QVERIFY(!item(window->contentItem(), "sketchAdd"));
            backend.plan()->setSheetPage("3d", true);
            backend.plan()->addSketchView(QVector3D(), QVector3D());
            QCOMPARE(backend.plan()->sketchViewCount(), 2);
            sheet->show("3d", 1);
            auto *remove = item(window->contentItem(), "sketchRemove");
            QTRY_VERIFY(remove->isVisible());
            QMetaObject::invokeMethod(remove, "clicked");
            QCOMPARE(backend.plan()->sketchViewCount(), 1);
            QCOMPARE(sheet->reportIndex(), 0);
            // The plan's 0 put elsewhere from the plan's menu: the rig and the view move by as much.
            if (!backend.plan()->pipes().isEmpty()) {
                auto *view = item(window->contentItem(), "planView");
                const QPointF pipeWas = backend.plan()->pipes().first().a;
                const double centerWas = view->property("centerX").toDouble();
                QMetaObject::invokeMethod(window, "originAt", Q_ARG(QVariant, QVariant(QPointF(123457, 98765))));
                QCOMPARE(backend.plan()->pipes().first().a, pipeWas - QPointF(123457, 98765));
                QCOMPARE(view->property("centerX").toDouble(), centerWas - 123457);
                backend.plan()->undo();
                QCOMPARE(backend.plan()->pipes().first().a, pipeWas);
                view->setProperty("centerX", centerWas);
                view->setProperty("centerY", view->property("centerY").toDouble() + 98765);
            }
            // The plan's page stood up, from its button; the 3D one stays across.
            sheet->show("top");
            auto *portrait = item(window->contentItem(), "pagePortrait");
            QTRY_VERIFY(portrait && portrait->isVisible());
            QMetaObject::invokeMethod(portrait, "clicked");
            QVERIFY(backend.plan()->pagePortrait("top") && !backend.plan()->pagePortrait("3d"));
            QTRY_VERIFY(portrait->property("highlighted").toBool());
            QTest::qWait(100);
            if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOTS"))
                window->grabWindow().save(qEnvironmentVariable("LXPLOT_SHOTS") + "/portrait.png");
            backend.plan()->undo();
            QVERIFY(!backend.plan()->pagePortrait("top"));
            // The pages, small: the first dragged after the second, one taken out, one opened.
            QMetaObject::invokeMethod(item(window->contentItem(), "sheetOverview"), "clicked");
            auto *grid = item(window->contentItem(), "pageGrid");
            QTRY_VERIFY(grid->isVisible() && item(window->contentItem(), "pageTile_1"));
            QTest::qWait(100);
            if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOTS"))
                window->grabWindow().save(qEnvironmentVariable("LXPLOT_SHOTS") + "/pages.png");
            const QStringList pagesBefore = backend.plan()->sheetPageList();
            auto *tile0 = item(window->contentItem(), "pageTile_0");
            auto *tile1 = item(window->contentItem(), "pageTile_1");
            const QPoint grab = tile0->mapToScene(QPointF(tile0->width() / 2, tile0->height() / 2)).toPoint();
            // On its left half: it still takes that page's place.
            const QPoint drop = tile1->mapToScene(QPointF(tile1->width() * 0.3, tile1->height() / 2)).toPoint();
            // In small steps, as a hand moves it (the grid must not take it to scroll).
            QTest::mousePress(window, Qt::LeftButton, {}, grab);
            for (int i = 1; i <= 16; ++i)
                QTest::mouseMove(window, grab + (drop - grab) * i / 16, 5);
            if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOTS"))
                window->grabWindow().save(qEnvironmentVariable("LXPLOT_SHOTS") + "/dragging.png");
            QTest::mouseRelease(window, Qt::LeftButton, {}, drop);
            QStringList reordered = pagesBefore;
            reordered.move(0, 1);
            QCOMPARE(backend.plan()->sheetPageList(), reordered);
            QVERIFY(grid->isVisible());
            QTRY_VERIFY(item(window->contentItem(), "pageRemove_1"));
            QMetaObject::invokeMethod(item(window->contentItem(), "pageRemove_1"), "clicked");
            QCOMPARE(backend.plan()->sheetPageList().size(), reordered.size() - 1);
            backend.plan()->undo();
            backend.plan()->undo();
            QCOMPARE(backend.plan()->sheetPageList(), pagesBefore);
            QTest::qWait(100); // the tiles made again, the ones before gone
            tile1 = item(window->contentItem(), "pageTile_1");
            QTRY_VERIFY(tile1);
            QTest::mouseClick(window, Qt::LeftButton, {}, tile1->mapToScene(QPointF(tile1->width() / 2, tile1->height() / 2)).toPoint());
            QTRY_VERIFY(!grid->isVisible());
            QCOMPARE(sheet->page(), 1);
            window->setProperty("mode", 0);
            window->resize(size);
        }
        // The patch list: a click on a fixture's patch, typed, Enter: patched,
        // and on to the next row's; the plan beside it.
        {
            const QSize size = window->size();
            window->resize(1600, 1000);
            window->setProperty("mode", 1);
            QTRY_VERIFY(item(window->contentItem(), "patchPlanView") && item(window->contentItem(), "patchPlanView")->isVisible());
            // Once the rows are made again for the new size (the ones before go later).
            QTest::qWait(200);
            auto *cell = item(window->contentItem(), "cell_0_patch");
            QTRY_VERIFY(cell && cell->isVisible() && cell->width() > 0);
            const QString first = backend.plan()->rows().first().toMap().value("uuid").toString();
            if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOTS"))
                window->grabWindow().save(qEnvironmentVariable("LXPLOT_SHOTS") + "/patch.png");
            {
                const QPoint at = cell->mapToScene(QPointF(cell->width() / 2, cell->height() / 2)).toPoint();
                QTest::mouseMove(window, at);
                QTest::mousePress(window, Qt::LeftButton, {}, at);
                QTest::qWait(30);
                QTest::mouseRelease(window, Qt::LeftButton, {}, at);
            }
            QTest::qWait(100);
            QTRY_VERIFY(window->activeFocusItem() && window->activeFocusItem()->objectName() == "cellEditor");
            QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
            for (const char c : QByteArray("9.301"))
                QTest::keyClick(window, c);
            QTest::keyClick(window, Qt::Key_Return);
            const auto patchOf = [&] {
                for (const Fixture &x : backend.plan()->fixtures())
                    if (x.uuid == first) return QString("%1.%2").arg(x.universe).arg(x.address);
                return QString();
            };
            QTRY_COMPARE(patchOf(), QString("9.301"));
            if (backend.plan()->rows().size() > 1)
                QTRY_VERIFY(window->activeFocusItem() && window->activeFocusItem()->objectName() == "cellEditor");
            QTest::keyClick(window, Qt::Key_Escape);
            QTRY_VERIFY(!window->activeFocusItem() || window->activeFocusItem()->objectName() != "cellEditor");
            backend.plan()->undo();

            // Two more; a lasso round the whole plan beside it picks the three fixtures.
            const QPointF hang = backend.plan()->fixtures().first().pos;
            backend.plan()->addFixture("Acme@Probe@1.gdtf", "Basic", hang.x() + 500, hang.y());
            backend.plan()->addFixture("Acme@Probe@1.gdtf", "Basic", hang.x() - 500, hang.y());
            auto *pane = item(window->contentItem(), "patchPlanMouse");
            QTest::qWait(100);
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, pane->mapToScene(QPointF(5, 5)).toPoint());
            QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier, pane->mapToScene(QPointF(5, 5)).toPoint()); // fitted
            QTest::qWait(100);
            const QPoint from = pane->mapToScene(QPointF(4, 4)).toPoint();
            const QPoint to = pane->mapToScene(QPointF(pane->width() - 4, pane->height() - 4)).toPoint();
            QTest::mousePress(window, Qt::LeftButton, {}, from);
            for (int i = 1; i <= 8; ++i)
                QTest::mouseMove(window, from + (to - from) * i / 8, 5);
            QTest::mouseRelease(window, Qt::LeftButton, {}, to);
            QCOMPARE(backend.plan()->selectionInfo().value("kind").toString(), QString("fixture"));
            QCOMPARE(backend.plan()->selectionInfo().value("fixtures").toInt(), 3);
            // Numbered on and patched on from the bar above the list.
            auto *ids = item(window->contentItem(), "severalIds");
            QTRY_VERIFY(ids->isVisible());
            if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOTS"))
                window->grabWindow().save(qEnvironmentVariable("LXPLOT_SHOTS") + "/several.png");
            ids->forceActiveFocus();
            for (const char ch : QByteArray("41"))
                QTest::keyClick(window, ch);
            QTest::keyClick(window, Qt::Key_Return);
            QList<int> numbers;
            for (const Fixture &x : backend.plan()->fixtures())
                numbers.append(x.fixtureId);
            std::sort(numbers.begin(), numbers.end());
            QCOMPARE(numbers, QList<int>({41, 42, 43}));
            auto *patchField = item(window->contentItem(), "severalPatch");
            patchField->forceActiveFocus();
            for (const char ch : QByteArray("3.1"))
                QTest::keyClick(window, ch);
            QTest::keyClick(window, Qt::Key_Return);
            QStringList patched;
            for (const Fixture &x : backend.plan()->fixtures())
                patched.append(QString("%1.%2").arg(x.universe).arg(x.address));
            patched.sort();
            QCOMPARE(patched, QStringList({"3.1", "3.4", "3.7"})); // three channels each
            // Ctrl on a row takes it out; Shift picks a run.
            QTest::qWait(100);
            auto *row1 = item(window->contentItem(), "cell_1_type");
            QTest::mouseClick(window, Qt::LeftButton, Qt::ControlModifier, row1->mapToScene(QPointF(10, 10)).toPoint());
            QCOMPARE(backend.plan()->selectionInfo().value("fixtures").toInt(), 2);
            QTest::qWait(100);
            auto *row0 = item(window->contentItem(), "cell_0_type");
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, row0->mapToScene(QPointF(10, 10)).toPoint());
            QCOMPARE(backend.plan()->selectionInfo().value("fixtures").toInt(), 1);
            QTest::qWait(100);
            auto *row2 = item(window->contentItem(), "cell_2_type");
            QTest::mouseClick(window, Qt::LeftButton, Qt::ShiftModifier, row2->mapToScene(QPointF(10, 10)).toPoint());
            QCOMPARE(backend.plan()->selectionInfo().value("fixtures").toInt(), 3);
            for (int i = 0; i < 4; ++i) // the patch, the numbers, the two fixtures
                backend.plan()->undo();
            QCOMPARE(backend.plan()->fixtures().size(), 1);
            window->setProperty("mode", 0);
            window->resize(size);
        }

        // The GDTF Share window opens on G.
        auto *share = window->findChild<QObject *>("shareDialog");
        backend.share()->setList({
            QJsonObject{{"rid", 901}, {"manufacturer", "Robert Juliat"}, {"uploader", "Manuf."}, {"revision", "1.0"},
                        {"fixture", "Dalis 862 Profile Wide Angle Asymmetric Cyclorama Light With A Very Long Name"},
                        {"lastModified", 1}, {"uuid", "a"}},
            QJsonObject{{"rid", 902}, {"manufacturer", "Acme"}, {"fixture", "Spot"}, {"uploader", "User"},
                        {"revision", "2"}, {"lastModified", 1}, {"uuid", "b"}}});
        QTest::keyClick(window, Qt::Key_G);
        QTRY_VERIFY(share->property("opened").toBool());
        QTest::qWait(300);
        if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOTS"))
            window->grabWindow().save(qEnvironmentVariable("LXPLOT_SHOTS") + "/share.png");
        // The User box hides users' files.
        auto *userBox = item(window->contentItem(), "shareShowUser");
        QVERIFY(userBox);
        QTest::mouseClick(window, Qt::LeftButton, {}, userBox->mapToScene(QPointF(12, userBox->height() / 2)).toPoint());
        QTRY_COMPARE(backend.share()->matches(), 1);
        QVERIFY(!backend.share()->showUser());
        backend.share()->setShowUser(true);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!share->property("visible").toBool());

        // Truss: picked in the drawing panel, laid a section a click, bolted end to end; Esc stops.
        window->setProperty("mode", 0);
        QTest::keyClick(window, Qt::Key_P);
        QTRY_VERIFY(item(window->contentItem(), "drawPanel")->isVisible());
        {
            // Narrowed to one maker and one shape: the pipe, then that maker's triangles.
            auto tap = [&](const char *name) {
                QQuickItem *it = nullptr;
                QTest::qWait(100); // the chips lay out again after each filter
                QTRY_VERIFY((it = item(window->contentItem(), name)));
                QTest::mouseClick(window, Qt::LeftButton, {}, it->mapToScene(QPointF(it->width() / 2, it->height() / 2)).toPoint());
            };
            auto *list = item(window->contentItem(), "trussList");
            QVERIFY(list);
            QVERIFY(!list->isVisible());
            tap("trussCurrent");
            QTRY_VERIFY(list->isVisible());
            QTest::qWait(100); // laid out
            tap("makerProlyte");
            tap("shapetriangle");
            QTRY_COMPARE(list->property("count").toInt(), 1 + 3); // H30D, X30D, H40D
            if (!qEnvironmentVariableIsEmpty("LXPLOT_SHOTS")) {
                QTest::qWait(100);
                window->grabWindow().save(qEnvironmentVariable("LXPLOT_SHOTS") + "/picker.png");
            }
            QTest::qWait(100);
            tap("truss_prolyte-h30d");
            QCOMPARE(window->property("drawTruss").toString(), QString("prolyte-h30d"));
            QTRY_VERIFY(!list->isVisible()); // closed once picked
            // Back to every maker and shape.
            tap("trussCurrent");
            QTest::qWait(100);
            tap("makerAll");
            tap("shapeAll");
            QTRY_COMPARE(list->property("count").toInt(), 1 + int(TrussModel::catalogue().size()));
            tap("trussCurrent");
            QTRY_VERIFY(!list->isVisible());
        }
        window->setProperty("drawTruss", "asd-sz290");
        window->setProperty("drawLength", 2000.0);
        window->setProperty("drawAngle", 0.0);
        QTRY_VERIFY(item(window->contentItem(), "section2000"));
        const int before = backend.plan()->pipeCount();
        auto *view = item(window->contentItem(), "planView");
        const QPointF at = view->property("pxPerMeter").toDouble() > 0
            ? area->mapToScene(QPointF(area->width() / 2, area->height() / 3)) : QPointF();
        QTest::mouseMove(window, at.toPoint());
        QTRY_VERIFY(view->property("pipePreview").toBool());
        QTest::mouseClick(window, Qt::LeftButton, {}, at.toPoint());
        QCOMPARE(backend.plan()->pipeCount(), before + 1);
        // Two metres to the right, where the next one goes: it snaps on.
        const double px = view->property("pxPerMeter").toDouble();
        const QPoint next = (at + QPointF(2 * px, 3)).toPoint();
        QTest::mouseMove(window, next);
        QTRY_VERIFY(view->property("pipeSnapped").toBool());
        QTest::mouseClick(window, Qt::LeftButton, {}, next);
        QCOMPARE(backend.plan()->pipeCount(), before + 1);
        QCOMPARE(backend.plan()->pipes().last().parts, (QList<double>{2000, 2000}));
        QCOMPARE(window->property("tool").toString(), QString("pipe"));
        // A 90° corner from the panel, onto the far end, turning toward the pointer; then back to sections.
        auto *cornerButton = item(window->contentItem(), "corner90x2");
        QVERIFY(cornerButton);
        QTest::mouseClick(window, Qt::LeftButton, {}, cornerButton->mapToScene(QPointF(cornerButton->width() / 2, cornerButton->height() / 2)).toPoint());
        QCOMPARE(window->property("drawWays").toInt(), 2);
        const QPoint bend = (at + QPointF(3.4 * px, -0.3 * px)).toPoint();
        QTest::mouseMove(window, bend);
        QTRY_VERIFY(view->property("pipeSnapped").toBool());
        QTest::mouseClick(window, Qt::LeftButton, {}, bend);
        QCOMPARE(backend.plan()->pipeCount(), before + 2);
        QVERIFY(backend.plan()->pipes().last().isCorner());
        QCOMPARE(window->property("drawWays").toInt(), 0);
        QTest::keyClick(window, Qt::Key_Escape);
        QCOMPARE(window->property("tool").toString(), QString("select"));
        QVERIFY(!view->property("pipePreview").toBool());

        // A fixture's ID bubble is picked up and dragged off its place.
        {
            Plan *plan = backend.plan();
            const Fixture fx = plan->fixtures().first();
            plan->select(fx.uuid);
            plan->setSelected("fixtureId", 42);
            auto *pv = qobject_cast<PlanView *>(view);
            QVERIFY(pv);
            const QPointF at0 = pv->toView(fx.pos.x(), fx.pos.y());
            QPointF grab;
            for (int dy = 0; dy < 120 && grab.isNull(); dy += 2)
                if (pv->labelAt(at0.x(), at0.y() + dy).value("part").toString() == "id")
                    grab = QPointF(at0.x(), at0.y() + dy + 3);
            QVERIFY(!grab.isNull());
            const QPoint from = view->mapToScene(grab).toPoint();
            QTest::mousePress(window, Qt::LeftButton, {}, from);
            for (int i = 1; i <= 6; ++i)
                QTest::mouseMove(window, from + QPoint(i * 10, i * 10));
            QTest::mouseRelease(window, Qt::LeftButton, {}, from + QPoint(60, 60));
            const Fixture after = plan->fixtures().first();
            QVERIFY(after.idOffset.x() > 0 && after.idOffset.y() < 0);
            QCOMPARE(after.pos, fx.pos);
            plan->undo();
            QVERIFY(plan->fixtures().first().idOffset.isNull());
        }

        // Shift+D spreads the selected fixtures between two clicks on the plan.
        {
            Plan *plan = backend.plan();
            QVERIFY(!plan->fixtures().isEmpty());
            const qsizetype count = plan->fixtures().size();
            if (count < 2)
                QVERIFY(!plan->addFixture(plan->fixtures().first().type, plan->fixtures().first().mode, 0, -6000).isEmpty());
            {
                // The clicks where they are, not held on the pipe's middle by the magnet.
                QTest::keyClick(window, Qt::Key_M, Qt::ShiftModifier);
                QVERIFY(!backend.magnet());
                plan->select(plan->fixtures()[0].uuid);
                plan->select(plan->fixtures()[1].uuid, true);
                QTest::keyClick(window, Qt::Key_D, Qt::ShiftModifier);
                QCOMPARE(window->property("tool").toString(), QString("spread"));
                auto *pv = qobject_cast<PlanView *>(view);
                // Two clicks either side of the middle of the view, 4 m apart.
                const QPointF mid = pv->toPlan(pv->width() / 2, pv->height() / 2);
                const QPointF left(std::round(mid.x() / 1000) * 1000 - 2000, std::round(mid.y() / 1000) * 1000);
                const QPoint from = view->mapToScene(pv->toView(left.x(), left.y())).toPoint();
                const QPoint to = view->mapToScene(pv->toView(left.x() + 4000, left.y())).toPoint();
                QTest::mouseClick(window, Qt::LeftButton, {}, from);
                QTest::mouseMove(window, to);
                QTest::mouseClick(window, Qt::LeftButton, {}, to);
                QCOMPARE(window->property("tool").toString(), QString("select"));
                QList<double> xs{plan->fixtures()[0].pos.x(), plan->fixtures()[1].pos.x()};
                std::sort(xs.begin(), xs.end());
                // (Over a pipe they hang on it: its line, to the micron.)
                QVERIFY(std::abs(xs[0] - left.x()) < 1e-3 && std::abs(xs[1] - left.x() - 4000) < 1e-3);
                backend.setMagnet(true);
                plan->undo();
                if (count < 2)
                    plan->undo();
                QCOMPARE(plan->fixtures().size(), count);
            }
        }

        // 4 shows the four views; in the front one a fixture is dragged up, and R turns it there.
        {
            Plan *plan = backend.plan();
            QTest::keyClick(window, Qt::Key_4);
            QCOMPARE(window->property("mode").toInt(), 4);
            auto *front = qobject_cast<PlanView *>(item(window->contentItem(), "frontView"));
            QVERIFY(front);
            QTest::qWait(200);
            const Fixture fx = plan->fixtures().first();
            QPointF centre;
            for (const ElevationItem &e : plan->elevation("front"))
                if (e.uuid == fx.uuid)
                    centre = e.bounds().center();
            QVERIFY(!centre.isNull());
            const QPoint from = front->mapToScene(front->toView(centre.x(), centre.y())).toPoint();
            QVERIFY(front->isVisible() && QRectF(0, 0, front->width(), front->height()).contains(front->toView(centre.x(), centre.y())));
            QTest::mouseMove(window, from);
            QTest::mousePress(window, Qt::LeftButton, {}, from);
            for (int i = 1; i <= 6; ++i)
                QTest::mouseMove(window, from - QPoint(0, i * 10));
            QTest::mouseRelease(window, Qt::LeftButton, {}, from - QPoint(0, 60));
            QCOMPARE(plan->selection(), QStringList{fx.uuid});
            QVERIFY(plan->fixtures().first().z > fx.z + 100);
            QVERIFY(plan->fixtures().first().pipe.isEmpty());
            QCOMPARE(window->property("activeView").toString(), QString("front"));
            QTest::keyClick(window, Qt::Key_R);
            const QVector3D beam = plan->fixtures().first().orientation().rotatedVector({0, 0, -1});
            QVERIFY2(std::abs(beam.z()) < 1e-3f, qPrintable(QString::number(beam.z())));
            plan->undo();
            plan->undo();
            QCOMPARE(plan->fixtures().first().z, fx.z);
            QTest::keyClick(window, Qt::Key_4);
            QCOMPARE(window->property("mode").toInt(), 0);
        }

        // S draws shapes, one after another, two clicks each, until Esc.
        QTest::keyClick(window, Qt::Key_S);
        QCOMPARE(window->property("tool").toString(), QString("shape"));
        QVERIFY(item(window->contentItem(), "shapePanel")->isVisible());
        auto *boxButton = item(window->contentItem(), "shape_box");
        QTest::mouseClick(window, Qt::LeftButton, {}, boxButton->mapToScene(QPointF(boxButton->width() / 2, boxButton->height() / 2)).toPoint());
        QCOMPARE(window->property("drawShape").toString(), QString("box"));
        const int shapes = backend.plan()->tapeCount();
        const QPoint corner1 = (at + QPointF(0, 2 * px)).toPoint(), corner2 = (at + QPointF(2 * px, 3 * px)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, {}, corner1);
        QTest::mouseMove(window, corner2);
        QTRY_VERIFY(view->property("pipePreview").toBool());
        QTest::mouseClick(window, Qt::LeftButton, {}, corner2);
        QCOMPARE(backend.plan()->tapeCount(), shapes + 1);
        QCOMPARE(backend.plan()->tapes().last().kind, QString("box"));
        QCOMPARE(window->property("tool").toString(), QString("shape"));
        QTest::keyClick(window, Qt::Key_Escape);
        QCOMPARE(window->property("tool").toString(), QString("select"));

        // A saved plan shows under Recent; a copy left by a crash comes back
        // through the window as the plan, unsaved.
        QVERIFY(backend.plan()->save(dir.path() + "/window.lxplot"));
        QTRY_VERIFY(item(window->contentItem(), "recentButton")->isVisible());
        const QString left = backend.recovery()->folder() + "/left.lxplot-recovery";
        QJsonObject copy{{"of", ""}, {"name", "left"}, {"savedAt", "2026-12-12T05:40:00"}};
        Plan crashed(library);
        crashed.addFixture("Acme@Probe@1.gdtf", "", 0, 0);
        copy.insert("plan", crashed.toJson());
        QVERIFY(write(left, QJsonDocument(copy).toJson()));
        QVERIFY(QMetaObject::invokeMethod(window, "carryOn", Q_ARG(QVariant, QVariant("recover:" + left))));
        QCOMPARE(backend.plan()->fixtureCount(), 1);
        QVERIFY(backend.plan()->dirty());
        QVERIFY(!QFile::exists(left));

        // An external library: the list switches to it, and a type hung from it
        // is copied into the library first.
        {
            QDir().mkpath(dir.path() + "/catalogue");
            writeGdtf(dir.path() + "/catalogue", "Acme@Other@1.gdtf");
            backend.setExternalFolder(dir.path() + "/catalogue");
            auto *source = item(window->contentItem(), "librarySource");
            QVERIFY(source);
            QTRY_VERIFY(source->isVisible());
            auto *pane = list->parentItem();
            while (pane && !pane->property("showingExternal").isValid())
                pane = pane->parentItem();
            QVERIFY(pane);
            pane->setProperty("external", true);
            QTRY_COMPARE(list->property("count").toInt(), 1);
            list->setProperty("currentIndex", 0);
            QCOMPARE(pane->property("currentFileName").toString(), QString("Acme@Other@1.gdtf"));
            QVERIFY(!library->type("Acme@Other@1.gdtf"));
            QMetaObject::invokeMethod(pane, "place");
            QVERIFY(library->type("Acme@Other@1.gdtf"));
            QTest::keyClick(window, Qt::Key_Escape);
            pane->setProperty("external", false);
            backend.setExternalFolder(QString());
            QTRY_VERIFY(!source->isVisible());
        }

        // A section stood up in three clicks on the plan, then a volume's heights taken off it in the side view.
        {
            CadDrawing section;
            QString error;
            QVERIFY(Cad::readDxf(sectionDxf(), &section, &error));
            const QString uuid = backend.plan()->addUnderlay(section, "Section");
            window->setProperty("mode", 0);
            window->setProperty("plotView", "top");
            auto *planView = item(window->contentItem(), "planView");
            auto *planArea = item(window->contentItem(), "planArea");
            QVERIFY(planView && planArea);
            // The three clicks (x 0 to 1 m, y -3 to 5 m) in the middle of the view, whatever
            // the window's size: at its edges the view's own buttons would take them.
            planView->setProperty("pxPerMeter", std::min(20.0, std::min(planArea->width(), planArea->height()) * 0.5 / 8));
            planView->setProperty("centerX", 500.0);
            planView->setProperty("centerY", 1000.0);
            auto at = [&](QQuickItem *view, QQuickItem *area, double x, double y) {
                QPointF p;
                QMetaObject::invokeMethod(view, "toView", Q_RETURN_ARG(QPointF, p), Q_ARG(double, x), Q_ARG(double, y));
                return area->mapToScene(p).toPoint();
            };
            window->setProperty("drawingUuid", uuid);
            window->setProperty("tool", "standDrawing");
            // Nothing left over the plan from the steps before (a popup closing
            // would take the first click), the window ready for clicks.
            QVERIFY(QTest::qWaitForWindowActive(window));
            QTRY_VERIFY2(openPopups(window).isEmpty(), qPrintable(openPopups(window).join(", ")));
            // Its floor's left end (held by the magnet), where it goes, and which way it runs:
            // each click taken before the next.
            const QList<QPointF> clicks{{60, 2050}, {1000, -3000}, {1000, 5000}};
            for (int i = 0; i < clicks.size(); ++i) {
                const QPoint p = at(planView, planArea, clicks[i].x(), clicks[i].y());
                // The plan's own, not a button or a panel over it.
                QQuickItem *top = window->contentItem();
                for (QQuickItem *in = top; in;) {
                    QQuickItem *next = nullptr;
                    const QList<QQuickItem *> children = in->childItems();
                    for (auto c = children.crbegin(); c != children.crend(); ++c)
                        if ((*c)->isVisible() && (*c)->isEnabled() && (*c)->contains((*c)->mapFromScene(p))
                            && ((*c)->acceptedMouseButtons() || !(*c)->childItems().isEmpty())) {
                            next = *c;
                            break;
                        }
                    if (next)
                        top = next;
                    in = next;
                }
                QVERIFY2(top == planArea || planArea->isAncestorOf(top),
                         qPrintable(QString("click %1 at %2,%3 lands on %4 (%5); window %6×%7, plan %8×%9")
                                        .arg(i + 1).arg(p.x()).arg(p.y()).arg(top->objectName(), top->metaObject()->className())
                                        .arg(window->width()).arg(window->height()).arg(planArea->width()).arg(planArea->height())));
                QTest::mouseClick(window, Qt::LeftButton, {}, p);
                if (i + 1 < clicks.size())
                    QTRY_COMPARE_WITH_TIMEOUT(window->property("standStep").toInt(), i + 1, 2000);
            }
            QTRY_VERIFY2_WITH_TIMEOUT(backend.plan()->underlays().last().standing,
                                      qPrintable(QString("not stood up, tool %1").arg(window->property("tool").toString())), 2000);
            const Underlay u = backend.plan()->underlays().last();
            QVERIFY(u.standing);
            QVERIFY(QLineF(u.base, QPointF(0, 2)).length() < 1e-6);
            QVERIFY(std::abs(u.rotation - 90) < 1);
            QCOMPARE(window->property("mode").toInt(), 4);
            QCOMPARE(window->property("tool").toString(), QString("select"));

            // The gallery's underside and top, clicked near its corners in the side view.
            window->setProperty("tool", "heights");
            auto *sideView = item(window->contentItem(), "sideView");
            auto *sideArea = item(window->contentItem(), "sideArea");
            QVERIFY(sideView && sideArea);
            // Once the four views are laid out and fitted on their own.
            QTest::qWait(300);
            sideView->setProperty("pxPerMeter", 40.0);
            sideView->setProperty("centerX", 0.0);
            sideView->setProperty("centerY", 4000.0);
            const QPointF bottom = Plan::project("side", u.roomPoint(QPointF(3, 6)));
            const QPointF top = Plan::project("side", u.roomPoint(QPointF(3, 6.5)));
            QTest::mouseClick(window, Qt::LeftButton, {}, at(sideView, sideArea, bottom.x() + 60, bottom.y() - 60));
            QTest::mouseClick(window, Qt::LeftButton, {}, at(sideView, sideArea, top.x() + 60, top.y() + 60));
            QCOMPARE(window->property("extrudeBase").toDouble(), 4000.0);
            QCOMPARE(window->property("extrudeTall").toDouble(), 500.0);
            QCOMPARE(window->property("tool").toString(), QString("drawingPick"));
            QTest::keyClick(window, Qt::Key_Escape);
            window->setProperty("mode", 0);
            backend.plan()->removeUnderlay(uuid);
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(LxplotTests)
#include "lxplot_tests.moc"
