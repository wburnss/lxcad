#pragma once

#include <QList>
#include <QObject>
#include <QStringList>
#include <QUrl>

// Open and save dialogs, behind an interface so tests can answer them.
// `purpose` comes back with the answer, so one picker serves every action.
struct FileFilter {
    QString name;
    QStringList patterns; // "*.mvr"
};

class FilePicker : public QObject {
    Q_OBJECT

public:
    explicit FilePicker(QObject *parent = nullptr) : QObject(parent) {}
    virtual ~FilePicker() = default;

    virtual void open(const QString &purpose, const QString &title, const QList<FileFilter> &filters, bool multiple) = 0;
    virtual void save(const QString &purpose, const QString &title, const QString &suggestedPath, const FileFilter &filter) = 0;
    // A folder; the answer comes through `opened` with one URL.
    virtual void openFolder(const QString &purpose, const QString &title, const QString &startFolder) = 0;

signals:
    void opened(const QString &purpose, const QList<QUrl> &urls);
    void saved(const QString &purpose, const QUrl &url);
    void failed(const QString &message);
};
