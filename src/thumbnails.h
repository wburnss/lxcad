#pragma once

#include <QHash>
#include <QMutex>
#include <QQuickImageProvider>

#include <functional>

class Library;

// Fixture type pictures for QML, as image://gdtf/<file name>: from the
// library, else from the external library `other` gives (if any).
class Thumbnails : public QQuickImageProvider {
public:
    explicit Thumbnails(Library *library, std::function<Library *()> other = {});
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

private:
    Library *m_library;
    std::function<Library *()> m_other;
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
