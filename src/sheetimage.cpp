#include "sheetimage.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QImage>
#include <QImageReader>
#include <QMutex>
#include <QPainter>
#include <QSvgRenderer>

#include <memory>

namespace {
constexpr int kMaxPixels = 1600;
constexpr qint64 kMaxBytes = 8 * 1024 * 1024;

// The messages' context, for the translator.
struct Texts {
    Q_DECLARE_TR_FUNCTIONS(SheetImage)
};

// Decoded once: the bytes behind a data URL, as a picture or an SVG.
struct Decoded {
    QImage image;
    std::shared_ptr<QSvgRenderer> svg;
    QSizeF size;
};

QByteArray bytesOf(const QString &data, bool *svg) {
    const int comma = data.indexOf(QLatin1Char(','));
    if (!data.startsWith(QLatin1String("data:image/")) || comma < 0)
        return {};
    const QStringView head = QStringView(data).left(comma);
    *svg = head.contains(QLatin1String("svg"));
    const QByteArray body = QStringView(data).mid(comma + 1).toLatin1();
    return head.endsWith(QLatin1String(";base64")) ? QByteArray::fromBase64(body) : QByteArray::fromPercentEncoding(body);
}

const Decoded &decoded(const QString &data) {
    static QMutex mutex;
    static QHash<QString, Decoded> cache;
    QMutexLocker lock(&mutex);
    auto it = cache.find(data);
    if (it != cache.end())
        return *it;
    if (cache.size() > 64)
        cache.clear();
    Decoded d;
    bool svg = false;
    const QByteArray bytes = bytesOf(data, &svg);
    if (svg) {
        auto r = std::make_shared<QSvgRenderer>(bytes);
        if (r->isValid()) {
            const QRectF box = r->viewBoxF();
            d.size = box.isEmpty() ? QSizeF(r->defaultSize()) : box.size();
            d.svg = r;
        }
    } else if (d.image.loadFromData(bytes)) {
        d.size = d.image.size();
    }
    return *cache.insert(data, d);
}
} // namespace

namespace SheetImage {

QString fromFile(const QString &path, QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = Texts::tr("%1 can't be read").arg(path);
        return {};
    }
    if (file.size() > kMaxBytes * 4) {
        if (error)
            *error = Texts::tr("This picture is too big");
        return {};
    }
    const QByteArray bytes = file.readAll();
    const bool svg = path.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive) || bytes.left(512).contains("<svg");
    if (svg) {
        if (bytes.size() > kMaxBytes || !QSvgRenderer(bytes).isValid()) {
            if (error)
                *error = Texts::tr("This SVG can't be drawn");
            return {};
        }
        return QStringLiteral("data:image/svg+xml;base64,") + QString::fromLatin1(bytes.toBase64());
    }
    QBuffer buffer;
    buffer.setData(bytes);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    const QByteArray format = reader.format();
    QImage image = reader.read();
    if (image.isNull()) {
        if (error)
            *error = Texts::tr("This is not a picture LXPlot can read");
        return {};
    }
    // Kept as it is when small enough; else smaller, as a PNG (with its
    // transparency) or a JPEG (a photo).
    const bool small = image.width() <= kMaxPixels && image.height() <= kMaxPixels && bytes.size() <= kMaxBytes / 4;
    if (small && (format == "png" || format == "jpeg"))
        return QStringLiteral("data:image/%1;base64,").arg(QString::fromLatin1(format)) + QString::fromLatin1(bytes.toBase64());
    if (image.width() > kMaxPixels || image.height() > kMaxPixels)
        image = image.scaled(kMaxPixels, kMaxPixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QByteArray out;
    QBuffer sink(&out);
    sink.open(QIODevice::WriteOnly);
    const bool photo = !image.hasAlphaChannel() && format == "jpeg";
    image.save(&sink, photo ? "JPEG" : "PNG", photo ? 88 : -1);
    return QStringLiteral("data:image/%1;base64,").arg(photo ? QStringLiteral("jpeg") : QStringLiteral("png")) + QString::fromLatin1(out.toBase64());
}

QSizeF size(const QString &data) { return data.isEmpty() ? QSizeF() : decoded(data).size; }

bool isValid(const QString &data) { return !size(data).isEmpty(); }

QRectF fitted(const QString &data, const QRectF &box, Qt::Alignment align) {
    const QSizeF own = size(data);
    if (own.isEmpty() || box.isEmpty())
        return {};
    const QSizeF s = own.scaled(box.size(), Qt::KeepAspectRatio);
    double x = box.left() + (box.width() - s.width()) / 2, y = box.top() + (box.height() - s.height()) / 2;
    if (align & Qt::AlignLeft) x = box.left();
    else if (align & Qt::AlignRight) x = box.right() - s.width();
    if (align & Qt::AlignTop) y = box.top();
    else if (align & Qt::AlignBottom) y = box.bottom() - s.height();
    return QRectF(QPointF(x, y), s);
}

QRectF paint(QPainter &painter, const QString &data, const QRectF &box, Qt::Alignment align) {
    const QRectF r = fitted(data, box, align);
    if (r.isEmpty())
        return {};
    const Decoded &d = decoded(data);
    if (d.svg) {
        d.svg->render(&painter, r);
    } else {
        painter.save();
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(r, d.image);
        painter.restore();
    }
    return r;
}

} // namespace SheetImage
