#pragma once

#include <QQuick3DTextureData>

// An imported model's picture on one of its looks (wood, metal…), for the
// 3D view: Quick3D's Texture reads no image providers.
class PropLook : public QQuick3DTextureData {
    Q_OBJECT
    Q_PROPERTY(QString model READ model WRITE setModel NOTIFY changed)
    Q_PROPERTY(int look READ look WRITE setLook NOTIFY changed)
public:
    explicit PropLook(QQuick3DObject *parent = nullptr) : QQuick3DTextureData(parent) {}
    QString model() const { return m_model; }
    void setModel(const QString &model);
    int look() const { return m_look; }
    void setLook(int look);

signals:
    void changed();

private:
    void load();
    QString m_model;
    int m_look = -1;
};
