#pragma once

#include <QObject>
#include <QPointer>

#include "filepicker.h"
#include "gdtfshare.h"
#include "library.h"
#include "plan.h"
#include "recovery.h"
#include "simulator.h"

// What the window works with: the library, the plan, GDTF Share, and the
// file dialogs that open, save and export, with one line of news for the
// status bar.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(Library *library READ library CONSTANT)
    Q_PROPERTY(LibraryFilter *libraryFilter READ libraryFilter CONSTANT)
    // A library looked at but not kept in: a folder of .gdtf files (a whole
    // catalogue downloaded, a colleague's), never written to. Its types are
    // copied into the library to be used.
    Q_PROPERTY(Library *externalLibrary READ externalLibrary NOTIFY externalChanged)
    Q_PROPERTY(LibraryFilter *externalFilter READ externalFilter NOTIFY externalChanged)
    Q_PROPERTY(QString externalFolder READ externalFolder NOTIFY externalChanged)
    Q_PROPERTY(Plan *plan READ plan CONSTANT)
    Q_PROPERTY(GdtfShare *share READ share CONSTANT)
    Q_PROPERTY(Simulator *simulator READ simulator CONSTANT)
    Q_PROPERTY(Recovery *recovery READ recovery CONSTANT)
    // Plans and scenes opened or saved lately, the latest first.
    Q_PROPERTY(QStringList recentFiles READ recentFiles NOTIFY recentFilesChanged)
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)
    Q_PROPERTY(bool messageIsError READ messageIsError NOTIFY messageChanged)
    // R is held down: the wheel or trackpad turns the selection meanwhile.
    Q_PROPERTY(bool turning READ turning NOTIFY turningChanged)
    // Whether what is drawn or moved holds on the points of what is near, remembered between runs.
    Q_PROPERTY(bool magnet READ magnet WRITE setMagnet NOTIFY magnetChanged)
    // The plot's views black on white, kept from one run to the next.
    Q_PROPERTY(bool paperView READ paperView WRITE setPaperView NOTIFY paperViewChanged)
    // Trusses on hoists drawn too as they hang still on their chains, their bending made larger.
    Q_PROPERTY(bool showHanging READ showHanging WRITE setShowHanging NOTIFY showHangingChanged)
    // The app's version, as built.
    Q_PROPERTY(QString version READ version CONSTANT)
    // The user guide's language: "en", "fr", or empty for the app's own
    // (French when it is French, else English); kept between runs.
    Q_PROPERTY(QString guideLanguage READ guideLanguage WRITE setGuideLanguage NOTIFY guideLanguageChanged)

public:
    // The backend owns everything it is given.
    Backend(FilePicker *picker, Library *library, QObject *parent = nullptr);

    Library *library() const { return m_library; }
    LibraryFilter *libraryFilter() const { return m_filter; }
    Library *externalLibrary() const { return m_external; }
    LibraryFilter *externalFilter() const { return m_externalFilter; }
    QString externalFolder() const { return m_external ? m_external->folder() : QString(); }
    // Looks at the .gdtf files of `folder` as the external library; empty closes it.
    Q_INVOKABLE void setExternalFolder(const QString &folder);
    Q_INVOKABLE void chooseExternalFolder();
    // Copies a type of the external library into the library (unless a file of
    // that name is there already) and reads it at once. False when it can't.
    Q_INVOKABLE bool copyToLibrary(const QString &fileName);
    Plan *plan() const { return m_plan; }
    GdtfShare *share() const { return m_share; }
    Simulator *simulator() const { return m_simulator; }
    Recovery *recovery() const { return m_recovery; }
    QStringList recentFiles() const { return m_recent; }
    QString message() const { return m_message; }
    bool messageIsError() const { return m_messageIsError; }
    bool turning() const { return m_turning; }
    bool magnet() const { return m_magnet; }
    void setMagnet(bool on);
    bool paperView() const { return m_paperView; }
    void setPaperView(bool on);
    bool showHanging() const { return m_showHanging; }
    QString version() const;
    QString guideLanguage() const { return m_guideLanguage; }
    void setGuideLanguage(const QString &language);
    // The user guide in that language ("en" or "fr"; else English), Markdown.
    Q_INVOKABLE QString guide(const QString &language) const;
    void setShowHanging(bool on);

    // Opens a .lxplot, an .mvr, or adds .gdtf files to the library.
    Q_INVOKABLE bool openPath(const QString &path);
    Q_INVOKABLE void chooseOpen();
    Q_INVOKABLE void chooseGdtf();
    // A DWG or DXF to lay under the plan.
    Q_INVOKABLE void chooseDrawing();
    // A picture (PNG, JPEG, SVG…) for `target` (the caller's own word: "logo:0",
    // "page"…); it comes back through imageChosen as a SheetImage data URL.
    Q_INVOKABLE void chooseImage(const QString &target);
    // A 3D model file to make a model of (Plan.importModel); it comes back through modelImported.
    Q_INVOKABLE void chooseModel();
    Q_INVOKABLE QString importModel(const QString &pathOrUrl);
    Q_INVOKABLE QString imageFromFile(const QString &pathOrUrl);
    // Picks another folder for the library, kept for the next start.
    Q_INVOKABLE void chooseLibraryFolder();
    // Back to the folder LXPlot uses when none is chosen.
    Q_INVOKABLE void useStandardLibraryFolder();
    Q_INVOKABLE QString standardLibraryFolder() const;
    // Saves to the plan's own file, or asks where first. `then` comes back
    // through saved() once it is written, so the window can carry on
    // (quit, start a new plan) only when the work is safe.
    Q_INVOKABLE void save(const QString &then = QString());
    Q_INVOKABLE void saveAs(const QString &then = QString());
    Q_INVOKABLE void chooseExport(const QString &kind); // "mvr", "pdf" or "csv"
    Q_INVOKABLE void newPlan();
    Q_INVOKABLE void dismissMessage();
    Q_INVOKABLE void forgetRecentFiles();
    // The plan last opened or saved that is still there, or empty: offered at the start.
    Q_INVOKABLE QString lastFile() const;

signals:
    void externalChanged();
    void messageChanged();
    void saved(const QString &then);
    void turningChanged();
    void magnetChanged();
    void paperViewChanged();
    void showHangingChanged();
    void guideLanguageChanged();
    void recentFilesChanged();
    // R came back up; a quick press with no turning means a quarter turn.
    void turnReleased();
    // Alt came back up, which ends a turn made with Alt and the trackpad.
    // (A touchpad is ignored while a letter is held, but not a modifier.)
    void altReleased();
    // Alt+G or AltGr+G (Shift: up a level): through groups of groups.
    void groupStep(bool up);
    void imageChosen(const QString &target, const QString &data);
    void modelImported(const QString &id);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

public:
    // A note in the window's status line.
    // Whether Ctrl (or Shift) is held now: a click that adds to the selection.
    Q_INVOKABLE bool adding() const;
    Q_INVOKABLE void say(const QString &message, bool error = false);

private:
    void onOpened(const QString &purpose, const QList<QUrl> &urls);
    void moveLibrary(const QString &folder, bool chosen);
    void onSaved(const QString &purpose, const QUrl &url);
    QString suggested(const QString &extension) const;
    void remember(const QString &path);
    void writeRecent();

    bool m_turning = false;
    bool m_altGr = false; // AltGr held: Qt gives no modifier for it on every system
    bool m_magnet = true;
    bool m_paperView = false;
    bool m_showHanging = false;
    QString m_guideLanguage;
    void writeSetting(const QString &key, bool value);
    void writeSetting(const QString &key, const QString &value);
    FilePicker *m_picker;
    Library *m_library;
    Library *m_external = nullptr;
    LibraryFilter *m_externalFilter = nullptr;
    LibraryFilter *m_filter;
    Plan *m_plan;
    GdtfShare *m_share;
    Simulator *m_simulator;
    Recovery *m_recovery;
    QStringList m_recent;
    QString m_message;
    bool m_messageIsError = false;
    QString m_pendingThen;
};
