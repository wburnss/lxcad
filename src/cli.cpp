#include "cli.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include "library.h"
#include "plan.h"

namespace {
QTextStream &out() {
    static QTextStream s(stdout);
    return s;
}
QTextStream &err() {
    static QTextStream s(stderr);
    return s;
}

const char *kUsage =
    "Usage:\n"
    "  rigplan [file]                         open the window, with a .rigplan, .mvr or .gdtf\n"
    "  rigplan info <file.gdtf>... [--json]   what a fixture type holds: modes, footprints, size\n"
    "  rigplan convert <in> <out>             .rigplan or .mvr in; .rigplan, .mvr, .pdf or .csv out\n"
    "  rigplan --help | --version\n";

int info(const QStringList &files, bool json) {
    QJsonArray all;
    int failures = 0;
    for (const QString &path : files) {
        QString error;
        const GdtfType t = Gdtf::load(path, &error);
        if (!t.isValid()) {
            err() << path << ": " << error << "\n";
            ++failures;
            continue;
        }
        QJsonArray modes;
        for (const GdtfMode &m : t.modes)
            modes.append(QJsonObject{{QStringLiteral("name"), m.name}, {QStringLiteral("footprint"), m.footprint}});
        const QRectF b = t.bounds();
        all.append(QJsonObject{
            {QStringLiteral("file"), t.fileName}, {QStringLiteral("manufacturer"), t.manufacturer},
            {QStringLiteral("name"), t.name}, {QStringLiteral("shortName"), t.shortName},
            {QStringLiteral("modes"), modes}, {QStringLiteral("weightKg"), t.weight},
            {QStringLiteral("powerW"), t.power}, {QStringLiteral("beamAngle"), t.beamAngle},
            {QStringLiteral("moving"), t.moving},
            {QStringLiteral("topViewMm"), QJsonArray{qRound(b.width() * 1000), qRound(b.height() * 1000)}},
        });
        if (!json) {
            out() << t.label() << "\n";
            for (const GdtfMode &m : t.modes)
                out() << "  " << m.name << ": " << m.footprint << " channels\n";
            out() << "  " << t.weight << " kg, " << t.power << " W, beam " << t.beamAngle << "°\n";
        }
    }
    if (json)
        out() << QJsonDocument(all).toJson(QJsonDocument::Indented);
    return failures ? 1 : 0;
}

int convert(const QString &in, const QString &target) {
    // A scratch library, so converting never adds to the user's.
    Library library;
    library.reload();
    // The reload is asynchronous; read the folder synchronously instead.
    for (const QFileInfo &f : QDir(library.folder()).entryInfoList({QStringLiteral("*.gdtf")}, QDir::Files))
        library.loadNow(f.absoluteFilePath());
    Plan plan(&library);
    QString failure;
    QObject::connect(&plan, &Plan::failed, [&failure](const QString &m) { failure = m; });
    const bool read = in.endsWith(QLatin1String(".mvr"), Qt::CaseInsensitive) ? plan.importMvr(in) : plan.load(in);
    if (!read) {
        err() << failure << "\n";
        return 1;
    }
    const QString suffix = QFileInfo(target).suffix().toLower();
    bool ok = false;
    if (suffix == QLatin1String("mvr")) ok = plan.exportMvr(target);
    else if (suffix == QLatin1String("pdf")) ok = plan.exportPdf(target);
    else if (suffix == QLatin1String("csv")) ok = plan.exportCsv(target);
    else if (suffix == QLatin1String("rigplan")) ok = plan.save(target);
    else failure = QStringLiteral("Unknown output type: .%1").arg(suffix);
    if (!ok) {
        err() << failure << "\n";
        return 1;
    }
    out() << "Wrote " << target << " (" << plan.fixtureCount() << " fixtures, " << plan.pipeCount() << " pipes)\n";
    return 0;
}
} // namespace

namespace Cli {

bool isCommand(const QStringList &args) {
    const QString first = args.value(1);
    return first == QLatin1String("info") || first == QLatin1String("convert") || first == QLatin1String("--help")
           || first == QLatin1String("-h") || first == QLatin1String("--version");
}

int run(const QStringList &args) {
    const QString command = args.value(1);
    if (command == QLatin1String("--version")) {
        out() << "rigplan " << QCoreApplication::applicationVersion() << "\n";
        return 0;
    }
    if (command == QLatin1String("info")) {
        QStringList files = args.mid(2);
        const bool json = files.removeAll(QStringLiteral("--json")) > 0;
        if (!files.isEmpty())
            return info(files, json);
    }
    if (command == QLatin1String("convert") && args.size() == 4)
        return convert(args[2], args[3]);
    (command == QLatin1String("--help") || command == QLatin1String("-h") ? out() : err()) << kUsage;
    return command == QLatin1String("--help") || command == QLatin1String("-h") ? 0 : 1;
}

} // namespace Cli
