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
    Q_PROPERTY(QVariantList results READ results NOTIFY resultsChanged)
    Q_PROPERTY(int total READ total NOTIFY resultsChanged)
    Q_PROPERTY(int matches READ matches NOTIFY resultsChanged)
    Q_PROPERTY(QString downloading READ downloading NOTIFY stateChanged)
    // Newer revisions of the library's types: [{ fileName, label, from, to, rid, byManufacturer }].
    Q_PROPERTY(QVariantList updates READ updates NOTIFY updatesChanged)
    Q_PROPERTY(bool updating READ updating NOTIFY updatesChanged)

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
    QVariantList results() const { return m_results; }
    int total() const { return int(m_list.size()); }
    int matches() const { return m_matches; }
    QString downloading() const { return m_downloading; }

    // Looks for a saved login and signs in with it; shows the cached list
    // meanwhile.
    Q_INVOKABLE void start();
    Q_INVOKABLE void signIn(const QString &user, const QString &password, bool remember);
    Q_INVOKABLE void signOut();
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void download(int rid);
    // Works out `updates` from the list and the library.
    Q_INVOKABLE void checkUpdates();
    // Downloads each update and retires the revisions it replaces.
    Q_INVOKABLE void updateLibrary();
    QVariantList updates() const { return m_updates; }
    bool updating() const { return !m_updateQueue.isEmpty(); }

    // For tests: a list as the API returns it.
    void setList(const QJsonArray &list);

signals:
    void stateChanged();
    void resultsChanged();
    void downloaded(const QString &fileName);
    void updatesChanged();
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
    QVariantList m_updates;
    QList<QVariantMap> m_updateQueue;
    QVariantMap m_replacedNow;
    void saveDownloads() const;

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
    QJsonArray m_list;
    QDateTime m_listTime;
    QVariantList m_results;
    int m_matches = 0;
    QString m_downloading;
    QHash<int, QString> m_downloads; // rid -> file name in the library
    bool m_retried = false;
};
