#include "proplook.h"

#include "props.h"

#include <QImage>

void PropLook::setModel(const QString &model) {
    if (model == m_model)
        return;
    m_model = model;
    load();
    emit changed();
}

void PropLook::setLook(int look) {
    if (look == m_look)
        return;
    m_look = look;
    load();
    emit changed();
}

void PropLook::load() {
    QImage image = Props::lookImage(m_model, m_look);
    if (image.isNull()) {
        image = QImage(1, 1, QImage::Format_RGBA8888);
        image.fill(Qt::white);
    }
    image = image.convertToFormat(QImage::Format_RGBA8888);
    setSize(image.size());
    setFormat(QQuick3DTextureData::RGBA8);
    setHasTransparency(image.hasAlphaChannel() && !image.isNull() && image.pixelColor(0, 0).alpha() < 255);
    setTextureData(QByteArray(reinterpret_cast<const char *>(image.constBits()), image.sizeInBytes()));
}
