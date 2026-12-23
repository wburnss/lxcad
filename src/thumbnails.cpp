#include "thumbnails.h"

#include <QBuffer>
#include <QPainter>
#include <algorithm>
#include <cmath>
#include <QImageReader>
#include <QUrl>

#include "gdtf.h"
#include "library.h"
#include "ziparchive.h"

Thumbnails::Thumbnails(Library *library, std::function<Library *()> other)
    : QQuickImageProvider(QQuickImageProvider::Image), m_library(library), m_other(std::move(other)) {}

QImage Thumbnails::requestImage(const QString &id, QSize *size, const QSize &requestedSize) {
    QString format;
    const QString name = QUrl::fromPercentEncoding(id.toUtf8());
    QByteArray data = m_library->thumbnail(name, &format);
    if (data.isEmpty() && m_other)
        if (Library *other = m_other())
            data = other->thumbnail(name, &format);
    QBuffer buffer(&data);
    QImageReader reader(&buffer, format.toLatin1());
    if (requestedSize.isValid())
        reader.setScaledSize(reader.size().scaled(requestedSize, Qt::KeepAspectRatio));
    const QImage image = reader.read();
    if (size)
        *size = image.size();
    return image;
}

GoboImages::GoboImages(Library *library) : QQuickImageProvider(QQuickImageProvider::Image), m_library(library) {}

QImage GoboImages::requestImage(const QString &id, QSize *size, const QSize &) {
    QMutexLocker locker(&m_lock);
    QImage &image = m_cache[id];
    if (image.isNull()) {
        const QString file = QUrl::fromPercentEncoding(id.section(QLatin1Char('/'), 0, 0).toUtf8());
        const QString media = QUrl::fromPercentEncoding(id.section(QLatin1Char('/'), 1).toUtf8());
        QImage source;
        if (const GdtfType *t = m_library->type(file)) {
            for (const QString &entry : Zip::list(t->path))
                if (entry.compare(QLatin1String("wheels/") + media + QLatin1String(".png"), Qt::CaseInsensitive) == 0
                    || (source.isNull() && entry.startsWith(QLatin1String("wheels/") + media + QLatin1Char('.'), Qt::CaseInsensitive)))
                    source = QImage::fromData(Zip::read(t->path, entry));
        }
        const int side = 256;
        image = QImage(side, side, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::black);
        QPainter p(&image);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        if (!source.isNull())
            p.drawImage(QRect(0, 0, side, side), source.scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        else
            p.fillRect(image.rect(), Qt::white);
        p.end();
        // Gray, opaque: the light is how bright it is, whatever its alpha.
        for (int y = 0; y < side; ++y) {
            auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 0; x < side; ++x) {
                const double dx = (x + 0.5) / side * 2 - 1, dy = (y + 0.5) / side * 2 - 1;
                const double edge = std::clamp((1 - std::sqrt(dx * dx + dy * dy)) / 0.08, 0.0, 1.0);
                const int v = int(qGray(line[x]) * edge);
                line[x] = qRgb(v, v, v);
            }
        }
    }
    if (size)
        *size = image.size();
    return image;
}

