// lxplot: lighting plans from GDTF fixture types, exported to MVR, PDF and CSV.

#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QStandardPaths>
#include <QIcon>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>

#include "proplook.h"
#include "backend.h"
#include "cli.h"
#include "planview.h"
#include "sheetview.h"
#include "trussgeometry.h"
#include "drapegeometry.h"
#include "prismgeometry.h"
#include "detailgeometry.h"
#include "underlaygeometry.h"
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
#include <QApplication>
#include "dialogfilepicker.h"
#else
#include "portalfilepicker.h"
#endif
#ifdef Q_OS_WIN
#include <windows.h>
#include <cstdio>
#endif
#include "thumbnails.h"
#include "theme.h"
#include "translator.h"

namespace {
// The app was called Rig Plan, then LXCAD: its settings, library, recovery
// copies and caches move to LXPlot's folders once, the first time it starts.
void moveFromOldNames() {
    const QList<QPair<QStandardPaths::StandardLocation, QStandardPaths::StandardLocation>> places = {
        {QStandardPaths::GenericConfigLocation, QStandardPaths::AppConfigLocation},
        {QStandardPaths::GenericDataLocation, QStandardPaths::AppLocalDataLocation},
        {QStandardPaths::GenericCacheLocation, QStandardPaths::GenericCacheLocation},
    };
    // The latest name first: its folders are the ones in use.
    for (const QString &name : {QStringLiteral("lxcad"), QStringLiteral("rigplan")}) {
        for (const auto &[generic, own] : places) {
            const QString from = QStandardPaths::writableLocation(generic) + QLatin1Char('/') + name;
            const QString to = own == generic ? QStandardPaths::writableLocation(generic) + QStringLiteral("/lxplot")
                                              : QStandardPaths::writableLocation(own);
            if (from == to || !QFileInfo(from).isDir() || QFileInfo::exists(to))
                continue;
            QDir().mkpath(QFileInfo(to).path());
            if (!QDir().rename(from, to))
                continue;
            // Unsaved work left under the old name.
            QDir recovery(to + QStringLiteral("/recovery"));
            for (const QFileInfo &f : recovery.entryInfoList({QStringLiteral("*.%1-recovery").arg(name)}, QDir::Files))
                recovery.rename(f.fileName(), f.completeBaseName() + QStringLiteral(".lxplot-recovery"));
        }
    }
}
} // namespace

int main(int argc, char *argv[]) {
    // QGuiApplication needs a display unless told otherwise; commands run without one.
    QStringList rawArgs;
    for (int i = 0; i < argc; ++i)
        rawArgs.append(QString::fromLocal8Bit(argv[i]));
    const bool command = Cli::isCommand(rawArgs);
    if (command) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
#ifdef Q_OS_WIN
        // LXPlot.exe is a windowed program: a command's output goes to the
        // console it was typed in, when there is one.
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE *stream = nullptr;
            freopen_s(&stream, "CONOUT$", "w", stdout);
            freopen_s(&stream, "CONOUT$", "w", stderr);
        }
#endif
    }

#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    // Qt Widgets, for the system's open and save dialogs.
    QApplication app(argc, argv);
#else
    QGuiApplication app(argc, argv);
#endif
    app.setApplicationName("lxplot");
    app.setApplicationVersion(QStringLiteral(LXPLOT_VERSION));

    // Matches the window to lxplot.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("lxplot");
    app.setWindowIcon(QIcon::fromTheme("lxplot", QIcon(":/lxplot.svg")));

    moveFromOldNames();
    if (command)
        return Cli::run(app.arguments());

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    auto *library = new Library;
    // The fixtures it comes with: conventionals (PAR 64s, profiles, PCs) and a few LED ones.
    library->addMissing(QStringLiteral(":/conventional"));
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    Backend backend(new DialogFilePicker, library);
#else
    Backend backend(new PortalFilePicker, library);
#endif
    backend.library()->reload();
    backend.share()->start();
    qmlRegisterType<PlanView>("Lxplot", 1, 0, "PlanView");
    qmlRegisterType<SheetView>("Lxplot", 1, 0, "SheetView");
    qmlRegisterType<TrussGeometry>("Lxplot", 1, 0, "TrussGeometry");
    qmlRegisterType<DrapeGeometry>("Lxplot", 1, 0, "DrapeGeometry");
    qmlRegisterType<PrismGeometry>("Lxplot", 1, 0, "PrismGeometry");
    qmlRegisterType<DetailGeometry>("Lxplot", 1, 0, "DetailGeometry");
    qmlRegisterType<PropLook>("Lxplot", 1, 0, "PropLook");
    qmlRegisterType<UnderlayGeometry>("Lxplot", 1, 0, "UnderlayGeometry");
    qmlRegisterUncreatableType<Plan>("Lxplot", 1, 0, "Plan", QStringLiteral("The backend owns the plan"));

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.addImageProvider(QStringLiteral("gdtf"), new Thumbnails(backend.library(), [&backend] { return backend.externalLibrary(); }));
    engine.addImageProvider(QStringLiteral("gobo"), new GoboImages(backend.library()));
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;
    if (const QString file = app.arguments().value(1); !file.isEmpty()) {
        // A file given: the last plan is not offered, even while a drawing is still being read.
        if (QObject *offer = engine.rootObjects().constFirst()->findChild<QObject *>(QStringLiteral("offerLast")))
            offer->setProperty("running", false);
        backend.openPath(file);
    }

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
