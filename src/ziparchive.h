#pragma once

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

// GDTF and MVR files are both ZIP archives. These read and write them through
// libarchive, which every Arch system already has.
namespace Zip {

// The names of every file in the archive, or an empty list when it can't be read.
QStringList list(const QString &archivePath, QString *error = nullptr);

// One file's bytes; a null QByteArray when the archive or the entry is missing.
QByteArray read(const QString &archivePath, const QString &entry, QString *error = nullptr);

// The same, from an archive already in memory.
QByteArray readFromData(const QByteArray &archive, const QString &entry, QString *error = nullptr);

// Writes a new archive with these entries, atomically: the target is either
// left as it was or replaced whole.
bool write(const QString &archivePath, const QList<QPair<QString, QByteArray>> &entries,
           QString *error = nullptr);

} // namespace Zip
