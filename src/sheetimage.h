#pragma once

#include <QRectF>
#include <QString>

class QPainter;

// Pictures kept inside a plan (a contact's logo, an image put on a sheet
// page): a data URL, "data:image/png;base64,…" or "data:image/svg+xml;…",
// so the plan file carries them along.
namespace SheetImage {
// The file read into one: an SVG as it is, a picture as PNG or JPEG, made
// smaller past 1600 px. Empty (and why, in `error`) when it isn't a picture.
QString fromFile(const QString &path, QString *error = nullptr);
// Its own proportions: width and height, any unit (an SVG's view box).
QSizeF size(const QString &data);
bool isValid(const QString &data);
// Drawn as large as fits in `box`, its proportions kept, aligned as asked
// (Qt::AlignLeft / AlignRight / AlignHCenter with AlignTop / AlignVCenter…);
// where it went.
QRectF paint(QPainter &painter, const QString &data, const QRectF &box, Qt::Alignment align = Qt::AlignCenter);
QRectF fitted(const QString &data, const QRectF &box, Qt::Alignment align = Qt::AlignCenter);
} // namespace SheetImage
