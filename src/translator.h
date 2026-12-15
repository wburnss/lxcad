#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QJsonValue>
#include <QLocale>
#include <QReadWriteLock>
#include <QTimer>
#include <QTranslator>

#include <memory>

// Follows the language picked under Omarchy's Setup > Region > Language. Catalogs are
// flat JSON objects from English source text to translation, one per Omarchy
// language code (i18n/da.json, i18n/pt-BR.json), so QML keeps plain
// qsTr("Save") and C++ keeps tr("Save"). A counted string,
// qsTr("%n clips", "", count), maps to an object of plural forms keyed by
// CLDR category ({"one": "%n klip", "other": "%n klip"}).
class Translator : public QTranslator {
    Q_OBJECT
    Q_PROPERTY(QString language READ language NOTIFY changed)

public:
    explicit Translator(const QString &languageFile = {}, const QString &catalogDirectory = ":/i18n",
                        QObject *parent = nullptr);
    ~Translator() override;

    QString language() const;
    // One in this language whatever Omarchy's is, for a page printed in it:
    // it leaves the app's locale and layout alone and watches nothing.
    static std::unique_ptr<Translator> fixed(const QString &language);
    bool isEmpty() const override;
    QString translate(const char *context, const char *sourceText, const char *disambiguation = nullptr,
                      int n = -1) const override;

    static QString readLanguage(const QString &path, bool system = false);
    static QString pluralCategory(const QString &language, long long count);
    static QLocale formatLocale(const QString &language);

signals:
    void changed();

private:
    struct Fixed {};
    Translator(const QString &language, Fixed);
    void reload();
    void loadCatalogs(const QString &language);

    QString m_languageFile;
    QString m_fixedLanguage;
    bool m_systemLanguage = false; // the system's language when Omarchy's file isn't there (macOS)
    QString m_catalogDirectory;
    // A translation, and the language whose catalog it came from, so a
    // counted string falling back to English takes English plural rules.
    struct Entry {
        QJsonValue value;
        QString language;
    };

    // translate() also runs on worker threads (an app's background errors),
    // while a language switch replaces the catalog on the GUI thread.
    mutable QReadWriteLock m_lock;
    QString m_language;
    QHash<QString, Entry> m_strings;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
};
