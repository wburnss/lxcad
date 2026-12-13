#include "dialogfilepicker.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTimer>

namespace {

QString nameFilter(const FileFilter &f) {
    return QStringLiteral("%1 (%2)").arg(f.name, f.patterns.join(QLatin1Char(' ')));
}

QString documents() {
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

} // namespace

void DialogFilePicker::open(const QString &purpose, const QString &title, const QList<FileFilter> &filters, bool multiple) {
    QStringList names;
    for (const FileFilter &f : filters)
        names.append(nameFilter(f));
    names.append(tr("All files (*)"));
    // Once the QML handler that asked has returned: the dialog runs its own loop.
    QTimer::singleShot(0, this, [this, purpose, title, names, multiple] {
        QList<QUrl> urls;
        if (multiple)
            urls = QFileDialog::getOpenFileUrls(nullptr, title, QUrl::fromLocalFile(documents()), names.join(QStringLiteral(";;")));
        else if (const QUrl url = QFileDialog::getOpenFileUrl(nullptr, title, QUrl::fromLocalFile(documents()),
                                                              names.join(QStringLiteral(";;")));
                 !url.isEmpty())
            urls = {url};
        // Cancelled: nothing, as the portal does.
        if (!urls.isEmpty())
            emit opened(purpose, urls);
    });
}

void DialogFilePicker::save(const QString &purpose, const QString &title, const QString &suggestedPath, const FileFilter &filter) {
    const QFileInfo target(suggestedPath);
    const QString folder = target.absolutePath().isEmpty() || !target.absoluteDir().exists() ? documents() : target.absolutePath();
    const QString start = QDir(folder).filePath(target.fileName());
    QTimer::singleShot(0, this, [this, purpose, title, start, filter] {
        const QUrl url = QFileDialog::getSaveFileUrl(nullptr, title, QUrl::fromLocalFile(start), nameFilter(filter));
        if (!url.isEmpty())
            emit saved(purpose, url);
    });
}

void DialogFilePicker::openFolder(const QString &purpose, const QString &title, const QString &startFolder) {
    QTimer::singleShot(0, this, [this, purpose, title, startFolder] {
        const QUrl url = QFileDialog::getExistingDirectoryUrl(
            nullptr, title, QUrl::fromLocalFile(QDir(startFolder).exists() ? startFolder : documents()));
        if (!url.isEmpty())
            emit opened(purpose, {url});
    });
}
