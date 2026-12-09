#include "library.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoopLocker>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThreadPool>
#include <QUrl>

#include <algorithm>

Library::Library(const QString &folder, QObject *parent)
    : QAbstractListModel(parent),
      m_folder(folder.isEmpty()
                   ? QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/rigplan/library")
                   : folder) {
    QDir().mkpath(m_folder);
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
    case HasThumbnailRole: return !t.thumbnail.isEmpty();
    case SearchRole: return t.label() + QLatin1Char(' ') + t.shortName + QLatin1Char(' ') + t.longName;
    }
    return {};
}

QHash<int, QByteArray> Library::roleNames() const {
    return {
        {FileNameRole, "fileName"}, {ManufacturerRole, "manufacturer"}, {NameRole, "name"},
        {LabelRole, "label"}, {ModesRole, "modes"}, {MovingRole, "moving"}, {WeightRole, "weight"},
        {PowerRole, "power"}, {BeamAngleRole, "beamAngle"}, {HasThumbnailRole, "hasThumbnail"},
    };
}

void Library::setError(const QString &message) {
    m_lastError = message;
    emit lastErrorChanged();
}

void Library::insert(const GdtfType &type) {
    for (int i = 0; i < m_types.size(); ++i) {
        if (m_types[i].fileName == type.fileName) {
            m_types[i] = type;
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
    m_types.insert(row, type);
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
    ++m_pending;
    if (m_pending == 1)
        emit loadingChanged();
    QPointer<Library> self(this);
    // Parsing a few hundred files takes a moment; the window stays responsive
    // and the app waits for the work before quitting.
    QThreadPool::globalInstance()->start([self, paths, locker = std::make_shared<QEventLoopLocker>()] {
        QList<GdtfType> types;
        QStringList errors;
        for (const QString &path : paths) {
            QString error;
            GdtfType t = Gdtf::load(path, &error);
            if (t.isValid())
                types.append(std::move(t));
            else
                errors.append(QFileInfo(path).fileName() + QStringLiteral(": ") + error);
        }
        QMetaObject::invokeMethod(qApp, [self, types, errors] {
            if (!self)
                return;
            for (const GdtfType &t : types)
                self->insert(t);
            if (!errors.isEmpty())
                self->setError(tr("Could not read %1").arg(errors.join(QStringLiteral("; "))));
            if (--self->m_pending == 0)
                emit self->loadingChanged();
        });
    });
}

void Library::reload() {
    QStringList paths;
    const QFileInfoList files = QDir(m_folder).entryInfoList({QStringLiteral("*.gdtf"), QStringLiteral("*.GDTF")}, QDir::Files);
    for (const QFileInfo &f : files)
        paths.append(f.absoluteFilePath());
    loadAsync(paths);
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
    map.insert(QStringLiteral("description"), t->description);
    return map;
}

QByteArray Library::thumbnail(const QString &fileName, QString *format) const {
    const GdtfType *t = type(fileName);
    if (!t)
        return {};
    if (format)
        *format = t->thumbnailFormat;
    return t->thumbnail;
}

LibraryFilter::LibraryFilter(Library *library, QObject *parent) : QSortFilterProxyModel(parent) {
    setSourceModel(library);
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

bool LibraryFilter::filterAcceptsRow(int row, const QModelIndex &parent) const {
    if (m_query.trimmed().isEmpty())
        return true;
    const QString haystack = sourceModel()->index(row, 0, parent).data(Library::SearchRole).toString();
    // Every word typed must appear somewhere: "robe esp" finds the Esprite.
    for (const QString &word : m_query.split(QLatin1Char(' '), Qt::SkipEmptyParts))
        if (!haystack.contains(word, Qt::CaseInsensitive))
            return false;
    return true;
}
