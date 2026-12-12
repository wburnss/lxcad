#include "recovery.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

#include "plan.h"

namespace {
constexpr auto kSuffix = ".rigplan-recovery";

QJsonObject readCopy(const QString &file) {
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QJsonObject json = QJsonDocument::fromJson(f.readAll()).object();
    return json.value(QStringLiteral("plan")).isObject() ? json : QJsonObject();
}

QString lockOf(const QString &file) {
    return file.left(file.size() - int(qstrlen(kSuffix))) + QStringLiteral(".lock");
}
} // namespace

Recovery::Recovery(Plan *plan, const QString &folder, QObject *parent)
    : QObject(parent), m_plan(plan),
      m_folder(folder.isEmpty()
                   ? QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath(QStringLiteral("recovery"))
                   : folder),
      m_id(QUuid::createUuid().toString(QUuid::WithoutBraces)) {
    QDir().mkpath(m_folder);
    // Looked at before this run's own lock is there, so it is never offered.
    scan();
    m_lock = std::make_unique<QLockFile>(QDir(m_folder).filePath(m_id + QStringLiteral(".lock")));
    m_lock->setStaleLockTime(0);
    m_lock->tryLock(0);
    m_timer.setSingleShot(true);
    m_timer.setInterval(3000);
    connect(&m_timer, &QTimer::timeout, this, &Recovery::writeNow);
    connect(m_plan, &Plan::changed, &m_timer, qOverload<>(&QTimer::start));
    // Saving makes the copy useless at once, not three seconds later.
    connect(m_plan, &Plan::filePathChanged, this, [this] {
        if (!m_plan->dirty())
            QFile::remove(ownFile());
    });
}

Recovery::~Recovery() {
    // A normal quit: either the work was saved or the user chose to drop it.
    QFile::remove(ownFile());
    m_lock.reset();
}

QString Recovery::ownFile() const {
    return QDir(m_folder).filePath(m_id + QLatin1String(kSuffix));
}

void Recovery::writeNow() {
    m_timer.stop();
    if (!m_plan->dirty()) {
        QFile::remove(ownFile());
        return;
    }
    QJsonObject json;
    json.insert(QStringLiteral("of"), m_plan->filePath());
    json.insert(QStringLiteral("name"), m_plan->displayName());
    json.insert(QStringLiteral("savedAt"), QDateTime::currentDateTime().toString(Qt::ISODate));
    json.insert(QStringLiteral("plan"), m_plan->toJson());
    QSaveFile file(ownFile());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(json).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

void Recovery::scan() {
    m_left.clear();
    const QFileInfoList files = QDir(m_folder).entryInfoList({QStringLiteral("*") + QLatin1String(kSuffix)},
                                                             QDir::Files, QDir::Time);
    for (const QFileInfo &info : files) {
        const QString file = info.absoluteFilePath();
        if (file == ownFile())
            continue;
        // Still locked: another Rig Plan is running and working on it.
        QLockFile lock(lockOf(file));
        lock.setStaleLockTime(0);
        if (!lock.tryLock(0))
            continue;
        lock.unlock();
        const QJsonObject json = readCopy(file);
        if (json.isEmpty()) {
            QFile::remove(file);
            continue;
        }
        const QJsonObject plan = json.value(QStringLiteral("plan")).toObject();
        m_left.append(QVariantMap{
            {QStringLiteral("file"), file},
            {QStringLiteral("name"), json.value(QStringLiteral("name")).toString()},
            {QStringLiteral("of"), json.value(QStringLiteral("of")).toString()},
            {QStringLiteral("savedAt"), QDateTime::fromString(json.value(QStringLiteral("savedAt")).toString(), Qt::ISODate)},
            {QStringLiteral("fixtures"), plan.value(QStringLiteral("fixtures")).toArray().size()},
        });
    }
    emit leftChanged();
}

bool Recovery::recover(const QString &file) {
    const QJsonObject json = readCopy(file);
    if (json.isEmpty() || !m_plan->recover(json.value(QStringLiteral("plan")).toObject(), json.value(QStringLiteral("of")).toString()))
        return false;
    // It lives on as this run's own copy.
    writeNow();
    discard(file);
    return true;
}

void Recovery::discard(const QString &file) {
    QFile::remove(file);
    QFile::remove(lockOf(file));
    for (int i = 0; i < m_left.size(); ++i)
        if (m_left[i].toMap().value(QStringLiteral("file")).toString() == file) {
            m_left.removeAt(i);
            emit leftChanged();
            break;
        }
}
