#include "thumbnails.h"

#include <QBuffer>
#include <QImageReader>
#include <QUrl>

#include "library.h"

Thumbnails::Thumbnails(Library *library) : QQuickImageProvider(QQuickImageProvider::Image), m_library(library) {}

QImage Thumbnails::requestImage(const QString &id, QSize *size, const QSize &requestedSize) {
    QString format;
    QByteArray data = m_library->thumbnail(QUrl::fromPercentEncoding(id.toUtf8()), &format);
    QBuffer buffer(&data);
    QImageReader reader(&buffer, format.toLatin1());
    if (requestedSize.isValid())
        reader.setScaledSize(reader.size().scaled(requestedSize, Qt::KeepAspectRatio));
    const QImage image = reader.read();
    if (size)
        *size = image.size();
    return image;
}
