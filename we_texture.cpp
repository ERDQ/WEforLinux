// we_texture.cpp — bkz. we_texture.h
#include "we_texture.h"

#include <QQuickWindow>
#include <QSGTexture>
#include <QImageReader>
#include <QUrl>
#include <QRunnable>
#include <QHash>
#include <QMutex>

namespace {
// Aynı dosya birçok efekt örneğinde kullanılıyor (Scarlet Girl: 116 maske, ~600 sampler): doku pencere
// (render bağlamı) + yol + ayarlar başına BİR kez oluşturulur, referans sayılır. QSGTexture'lar yalnızca
// render iş parçacığında oluşturulur/silinir (updatePaintNode ve zamanlanmış temizlik işi).
struct Shared { QSGTexture *tex = nullptr; int refs = 0; };
QMutex g_mutex;
QHash<QString, Shared> g_cache;

QString localPath(const QString &s) { return s.startsWith("file:") ? QUrl(s).toLocalFile() : s; }

void releaseKey(const QString &key) {
    QMutexLocker lock(&g_mutex);
    auto it = g_cache.find(key);
    if (it == g_cache.end()) return;
    if (--it->refs <= 0) {
        delete it->tex;
        g_cache.erase(it);
    }
}

class TextureCleanup : public QRunnable {
public:
    TextureCleanup(QString key, WeTextureProvider *p) : m_key(std::move(key)), m_p(p) {}
    void run() override {
        if (!m_key.isEmpty()) releaseKey(m_key);
        delete m_p;
    }
private:
    QString m_key;
    WeTextureProvider *m_p;
};
}

WeTexture::WeTexture(QQuickItem *parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
}

WeTexture::~WeTexture() {
    // releaseResources çağrılmadıysa (pencereye hiç girmedi) sağlayıcı GUI iş parçacığında kalmıştır
    if (!m_key.isEmpty()) releaseKey(m_key);
    if (m_provider) m_provider->deleteLater();
}

void WeTexture::setSource(const QString &s) {
    if (s == m_source) return;
    m_source = s;
    m_dirty = true;
    emit sourceChanged();
    update();
}

QSGTextureProvider *WeTexture::textureProvider() const {
    if (!m_provider) m_provider = new WeTextureProvider;
    return m_provider;
}

void WeTexture::itemChange(ItemChange change, const ItemChangeData &value) {
    if (change == ItemSceneChange && value.window) { m_dirty = true; update(); }
    QQuickItem::itemChange(change, value);
}

QSGNode *WeTexture::updatePaintNode(QSGNode *old, UpdatePaintNodeData *) {
    // Render iş parçacığı (GUI bekliyor)
    if (!m_dirty || !window() || m_source.isEmpty()) return old;
    m_dirty = false;
    textureProvider();
    const QString key = QString::number(quintptr(window()), 16) + '|' + QString::number(int(m_repeat))
                        + QString::number(int(m_smooth)) + QString::number(int(m_mipmap)) + '|' + m_source;
    if (key == m_key) return old;
    QSGTexture *tex = nullptr;
    {
        QMutexLocker lock(&g_mutex);
        auto it = g_cache.find(key);
        if (it != g_cache.end()) {
            ++it->refs;
            tex = it->tex;
        } else {
            QImageReader reader(localPath(m_source));
            const QImage img = reader.read();   // CPU kopyası yalnızca yükleme süresince yaşar
            if (img.isNull()) {
                qWarning().noquote() << "[WeTexture] okunamadı:" << m_source << reader.errorString();
            } else {
                tex = window()->createTextureFromImage(img);
                if (tex) {
                    const QSGTexture::WrapMode wrap = m_repeat ? QSGTexture::Repeat : QSGTexture::ClampToEdge;
                    tex->setHorizontalWrapMode(wrap);
                    tex->setVerticalWrapMode(wrap);
                    tex->setFiltering(m_smooth ? QSGTexture::Linear : QSGTexture::Nearest);
                    tex->setMipmapFiltering(m_mipmap && m_smooth ? QSGTexture::Linear : QSGTexture::None);
                }
            }
            if (tex) g_cache.insert(key, Shared{tex, 1});
        }
    }
    if (!m_key.isEmpty()) releaseKey(m_key);   // kaynak değiştiyse eskisi
    m_key = tex ? key : QString();
    m_provider->m_texture = tex;
    emit m_provider->textureChanged();
    return old;
}

void WeTexture::releaseResources() {
    if (window() && (m_provider || !m_key.isEmpty())) {
        window()->scheduleRenderJob(new TextureCleanup(m_key, m_provider), QQuickWindow::BeforeSynchronizingStage);
        m_provider = nullptr;
        m_key.clear();
    }
    m_dirty = true;   // sahne grafiği yeniden kurulursa doku yeniden alınsın
}
