#pragma once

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
