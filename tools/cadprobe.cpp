// Reads a DXF or a DWG and prints what it holds; with a second argument,
// draws it into that PNG, each layer in its own color on black.
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QImage>
#include <QMap>
#include <QPainter>
#include <QTextStream>
#include "cad.h"
#include "library.h"
#include "plan.h"
#include "planrenderer.h"
#include <QTemporaryDir>
#include <QVector3D>
int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    QTextStream out(stdout);
    if (app.arguments().value(1).endsWith(QLatin1String(".lxplot"))) {
        // A plan: its 3D sketch, as the PDF draws it, into the PNG.
        QTemporaryDir dir;
        Library library(dir.path());
        Plan plan(&library);
        if (!plan.load(app.arguments().value(1)))
            return 1;
        QImage image(2400, 1600, QImage::Format_RGB32);
        image.fill(Qt::white);
        QPainter painter(&image);
        plan.setSketchCamera(QVector3D(-18000, -22000, 14000), QVector3D(0.55f, 0.65f, -0.45f).normalized());
        plan.paintSketch3d(painter, QRectF(0, 0, 2400, 1600), 8);
        painter.end();
        image.save(app.arguments().value(2));
        out << "sketched\n";
        return 0;
    }
    CadDrawing d;
    QString error;
    QElapsedTimer timer;
    timer.start();
    if (!Cad::readFile(app.arguments().value(1), &d, &error)) {
        out << "failed: " << error << "\n";
        return 1;
    }
    out << "read in " << timer.elapsed() << " ms; converter " << Cad::dwgConverter() << "\n";
    qsizetype points = 0;
    for (const auto &p : d.paths)
        points += p.points.size();
    out << d.paths.size() << " paths, " << points << " points, " << d.texts.size() << " texts, " << d.layers.size() << " layers\n";
    out << "units " << d.unitMm << " mm (guessed " << d.guessedUnitMm() << "), bounds " << d.bounds.x() << "," << d.bounds.y() << " "
        << d.bounds.width() << " x " << d.bounds.height() << "\n";
    out << "skipped: " << d.skipped << "\n";
    QMap<int, int> perLayer;
    for (const auto &p : d.paths)
        ++perLayer[p.layer];
    for (int i = 0; i < d.layers.size(); ++i)
        out << "  layer " << d.layers[i].name << (d.layers[i].off ? " (off)" : "") << " #" << QString::number(d.layers[i].color & 0xffffff, 16)
            << " " << perLayer.value(i) << "\n";
    out << "packed " << d.pack().size() << " bytes\n";
    // With CADPROBE_PIPES=<layer>[:<scale>] and CADPROBE_SAVE=<file.lxplot>: pipes from that layer, saved in a plan.
    if (const QString pipes = qEnvironmentVariable("CADPROBE_PIPES"); !pipes.isEmpty()) {
        QTemporaryDir dir;
        Library library(dir.path());
        Plan plan(&library);
        const QString uuid = plan.addUnderlay(d, QStringLiteral("probe"), true);
        if (pipes.contains(':'))
            plan.setUnderlay(uuid, QStringLiteral("scale"), pipes.section(':', 1).toDouble());
        timer.restart();
        const int n = plan.pipesFromUnderlay(uuid, pipes.section(':', 0, 0));
        out << n << " pipes in " << timer.elapsed() << " ms\n";
        for (const Pipe &p : plan.pipes())
            out << "  " << p.name << " " << qRound(QLineF(p.a, p.b).length()) << " mm at " << qRound(p.a.x()) << "," << qRound(p.a.y()) << "\n";
        // What a click on the middle of each curved path would pick: doors and drapes found.
        int curved = 0, doors = 0, drapes = 0;
        const Underlay &u = plan.underlays().first();
        for (const auto &path : d.paths) {
            if (path.points.size() < 5 || path.closed)
                continue;
            ++curved;
            const QPointF mid = u.transform().map(path.points[path.points.size() / 2]);
            const QVariantMap e = plan.underlayElementAt(mid.x(), mid.y(), 5);
            if (e.contains("door") && !e.value("straight").toBool()) {
                ++doors;
                const QVariantMap door = e.value("door").toMap();
                out << "  door " << d.layers[path.layer].name << " "
                    << qRound(QLineF(door.value("x1").toDouble(), door.value("y1").toDouble(), door.value("x2").toDouble(), door.value("y2").toDouble()).length())
                    << " mm wide\n";
            }
            if (e.contains("drape")) {
                ++drapes;
                const QVariantMap dr = e.value("drape").toMap();
                out << "  drape " << d.layers[path.layer].name << " "
                    << qRound(QLineF(dr.value("x1").toDouble(), dr.value("y1").toDouble(), dr.value("x2").toDouble(), dr.value("y2").toDouble()).length())
                    << " mm\n";
            }
        }
        out << curved << " curved paths, " << doors << " doors, " << drapes << " drapes\n";
        if (const QString save = qEnvironmentVariable("CADPROBE_SAVE"); !save.isEmpty())
            plan.save(save);
    }
    // With CADPROBE_LAYER set, that layer's paths point by point.
    if (const QString dump = qEnvironmentVariable("CADPROBE_LAYER"); !dump.isEmpty())
        for (const auto &p : d.paths)
            if (d.layers[p.layer].name == dump) {
                out << (p.closed ? "  closed" : "  open") << " #" << QString::number(p.color & 0xffffff, 16) << ":";
                for (const QPointF &q : p.points)
                    out << " " << q.x() << "," << q.y();
                out << "\n";
            }
    for (const auto &p : d.paths)
        if (p.closed && d.layers[p.layer].name.contains("STAGE")) {
            out << "  closed on " << d.layers[p.layer].name << ":";
            for (const QPointF &q : p.points)
                out << " " << q.x() << "," << q.y();
            out << "\n";
        }
    for (int i = 0; i < std::min<qsizetype>(15, d.texts.size()); ++i)
        out << "  text " << d.texts[i].text.left(40).replace('\n', " / ") << " h=" << d.texts[i].height << "\n";
    out.flush();
    {
        // The plan with it laid under, drawn as the window draws it.
        QTemporaryDir dir;
        Library library(dir.path());
        Plan plan(&library);
        plan.addUnderlay(d, QStringLiteral("probe"));
        for (double zoom : {1.0, 4.0, 20.0}) {
            QImage image(1920, 1080, QImage::Format_ARGB32_Premultiplied);
            QPainter painter(&image);
            const QRectF r = plan.extent();
            const double px = std::min(1920 / r.width(), 1080 / r.height()) * 1000 * zoom;
            const QTransform t = PlanRenderer::transform(QRectF(0, 0, 1920, 1080), r.center(), px);
            PlanStyle style;
            style.background = Qt::black;
            style.ink = Qt::white;
            QElapsedTimer paintTimer;
            paintTimer.start();
            PlanRenderer::paint(painter, plan, t, QRectF(0, 0, 1920, 1080), style);
            out << "plan drawn at zoom " << zoom << " in " << paintTimer.elapsed() << " ms\n";
            painter.end();
            if (zoom == 4.0)
                image.save(app.arguments().value(2, QStringLiteral("/dev/null")) + QStringLiteral(".plan.png"));
        }
        out.flush();
    }
    if (argc > 2) {
        const int size = 3000;
        // CADPROBE_RECT=x,y,w,h draws that part of the drawing only.
        if (const QStringList r = qEnvironmentVariable("CADPROBE_RECT").split(','); r.size() == 4)
            d.bounds = QRectF(r[0].toDouble(), r[1].toDouble(), r[2].toDouble(), r[3].toDouble());
        QImage image(size, size * std::max(0.1, d.bounds.height() / std::max(1.0, d.bounds.width())), QImage::Format_RGB32);
        image.fill(Qt::black);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        const double s = (size - 20) / d.bounds.width();
        QTransform t;
        t.translate(10, image.height() - 10);
        t.scale(s, -s);
        t.translate(-d.bounds.left(), -d.bounds.top());
        for (const auto &p : d.paths) {
            if (d.layers[p.layer].off)
                continue;
            QPen pen{QColor(d.colorOf(p)), 0};
            pen.setCosmetic(true);
            if (p.dashed)
                pen.setStyle(Qt::DashLine);
            painter.setPen(pen);
            const QPolygonF poly = t.map(p.points);
            if (p.closed)
                painter.drawPolygon(poly);
            else
                painter.drawPolyline(poly);
        }
        for (const auto &x : d.texts) {
            if (d.layers[x.layer].off)
                continue;
            painter.save();
            painter.translate(t.map(x.at));
            painter.rotate(-x.rotation);
            QFont f;
            f.setPixelSize(std::max(1, int(x.height * s)));
            painter.setFont(f);
            painter.setPen(QColor(d.colorOf(x)));
            painter.drawText(QPointF(0, 0), x.text.section('\n', 0, 0));
            painter.restore();
        }
        painter.end();
        image.save(app.arguments().value(2));
        out << "drawn\n";
    }
}
