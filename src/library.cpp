#include "library.h"

#ifdef __GLIBC__
#include <malloc.h>
#endif

#include <QJsonObject>
#include <QDateTime>
#include <QJsonArray>

#include <QJsonDocument>

#include <QCoreApplication>
#include <QDir>
#include <QEventLoopLocker>
#include <QFile>
#include <QFileInfo>
#include <QMutexLocker>
#include <QPointer>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QThread>
#include <QThreadPool>
#include <QCryptographicHash>
#include <QQuaternion>
#include <QUrl>
#include <QVector3D>

#include "glb.h"
#include "ziparchive.h"

#include <algorithm>

namespace {
// A replaced file gets fresh models: its time and size are in the key.
QByteArray cacheKey(const QString &path) {
    const QFileInfo info(path);
    return path.toUtf8() + '|' + QByteArray::number(info.lastModified().toMSecsSinceEpoch()) + '|'
           + QByteArray::number(info.size());
}
} // namespace

namespace {
QString uiSettingsPath() {
    return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + QStringLiteral("/ui.ini");
}
} // namespace

QString Library::chosenFolder() {
    return QSettings(uiSettingsPath(), QSettings::IniFormat).value(QStringLiteral("Library/folder")).toString();
}

void Library::setChosenFolder(const QString &folder) {
    QSettings settings(uiSettingsPath(), QSettings::IniFormat);
    if (folder.isEmpty())
        settings.remove(QStringLiteral("Library/folder"));
    else
        settings.setValue(QStringLiteral("Library/folder"), folder);
}

bool Library::folderChosen() const {
    const QString chosen = chosenFolder();
    return !chosen.isEmpty() && QDir(chosen).absolutePath() == QDir(m_folder).absolutePath();
}

QString Library::defaultFolder() {
    const QString chosen = chosenFolder();
    if (!chosen.isEmpty() && QFileInfo(chosen).isDir())
        return chosen;
    return standardFolder();
}

QString Library::standardFolder() {
    QDir dir(QCoreApplication::applicationDirPath());
    // LXPlot.app/Contents/MacOS: the library goes beside the bundle.
    if (dir.path().endsWith(QLatin1String(".app/Contents/MacOS")))
        dir.setPath(QDir::cleanPath(dir.filePath(QStringLiteral("../../.."))));
    for (const char *name : {"LXPlot Library", "LXCAD Library", "Rig Plan Library"}) { // the last two from before the renames
        const QString beside = dir.filePath(QLatin1String(name));
        if (QFileInfo(beside).isDir())
            return beside;
    }
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/lxplot/library");
}

Library::Library(const QString &folder, QObject *parent)
    : QAbstractListModel(parent),
      m_folder(folder.isEmpty() ? defaultFolder() : folder) {
    QDir().mkpath(m_folder);
    m_modelCache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/lxplot/models");
    loadReplaced();
}

void Library::addMissing(const QString &from) {
    for (const QFileInfo &file : QDir(from).entryInfoList({QStringLiteral("*.gdtf")}, QDir::Files)) {
        const QString to = QDir(m_folder).filePath(file.fileName());
        if (!QFile::exists(to) && QFile::copy(file.filePath(), to))
            QFile::setPermissions(to, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther);
    }
}

void Library::loadReplaced() {
    QHash<QString, QString> replaced;
    QFile file(QDir(m_folder).filePath(QStringLiteral("replaced.json")));
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
        for (auto it = o.begin(); it != o.end(); ++it)
            replaced.insert(it.key(), it.value().toString());
    }
    QMutexLocker lock(&m_typesLock);
    m_replaced = std::move(replaced);
}

QString Library::current(const QString &fileName) const {
    QString name = fileName;
    for (int hops = 0; hops < 16 && m_replaced.contains(name); ++hops)
        name = m_replaced.value(name);
    return name;
}

bool Library::remove(const QString &fileName) {
    int row = -1;
    for (int i = 0; i < m_types.size(); ++i)
        if (m_types[i].fileName == fileName)
            row = i;
    if (row < 0)
        return false;
    const QString path = m_types[row].path;
    // Only a file of the library's own folder: one read from elsewhere stays.
    if (!path.isEmpty() && QFileInfo(path).absolutePath() == QDir(m_folder).absolutePath() && QFile::exists(path)
        && !QFile::moveToTrash(path) && !QFile::remove(path)) {
        setError(tr("Could not delete %1").arg(fileName));
        return false;
    }
    beginRemoveRows(QModelIndex(), row, row);
    {
        QMutexLocker lock(&m_typesLock);
        m_types.removeAt(row);
    }
    endRemoveRows();
    m_scenes.clear();
    emit countChanged();
    return true;
}

bool Library::retire(const QString &oldName, const QString &newName, QString *error) {
    if (oldName == newName || !type(newName))
        return false;
    int row = -1;
    for (int i = 0; i < m_types.size(); ++i)
        if (m_types[i].fileName == oldName)
            row = i;
    if (row < 0)
        return false;
    // Kept, out of the way, in case the old revision is wanted back.
    const QString old = QDir(m_folder).filePath(QStringLiteral("old"));
    QDir().mkpath(old);
    const QString from = m_types[row].path, to = QDir(old).filePath(QFileInfo(from).fileName());
    QFile::remove(to);
    if (!QFile::rename(from, to)) {
        if (error)
            *error = tr("Could not move %1 aside").arg(oldName);
        return false;
    }
    beginRemoveRows(QModelIndex(), row, row);
    {
        QMutexLocker lock(&m_typesLock);
        m_types.removeAt(row);
    }
    endRemoveRows();
    m_scenes.clear();
    {
        QMutexLocker lock(&m_typesLock);
        m_replaced.insert(oldName, newName);
        // Whatever pointed at the old one points at the new one.
        for (auto it = m_replaced.begin(); it != m_replaced.end(); ++it)
            if (it.value() == oldName)
                it.value() = newName;
    }
    QJsonObject o;
    for (auto it = m_replaced.cbegin(); it != m_replaced.cend(); ++it)
        o.insert(it.key(), it.value());
    QSaveFile file(QDir(m_folder).filePath(QStringLiteral("replaced.json")));
    file.setDirectWriteFallback(false);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(o).toJson());
        file.commit();
    }
    emit countChanged();
    return true;
}

int Library::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : int(m_types.size());
}

QVariant Library::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_types.size())
        return {};
    const GdtfType &t = m_types[index.row()];
    switch (role) {
    case Qt::DisplayRole:
    case LabelRole: return t.label();
    case FileNameRole: return t.fileName;
    case ManufacturerRole: return t.manufacturer;
    case NameRole: return t.name;
    case ModesRole: {
        QVariantList modes;
        for (const GdtfMode &m : t.modes)
            modes.append(QVariantMap{{QStringLiteral("name"), m.name}, {QStringLiteral("footprint"), m.footprint}});
        return modes;
    }
    case MovingRole: return t.moving;
    case WeightRole: return t.weight;
    case PowerRole: return t.power;
    case BeamAngleRole: return t.beamAngle;
    case HasThumbnailRole: return !t.thumbnailFormat.isEmpty();
    case SearchRole: return t.label() + QLatin1Char(' ') + t.shortName + QLatin1Char(' ') + t.longName;
    case BrandRole: return brand(t.manufacturer);
    case ShapelessRole: return t.sizeGuessed;
    }
    return {};
}

QHash<int, QByteArray> Library::roleNames() const {
    return {
        {FileNameRole, "fileName"}, {ManufacturerRole, "manufacturer"}, {NameRole, "name"},
        {LabelRole, "label"}, {ModesRole, "modes"}, {MovingRole, "moving"}, {WeightRole, "weight"},
        {PowerRole, "power"}, {BeamAngleRole, "beamAngle"}, {HasThumbnailRole, "hasThumbnail"},
        {BrandRole, "brand"}, {ShapelessRole, "shapeless"},
    };
}

QString Library::brand(const QString &manufacturer) {
    QString b = manufacturer.simplified();
    // Company words that only some files carry.
    static const QStringList tails = {
        QStringLiteral("Lighting Technology"), QStringLiteral("Lighting"), QStringLiteral("Professional"),
        QStringLiteral("Pro"), QStringLiteral("GmbH"), QStringLiteral("Ltd"), QStringLiteral("Ltd."),
        QStringLiteral("Inc"), QStringLiteral("Inc."), QStringLiteral("S.A."), QStringLiteral("SAS"),
        QStringLiteral("s.r.o."), QStringLiteral("a.s."),
    };
    for (bool again = true; again;) {
        again = false;
        for (const QString &tail : tails)
            if (b.size() > tail.size() + 1 && b.endsWith(QLatin1Char(' ') + tail, Qt::CaseInsensitive)) {
                b.chop(tail.size() + 1);
                b = b.trimmed();
                if (b.endsWith(QLatin1Char(',')))
                    b.chop(1);
                again = true;
            }
    }
    if (b.isEmpty())
        return tr("Other");
    // The first letter up, so "robe" and "Robe" meet.
    return b.left(1).toUpper() + b.mid(1);
}

void Library::setError(const QString &message) {
    m_lastError = message;
    emit lastErrorChanged();
}

namespace {
// GDTF's axes (Z up, Y away) to Qt Quick 3D's (Y up, Z towards the viewer),
// and metres to centimetres.
QMatrix4x4 toQt(const QMatrix4x4 &m) {
    QMatrix4x4 p(1, 0, 0, 0,
                 0, 0, 1, 0,
                 0, -1, 0, 0,
                 0, 0, 0, 1);
    return p * m * p.transposed();
}

// A part's .3ds model as a .glb.
QByteArray glbFrom3ds(const QByteArray &data, const QVector3D &size) {
    const Glb::Mesh mesh = Glb::from3ds(data, size);
    return mesh.isEmpty() ? QByteArray() : Glb::write(mesh, QColor(64, 64, 68), true);
}

QVariantMap placement(const QMatrix4x4 &gdtf) {
    const QMatrix4x4 q = toQt(gdtf);
    return {
        {QStringLiteral("position"), QVector3D(q(0, 3), q(1, 3), q(2, 3)) * 100},
        {QStringLiteral("rotation"), QQuaternion::fromRotationMatrix(q.toGenericMatrix<3, 3>())},
    };
}
} // namespace

QVariantMap Library::scene3d(const QString &fileName) {
    const GdtfType *t = visual(fileName);
    if (!t)
        return {};
    const auto cached = m_scenes.constFind(t->fileName);
    if (cached != m_scenes.constEnd())
        return *cached;

    // Each type's models go in a folder named after its file, so two
    // revisions of a fixture never share one.
    const QString folder = m_modelCache + QLatin1Char('/')
                           + QString::fromLatin1(QCryptographicHash::hash(cacheKey(t->path), QCryptographicHash::Sha1).toHex().left(16));
    QVariantList parts, beams;
    // The same by the joint they turn with, for the simulator to turn them.
    QList<QVariantList> groupParts(std::max<qsizetype>(1, t->joints.size())), groupBeams(groupParts.size());
    QHash<QString, QString> unpacked;
    for (const GdtfPart &part : t->parts) {
        QVariantMap map = placement(part.world);
        // A box's size in Qt's axes: length along X, height along Y, width along Z.
        map.insert(QStringLiteral("size"), QVector3D(part.size.x(), part.size.z(), part.size.y()) * 100);
        map.insert(QStringLiteral("modelScale"), part.modelScale);
        QUrl model;
        if (!part.gltfEntry.isEmpty()) {
            QString local = unpacked.value(part.gltfEntry);
            if (local.isEmpty()) {
                local = folder + QLatin1Char('/') + QFileInfo(part.gltfEntry).fileName();
                if (!QFileInfo::exists(local)) {
                    const QByteArray data = Zip::read(t->path, part.gltfEntry);
                    QDir().mkpath(folder);
                    QSaveFile file(local);
                    file.setDirectWriteFallback(false);
                    if (data.isEmpty() || !file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
                        local.clear();
                }
                unpacked.insert(part.gltfEntry, local);
            }
            if (!local.isEmpty())
                model = QUrl::fromLocalFile(local);
        } else if (!part.entry3ds.isEmpty()) {
            // Only a .3ds: made a .glb once, in metres and glTF's axes, stretched to the
            // size the description gives the part (makers draw in mm, inches or metres).
            const QString key = part.entry3ds + QLatin1Char('|') + part.model;
            QString local = unpacked.value(key);
            if (local.isEmpty()) {
                local = folder + QLatin1Char('/') + QFileInfo(part.entry3ds).completeBaseName() + QLatin1Char('-')
                        + QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex().left(8))
                        + QStringLiteral(".3ds-v1.glb");
                if (!QFileInfo::exists(local)) {
                    const QByteArray glb = glbFrom3ds(Zip::read(t->path, part.entry3ds), part.size);
                    QDir().mkpath(folder);
                    QSaveFile file(local);
                    file.setDirectWriteFallback(false);
                    if (glb.isEmpty() || !file.open(QIODevice::WriteOnly) || file.write(glb) != glb.size() || !file.commit())
                        local.clear();
                }
                unpacked.insert(key, local);
            }
            if (!local.isEmpty())
                model = QUrl::fromLocalFile(local);
        }
        map.insert(QStringLiteral("model"), model);
        parts.append(map);
        groupParts[std::clamp<qsizetype>(part.joint, 0, groupParts.size() - 1)].append(map);
    }
    for (const GdtfBeam &beam : t->beams) {
        QVariantMap map = placement(beam.world);
        map.insert(QStringLiteral("angle"), beam.angle);
        map.insert(QStringLiteral("radius"), beam.radius * 100);
        map.insert(QStringLiteral("index"), beams.size());
        beams.append(map);
        groupBeams[std::clamp<qsizetype>(beam.joint, 0, groupBeams.size() - 1)].append(map);
    }
    QVariantList groups;
    for (qsizetype i = 0; i < groupParts.size(); ++i)
        groups.append(QVariantMap{{QStringLiteral("parts"), groupParts[i]}, {QStringLiteral("beams"), groupBeams[i]}});
    QVariantMap scene{{QStringLiteral("parts"), parts}, {QStringLiteral("beams"), beams}, {QStringLiteral("groups"), groups}};
    m_scenes.insert(t->fileName, scene);
    return scene;
}

void Library::insert(const GdtfType &type) {
    m_scenes.clear();
    for (int i = 0; i < m_types.size(); ++i) {
        if (m_types[i].fileName == type.fileName) {
            {
                QMutexLocker lock(&m_typesLock);
                m_types[i] = type;
            }
            emit dataChanged(index(i), index(i));
            emit typeAdded(type.fileName);
            return;
        }
    }
    const auto pos = std::lower_bound(m_types.begin(), m_types.end(), type, [](const GdtfType &a, const GdtfType &b) {
        return a.label().compare(b.label(), Qt::CaseInsensitive) < 0;
    });
    const int row = int(pos - m_types.begin());
    beginInsertRows({}, row, row);
    {
        QMutexLocker lock(&m_typesLock);
        m_types.insert(row, type);
    }
    endInsertRows();
    emit countChanged();
    emit typeAdded(type.fileName);
}

bool Library::loadNow(const QString &path) {
    QString error;
    const GdtfType t = Gdtf::load(path, &error);
    if (!t.isValid()) {
        setError(tr("Could not read %1: %2").arg(QFileInfo(path).fileName(), error));
        return false;
    }
    insert(t);
    return true;
}

void Library::loadAsync(const QStringList &paths) {
    if (paths.isEmpty())
        return;
    // A big folder (a whole catalogue) in batches, read side by side and
    // listed as each is done.
    constexpr int kBatch = 48;
    if (paths.size() > kBatch) {
        for (int i = 0; i < paths.size(); i += kBatch)
            loadAsync(paths.mid(i, kBatch));
        return;
    }
    ++m_pending;
    if (m_pending == 1)
        emit loadingChanged();
    QPointer<Library> self(this);
    const int generation = m_generation;
    // Parsing a few hundred files takes a moment; the window stays responsive
    // and the app waits for the work before quitting, unless it is a catalogue
    // looked at: that is left where it is (and picked up next time).
    // A catalogue on a pool of its own, half the cores: each file's description
    // is held whole while read, and the library's own types come first.
    static QThreadPool *catalogues = [] {
        auto *pool = new QThreadPool(qApp);
        pool->setMaxThreadCount(std::max(2, QThread::idealThreadCount() / 2));
        return pool;
    }();
    (m_light ? catalogues : QThreadPool::globalInstance())->start([self, paths, generation, light = m_light, cancel = m_cancel, locker = m_light ? nullptr : std::make_shared<QEventLoopLocker>()] {
        QList<GdtfType> types;
        QStringList errors;
        for (const QString &path : paths) {
            if (cancel->load())
                break;
            QString error;
            GdtfType t = light ? Gdtf::loadLight(path, &error) : Gdtf::load(path, &error);
            if (t.isValid())
                types.append(std::move(t));
            else
                errors.append(QFileInfo(path).fileName() + QStringLiteral(": ") + error);
        }
        QMetaObject::invokeMethod(qApp, [self, types, errors, generation] {
            if (!self)
                return;
            // Read from a folder the library has since left.
            const bool stale = generation != self->m_generation;
            if (!stale)
                self->insertAll(types);
            if (!errors.isEmpty() && !stale) {
                // A catalogue can hold many broken files: a few named, the rest counted.
                QStringList shown = errors.mid(0, 3);
                if (errors.size() > 3)
                    shown.append(tr("%n more", "", int(errors.size() - 3)));
                self->setError(tr("Could not read %1").arg(shown.join(QStringLiteral("; "))));
            }
            if (--self->m_pending == 0) {
#ifdef __GLIBC__
                // Reading big files side by side leaves the heap swollen: give it back.
                malloc_trim(0);
#endif
                if (self->m_light && !stale)
                    self->writeCache();
                emit self->loadingChanged();
            }
        });
    });
}

int Library::setFolder(const QString &folder, QString *error) {
    const QString target = QDir(folder).absolutePath();
    if (folder.isEmpty() || !QDir().mkpath(target) || !QFileInfo(target).isWritable()) {
        if (error)
            *error = tr("%1 can't be written to").arg(folder);
        return -1;
    }
    if (target == QDir(m_folder).absolutePath())
        return 0;
    // A new folder starts with what is here, so no plan loses its types.
    int copied = 0;
    const QStringList patterns{QStringLiteral("*.gdtf"), QStringLiteral("*.GDTF")};
    if (QDir(target).entryList(patterns, QDir::Files).isEmpty()) {
        for (const QFileInfo &file : QDir(m_folder).entryInfoList(patterns, QDir::Files))
            if (QFile::copy(file.filePath(), QDir(target).filePath(file.fileName())))
                ++copied;
        const QString replaced = QDir(m_folder).filePath(QStringLiteral("replaced.json"));
        if (QFile::exists(replaced))
            QFile::copy(replaced, QDir(target).filePath(QStringLiteral("replaced.json")));
    }
    ++m_generation;
    m_cancel->store(true);
    m_cancel = std::make_shared<std::atomic_bool>(false);
    beginResetModel();
    {
        QMutexLocker lock(&m_typesLock);
        m_types.clear();
    }
    m_scenes.clear();
    m_folder = target;
    loadReplaced();
    endResetModel();
    emit countChanged();
    emit folderChanged();
    return copied;
}

void Library::reload() {
    QStringList paths;
    const QFileInfoList files = QDir(m_folder).entryInfoList({QStringLiteral("*.gdtf"), QStringLiteral("*.GDTF")}, QDir::Files);
    if (!m_light) {
        for (const QFileInfo &f : files)
            paths.append(f.absoluteFilePath());
        loadAsync(paths);
        return;
    }
    // A light library (a whole catalogue) remembers what it read: only the
    // files new or changed since are read again.
    const QHash<QString, CachedType> cache = readCache();
    QList<GdtfType> known;
    for (const QFileInfo &f : files) {
        const auto it = cache.constFind(f.fileName());
        if (it != cache.constEnd() && it->size == f.size() && it->modified == f.lastModified().toMSecsSinceEpoch()) {
            GdtfType t = it->type;
            t.path = f.absoluteFilePath();
            known.append(std::move(t));
        } else {
            paths.append(f.absoluteFilePath());
        }
    }
    insertAll(known);
    if (paths.isEmpty()) {
        // Nothing to read, but files may have gone: the cache follows the folder.
        if (cache.size() != known.size())
            writeCache();
        return;
    }
    loadAsync(paths);
}

QString Library::cachePath() const {
    const QByteArray key = QCryptographicHash::hash(QDir(m_folder).absolutePath().toUtf8(), QCryptographicHash::Sha1).toHex().left(16);
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/catalogues/") + QString::fromLatin1(key)
           + QStringLiteral(".json");
}

QHash<QString, Library::CachedType> Library::readCache() const {
    QHash<QString, CachedType> out;
    QFile file(cachePath());
    if (!file.open(QIODevice::ReadOnly))
        return out;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    if (root.value(QStringLiteral("version")).toInt() != kCacheVersion)
        return out;
    const QJsonArray list = root.value(QStringLiteral("types")).toArray();
    out.reserve(list.size());
    for (const QJsonValue &v : list) {
        const QJsonObject o = v.toObject();
        CachedType c;
        c.size = qint64(o.value(QStringLiteral("size")).toDouble());
        c.modified = qint64(o.value(QStringLiteral("modified")).toDouble());
        GdtfType &t = c.type;
        t.fileName = o.value(QStringLiteral("fileName")).toString();
        t.manufacturer = o.value(QStringLiteral("manufacturer")).toString();
        t.name = o.value(QStringLiteral("name")).toString();
        t.shortName = o.value(QStringLiteral("shortName")).toString();
        t.longName = o.value(QStringLiteral("longName")).toString();
        t.description = o.value(QStringLiteral("description")).toString();
        t.fixtureTypeId = o.value(QStringLiteral("fixtureTypeId")).toString();
        for (const QJsonValue &m : o.value(QStringLiteral("modes")).toArray()) {
            const QJsonArray pair = m.toArray();
            t.modes.append(GdtfMode{pair.at(0).toString(), pair.at(1).toInt(), {}});
        }
        t.moving = o.value(QStringLiteral("moving")).toBool();
        t.weight = o.value(QStringLiteral("weight")).toDouble();
        t.power = o.value(QStringLiteral("power")).toDouble();
        t.beamAngle = o.value(QStringLiteral("beamAngle")).toDouble();
        t.zoomFrom = o.value(QStringLiteral("zoomFrom")).toDouble();
        t.zoomTo = o.value(QStringLiteral("zoomTo")).toDouble();
        t.beamType = o.value(QStringLiteral("beamType")).toString();
        t.sizeGuessed = o.value(QStringLiteral("sizeGuessed")).toBool();
        for (const QJsonValue &c2 : o.value(QStringLiteral("connectors")).toArray())
            t.connectors.append(c2.toString());
        t.thumbnailName = o.value(QStringLiteral("thumbnailName")).toString();
        t.thumbnailFormat = o.value(QStringLiteral("thumbnailFormat")).toString();
        if (t.isValid())
            out.insert(t.fileName, c);
    }
    return out;
}

void Library::writeCache() const {
    QJsonArray list;
    for (const GdtfType &t : m_types) {
        const QFileInfo f(t.path);
        if (!f.exists())
            continue;
        QJsonArray modes;
        for (const GdtfMode &m : t.modes)
            modes.append(QJsonArray{m.name, m.footprint});
        list.append(QJsonObject{
            {QStringLiteral("fileName"), t.fileName},
            {QStringLiteral("size"), double(f.size())},
            {QStringLiteral("modified"), double(f.lastModified().toMSecsSinceEpoch())},
            {QStringLiteral("manufacturer"), t.manufacturer},
            {QStringLiteral("name"), t.name},
            {QStringLiteral("shortName"), t.shortName},
            {QStringLiteral("longName"), t.longName},
            {QStringLiteral("description"), t.description},
            {QStringLiteral("fixtureTypeId"), t.fixtureTypeId},
            {QStringLiteral("modes"), modes},
            {QStringLiteral("moving"), t.moving},
            {QStringLiteral("weight"), t.weight},
            {QStringLiteral("power"), t.power},
            {QStringLiteral("beamAngle"), t.beamAngle},
            {QStringLiteral("zoomFrom"), t.zoomFrom},
            {QStringLiteral("zoomTo"), t.zoomTo},
            {QStringLiteral("beamType"), t.beamType},
            {QStringLiteral("sizeGuessed"), t.sizeGuessed},
            {QStringLiteral("connectors"), QJsonArray::fromStringList(t.connectors)},
            {QStringLiteral("thumbnailName"), t.thumbnailName},
            {QStringLiteral("thumbnailFormat"), t.thumbnailFormat},
        });
    }
    const QString path = cachePath();
    QDir().mkpath(QFileInfo(path).path());
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonObject{{QStringLiteral("version"), kCacheVersion}, {QStringLiteral("types"), list}})
                       .toJson(QJsonDocument::Compact));
        file.commit();
    }
}

void Library::insertAll(const QList<GdtfType> &types) {
    if (types.isEmpty())
        return;
    // Into an empty list (a catalogue opened): all at once, sorted, so the
    // list and its filter take them in one go rather than row by row.
    if (m_types.isEmpty()) {
        QList<GdtfType> sorted = types;
        std::stable_sort(sorted.begin(), sorted.end(), [](const GdtfType &a, const GdtfType &b) {
            return a.label().compare(b.label(), Qt::CaseInsensitive) < 0;
        });
        beginResetModel();
        {
            QMutexLocker lock(&m_typesLock);
            m_types = std::move(sorted);
        }
        m_scenes.clear();
        endResetModel();
        emit countChanged();
        for (const GdtfType &t : std::as_const(m_types))
            emit typeAdded(t.fileName);
        return;
    }
    for (const GdtfType &t : types)
        insert(t);
}

int Library::importFiles(const QList<QUrl> &urls) {
    QStringList added;
    for (const QUrl &url : urls) {
        const QString source = url.isLocalFile() ? url.toLocalFile() : url.toString();
        const QFileInfo info(source);
        const QString target = QDir(m_folder).filePath(info.fileName());
        if (QFileInfo(target).absoluteFilePath() == info.absoluteFilePath())
            continue;
        QFile::remove(target);
        if (!QFile::copy(source, target)) {
            setError(tr("Could not copy %1 into the library").arg(info.fileName()));
            continue;
        }
        added.append(target);
    }
    loadAsync(added);
    return int(added.size());
}

bool Library::addData(const QString &fileName, const QByteArray &data, QString *error) {
    QString name = QFileInfo(fileName).fileName();
    if (!name.endsWith(QLatin1String(".gdtf"), Qt::CaseInsensitive))
        name += QStringLiteral(".gdtf");
    const QString target = QDir(m_folder).filePath(name);
    if (!QFileInfo::exists(target)) {
        QSaveFile file(target);
        file.setDirectWriteFallback(false);
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
            if (error)
                *error = file.errorString();
            return false;
        }
    }
    if (type(name))
        return true;
    QString err;
    const GdtfType t = Gdtf::load(target, &err);
    if (!t.isValid()) {
        if (error)
            *error = err;
        return false;
    }
    insert(t);
    return true;
}

const GdtfType *Library::type(const QString &fileName) const {
    for (const GdtfType &t : m_types)
        if (t.fileName == fileName)
            return &t;
    // A revision since replaced by a newer one.
    if (m_replaced.contains(fileName)) {
        const QString now = current(fileName);
        return m_replaced.contains(now) ? nullptr : type(now);
    }
    // MVR files often name the spec without its extension.
    if (!fileName.endsWith(QLatin1String(".gdtf"), Qt::CaseInsensitive))
        return type(fileName + QStringLiteral(".gdtf"));
    return nullptr;
}

namespace {
QString simplified(const QString &s) {
    QString out;
    for (const QChar c : s)
        if (c.isLetterOrNumber())
            out += c.toLower();
    return out;
}
} // namespace

const GdtfType *Library::visual(const QString &fileName) const {
    const GdtfType *t = type(fileName);
    if (!t || !t->outline.isEmpty())
        return t;
    const QString name = simplified(t->name);
    const QString maker = simplified(t->manufacturer);
    for (const GdtfType &other : m_types) {
        if (other.outline.isEmpty() || simplified(other.name) != name)
            continue;
        // "Robe" and "Robe Lighting" are the same maker.
        const QString otherMaker = simplified(other.manufacturer);
        if (otherMaker.startsWith(maker) || maker.startsWith(otherMaker))
            return &other;
    }
    return t;
}

int Library::rowOf(const QString &fileName) const {
    for (int i = 0; i < m_types.size(); ++i)
        if (m_types[i].fileName == fileName)
            return i;
    return -1;
}

QVariantMap Library::info(const QString &fileName) const {
    const GdtfType *t = type(fileName);
    if (!t)
        return {};
    const int row = rowOf(t->fileName);
    QVariantMap map;
    const QHash<int, QByteArray> roles = roleNames();
    for (auto it = roles.cbegin(); it != roles.cend(); ++it)
        map.insert(QString::fromLatin1(it.value()), data(index(row), it.key()));
    map.insert(QStringLiteral("beamType"), t->beamType);
    map.insert(QStringLiteral("beamText"), t->beamText());
    map.insert(QStringLiteral("description"), t->description);
    map.insert(QStringLiteral("connectors"), t->connectors);
    return map;
}

QByteArray Library::thumbnail(const QString &fileName, QString *format) const {
    // Asked for from the pictures' own thread, while the list may be changing.
    QString path, entry;
    {
        QMutexLocker lock(&m_typesLock);
        const GdtfType *t = type(fileName);
        if (!t)
            return {};
        if (format)
            *format = t->thumbnailFormat;
        if (!t->thumbnail.isEmpty() || t->thumbnailFormat.isEmpty())
            return t->thumbnail;
        path = t->path;
        entry = t->thumbnailName + QLatin1Char('.') + t->thumbnailFormat;
    }
    // A light type's is read from its file.
    return Zip::read(path, entry);
}

LibraryFilter::LibraryFilter(Library *library, QObject *parent) : QSortFilterProxyModel(parent) {
    setSourceModel(library);
    // Before the change reaches the filter, so it works out the folded rows anew.
    connect(library, &QAbstractItemModel::rowsAboutToBeInserted, this, &LibraryFilter::sourceChanging);
    connect(library, &QAbstractItemModel::rowsAboutToBeRemoved, this, &LibraryFilter::sourceChanging);
    connect(library, &QAbstractItemModel::modelAboutToBeReset, this, &LibraryFilter::sourceChanging);
    connect(library, &QAbstractItemModel::dataChanged, this, &LibraryFilter::sourceChanging);
    setDynamicSortFilter(true);
    sort(0);
}

bool LibraryFilter::lessThan(const QModelIndex &left, const QModelIndex &right) const {
    const int byBrand = QString::localeAwareCompare(left.data(Library::BrandRole).toString().toLower(),
                                                    right.data(Library::BrandRole).toString().toLower());
    if (byBrand != 0)
        return byBrand < 0;
    const int byName = QString::localeAwareCompare(left.data(Library::NameRole).toString().toLower(),
                                                   right.data(Library::NameRole).toString().toLower());
    if (byName != 0)
        return byName < 0;
    return left.data(Library::FileNameRole).toString() < right.data(Library::FileNameRole).toString();
}

void LibraryFilter::setQuery(const QString &query) {
    if (query == m_query)
        return;
    beginFilterChange();
    m_query = query;
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
    emit queryChanged();
}

QString LibraryFilter::fileNameAt(int row) const {
    return data(index(row, 0), Library::FileNameRole).toString();
}

void LibraryFilter::setHideShapeless(bool hide) {
    if (hide == m_hideShapeless)
        return;
    beginFilterChange();
    m_hideShapeless = hide;
    m_firstDirty = true;
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
    emit hideShapelessChanged();
}

void LibraryFilter::sourceChanging() {
    m_firstDirty = true;
    // A row the change put ahead of a brand's kept one: the brand is looked at again once settled.
    if (m_refilterQueued)
        return;
    m_refilterQueued = true;
    QMetaObject::invokeMethod(this, [this] {
        m_refilterQueued = false;
        if (!m_query.trimmed().isEmpty())
            return;
        beginFilterChange();
        m_firstDirty = true;
        endFilterChange(QSortFilterProxyModel::Direction::Rows);
    }, Qt::QueuedConnection);
}

void LibraryFilter::setOpenBrands(const QStringList &brands) {
    if (brands == m_openBrands)
        return;
    beginFilterChange();
    m_openBrands = brands;
    m_open = QSet<QString>(brands.begin(), brands.end());
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
    emit openBrandsChanged();
}

bool LibraryFilter::filterAcceptsRow(int row, const QModelIndex &parent) const {
    if (!shown(row, parent))
        return false;
    if (!m_query.trimmed().isEmpty())
        return true;
    const QModelIndex index = sourceModel()->index(row, 0, parent);
    const QString brand = index.data(Library::BrandRole).toString();
    if (m_open.contains(brand))
        return true;
    if (m_firstDirty) {
        m_firstOfBrand.clear();
        const int rows = sourceModel()->rowCount(parent);
        for (int r = 0; r < rows; ++r) {
            if (!shown(r, parent))
                continue;
            const QModelIndex i = sourceModel()->index(r, 0, parent);
            const QString b = i.data(Library::BrandRole).toString();
            if (!m_firstOfBrand.contains(b))
                m_firstOfBrand.insert(b, i.data(Library::FileNameRole).toString());
        }
        m_firstDirty = false;
    }
    return m_firstOfBrand.value(brand) == index.data(Library::FileNameRole).toString();
}

bool LibraryFilter::shown(int row, const QModelIndex &parent) const {
    if (m_hideShapeless && sourceModel()->index(row, 0, parent).data(Library::ShapelessRole).toBool())
        return false;
    if (m_query.trimmed().isEmpty())
        return true;
    const QString haystack = sourceModel()->index(row, 0, parent).data(Library::SearchRole).toString();
    // Every word typed must appear somewhere: "robe esp" finds the Esprite.
    for (const QString &word : m_query.split(QLatin1Char(' '), Qt::SkipEmptyParts))
        if (!haystack.contains(word, Qt::CaseInsensitive))
            return false;
    return true;
}

Library::~Library() {
    m_cancel->store(true);
    // A catalogue left before it was all read: what was, is kept for next time.
    if (m_light && m_pending > 0)
        writeCache();
}
