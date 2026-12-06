// we_texture.h — Efekt shader'larına statik doku (maske, gürültü, akış haritası) veren hafif öğe.
//
// Eskiden her statik doku QML'de "ShaderEffectSource { sourceItem: Image {...}; mipmap: true }" ile
// sarılıyordu (yalnızca sarma modunu Repeat yapabilmek için). Bu her doku için üç kopya demekti:
// Image'ın çözülmüş QImage'ı (QML görüntü önbelleği), Image'ın GPU dokusu ve ShaderEffectSource'un
// tam boyutlu, mipmap'li ara FBO'su. Scarlet Girl'ün 116 tam ekran pulse maskesi ~1 GB+ yiyordu.
//
// WeTexture görüntüyü ilk çizimde okur, TEK bir GPU dokusu oluşturur (sarma/filtre/mipmap ayarlı),
// CPU kopyasını bırakır; aynı dosyayı kullanan örnekler dokuyu paylaşır (referans sayımlı). ShaderEffect sahipsiz kaynak öğeleri kendine bağladığı için sahnededir.
#pragma once

#include <QQuickItem>
#include <QSGTextureProvider>

class WeTextureProvider : public QSGTextureProvider {
    Q_OBJECT
public:
    QSGTexture *texture() const override { return m_texture; }
    QSGTexture *m_texture = nullptr;
};

class WeTexture : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(bool repeat MEMBER m_repeat)        // WE varsayılanı: sarma REPEAT (TEXI 2/8 → clamp)
    Q_PROPERTY(bool smooth READ smoothTex WRITE setSmoothTex)   // TEXI 1 (NoInterpolation) → false
    Q_PROPERTY(bool mipmap MEMBER m_mipmap)
public:
    explicit WeTexture(QQuickItem *parent = nullptr);
    ~WeTexture() override;

    QString source() const { return m_source; }
    void setSource(const QString &s);
    bool smoothTex() const { return m_smooth; }
    void setSmoothTex(bool s) { m_smooth = s; }

    bool isTextureProvider() const override { return true; }
    QSGTextureProvider *textureProvider() const override;

signals:
    void sourceChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void releaseResources() override;
    void itemChange(ItemChange change, const ItemChangeData &value) override;

private:
    QString m_source;
    QString m_key;               // paylaşılan doku önbelleğindeki anahtar (we_texture.cpp)
    bool m_dirty = true;
    bool m_repeat = true, m_smooth = true, m_mipmap = true;
    mutable WeTextureProvider *m_provider = nullptr;
};
