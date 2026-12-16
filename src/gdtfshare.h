#pragma once

#include <functional>

#include <QDateTime>
#include <QJsonArray>
#include <QObject>
#include <QSet>
#include <QVariantList>

class Library;
class QNetworkAccessManager;
class QNetworkReply;

// GDTF Share (gdtf-share.com): sign in with the user's account, browse its
// fixture list, and download files into the library. The password is kept
// in the desktop's keyring through secret-tool, never in a file. The list is
// cached for two hours, as the API's terms ask.
class GdtfShare : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool signedIn READ signedIn NOTIFY stateChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(QString user READ user NOTIFY stateChanged)
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)
    Q_PROPERTY(bool statusIsError READ statusIsError NOTIFY stateChanged)
    Q_PROPERTY(bool hasSavedLogin READ hasSavedLogin NOTIFY stateChanged)
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY resultsChanged)
    // Which files are listed: those the manufacturer made, those users made, or both.
    Q_PROPERTY(bool showManufacturer READ showManufacturer WRITE setShowManufacturer NOTIFY resultsChanged)
    Q_PROPERTY(bool showUser READ showUser WRITE setShowUser NOTIFY resultsChanged)
    Q_PROPERTY(QVariantList results READ results NOTIFY resultsChanged)
    Q_PROPERTY(int total READ total NOTIFY resultsChanged)
    Q_PROPERTY(int matches READ matches NOTIFY resultsChanged)
    Q_PROPERTY(QString downloading READ downloading NOTIFY stateChanged)
    // Newer revisions of the library's types: [{ fileName, label, from, to, rid, byManufacturer }].
    Q_PROPERTY(QVariantList updates READ updates NOTIFY updatesChanged)
    Q_PROPERTY(bool updating READ updating NOTIFY updatesChanged)
    // Ticked entries (by rid) waiting to be downloaded together, and their total size in bytes.
    Q_PROPERTY(int checkedCount READ checkedCount NOTIFY resultsChanged)
    Q_PROPERTY(double checkedSize READ checkedSize NOTIFY resultsChanged)
    // How many of the matches could be ticked: those not in the library yet.
    Q_PROPERTY(int checkableMatches READ checkableMatches NOTIFY resultsChanged)
    // A batch on its way: how many in all and how many are done.
    Q_PROPERTY(int queueTotal READ queueTotal NOTIFY queueChanged)
    Q_PROPERTY(int queueDone READ queueDone NOTIFY queueChanged)

public:
    explicit GdtfShare(Library *library, QObject *parent = nullptr);

    bool signedIn() const { return m_signedIn; }
    bool busy() const { return m_busy > 0; }
    QString user() const { return m_user; }
    QString status() const { return m_status; }
    bool statusIsError() const { return m_statusIsError; }
    bool hasSavedLogin() const { return m_hasSavedLogin; }
    QString query() const { return m_query; }
    void setQuery(const QString &query);
    bool showManufacturer() const { return m_showManufacturer; }
    void setShowManufacturer(bool show);
    bool showUser() const { return m_showUser; }
    void setShowUser(bool show);
    QVariantList results() const { return m_results; }
    int total() const { return int(m_list.size()); }
    int matches() const { return m_matches; }
    QString downloading() const { return m_downloading; }
    int checkedCount() const { return int(m_checked.size()); }
    double checkedSize() const;
    int checkableMatches() const;
    int queueTotal() const { return m_queueTotal; }
    int queueDone() const { return m_queueDone; }

    // Looks for a saved login and signs in with it; shows the cached list
    // meanwhile.
    Q_INVOKABLE void start();
    Q_INVOKABLE void signIn(const QString &user, const QString &password, bool remember);
    Q_INVOKABLE void signOut();
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void download(int rid);
    Q_INVOKABLE void setChecked(int rid, bool checked);
    // Ticks every match of the search not in the library yet, shown or not; false clears every tick.
    Q_INVOKABLE void checkAll(bool checked);
    // Ticks the latest revision the manufacturer made of every fixture type
    // on GDTF Share, whatever the search: those with a revision in the library
    // already are left out (Update library brings them up to date).
    Q_INVOKABLE void checkManufacturersLatest();
    // What that would tick: { count, size } (size in bytes).
    Q_INVOKABLE QVariantMap manufacturersLatest() const;
    // Downloads the ticked entries one after the other.
    Q_INVOKABLE void downloadChecked();
    // Stops a batch after the file on its way.
    Q_INVOKABLE void cancelDownloads();
    // Works out `updates` from the list and the library.
    Q_INVOKABLE void checkUpdates();
    // Downloads each update and retires the revisions it replaces.
    Q_INVOKABLE void updateLibrary();
    QVariantList updates() const { return m_updates; }
    bool updating() const { return !m_updateQueue.isEmpty(); }

    // Downloads go as files into `folder` (kept apart from the library, which
    // is left alone) rather than into the library; what is there already
    // counts as in the library. The command line's share-download uses it.
    void setSaveFolder(const QString &folder);

    // For tests: a list as the API returns it.
    void setList(const QJsonArray &list);

signals:
    void stateChanged();
    void resultsChanged();
    void downloaded(const QString &fileName);
    void updatesChanged();
    void queueChanged();
    // Every update is in; `replaced` maps each retired file to its new one.
    void libraryUpdated(const QVariantMap &replaced);

private:
    void post(const QString &user, const QString &password, bool remember);
    void fetchList();
    void filter();
    void setStatus(const QString &status, bool error = false);
    void beginBusy();
    void endBusy();
    QString cachePath() const;
    void loadCache();
    // Downloads one entry into the library, then calls `done` with its file name (empty on failure).
    void fetch(int rid, std::function<void(const QString &)> done);
    void nextUpdate();
    void nextDownload();
    bool inLibrary(int rid) const;
    QJsonObject entry(int rid) const;
    QList<int> manufacturersLatestRids() const;
    QList<int> m_matchedRids; // every match of the search, latest revision of each fixture
    QSet<int> m_checked;
    QList<int> m_downloadQueue;
    int m_queueTotal = 0;
    int m_queueDone = 0;
    int m_queueFailed = 0;
    QVariantList m_updates;
    QList<QVariantMap> m_updateQueue;
    QVariantMap m_replacedNow;
    void saveDownloads() const;
    QString downloadsPath() const;
    void loadDownloads();
    QString m_saveFolder;
    QSet<int> m_refetching; // signing in again for these before one more try

    Library *m_library;
    QNetworkAccessManager *m_net;
    bool m_signedIn = false;
    bool m_hasSavedLogin = false;
    int m_busy = 0;
    QString m_user;
    QString m_password; // only while signed in, to sign in again when the session expires
    QString m_status;
    bool m_statusIsError = false;
    QString m_query;
    bool m_showManufacturer = true;
    bool m_showUser = true;
    QJsonArray m_list;
    QDateTime m_listTime;
    QVariantList m_results;
    int m_matches = 0;
    QString m_downloading;
    QHash<int, QString> m_downloads; // rid -> file name in the library
    bool m_retried = false;
};
