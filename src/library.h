#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QSortFilterProxyModel>
#include <QStringList>
#include <QUrl>

#include "gdtf.h"

// The fixture types the user can place: every .gdtf in the library folder,
// read on a worker thread. MVR files and GDTF Share downloads add theirs here.
class Library : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QString folder READ folder NOTIFY folderChanged)
    // The user picked the folder (Library folder…), rather than LXCAD.
    Q_PROPERTY(bool folderChosen READ folderChosen NOTIFY folderChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

public:
    enum Roles {
        FileNameRole = Qt::UserRole + 1,
        ManufacturerRole,
        NameRole,
        LabelRole,
        ModesRole,      // [{ name, footprint }]
        MovingRole,
        WeightRole,
        PowerRole,
        BeamAngleRole,
        HasThumbnailRole,
        SearchRole,
        BrandRole,      // the manufacturer as the list groups it
        ShapelessRole,  // its file has no 3D shape: drawn as a guessed box
    };

    // One name per maker: "Robe Lighting" and "Robe", "Chauvet Professional"
    // and "Chauvet" are the same brand to whoever looks for them.
    static QString brand(const QString &manufacturer);

    // With no folder: the one the user chose (chosenFolder); else a "LXCAD
    // Library" folder beside the application (beside the .app on macOS) when
    // there is one, so the library can travel with it; else the user's data
    // folder (~/.local/share/lxcad/library).
    explicit Library(const QString &folder = QString(), QObject *parent = nullptr);
    static QString defaultFolder();
    // Where LXCAD keeps it when the user has chosen nothing.
    static QString standardFolder();
    // The folder the user chose, kept in the config folder's ui.ini; empty for none.
    static QString chosenFolder();
    static void setChosenFolder(const QString &folder);
    bool folderChosen() const;
    // Moves to another folder, empty until reload(). An empty or new folder gets a copy
    // of the fixture types here first, so the open plan keeps them. Returns how
    // many were copied, or -1 when the folder can't be used.
    int setFolder(const QString &folder, QString *error = nullptr);
    // Copies the fixture types in `from` (a folder, or one in the resources)
    // the library hasn't got yet: the conventional fixtures LXCAD comes with.
    void addMissing(const QString &from);
    // Light: each type kept as the list shows it (name, modes and their
    // footprints, whether it has a 3D shape), its thumbnail read from its file
    // when asked for; for a whole catalogue looked at, whose types are copied
    // into the library (and read in full) to be used. Set before reload().
    void setLight(bool light) { m_light = light; }
    // Where 3D models are unpacked; tests point it at a temp folder.
    void setModelCache(const QString &folder) { m_modelCache = folder; }

    QString folder() const { return m_folder; }
    bool loading() const { return m_pending > 0; }
    int count() const { return int(m_types.size()); }
    QString lastError() const { return m_lastError; }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    // Reads every .gdtf in the folder again.
    Q_INVOKABLE void reload();
    // Copies .gdtf files into the library, then reads them. The originals are
    // never changed. Returns how many were added.
    Q_INVOKABLE int importFiles(const QList<QUrl> &urls);
    // Stores bytes (from an MVR or a download) under `fileName`, unless a
    // file of that name is already there, and reads it.
    bool addData(const QString &fileName, const QByteArray &data, QString *error = nullptr);
    // Reads one file synchronously; tests and the command line use it.
    bool loadNow(const QString &path);

    const GdtfType *type(const QString &fileName) const;
    const QList<GdtfType> &types() const { return m_types; }
    // A newer revision has replaced `oldName`: the old file goes to old/ and
    // is no longer listed, and lookups of its name find `newName`.
    bool retire(const QString &oldName, const QString &newName, QString *error = nullptr);
    // Takes a fixture type out of the library: its file goes to the trash
    // (or, where there is none, is deleted). False when it can't be.
    Q_INVOKABLE bool remove(const QString &fileName);
    // The name a file goes by now, after any replacements.
    QString current(const QString &fileName) const;
    // The type to draw and total up for `fileName`. Files trimmed down by
    // other software (Capture's, inside its MVRs) have no dimensions or beam;
    // a complete file for the same fixture in the library stands in for them.
    const GdtfType *visual(const QString &fileName) const;
    Q_INVOKABLE QVariantMap info(const QString &fileName) const;
    Q_INVOKABLE int rowOf(const QString &fileName) const;
    QByteArray thumbnail(const QString &fileName, QString *format) const;
    // A fixture type as the 3D view draws it, in Qt Quick 3D's axes (Y up,
    // the audience towards +Z) and centimetres: { parts: [{ position,
    // rotation, size, model }], beams: [{ position, rotation, angle }] }.
    // `model` is the file URL of a glTF model, unpacked into the cache, or
    // empty for a box of `size`. `groups` has the same parts and beams (each
    // beam with its `index`) by the joint they turn with, the body first.
    Q_INVOKABLE QVariantMap scene3d(const QString &fileName);

signals:
    void loadingChanged();
    void countChanged();
    void folderChanged();
    void lastErrorChanged();
    void typeAdded(const QString &fileName);

private:
    void insert(const GdtfType &type);
    void loadReplaced();
    QHash<QString, QString> m_replaced; // retired file -> its replacement
    void loadAsync(const QStringList &paths);
    void setError(const QString &message);

    QString m_folder;
    QList<GdtfType> m_types; // kept sorted by label
    QHash<QString, QVariantMap> m_scenes;
    QString m_modelCache;
    bool m_light = false;
    int m_pending = 0;
    int m_generation = 0; // bumped on a folder change: loads still running for the old one are dropped
    QString m_lastError;
};

// The library as the list shows it: filtered by what the user types.
class LibraryFilter : public QSortFilterProxyModel {
    Q_OBJECT
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY queryChanged)
    // Leaves out the types whose file has no 3D shape.
    Q_PROPERTY(bool hideShapeless READ hideShapeless WRITE setHideShapeless NOTIFY hideShapelessChanged)

public:
    bool hideShapeless() const { return m_hideShapeless; }
    void setHideShapeless(bool hide);
    explicit LibraryFilter(Library *library, QObject *parent = nullptr);
    QString query() const { return m_query; }
    void setQuery(const QString &query);
    Q_INVOKABLE QString fileNameAt(int row) const;

signals:
    void queryChanged();
    void hideShapelessChanged();

protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override;
    // By brand, then by name.
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override;

private:
    QString m_query;
    bool m_hideShapeless = false;
};
