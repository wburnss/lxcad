#pragma once

#include <QHash>
#include <QMutex>
#include <QQuickImageProvider>

class Library;

// Fixture type pictures for QML, as image://gdtf/<file name>.
class Thumbnails : public QQuickImageProvider {
public:
    explicit Thumbnails(Library *library);
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

private:
    Library *m_library;
};

// A gobo's image, from the file's wheels folder, as it falls on the floor:
// its light white on black, in a soft-edged circle. "image://gobo/<type file>/<media>".
class GoboImages : public QQuickImageProvider {
public:
    explicit GoboImages(Library *library);
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

private:
    Library *m_library;
    QMutex m_lock;
    QHash<QString, QImage> m_cache;
};
