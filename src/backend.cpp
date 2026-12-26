#include "modelimport.h"
#include "props.h"
#include "backend.h"
#include "sheetimage.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QKeyEvent>

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>

#include <memory>

#include "cad.h"

bool Backend::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease)
        return QObject::eventFilter(watched, event);
    auto *key = static_cast<QKeyEvent *>(event);
    if (key->key() == Qt::Key_AltGr)
        m_altGr = event->type() == QEvent::KeyPress;
    // Alt+G, or AltGr+G whatever its layout makes of it (the G key by its place,
    // as AltGr gives it another character): a step through groups.
    if (event->type() == QEvent::KeyPress && watched->isWindowType()) {
        const Qt::KeyboardModifiers mods = key->modifiers();
        const bool alt = (mods & (Qt::AltModifier | Qt::GroupSwitchModifier)) || m_altGr;
        const quint32 scan = key->nativeScanCode();
#if defined(Q_OS_WIN)
        const bool gKey = key->key() == Qt::Key_G || scan == 0x22;
#elif defined(Q_OS_MACOS)
        const bool gKey = key->key() == Qt::Key_G || key->nativeVirtualKey() == 5; // kVK_ANSI_G
#else
        const bool gKey = key->key() == Qt::Key_G || scan == 42; // evdev KEY_G + 8
#endif
        QObject *focus = QGuiApplication::focusObject();
        const bool typing = focus && focus->property("cursorPosition").isValid();
        if (alt && gKey && !typing && !(mods & Qt::ControlModifier && !(mods & Qt::AltModifier))) {
            if (!key->isAutoRepeat())
                emit groupStep(mods & Qt::ShiftModifier);
            return true;
        }
    }
    if (key->key() == Qt::Key_Alt && event->type() == QEvent::KeyRelease && !key->isAutoRepeat() && watched->isWindowType()) {
        emit altReleased();
        return QObject::eventFilter(watched, event);
    }
    // Only bare R, only once per press, and never while typing in a field.
    if (key->key() != Qt::Key_R || key->isAutoRepeat() || (key->modifiers() & ~Qt::KeypadModifier) != Qt::NoModifier)
        return QObject::eventFilter(watched, event);
    // The event goes past several objects; act on the window's only.
    if (!watched->isWindowType())
        return QObject::eventFilter(watched, event);
    QObject *focus = QGuiApplication::focusObject();
    if (focus && focus->property("cursorPosition").isValid())
        return QObject::eventFilter(watched, event);
    const bool down = event->type() == QEvent::KeyPress;
    if (down == m_turning)
        return true;
    m_turning = down;
    emit turningChanged();
    if (!down)
        emit turnReleased();
    return true;
}

Backend::Backend(FilePicker *picker, Library *library, QObject *parent)
    : QObject(parent), m_picker(picker), m_library(library) {
    m_picker->setParent(this);
    m_library->setParent(this);
    m_filter = new LibraryFilter(m_library, this);
    m_plan = new Plan(m_library, this);
    m_share = new GdtfShare(m_library, this);
    m_simulator = new Simulator(m_plan, m_library, this);
    m_recovery = new Recovery(m_plan, QString(), this);
    {
        QFile file(QDir(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)).filePath(QStringLiteral("recent.json")));
        if (file.open(QIODevice::ReadOnly))
            for (const QJsonValue &v : QJsonDocument::fromJson(file.readAll()).array())
                m_recent.append(v.toString());
    }
    {
        QFile file(QDir(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)).filePath(QStringLiteral("settings.json")));
        if (file.open(QIODevice::ReadOnly))
        {
            const QJsonObject settings = QJsonDocument::fromJson(file.readAll()).object();
            m_magnet = settings.value(QStringLiteral("magnet")).toBool(true);
            m_paperView = settings.value(QStringLiteral("paperView")).toBool(false);
            m_showHanging = settings.value(QStringLiteral("showHanging")).toBool(false);
            m_guideLanguage = settings.value(QStringLiteral("guideLanguage")).toString();
            const QString external = settings.value(QStringLiteral("externalLibrary")).toString();
            if (!external.isEmpty() && QFileInfo(external).isDir())
                setExternalFolder(external);
        }
    }
    // A plan saved or opened goes to the top of the recent files.
    connect(m_plan, &Plan::filePathChanged, this, [this] {
        if (!m_plan->filePath().isEmpty() && QFileInfo::exists(m_plan->filePath()))
            remember(m_plan->filePath());
    });
    // Shortcuts only see a key go down; holding R needs its release too.
    if (QCoreApplication::instance())
        QCoreApplication::instance()->installEventFilter(this);
    connect(m_picker, &FilePicker::opened, this, &Backend::onOpened);
    connect(m_picker, &FilePicker::saved, this, &Backend::onSaved);
    connect(m_picker, &FilePicker::failed, this, [this](const QString &m) { say(m, true); });
    connect(m_plan, &Plan::failed, this, [this](const QString &m) { say(m, true); });
    connect(m_plan, &Plan::notice, this, [this](const QString &m) { say(m); });
    connect(m_library, &Library::lastErrorChanged, this, [this] { say(m_library->lastError(), true); });
    connect(m_share, &GdtfShare::downloaded, this, [this](const QString &name) {
        say(tr("%1 is in the library").arg(QFileInfo(name).completeBaseName()));
    });
}

void Backend::say(const QString &message, bool error) {
    m_message = message;
    m_messageIsError = error;
    emit messageChanged();
}

void Backend::dismissMessage() {
    say(QString());
}

namespace {
constexpr int kRecentLimit = 10;
}

QString Backend::lastFile() const {
    for (const QString &path : m_recent)
        if (QFileInfo(path).isFile())
            return path;
    return {};
}

void Backend::remember(const QString &path) {
    const QString absolute = QFileInfo(path).absoluteFilePath();
    if (!m_recent.isEmpty() && m_recent.first() == absolute)
        return;
    m_recent.removeAll(absolute);
    m_recent.prepend(absolute);
    while (m_recent.size() > kRecentLimit)
        m_recent.removeLast();
    writeRecent();
}

void Backend::forgetRecentFiles() {
    m_recent.clear();
    writeRecent();
}

void Backend::setMagnet(bool on) {
    if (on == m_magnet)
        return;
    m_magnet = on;
    writeSetting(QStringLiteral("magnet"), on);
    emit magnetChanged();
}

void Backend::setPaperView(bool on) {
    if (on == m_paperView)
        return;
    m_paperView = on;
    writeSetting(QStringLiteral("paperView"), on);
    emit paperViewChanged();
}

void Backend::setShowHanging(bool on) {
    if (on == m_showHanging)
        return;
    m_showHanging = on;
    writeSetting(QStringLiteral("showHanging"), on);
    emit showHangingChanged();
}

QString Backend::version() const {
    const QString v = QCoreApplication::applicationVersion();
    return v.isEmpty() ? QStringLiteral("dev") : v;
}

void Backend::setGuideLanguage(const QString &language) {
    const QString l = language == QLatin1String("en") || language == QLatin1String("fr") ? language : QString();
    if (l == m_guideLanguage)
        return;
    m_guideLanguage = l;
    writeSetting(QStringLiteral("guideLanguage"), l);
    emit guideLanguageChanged();
}

QString Backend::guide(const QString &language) const {
    QFile file(QStringLiteral(":/guide/%1.md").arg(language == QLatin1String("fr") ? QStringLiteral("fr") : QStringLiteral("en")));
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

void Backend::writeSetting(const QString &key, const QString &value) {
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    QDir().mkpath(folder);
    QSaveFile file(QDir(folder).filePath(QStringLiteral("settings.json")));
    QFile old(file.fileName());
    QJsonObject settings = old.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(old.readAll()).object() : QJsonObject();
    settings.insert(key, value);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(settings).toJson());
        file.commit();
    }
}

void Backend::writeSetting(const QString &key, bool value) {
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    QDir().mkpath(folder);
    QSaveFile file(QDir(folder).filePath(QStringLiteral("settings.json")));
    QFile old(file.fileName());
    QJsonObject settings = old.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(old.readAll()).object() : QJsonObject();
    settings.insert(key, value);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(settings).toJson());
        file.commit();
    }
}

void Backend::writeRecent() {
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    QDir().mkpath(folder);
    QSaveFile file(QDir(folder).filePath(QStringLiteral("recent.json")));
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonArray::fromStringList(m_recent)).toJson());
        file.commit();
    }
    emit recentFilesChanged();
}

QString Backend::suggested(const QString &extension) const {
    const QString folder = m_plan->filePath().isEmpty()
                               ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                               : QFileInfo(m_plan->filePath()).absolutePath();
    // "lighting.pdf": the plan's name, a dash, that.
    return QDir(folder).filePath(m_plan->displayName()
                                 + (extension.contains(QLatin1Char('.')) ? QStringLiteral(" - ") : QStringLiteral("."))
                                 + extension);
}

bool Backend::openPath(const QString &path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QLatin1String("gdtf")) {
        const int added = m_library->importFiles({QUrl::fromLocalFile(path)});
        if (added > 0)
            say(tr("Adding %1 to the library").arg(QFileInfo(path).completeBaseName()));
        return added > 0;
    }
    if (!QFileInfo::exists(path)) {
        say(tr("%1 is not there any more").arg(QFileInfo(path).fileName()), true);
        if (m_recent.removeAll(QFileInfo(path).absoluteFilePath()) > 0)
            writeRecent();
        return false;
    }
    if (suffix == QLatin1String("dxf") || suffix == QLatin1String("dwg") || suffix == QLatin1String("pdf")) {
        // Converting and reading a venue takes seconds: on a thread of its own,
        // so the window goes on answering and says what it is doing.
        auto drawing = std::make_shared<CadDrawing>();
        auto error = std::make_shared<QString>();
        auto read = std::make_shared<bool>(false);
        QThread *thread = QThread::create([path, drawing, error, read] { *read = Cad::readFile(path, drawing.get(), error.get()); });
        connect(thread, &QThread::finished, this, [this, thread, path, drawing, error, read] {
            thread->deleteLater();
            m_plan->layDrawing(path, *drawing, *read, *error);
        });
        say(suffix == QLatin1String("dwg") ? tr("Converting %1…").arg(QFileInfo(path).fileName())
                                           : tr("Reading %1…").arg(QFileInfo(path).fileName()));
        thread->start();
        return true;
    }
    if (suffix == QLatin1String("mvr")) {
        if (!m_plan->importMvr(path))
            return false;
        remember(path);
        return true;
    }
    if (m_plan->load(path)) {
        say(QString());
        return true;
    }
    return false;
}

void Backend::chooseOpen() {
    m_picker->open(QStringLiteral("open"), tr("Open a Plan"),
                   {{tr("Plans and MVR scenes"), {QStringLiteral("*.lxplot"), QStringLiteral("*.lxcad"), QStringLiteral("*.rigplan"), QStringLiteral("*.mvr"), QStringLiteral("*.dwg"), QStringLiteral("*.dxf"), QStringLiteral("*.DWG"), QStringLiteral("*.DXF")}},
                    {tr("Drawings to lay under the plan"), {QStringLiteral("*.dwg"), QStringLiteral("*.dxf"), QStringLiteral("*.pdf"), QStringLiteral("*.DWG"), QStringLiteral("*.DXF"), QStringLiteral("*.PDF")}}}, false);
}

void Backend::chooseDrawing() {
    m_picker->open(QStringLiteral("drawing"), tr("Lay a Drawing under the Plan"),
                   {{tr("DWG, DXF and PDF drawings"), {QStringLiteral("*.dwg"), QStringLiteral("*.dxf"), QStringLiteral("*.pdf"), QStringLiteral("*.DWG"), QStringLiteral("*.DXF"), QStringLiteral("*.PDF")}}}, false);
}

void Backend::chooseImage(const QString &target) {
    m_picker->open(QStringLiteral("image:") + target, tr("Choose a Picture"),
                   {{tr("Pictures and SVG drawings"), {QStringLiteral("*.png"), QStringLiteral("*.jpg"), QStringLiteral("*.jpeg"),
                                                       QStringLiteral("*.svg"), QStringLiteral("*.webp"), QStringLiteral("*.bmp"),
                                                       QStringLiteral("*.gif"), QStringLiteral("*.PNG"), QStringLiteral("*.JPG"),
                                                       QStringLiteral("*.JPEG"), QStringLiteral("*.SVG")}}},
                   false);
}

void Backend::chooseModel() {
    m_picker->open(QStringLiteral("model"), tr("Import a 3D Model"),
                   {{tr("3D models (glTF, OBJ, STL, Collada, 3DS)"), ModelImport::patterns()}}, false);
}

QString Backend::importModel(const QString &pathOrUrl) {
    const QUrl url(pathOrUrl);
    const QString path = url.isLocalFile() ? url.toLocalFile() : pathOrUrl;
    const QString id = m_plan->importModel(path);
    if (!id.isEmpty()) {
        say(tr("%1 is a model now: click where it goes").arg(Props::name(id)));
        emit modelImported(id);
    }
    return id;
}

QString Backend::imageFromFile(const QString &pathOrUrl) {
    const QUrl url(pathOrUrl);
    const QString path = url.isLocalFile() ? url.toLocalFile() : pathOrUrl;
    QString error;
    const QString data = SheetImage::fromFile(path, &error);
    if (data.isEmpty())
        say(error, true);
    return data;
}

void Backend::chooseGdtf() {
    m_picker->open(QStringLiteral("gdtf"), tr("Add Fixture Types"),
                   {{tr("GDTF fixture types"), {QStringLiteral("*.gdtf")}}}, true);
}

void Backend::save(const QString &then) {
    if (m_plan->filePath().isEmpty()) {
        saveAs(then);
        return;
    }
    if (m_plan->save())
        emit saved(then);
}

void Backend::saveAs(const QString &then) {
    m_pendingThen = then;
    m_picker->save(QStringLiteral("save"), tr("Save the Plan"), suggested(QStringLiteral("lxplot")),
                   {tr("LXPlot"), {QStringLiteral("*.lxplot")}});
}

void Backend::chooseExport(const QString &kind) {
    if (kind == QLatin1String("mvr"))
        m_picker->save(QStringLiteral("mvr"), tr("Export MVR"), suggested(QStringLiteral("mvr")),
                       {tr("MVR scene"), {QStringLiteral("*.mvr")}});
    else if (kind == QLatin1String("pdf"))
        m_picker->save(QStringLiteral("pdf"), tr("Export PDF"), suggested(QStringLiteral("pdf")),
                       {tr("PDF"), {QStringLiteral("*.pdf")}});
    else if (kind == QLatin1String("pdf-lighting"))
        m_picker->save(kind, tr("Export the Lighting PDF"), suggested(tr("lighting") + QStringLiteral(".pdf")),
                       {tr("PDF"), {QStringLiteral("*.pdf")}});
    else if (kind == QLatin1String("pdf-structure"))
        m_picker->save(kind, tr("Export the Structure PDF"), suggested(tr("structure") + QStringLiteral(".pdf")),
                       {tr("PDF"), {QStringLiteral("*.pdf")}});
    else if (kind == QLatin1String("csv"))
        m_picker->save(QStringLiteral("csv"), tr("Export the Patch List"), suggested(QStringLiteral("csv")),
                       {tr("CSV"), {QStringLiteral("*.csv")}});
}

void Backend::newPlan() {
    m_plan->clear();
    say(QString());
}

void Backend::onOpened(const QString &purpose, const QList<QUrl> &urls) {
    if (urls.isEmpty())
        return;
    if (purpose == QLatin1String("gdtf")) {
        const int added = m_library->importFiles(urls);
        say(tr("Adding %Ln fixture types to the library", "", added));
    } else if (purpose == QLatin1String("open") || purpose == QLatin1String("drawing")) {
        openPath(urls.first().toLocalFile());
    } else if (purpose == QLatin1String("libraryFolder")) {
        moveLibrary(urls.first().toLocalFile(), true);
    } else if (purpose == QLatin1String("externalFolder")) {
        setExternalFolder(urls.first().toLocalFile());
    } else if (purpose == QLatin1String("model")) {
        importModel(urls.first().toLocalFile());
    } else if (purpose.startsWith(QLatin1String("image:"))) {
        if (const QString data = imageFromFile(urls.first().toLocalFile()); !data.isEmpty())
            emit imageChosen(purpose.mid(6), data);
    }
}

void Backend::setExternalFolder(const QString &folder) {
    const QString path = folder.isEmpty() ? QString() : QDir(folder).absolutePath();
    if (path == externalFolder())
        return;
    if (!path.isEmpty() && QDir(path).absolutePath() == QDir(m_library->folder()).absolutePath()) {
        say(tr("That is the library's own folder"), true);
        return;
    }
    if (!path.isEmpty() && !QFileInfo(path).isDir()) {
        say(tr("No folder %1").arg(path), true);
        return;
    }
    // QML lets go of them when told below.
    if (m_externalFilter)
        m_externalFilter->deleteLater();
    // Pictures may still be read from it off the main thread: let go of it a while later.
    if (m_external)
        QTimer::singleShot(10000, m_external, &QObject::deleteLater);
    m_external = nullptr;
    m_externalFilter = nullptr;
    if (!path.isEmpty()) {
        m_external = new Library(path, this);
        m_external->setLight(true);
        m_externalFilter = new LibraryFilter(m_external, this);
        m_external->reload();
    }
    writeSetting(QStringLiteral("externalLibrary"), path);
    emit externalChanged();
}

void Backend::chooseExternalFolder() {
    m_picker->openFolder(QStringLiteral("externalFolder"), tr("External library"),
                         m_external ? m_external->folder() : QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
}

bool Backend::copyToLibrary(const QString &fileName) {
    if (m_library->type(fileName))
        return true;
    const GdtfType *t = m_external ? m_external->type(fileName) : nullptr;
    if (!t) {
        say(tr("%1 is in neither library").arg(fileName), true);
        return false;
    }
    const QString target = QDir(m_library->folder()).filePath(QFileInfo(t->path).fileName());
    if (!QFileInfo::exists(target) && !QFile::copy(t->path, target)) {
        say(tr("Could not copy %1 into the library").arg(fileName), true);
        return false;
    }
    QFile::setPermissions(target, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther);
    if (!m_library->loadNow(target)) {
        say(tr("Could not read %1").arg(fileName), true);
        return false;
    }
    say(tr("%1 copied into the library").arg(t->label()));
    return true;
}

void Backend::chooseLibraryFolder() {
    m_picker->openFolder(QStringLiteral("libraryFolder"), tr("Library folder"), m_library->folder());
}

QString Backend::standardLibraryFolder() const {
    return Library::standardFolder();
}

void Backend::useStandardLibraryFolder() {
    moveLibrary(Library::standardFolder(), false);
}

void Backend::moveLibrary(const QString &folder, bool chosen) {
    QString error;
    const int copied = m_library->setFolder(folder, &error);
    if (copied < 0) {
        say(error, true);
        return;
    }
    Library::setChosenFolder(chosen ? m_library->folder() : QString());
    emit m_library->folderChanged();
    // The fixtures it comes with, wherever it is.
    m_library->addMissing(QStringLiteral(":/conventional"));
    m_library->reload();
    say(copied > 0 ? tr("Library in %1 · %Ln fixture types copied there", "", copied).arg(m_library->folder())
                   : tr("Library in %1").arg(m_library->folder()));
}

void Backend::onSaved(const QString &purpose, const QUrl &url) {
    QString path = url.toLocalFile();
    auto withSuffix = [&path](const char *suffix) {
        if (!path.endsWith(QLatin1Char('.') + QLatin1String(suffix), Qt::CaseInsensitive))
            path += QLatin1Char('.') + QLatin1String(suffix);
    };
    if (purpose == QLatin1String("save")) {
        // A plan from before a rename keeps its .lxcad or .rigplan name.
        if (!path.endsWith(QLatin1String(".lxcad"), Qt::CaseInsensitive)
            && !path.endsWith(QLatin1String(".rigplan"), Qt::CaseInsensitive))
            withSuffix("lxplot");
        if (m_plan->save(path)) {
            say(tr("Saved %1").arg(QFileInfo(path).fileName()));
            emit saved(std::exchange(m_pendingThen, QString()));
        }
    } else if (purpose == QLatin1String("mvr")) {
        withSuffix("mvr");
        if (m_plan->exportMvr(path))
            say(tr("Exported %1").arg(QFileInfo(path).fileName()));
    } else if (purpose.startsWith(QLatin1String("pdf"))) {
        withSuffix("pdf");
        if (m_plan->exportPdf(path, purpose.mid(4)))
            say(tr("Exported %1").arg(QFileInfo(path).fileName()));
    } else if (purpose == QLatin1String("csv")) {
        withSuffix("csv");
        if (m_plan->exportCsv(path))
            say(tr("Exported %1").arg(QFileInfo(path).fileName()));
    }
}

bool Backend::adding() const {
    return (QGuiApplication::keyboardModifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) != 0;
}
