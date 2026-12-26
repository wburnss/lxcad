#include "cli.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include "gdtfshare.h"
#include "library.h"
#include "plan.h"

#include <QEventLoop>
#include <QTimer>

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
    "  lxplot [file]                         open the window, with a .lxplot, .mvr or .gdtf\n"
    "  lxplot info <file.gdtf>... [--json]   what a fixture type holds: modes, footprints, size\n"
    "  lxplot convert <in> <out> [--lighting | --structure]\n"
    "                                       .lxplot, .mvr, .dwg, .dxf or .pdf in (a drawing laid under an\n"
    "                                       empty plan); .lxplot, .mvr, .pdf or .csv out;\n"
    "                                       a PDF of the lighting or the structure pages alone\n"
    "  lxplot update-library [--check]       newer revisions from GDTF Share, with the login the window saved\n"
    "  lxplot share-download <folder> [--check]\n"
    "                                       the manufacturers' latest revision of every fixture type on\n"
    "                                       GDTF Share, as files into a folder of its own (run it again\n"
    "                                       to resume); --check says how many and how big\n"
    "  lxplot --help | --version\n";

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

int convert(const QString &in, const QString &target, const QString &part = QString()) {
    // A scratch library, so converting never adds to the user's.
    Library library;
    library.reload();
    // The reload is asynchronous; read the folder synchronously instead.
    for (const QFileInfo &f : QDir(library.folder()).entryInfoList({QStringLiteral("*.gdtf")}, QDir::Files))
        library.loadNow(f.absoluteFilePath());
    Plan plan(&library);
    QString failure;
    QObject::connect(&plan, &Plan::failed, [&failure](const QString &m) { failure = m; });
    const QString inSuffix = QFileInfo(in).suffix().toLower();
    const bool read = inSuffix == QLatin1String("mvr") ? plan.importMvr(in)
                      : inSuffix == QLatin1String("dwg") || inSuffix == QLatin1String("dxf") || inSuffix == QLatin1String("pdf") ? !plan.importDrawing(in).isEmpty()
                                                                                             : plan.load(in);
    if (!read) {
        err() << failure << "\n";
        return 1;
    }
    const QString suffix = QFileInfo(target).suffix().toLower();
    bool ok = false;
    if (suffix == QLatin1String("mvr")) ok = plan.exportMvr(target);
    else if (suffix == QLatin1String("pdf")) ok = plan.exportPdf(target, part);
    else if (suffix == QLatin1String("csv")) ok = plan.exportCsv(target);
    else if (suffix == QLatin1String("lxplot") || suffix == QLatin1String("lxcad") || suffix == QLatin1String("rigplan")) ok = plan.save(target);
    else failure = QStringLiteral("Unknown output type: .%1").arg(suffix);
    if (!ok) {
        err() << failure << "\n";
        return 1;
    }
    out() << "Wrote " << target << " (" << plan.fixtureCount() << " fixtures, " << plan.pipeCount() << " pipes)\n";
    return 0;
}
// Waits for `done`, giving up after `seconds`.
bool waitFor(const std::function<bool()> &done, int seconds) {
    QEventLoop loop;
    QTimer tick;
    tick.setInterval(50);
    QObject::connect(&tick, &QTimer::timeout, &loop, [&] {
        if (done())
            loop.quit();
    });
    QTimer::singleShot(seconds * 1000, &loop, &QEventLoop::quit);
    tick.start();
    if (!done())
        loop.exec();
    return done();
}

int shareDownload(const QString &folder, bool apply) {
    GdtfShare share(nullptr);
    share.setSaveFolder(QDir(folder).absolutePath());
    share.start();
    waitFor([&] { return share.signedIn() && !share.busy(); }, 120);
    if (!share.signedIn()) {
        err() << (share.status().isEmpty() ? QStringLiteral("Not signed in: sign in to GDTF Share once from the window (G)")
                                           : share.status())
              << "\n";
        return 1;
    }
    const QVariantMap latest = share.manufacturersLatest();
    const int count = latest.value(QStringLiteral("count")).toInt();
    out() << count << " fixture types to download, " << QString::number(latest.value(QStringLiteral("size")).toDouble() / 1e9, 'f', 2)
          << " GB, into " << QDir(folder).absolutePath() << "\n";
    out().flush();
    if (!apply || count == 0)
        return 0;
    share.checkManufacturersLatest();
    int shown = -1;
    QObject::connect(&share, &GdtfShare::queueChanged, [&] {
        if (share.queueTotal() > 0 && share.queueDone() != shown && share.queueDone() % 25 == 0) {
            shown = share.queueDone();
            out() << share.queueDone() << " / " << share.queueTotal() << "\n";
            out().flush();
        }
    });
    share.downloadChecked();
    waitFor([&] { return share.queueTotal() == 0; }, 24 * 60 * 60);
    out() << share.status() << "\n";
    return share.statusIsError() ? 1 : 0;
}

int updateLibrary(bool apply) {
    Library library;
    for (const QFileInfo &f : QDir(library.folder()).entryInfoList({QStringLiteral("*.gdtf")}, QDir::Files))
        library.loadNow(f.absoluteFilePath());
    GdtfShare share(&library);
    share.start();
    // Signing in from the keyring, then the list when the cached one is stale.
    waitFor([&] { return share.signedIn() && !share.busy(); }, 120);
    if (!share.signedIn()) {
        err() << (share.status().isEmpty() ? QStringLiteral("Not signed in: sign in to GDTF Share once from the window (G)")
                                           : share.status())
              << "\n";
        return 1;
    }
    share.checkUpdates();
    const QVariantList updates = share.updates();
    if (updates.isEmpty()) {
        out() << "The library is up to date (" << library.count() << " fixture types)\n";
        return 0;
    }
    for (const QVariant &v : updates) {
        const QVariantMap u = v.toMap();
        out() << u.value("label").toString() << ": " << u.value("from").toString() << " -> " << u.value("to").toString()
              << (u.value("byManufacturer").toBool() ? " (manufacturer)" : " (user)") << "\n";
    }
    if (!apply)
        return 0;
    QVariantMap replaced;
    bool finished = false;
    QObject::connect(&share, &GdtfShare::libraryUpdated, [&](const QVariantMap &r) {
        replaced = r;
        finished = true;
    });
    share.updateLibrary();
    waitFor([&] { return finished; }, 600);
    for (auto it = replaced.cbegin(); it != replaced.cend(); ++it)
        out() << "  " << it.key() << "\n    -> " << it.value().toString() << "\n";
    out() << replaced.size() << " of " << updates.size() << " updated; the old files are in " << library.folder() << "/old\n";
    if (!share.status().isEmpty() && share.statusIsError())
        err() << share.status() << "\n";
    return replaced.size() == updates.size() ? 0 : 1;
}
} // namespace

namespace Cli {

bool isCommand(const QStringList &args) {
    const QString first = args.value(1);
    return first == QLatin1String("info") || first == QLatin1String("convert") || first == QLatin1String("update-library") || first == QLatin1String("share-download")
           || first == QLatin1String("--help")
           || first == QLatin1String("-h") || first == QLatin1String("--version");
}

int run(const QStringList &args) {
    const QString command = args.value(1);
    if (command == QLatin1String("--version")) {
        out() << "lxplot " << QCoreApplication::applicationVersion() << "\n";
        return 0;
    }
    if (command == QLatin1String("info")) {
        QStringList files = args.mid(2);
        const bool json = files.removeAll(QStringLiteral("--json")) > 0;
        if (!files.isEmpty())
            return info(files, json);
    }
    if (command == QLatin1String("share-download") && args.size() >= 3 && !args[2].startsWith(QLatin1String("--")))
        return shareDownload(args[2], !args.contains(QStringLiteral("--check")));
    if (command == QLatin1String("update-library"))
        return updateLibrary(!args.contains(QStringLiteral("--check")));
    if (command == QLatin1String("convert") && args.size() == 4)
        return convert(args[2], args[3]);
    if (command == QLatin1String("convert") && args.size() == 5
        && (args[4] == QLatin1String("--lighting") || args[4] == QLatin1String("--structure")))
        return convert(args[2], args[3], args[4].mid(2));
    (command == QLatin1String("--help") || command == QLatin1String("-h") ? out() : err()) << kUsage;
    return command == QLatin1String("--help") || command == QLatin1String("-h") ? 0 : 1;
}

} // namespace Cli
