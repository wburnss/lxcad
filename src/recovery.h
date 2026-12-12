#pragma once

#include <QDateTime>
#include <QLockFile>
#include <QObject>
#include <QTimer>
#include <QVariantList>

#include <memory>

class Plan;

// Keeps a copy of unsaved work on disk, a few seconds after each change, so a
// crash or a power cut loses nothing. Each running Rig Plan writes its own
// copy in the recovery folder, locked while it runs; a copy left unlocked was
// left by one that stopped without saving, and is offered back at the next
// start. A plan saved, or with nothing to save, has no copy.
class Recovery : public QObject {
    Q_OBJECT
    // What other runs left behind: {file, name, of, savedAt, fixtures}.
    Q_PROPERTY(QVariantList left READ left NOTIFY leftChanged)

public:
    // `folder` empty: the app's data folder's "recovery".
    explicit Recovery(Plan *plan, const QString &folder = QString(), QObject *parent = nullptr);
    ~Recovery() override;

    QVariantList left() const { return m_left; }
    QString folder() const { return m_folder; }
    QString ownFile() const;

    // Writes the copy now (or removes it when the plan is saved).
    void writeNow();
    // Opens a copy left behind as the plan, unsaved, then lets it go.
    Q_INVOKABLE bool recover(const QString &file);
    Q_INVOKABLE void discard(const QString &file);
    // Waiting between a change and the copy, in milliseconds.
    void setDelay(int ms) { m_timer.setInterval(ms); }

signals:
    void leftChanged();

private:
    void scan();

    Plan *m_plan;
    QString m_folder;
    QString m_id;
    std::unique_ptr<QLockFile> m_lock;
    QTimer m_timer;
    QVariantList m_left;
};
