#pragma once

#include <QObject>
#include <QPointer>

#include "filepicker.h"
#include "gdtfshare.h"
#include "library.h"
#include "plan.h"
#include "recovery.h"

// What the window works with: the library, the plan, GDTF Share, and the
// file dialogs that open, save and export, with one line of news for the
// status bar.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(Library *library READ library CONSTANT)
    Q_PROPERTY(LibraryFilter *libraryFilter READ libraryFilter CONSTANT)
    Q_PROPERTY(Plan *plan READ plan CONSTANT)
    Q_PROPERTY(GdtfShare *share READ share CONSTANT)
    Q_PROPERTY(Recovery *recovery READ recovery CONSTANT)
    // Plans and scenes opened or saved lately, the latest first.
    Q_PROPERTY(QStringList recentFiles READ recentFiles NOTIFY recentFilesChanged)
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)
    Q_PROPERTY(bool messageIsError READ messageIsError NOTIFY messageChanged)
    // R is held down: the wheel or trackpad turns the selection meanwhile.
    Q_PROPERTY(bool turning READ turning NOTIFY turningChanged)

public:
    // The backend owns everything it is given.
    Backend(FilePicker *picker, Library *library, QObject *parent = nullptr);

    Library *library() const { return m_library; }
    LibraryFilter *libraryFilter() const { return m_filter; }
    Plan *plan() const { return m_plan; }
    GdtfShare *share() const { return m_share; }
    Recovery *recovery() const { return m_recovery; }
    QStringList recentFiles() const { return m_recent; }
    QString message() const { return m_message; }
    bool messageIsError() const { return m_messageIsError; }
    bool turning() const { return m_turning; }

    // Opens a .rigplan, an .mvr, or adds .gdtf files to the library.
    Q_INVOKABLE bool openPath(const QString &path);
    Q_INVOKABLE void chooseOpen();
    Q_INVOKABLE void chooseGdtf();
    // Saves to the plan's own file, or asks where first. `then` comes back
    // through saved() once it is written, so the window can carry on
    // (quit, start a new plan) only when the work is safe.
    Q_INVOKABLE void save(const QString &then = QString());
    Q_INVOKABLE void saveAs(const QString &then = QString());
    Q_INVOKABLE void chooseExport(const QString &kind); // "mvr", "pdf" or "csv"
    Q_INVOKABLE void newPlan();
    Q_INVOKABLE void dismissMessage();
    Q_INVOKABLE void forgetRecentFiles();

signals:
    void messageChanged();
    void saved(const QString &then);
    void turningChanged();
    void recentFilesChanged();
    // R came back up; a quick press with no turning means a quarter turn.
    void turnReleased();
    // Alt came back up, which ends a turn made with Alt and the trackpad.
    // (A touchpad is ignored while a letter is held, but not a modifier.)
    void altReleased();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

public:
    // A note in the window's status line.
    Q_INVOKABLE void say(const QString &message, bool error = false);

private:
    void onOpened(const QString &purpose, const QList<QUrl> &urls);
    void onSaved(const QString &purpose, const QUrl &url);
    QString suggested(const QString &extension) const;
    void remember(const QString &path);
    void writeRecent();

    bool m_turning = false;
    FilePicker *m_picker;
    Library *m_library;
    LibraryFilter *m_filter;
    Plan *m_plan;
    GdtfShare *m_share;
    Recovery *m_recovery;
    QStringList m_recent;
    QString m_message;
    bool m_messageIsError = false;
    QString m_pendingThen;
};
