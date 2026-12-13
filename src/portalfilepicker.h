// Adapted from Omacut's src/portalfilepicker.h (https://github.com/omacom/omacut).
#pragma once

#include <QVariantMap>

#include "filepicker.h"

class QDBusPendingCallWatcher;

class PortalFilePicker : public FilePicker {
    Q_OBJECT

public:
    explicit PortalFilePicker(QObject *parent = nullptr);
    ~PortalFilePicker() override;

    void open(const QString &purpose, const QString &title, const QList<FileFilter> &filters, bool multiple) override;
    void save(const QString &purpose, const QString &title, const QString &suggestedPath, const FileFilter &filter) override;
    void openFolder(const QString &purpose, const QString &title, const QString &startFolder) override;

private slots:
    void handleResponse(uint response, const QVariantMap &results);

private:
    enum class Action {
        None,
        Open,
        Export
    };

    void requestFile(const QString &method, const QString &title,
                     QVariantMap options, Action action);
    bool connectToRequestPath(const QString &path);
    void clearPending();
    // Best-effort Close of the pending portal request, if there is one.
    void closePendingRequest();

    QString m_pendingPath;
    QString m_pendingPurpose;
    QString m_pendingPurposeNext;
    Action m_pendingAction = Action::None;
    // Bumped per request, so a late reply for a replaced request is ignored.
    int m_pendingGeneration = 0;
    QDBusPendingCallWatcher *m_pendingWatcher = nullptr;
};
