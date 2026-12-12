#include "ziparchive.h"

#include <QFile>
#include <QSaveFile>

#include <archive.h>
#include <archive_entry.h>

namespace {

struct Reader {
    archive *a = archive_read_new();
    Reader() {
        archive_read_support_format_zip(a);
    }
    ~Reader() { archive_read_free(a); }
};

void setError(QString *error, const QString &message) {
    if (error)
        *error = message;
}

// Walks the archive and returns the bytes of `entry`, or collects names when
// `names` is given.
QByteArray walk(archive *a, const QString &entry, QStringList *names, bool *found) {
    archive_entry *e = nullptr;
    while (archive_read_next_header(a, &e) == ARCHIVE_OK) {
        const QString name = QString::fromUtf8(archive_entry_pathname_utf8(e)
                                                   ? archive_entry_pathname_utf8(e)
                                                   : archive_entry_pathname(e));
        if (names) {
            names->append(name);
            archive_read_data_skip(a);
            continue;
        }
        if (name.compare(entry, Qt::CaseInsensitive) != 0) {
            archive_read_data_skip(a);
            continue;
        }
        QByteArray data;
        char buffer[64 * 1024];
        la_ssize_t n;
        while ((n = archive_read_data(a, buffer, sizeof buffer)) > 0)
            data.append(buffer, n);
        if (n < 0)
            return {};
        *found = true;
        return data.isNull() ? QByteArray("") : data;
    }
    return {};
}

} // namespace

namespace Zip {

QStringList list(const QString &archivePath, QString *error) {
    Reader r;
    if (archive_read_open_filename(r.a, QFile::encodeName(archivePath).constData(), 64 * 1024) != ARCHIVE_OK) {
        setError(error, QString::fromUtf8(archive_error_string(r.a)));
        return {};
    }
    QStringList names;
    bool found = false;
    walk(r.a, {}, &names, &found);
    return names;
}

QByteArray read(const QString &archivePath, const QString &entry, QString *error) {
    Reader r;
    if (archive_read_open_filename(r.a, QFile::encodeName(archivePath).constData(), 64 * 1024) != ARCHIVE_OK) {
        setError(error, QString::fromUtf8(archive_error_string(r.a)));
        return {};
    }
    bool found = false;
    QByteArray data = walk(r.a, entry, nullptr, &found);
    if (!found)
        setError(error, QStringLiteral("%1 has no %2").arg(archivePath, entry));
    return found ? data : QByteArray();
}

QByteArray readFromData(const QByteArray &archiveData, const QString &entry, QString *error) {
    Reader r;
    if (archive_read_open_memory(r.a, archiveData.constData(), size_t(archiveData.size())) != ARCHIVE_OK) {
        setError(error, QString::fromUtf8(archive_error_string(r.a)));
        return {};
    }
    bool found = false;
    QByteArray data = walk(r.a, entry, nullptr, &found);
    if (!found)
        setError(error, QStringLiteral("The archive has no %1").arg(entry));
    return found ? data : QByteArray();
}

bool write(const QString &archivePath, const QList<QPair<QString, QByteArray>> &entries, QString *error) {
    archive *a = archive_write_new();
    archive_write_set_format_zip(a);
    // libarchive pads its output to 10 KiB blocks, as for a tape: zeros after
    // the zip's end record, which strict readers take for a broken file.
    archive_write_set_bytes_in_last_block(a, 1);
    QByteArray out;
    // libarchive writes into a callback; collecting in memory keeps the save
    // atomic through QSaveFile below.
    auto writeCb = [](archive *, void *client, const void *buf, size_t len) -> la_ssize_t {
        static_cast<QByteArray *>(client)->append(static_cast<const char *>(buf), qsizetype(len));
        return la_ssize_t(len);
    };
    if (archive_write_open(a, &out, nullptr, writeCb, nullptr) != ARCHIVE_OK) {
        setError(error, QString::fromUtf8(archive_error_string(a)));
        archive_write_free(a);
        return false;
    }
    for (const auto &[name, data] : entries) {
        archive_entry *e = archive_entry_new();
        archive_entry_set_pathname_utf8(e, name.toUtf8().constData());
        archive_entry_set_size(e, data.size());
        archive_entry_set_filetype(e, AE_IFREG);
        archive_entry_set_perm(e, 0644);
        archive_entry_set_mtime(e, time(nullptr), 0);
        if (archive_write_header(a, e) != ARCHIVE_OK
            || archive_write_data(a, data.constData(), size_t(data.size())) < 0) {
            setError(error, QString::fromUtf8(archive_error_string(a)));
            archive_entry_free(e);
            archive_write_free(a);
            return false;
        }
        archive_entry_free(e);
    }
    archive_write_close(a);
    archive_write_free(a);

    QSaveFile file(archivePath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(out) != out.size() || !file.commit()) {
        setError(error, file.errorString());
        return false;
    }
    return true;
}

} // namespace Zip
