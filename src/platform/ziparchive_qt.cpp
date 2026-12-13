// GDTF and MVR archives through Qt's own zip reader and writer, where
// libarchive is not at hand (Windows). Same behaviour as ziparchive.cpp.
#include "ziparchive.h"

#include <QBuffer>
#include <QFile>
#include <QSaveFile>

#include <private/qzipreader_p.h>
#include <private/qzipwriter_p.h>

namespace {

void setError(QString *error, const QString &message) {
    if (error)
        *error = message;
}

// `entry`'s bytes, found whatever its case; `found` tells an empty file from none.
QByteArray entryOf(QZipReader &zip, const QString &entry, bool *found) {
    for (const QZipReader::FileInfo &info : zip.fileInfoList()) {
        if (!info.isFile || info.filePath.compare(entry, Qt::CaseInsensitive) != 0)
            continue;
        *found = true;
        const QByteArray data = zip.fileData(info.filePath);
        return data.isNull() ? QByteArray("") : data;
    }
    return {};
}

} // namespace

namespace Zip {

QStringList list(const QString &archivePath, QString *error) {
    QZipReader zip(archivePath);
    if (!zip.isReadable() || zip.status() != QZipReader::NoError) {
        setError(error, QStringLiteral("Cannot read %1").arg(archivePath));
        return {};
    }
    QStringList names;
    for (const QZipReader::FileInfo &info : zip.fileInfoList())
        if (info.isFile)
            names.append(info.filePath);
    return names;
}

QByteArray read(const QString &archivePath, const QString &entry, QString *error) {
    QZipReader zip(archivePath);
    if (!zip.isReadable() || zip.status() != QZipReader::NoError) {
        setError(error, QStringLiteral("Cannot read %1").arg(archivePath));
        return {};
    }
    bool found = false;
    const QByteArray data = entryOf(zip, entry, &found);
    if (!found)
        setError(error, QStringLiteral("%1 has no %2").arg(archivePath, entry));
    return found ? data : QByteArray();
}

QByteArray readFromData(const QByteArray &archive, const QString &entry, QString *error) {
    QBuffer buffer;
    buffer.setData(archive);
    buffer.open(QIODevice::ReadOnly);
    QZipReader zip(&buffer);
    if (zip.status() != QZipReader::NoError) {
        setError(error, QStringLiteral("The archive cannot be read"));
        return {};
    }
    bool found = false;
    const QByteArray data = entryOf(zip, entry, &found);
    if (!found)
        setError(error, QStringLiteral("The archive has no %1").arg(entry));
    return found ? data : QByteArray();
}

bool write(const QString &archivePath, const QList<QPair<QString, QByteArray>> &entries, QString *error) {
    // In memory first, so the save stays atomic through QSaveFile.
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    {
        QZipWriter zip(&buffer);
        zip.setCompressionPolicy(QZipWriter::AutoCompress);
        for (const auto &[name, data] : entries)
            zip.addFile(name, data);
        zip.close();
        if (zip.status() != QZipWriter::NoError) {
            setError(error, QStringLiteral("Cannot write %1").arg(archivePath));
            return false;
        }
    }
    QSaveFile file(archivePath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(buffer.data()) != buffer.data().size() || !file.commit()) {
        setError(error, file.errorString());
        return false;
    }
    return true;
}

} // namespace Zip
