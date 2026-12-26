#include "gdtfshare.h"

#include <QDir>
#include <QSet>
#include <QFileInfo>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkCookieJar>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrlQuery>

#include <QTimer>

#include <algorithm>
#include <memory>

#include "keyring.h"
#include "library.h"

namespace {
const QString kApi = QStringLiteral("https://gdtf-share.com/apis/public/");
// Named before the app was renamed LXPlot; kept so a saved login still works.
const QString kKeyringService = QStringLiteral("rigplan-gdtf-share");
// How long a downloaded list stays fresh: the API asks for about two hours.
constexpr qint64 kListLifetime = 2 * 60 * 60;
constexpr int kShown = 200;

QString safeFileName(QString s) {
    static const QRegularExpression bad(QStringLiteral("[/\\\\:*?\"<>|\\x00-\\x1f]"));
    s.replace(bad, QStringLiteral("_"));
    return s.trimmed();
}
} // namespace

GdtfShare::GdtfShare(Library *library, QObject *parent)
    : QObject(parent), m_library(library), m_net(new QNetworkAccessManager(this)) {
    m_net->setCookieJar(new QNetworkCookieJar(m_net));
    m_net->setTransferTimeout(60000);
    loadCache();
}

void GdtfShare::setStatus(const QString &status, bool error) {
    m_status = status;
    m_statusIsError = error;
    emit stateChanged();
}

void GdtfShare::beginBusy() {
    ++m_busy;
    emit stateChanged();
}

void GdtfShare::endBusy() {
    m_busy = std::max(0, m_busy - 1);
    emit stateChanged();
}

QString GdtfShare::cachePath() const {
    return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/lxplot");
}

void GdtfShare::loadCache() {
    QFile file(cachePath() + QStringLiteral("/gdtf-share.json"));
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
        m_listTime = QDateTime::fromSecsSinceEpoch(qint64(o.value(QStringLiteral("time")).toDouble()));
        // The API's terms: a cache is never older than a day.
        if (m_listTime.secsTo(QDateTime::currentDateTime()) < 24 * 60 * 60)
            m_list = o.value(QStringLiteral("list")).toArray();
    }
    loadDownloads();
    filter();
}

QString GdtfShare::downloadsPath() const {
    return m_saveFolder.isEmpty() ? cachePath() + QStringLiteral("/gdtf-share-downloads.json")
                                  : m_saveFolder + QStringLiteral("/.gdtf-share-downloads.json");
}

void GdtfShare::loadDownloads() {
    m_downloads.clear();
    QFile downloads(downloadsPath());
    if (downloads.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(downloads.readAll()).object();
        for (auto it = o.begin(); it != o.end(); ++it)
            m_downloads.insert(it.key().toInt(), it.value().toString());
    }
}

void GdtfShare::setSaveFolder(const QString &folder) {
    m_saveFolder = folder;
    if (!folder.isEmpty())
        QDir().mkpath(folder);
    loadDownloads();
    filter();
}

void GdtfShare::saveDownloads() const {
    QJsonObject o;
    for (auto it = m_downloads.cbegin(); it != m_downloads.cend(); ++it)
        o.insert(QString::number(it.key()), it.value());
    QDir().mkpath(QFileInfo(downloadsPath()).absolutePath());
    QSaveFile file(downloadsPath());
    file.setDirectWriteFallback(false);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

void GdtfShare::start() {
    if (m_signedIn || m_busy > 0)
        return;
    beginBusy();
    Keyring::load(this, kKeyringService, [this](const QString &user, const QString &password, bool missing) {
        endBusy();
        if (missing) {
            setStatus(tr("secret-tool is missing, so the login can't be remembered (install libsecret)"), true);
            return;
        }
        if (user.isEmpty() || password.isEmpty())
            return;
        m_hasSavedLogin = true;
        post(user, password, false);
    });
}

void GdtfShare::signIn(const QString &user, const QString &password, bool remember) {
    if (user.trimmed().isEmpty() || password.isEmpty()) {
        setStatus(tr("Enter your GDTF Share user name and password"), true);
        return;
    }
    post(user.trimmed(), password, remember);
}

void GdtfShare::post(const QString &user, const QString &password, bool remember) {
    QNetworkRequest request(QUrl(kApi + QStringLiteral("login.php")));
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    const QByteArray body = QJsonDocument(QJsonObject{{QStringLiteral("user"), user}, {QStringLiteral("password"), password}})
                                .toJson(QJsonDocument::Compact);
    beginBusy();
    setStatus(tr("Signing in…"));
    QNetworkReply *reply = m_net->post(request, body);
    connect(reply, &QNetworkReply::finished, this, [this, reply, user, password, remember] {
        reply->deleteLater();
        endBusy();
        const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
        if (!o.value(QStringLiteral("result")).toBool()) {
            m_signedIn = false;
            const QString why = o.value(QStringLiteral("error")).toString();
            setStatus(tr("Could not sign in: %1").arg(why.isEmpty() ? reply->errorString() : why), true);
            return;
        }
        m_signedIn = true;
        m_user = user;
        m_password = password;
        m_retried = false;
        setStatus(QString());
        if (remember) {
            Keyring::store(this, kKeyringService, QStringLiteral("LXPlot: GDTF Share"), user, password, [this](bool ok) {
                if (ok) {
                    m_hasSavedLogin = true;
                    emit stateChanged();
                } else {
                    setStatus(tr("Signed in, but the keyring would not keep the password"), true);
                }
            });
        }
        emit stateChanged();
        if (m_list.isEmpty() || m_listTime.secsTo(QDateTime::currentDateTime()) > kListLifetime)
            fetchList();
    });
}

void GdtfShare::signOut() {
    m_signedIn = false;
    m_password.clear();
    m_net->setCookieJar(new QNetworkCookieJar(m_net));
    if (m_hasSavedLogin) {
        Keyring::clear(this, kKeyringService);
        m_hasSavedLogin = false;
    }
    setStatus(QString());
}

void GdtfShare::refresh() {
    if (!m_signedIn) {
        setStatus(tr("Sign in to refresh the list"));
        return;
    }
    fetchList();
}

void GdtfShare::fetchList() {
    beginBusy();
    setStatus(tr("Downloading the fixture list…"));
    QNetworkReply *reply = m_net->get(QNetworkRequest(QUrl(kApi + QStringLiteral("getList.php"))));
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        endBusy();
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
        if (code == 401 && !m_retried && !m_password.isEmpty()) {
            // The session lasts two hours; sign in again once.
            m_retried = true;
            post(m_user, m_password, false);
            return;
        }
        if (!o.value(QStringLiteral("result")).toBool()) {
            setStatus(tr("Could not get the list: %1").arg(o.value(QStringLiteral("error")).toString(reply->errorString())), true);
            return;
        }
        m_list = o.value(QStringLiteral("list")).toArray();
        m_listTime = QDateTime::currentDateTime();
        QDir().mkpath(cachePath());
        QSaveFile file(cachePath() + QStringLiteral("/gdtf-share.json"));
        file.setDirectWriteFallback(false);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(QJsonDocument(QJsonObject{{QStringLiteral("time"), double(m_listTime.toSecsSinceEpoch())},
                                                 {QStringLiteral("list"), m_list}})
                           .toJson(QJsonDocument::Compact));
            file.commit();
        }
        setStatus(QString());
        filter();
    });
}

void GdtfShare::setList(const QJsonArray &list) {
    m_list = list;
    m_listTime = QDateTime::currentDateTime();
    filter();
}

void GdtfShare::setQuery(const QString &query) {
    if (query == m_query)
        return;
    m_query = query;
    filter();
}

void GdtfShare::setShowManufacturer(bool show) {
    if (show == m_showManufacturer)
        return;
    m_showManufacturer = show;
    filter();
}

void GdtfShare::setShowUser(bool show) {
    if (show == m_showUser)
        return;
    m_showUser = show;
    filter();
}

void GdtfShare::filter() {
    // One entry per fixture: its latest revision.
    QHash<QString, QJsonObject> latest;
    const QStringList words = m_query.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QJsonValue &v : std::as_const(m_list)) {
        const QJsonObject o = v.toObject();
        // Before picking the latest: with users' files hidden, the latest the
        // manufacturer made is listed.
        const bool byManufacturer = o.value(QStringLiteral("uploader")).toString().startsWith(QLatin1String("Manuf"));
        if (!(byManufacturer ? m_showManufacturer : m_showUser))
            continue;
        const QString haystack = o.value(QStringLiteral("manufacturer")).toString() + QLatin1Char(' ')
                                 + o.value(QStringLiteral("fixture")).toString();
        bool match = true;
        for (const QString &w : words)
            if (!haystack.contains(w, Qt::CaseInsensitive)) {
                match = false;
                break;
            }
        if (!match)
            continue;
        const QString key = o.value(QStringLiteral("uuid")).toString(haystack);
        const auto it = latest.constFind(key);
        if (it == latest.constEnd()
            || o.value(QStringLiteral("lastModified")).toVariant().toLongLong() > it->value(QStringLiteral("lastModified")).toVariant().toLongLong())
            latest.insert(key, o);
    }
    QList<QJsonObject> sorted = latest.values();
    std::sort(sorted.begin(), sorted.end(), [](const QJsonObject &a, const QJsonObject &b) {
        const int m = a.value(QStringLiteral("manufacturer")).toString().compare(b.value(QStringLiteral("manufacturer")).toString(), Qt::CaseInsensitive);
        if (m != 0)
            return m < 0;
        return a.value(QStringLiteral("fixture")).toString().compare(b.value(QStringLiteral("fixture")).toString(), Qt::CaseInsensitive) < 0;
    });
    m_matches = int(sorted.size());
    m_matchedRids.clear();
    for (const QJsonObject &o : std::as_const(sorted))
        m_matchedRids.append(o.value(QStringLiteral("rid")).toVariant().toInt());
    m_results.clear();
    for (const QJsonObject &o : std::as_const(sorted)) {
        if (m_results.size() >= kShown)
            break;
        QStringList modes;
        for (const QJsonValue &m : o.value(QStringLiteral("modes")).toArray())
            modes.append(QStringLiteral("%1 (%2)").arg(m.toObject().value(QStringLiteral("name")).toString())
                             .arg(m.toObject().value(QStringLiteral("dmxfootprint")).toInt()));
        const int rid = o.value(QStringLiteral("rid")).toVariant().toInt();
        m_results.append(QVariantMap{
            {QStringLiteral("rid"), rid},
            {QStringLiteral("manufacturer"), o.value(QStringLiteral("manufacturer")).toString()},
            {QStringLiteral("fixture"), o.value(QStringLiteral("fixture")).toString()},
            {QStringLiteral("revision"), o.value(QStringLiteral("revision")).toString()},
            // The API's terms: say whether the manufacturer or a user made it.
            {QStringLiteral("byManufacturer"), o.value(QStringLiteral("uploader")).toString().startsWith(QLatin1String("Manuf"))},
            {QStringLiteral("rating"), o.value(QStringLiteral("rating")).toVariant().toDouble()},
            {QStringLiteral("modes"), modes.join(QStringLiteral(", "))},
            {QStringLiteral("inLibrary"), inLibrary(rid)},
            {QStringLiteral("checked"), m_checked.contains(rid)},
            {QStringLiteral("size"), o.value(QStringLiteral("filesize")).toVariant().toDouble()},
        });
    }
    emit resultsChanged();
}

bool GdtfShare::inLibrary(int rid) const {
    const QString name = m_downloads.value(rid);
    if (name.isEmpty())
        return false;
    if (!m_saveFolder.isEmpty())
        return QFileInfo::exists(m_saveFolder + QLatin1Char('/') + name);
    return m_library && m_library->type(name);
}

QJsonObject GdtfShare::entry(int rid) const {
    for (const QJsonValue &v : std::as_const(m_list))
        if (v.toObject().value(QStringLiteral("rid")).toVariant().toInt() == rid)
            return v.toObject();
    return {};
}

double GdtfShare::checkedSize() const {
    double size = 0;
    for (const QJsonValue &v : std::as_const(m_list)) {
        const QJsonObject o = v.toObject();
        if (m_checked.contains(o.value(QStringLiteral("rid")).toVariant().toInt()))
            size += o.value(QStringLiteral("filesize")).toVariant().toDouble();
    }
    return size;
}

int GdtfShare::checkableMatches() const {
    return int(std::count_if(m_matchedRids.cbegin(), m_matchedRids.cend(), [this](int rid) { return !inLibrary(rid); }));
}

void GdtfShare::setChecked(int rid, bool checked) {
    if (checked == m_checked.contains(rid) || (checked && inLibrary(rid)))
        return;
    if (checked)
        m_checked.insert(rid);
    else
        m_checked.remove(rid);
    filter();
}

void GdtfShare::checkAll(bool checked) {
    if (!checked)
        m_checked.clear();
    else
        for (int rid : std::as_const(m_matchedRids))
            if (!inLibrary(rid))
                m_checked.insert(rid);
    filter();
}

QList<int> GdtfShare::manufacturersLatestRids() const {
    // The fixture types with a revision in the library already, by uuid.
    QSet<QString> have;
    QHash<QString, QJsonObject> latest;
    for (const QJsonValue &v : std::as_const(m_list)) {
        const QJsonObject o = v.toObject();
        const QString key = o.value(QStringLiteral("uuid")).toString(o.value(QStringLiteral("manufacturer")).toString()
                                                                    + QLatin1Char(' ') + o.value(QStringLiteral("fixture")).toString());
        if (inLibrary(o.value(QStringLiteral("rid")).toVariant().toInt()))
            have.insert(key);
        if (!o.value(QStringLiteral("uploader")).toString().startsWith(QLatin1String("Manuf")))
            continue;
        const auto it = latest.constFind(key);
        if (it == latest.constEnd()
            || o.value(QStringLiteral("lastModified")).toVariant().toLongLong() > it->value(QStringLiteral("lastModified")).toVariant().toLongLong())
            latest.insert(key, o);
    }
    QList<int> rids;
    for (auto it = latest.cbegin(); it != latest.cend(); ++it)
        if (!have.contains(it.key()))
            rids.append(it->value(QStringLiteral("rid")).toVariant().toInt());
    return rids;
}

QVariantMap GdtfShare::manufacturersLatest() const {
    const QList<int> rids = manufacturersLatestRids();
    const QSet<int> set(rids.cbegin(), rids.cend());
    double size = 0;
    for (const QJsonValue &v : std::as_const(m_list)) {
        const QJsonObject o = v.toObject();
        if (set.contains(o.value(QStringLiteral("rid")).toVariant().toInt()))
            size += o.value(QStringLiteral("filesize")).toVariant().toDouble();
    }
    return {{QStringLiteral("count"), int(rids.size())}, {QStringLiteral("size"), size}};
}

void GdtfShare::checkManufacturersLatest() {
    for (int rid : manufacturersLatestRids())
        m_checked.insert(rid);
    filter();
}

void GdtfShare::downloadChecked() {
    if (m_queueTotal > 0 || m_checked.isEmpty())
        return;
    if (!m_signedIn) {
        setStatus(tr("Sign in to download"));
        return;
    }
    // In the list's order: maker, then fixture.
    QList<int> queue;
    for (int rid : std::as_const(m_matchedRids))
        if (m_checked.contains(rid))
            queue.append(rid);
    for (int rid : std::as_const(m_checked))
        if (!queue.contains(rid))
            queue.append(rid);
    m_downloadQueue = queue;
    m_queueTotal = int(queue.size());
    m_queueDone = 0;
    m_queueFailed = 0;
    emit queueChanged();
    nextDownload();
}

void GdtfShare::cancelDownloads() {
    if (m_downloadQueue.size() > 1)
        m_downloadQueue = {m_downloadQueue.first()};
}

void GdtfShare::nextDownload() {
    if (m_downloadQueue.isEmpty()) {
        const int done = m_queueDone - m_queueFailed;
        const int failed = m_queueFailed;
        const int skipped = m_queueTotal - m_queueDone;
        m_queueTotal = m_queueDone = m_queueFailed = 0;
        emit queueChanged();
        QString message = tr("%Ln fixture types downloaded", "", done);
        if (failed > 0)
            message += QStringLiteral(" · ") + tr("%Ln failed: still ticked", "", failed);
        if (skipped > 0)
            message += QStringLiteral(" · ") + tr("%Ln left, still ticked", "", skipped);
        setStatus(message, failed > 0);
        filter();
        return;
    }
    const int rid = m_downloadQueue.first();
    if (inLibrary(rid)) {
        m_downloadQueue.removeFirst();
        m_checked.remove(rid);
        ++m_queueDone;
        emit queueChanged();
        nextDownload();
        return;
    }
    fetch(rid, [this, rid](const QString &name) {
        if (!m_downloadQueue.isEmpty())
            m_downloadQueue.removeFirst();
        ++m_queueDone;
        if (name.isEmpty())
            ++m_queueFailed;
        else
            m_checked.remove(rid);
        emit queueChanged();
        // The next one after the event loop has had a turn.
        QMetaObject::invokeMethod(this, &GdtfShare::nextDownload, Qt::QueuedConnection);
    });
}

void GdtfShare::download(int rid) {
    fetch(rid, [this](const QString &name) {
        if (!name.isEmpty())
            emit downloaded(name);
    });
}

void GdtfShare::fetch(int rid, std::function<void(const QString &)> done) {
    if (!m_signedIn) {
        setStatus(tr("Sign in to download"));
        done(QString());
        return;
    }
    const QJsonObject entry = this->entry(rid);
    QUrl url(kApi + QStringLiteral("downloadFile.php"));
    url.setQuery(QUrlQuery{{QStringLiteral("rid"), QString::number(rid)}});
    beginBusy();
    m_downloading = entry.value(QStringLiteral("fixture")).toString();
    setStatus(tr("Downloading %1…").arg(m_downloading));
    QNetworkReply *reply = m_net->get(QNetworkRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, rid, entry, done] {
        reply->deleteLater();
        endBusy();
        m_downloading.clear();
        const QByteArray data = reply->readAll();
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        // The session lasts two hours: sign in again, then try once more.
        if (code == 401 && !m_password.isEmpty() && !m_refetching.contains(rid)) {
            m_refetching.insert(rid);
            m_signedIn = false;
            post(m_user, m_password, false);
            auto again = std::make_shared<std::function<void(int)>>();
            *again = [this, rid, done, again](int tries) {
                if (m_signedIn && m_busy == 0) {
                    fetch(rid, [this, rid, done](const QString &name) {
                        m_refetching.remove(rid);
                        done(name);
                    });
                } else if (tries > 600) {
                    m_refetching.remove(rid);
                    done(QString());
                } else {
                    QTimer::singleShot(100, this, [again, tries] { (*again)(tries + 1); });
                }
            };
            QTimer::singleShot(100, this, [again] { (*again)(0); });
            return;
        }
        // A .gdtf is a ZIP; an error comes back as JSON.
        if (code != 200 || !data.startsWith("PK")) {
            const QString why = QJsonDocument::fromJson(data).object().value(QStringLiteral("error")).toString(reply->errorString());
            setStatus(tr("Could not download: %1").arg(why), true);
            done(QString());
            return;
        }
        QString name = QStringLiteral("%1@%2@%3.gdtf")
                           .arg(safeFileName(entry.value(QStringLiteral("manufacturer")).toString()),
                                safeFileName(entry.value(QStringLiteral("fixture")).toString()),
                                safeFileName(entry.value(QStringLiteral("revision")).toString()));
        // The server names the file; its name is the one other software expects.
        static const QRegularExpression disposition(QStringLiteral("filename=\"?([^\";]+)"));
        const QString served = QUrl::fromPercentEncoding(
            disposition.match(QString::fromUtf8(reply->rawHeader("Content-Disposition"))).captured(1).toUtf8());
        if (served.endsWith(QLatin1String(".gdtf"), Qt::CaseInsensitive))
            name = safeFileName(served);
        QString error;
        if (!m_saveFolder.isEmpty()) {
            QSaveFile file(m_saveFolder + QLatin1Char('/') + name);
            if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
                setStatus(tr("Could not add it to the library: %1").arg(file.errorString()), true);
                done(QString());
                return;
            }
        } else if (!m_library || !m_library->addData(name, data, &error)) {
            setStatus(tr("Could not add it to the library: %1").arg(error), true);
            done(QString());
            return;
        }
        m_downloads.insert(rid, name);
        saveDownloads();
        setStatus(QString());
        filter();
        done(name);
    });
}

void GdtfShare::checkUpdates() {
    m_updates.clear();
    if (!m_library) {
        emit updatesChanged();
        return;
    }
    // Every revision on GDTF Share of each fixture type, by GDTF's own id.
    QHash<QString, QList<QJsonObject>> byId;
    for (const QJsonValue &v : std::as_const(m_list)) {
        const QJsonObject o = v.toObject();
        const QString id = o.value(QStringLiteral("uuid")).toString().toLower();
        if (!id.isEmpty())
            byId[id].append(o);
    }
    auto modified = [](const QJsonObject &o) { return o.value(QStringLiteral("lastModified")).toVariant().toLongLong(); };
    auto byMaker = [](const QJsonObject &o) { return o.value(QStringLiteral("uploader")).toString().startsWith(QLatin1String("Manuf")); };
    QSet<QString> have;
    for (const GdtfType &t : m_library->types())
        have.insert(t.fileName);
    auto shareName = [](const QJsonObject &o) {
        return QStringLiteral("%1@%2@%3.gdtf")
            .arg(safeFileName(o.value(QStringLiteral("manufacturer")).toString()),
                 safeFileName(o.value(QStringLiteral("fixture")).toString()),
                 safeFileName(o.value(QStringLiteral("revision")).toString()));
    };
    for (const GdtfType &t : m_library->types()) {
        // A file not named the way GDTF Share names them is someone's own: left alone.
        if (t.fileName.count(QLatin1Char('@')) < 2)
            continue;
        const QList<QJsonObject> revisions = byId.value(t.fixtureTypeId.toLower());
        if (revisions.isEmpty())
            continue;
        QJsonObject mine;
        for (const QJsonObject &o : revisions) {
            const int r = o.value(QStringLiteral("rid")).toVariant().toInt();
            if (shareName(o) == t.fileName || m_downloads.value(r) == t.fileName)
                mine = o;
        }
        // The maker's latest when the maker has published it, else anyone's.
        const bool maker = std::any_of(revisions.cbegin(), revisions.cend(), byMaker);
        QJsonObject latest;
        for (const QJsonObject &o : revisions)
            if ((!maker || byMaker(o)) && (latest.isEmpty() || modified(o) > modified(latest)))
                latest = o;
        // Only ever forward.
        if (!mine.isEmpty() && modified(latest) <= modified(mine))
            continue;
        const int rid = latest.value(QStringLiteral("rid")).toVariant().toInt();
        const QString name = shareName(latest);
        // Already the latest, under the name GDTF Share gives it or the one it was saved as.
        if (name == t.fileName || (m_downloads.contains(rid) && m_downloads.value(rid) == t.fileName))
            continue;
        if (have.contains(name) || (m_downloads.contains(rid) && have.contains(m_downloads.value(rid)))) {
            // The latest is in the library already: only the older one has to go.
            m_updates.append(QVariantMap{{QStringLiteral("fileName"), t.fileName}, {QStringLiteral("label"), t.label()},
                                         {QStringLiteral("from"), QFileInfo(t.fileName).completeBaseName().section(QLatin1Char('@'), 2)},
                                         {QStringLiteral("to"), latest.value(QStringLiteral("revision")).toString()},
                                         {QStringLiteral("rid"), rid}, {QStringLiteral("byManufacturer"), byMaker(latest)},
                                         {QStringLiteral("present"), have.contains(name) ? name : m_downloads.value(rid)}});
            continue;
        }
        m_updates.append(QVariantMap{{QStringLiteral("fileName"), t.fileName}, {QStringLiteral("label"), t.label()},
                                     {QStringLiteral("from"), QFileInfo(t.fileName).completeBaseName().section(QLatin1Char('@'), 2)},
                                     {QStringLiteral("to"), latest.value(QStringLiteral("revision")).toString()},
                                     {QStringLiteral("rid"), rid}, {QStringLiteral("byManufacturer"), byMaker(latest)}});
    }
    emit updatesChanged();
}

void GdtfShare::updateLibrary() {
    if (!m_updateQueue.isEmpty())
        return;
    for (const QVariant &u : std::as_const(m_updates))
        m_updateQueue.append(u.toMap());
    m_replacedNow.clear();
    emit updatesChanged();
    nextUpdate();
}

void GdtfShare::nextUpdate() {
    if (m_updateQueue.isEmpty()) {
        const QVariantMap replaced = m_replacedNow;
        checkUpdates();
        setStatus(replaced.isEmpty() ? QString() : tr("%Ln fixture types updated", "", int(replaced.size())));
        emit libraryUpdated(replaced);
        return;
    }
    const QVariantMap u = m_updateQueue.first();
    auto retire = [this, u](const QString &name) {
        m_updateQueue.removeFirst();
        if (!name.isEmpty() && m_library->retire(u.value(QStringLiteral("fileName")).toString(), name))
            m_replacedNow.insert(u.value(QStringLiteral("fileName")).toString(), name);
        emit updatesChanged();
        nextUpdate();
    };
    // Two old revisions can share one new one: fetch it once.
    const QString present = u.value(QStringLiteral("present")).toString();
    const int rid = u.value(QStringLiteral("rid")).toInt();
    if (!present.isEmpty() && m_library->type(present))
        retire(present);
    else if (m_downloads.contains(rid) && m_library->type(m_downloads.value(rid)))
        retire(m_downloads.value(rid));
    else
        fetch(rid, retire);
}
