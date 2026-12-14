// we_audiotexture.h — Ses spektrumunu shader'lara doku olarak veren öğe.
//
// Qt Quick ShaderEffect dizi uniform'larını (WE: float g_AudioSpectrum16Left[16] vb.) desteklemiyor.
// Çevirici bu dizileri global dizilere çevirip main() başında "we_AudioTex" dokusundan dolduruyor
// (helpers.h). Bu öğe o dokuyu sağlar: 64×6 RGBA, satırlar 16L,16R,32L,32R,64L,64R, değer kırmızıda.
// Ekranda görünmez (1px, ekran dışı) ama sahnede olmalı ki her karede güncellensin.
#pragma once

#include <QQuickItem>
#include <QSGTextureProvider>
#include <QImage>
#include <QPointer>

class WeAudioTextureProvider : public QSGTextureProvider {
    Q_OBJECT
public:
    QSGTexture *texture() const override { return m_texture; }
    QSGTexture *m_texture = nullptr;
};

class WeAudioTexture : public QQuickItem {
    Q_OBJECT
public:
    explicit WeAudioTexture(QQuickItem *parent = nullptr);
    ~WeAudioTexture() override;
    bool isTextureProvider() const override { return true; }
    QSGTextureProvider *textureProvider() const override;

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void releaseResources() override;

private:
    mutable WeAudioTextureProvider *m_provider = nullptr;
    mutable bool m_used = false;
    bool m_acquired = false;
    QSGTexture *m_retired = nullptr;
};
