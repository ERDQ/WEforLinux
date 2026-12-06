// we_audiotexture.cpp — bkz. we_audiotexture.h
#include "we_audiotexture.h"
#include "we_performance.h"
#include "we_audio.h"
#include "we_frameclock.h"

#include <QQuickWindow>
#include <QSGTexture>

WeAudioTexture::WeAudioTexture(QQuickItem *parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
    // Her karede yeniden yükle (sadece bir shader kullanıyorsa ve ses açıksa anlamlı)
    connect(WeFrameClock::instance(), &WeFrameClock::tick, this, [this]() {
        if (m_used && !weItemPaused(this)) {
            if (!m_acquired) { WeAudio::instance()->acquire(); m_acquired = true; }
            update();
        }
    });
}

WeAudioTexture::~WeAudioTexture() {
    if (m_acquired) WeAudio::instance()->release();
}

QSGTextureProvider *WeAudioTexture::textureProvider() const {
    // Render iş parçacığında çağrılır: biri (ShaderEffect) bu dokuyu örneklemek istiyor
    if (!m_provider) m_provider = new WeAudioTextureProvider;
    m_used = true;
    return m_provider;
}

QSGNode *WeAudioTexture::updatePaintNode(QSGNode *old, UpdatePaintNodeData *) {
    if (!m_provider || !window()) return old;
    QImage img(64, 6, QImage::Format_RGBA8888);
    img.fill(Qt::black);
    const int sizes[3] = {16, 32, 64};
    for (int r = 0; r < 6; ++r) {
        const QVector<float> sp = WeAudio::instance()->spectrum(sizes[r / 2], r % 2);
        uchar *line = img.scanLine(r);
        for (int i = 0; i < sp.size(); ++i) line[i * 4] = uchar(qBound(0.f, sp[i], 1.f) * 255.f);
    }
    // Önceki doku bu karede hâlâ bir efekt tarafından tutuluyor olabilir: bir kare geç sil
    delete m_retired;
    m_retired = m_provider->m_texture;
    m_provider->m_texture = window()->createTextureFromImage(img);
    if (m_provider->m_texture) m_provider->m_texture->setFiltering(QSGTexture::Nearest);
    emit m_provider->textureChanged();
    return old;
}

void WeAudioTexture::releaseResources() {
    if (m_provider) {
        delete m_provider->m_texture;
        m_provider->m_texture = nullptr;
    }
    delete m_retired;
    m_retired = nullptr;
}
