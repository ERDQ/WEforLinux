// we_puppet.h — Wallpaper Engine "puppet warp": iskelete bağlı ağ (.mdl) + kemik animasyonları.
//
// Model json'unda "puppet": "models/<ad>_puppet.mdl" olan görsel katmanlar düz bir dikdörtgen
// değil, kemiklerle bükülen bir üçgen ağı olarak çizilir. Bu item ağı CPU'da deforme eder
// (linear blend skinning) ve katmanın dokusuyla çizer; SceneLayerDelegate onu düz görselin
// yerine efekt zincirinin girdisi olarak kullanır.
//
// .mdl düzeni (Silksong 4k paketindeki MDLV0023/MDLS0004/MDLA0006 dosyasından çözüldü):
//   MDLV00xx\0  u32 bayrak, u32, u32, materyal yolu\0, 7×u32 (0), u32 bayrak2,
//               u32 vertexBayt, vertexler (80 bayt: konum3 normal3 tangent4 kemik4(u32)
//               ağırlık4 uv2), u32 indeksBayt, uint16 üçgen indeksleri, ...
//   MDLS00xx\0  u32 bölüm sonu, u32 kemik sayısı, kemik: ad\0 u32 bayrak i32 ebeveyn
//               u32 64 float[16] (yerel bind matrisi, sütun-ana) json\0
//   MDLA00xx\0  u32 bölüm sonu, u32 animasyon sayısı, animasyon: u32 id, i32, ad\0, mod\0
//               ("loop"/"mirror"/"single"), float fps, u32 uzunluk(kare), u32, u32 kemik sayısı,
//               kemik: u32, u32 bayt, kare (36 bayt): konum3 açı3 (radyan) ölçek3
// Koordinatlar: ağ uzayı görselin merkezine göre, piksel birimi, y yukarı.
#pragma once

#include <QQuickItem>
#include <QVariantList>
#include <QMatrix4x4>
#include <QVector2D>
#include <QVector3D>
#include <QImage>
#include <QElapsedTimer>
#include <memory>
#include <vector>

namespace WePuppetData {

struct Vertex { QVector3D pos; int bones[4]; float weights[4]; QVector2D uv; };
struct Bone { int parent = -1; QMatrix4x4 bindLocal; };
struct Frame { QVector3D pos, angles, scale; };
struct Animation {
    int id = 0;
    QString name, mode;          // mode: loop / mirror / single
    double fps = 30;
    int length = 1;              // kare sayısı (döngü uzunluğu)
    std::vector<std::vector<Frame>> tracks;   // [kemik][kare]
};
struct Model {
    std::vector<Vertex> vertices;
    std::vector<quint16> indices;
    std::vector<Bone> bones;
    std::vector<QMatrix4x4> inverseBind;      // dünya bind matrislerinin tersi
    std::vector<Animation> animations;
    QString error;
};

// Ayrıştırıcı; başarısızsa Model::error dolu döner.
std::shared_ptr<Model> loadMdl(const QString &path);

} // namespace WePuppetData

class WePuppetItem : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(QString puppetPath READ puppetPath WRITE setPuppetPath NOTIFY changed)
    Q_PROPERTY(QString texturePath READ texturePath WRITE setTexturePath NOTIFY changed)
    // Ağın piksel birimindeki boyutu (objenin "size"ı / görsel boyutu); item buna ölçeklenir
    Q_PROPERTY(QSizeF meshSize READ meshSize WRITE setMeshSize NOTIFY changed)
    // Sahne objesinin "animationlayers" dizisi: [{animation, rate, blend, visible, additive}]
    Q_PROPERTY(QVariantList animationLayers READ animationLayers WRITE setAnimationLayers NOTIFY changed)
    Q_PROPERTY(bool clampUvs MEMBER m_clampUvs NOTIFY changed)
public:
    explicit WePuppetItem(QQuickItem *parent = nullptr);
    QString puppetPath() const { return m_puppetPath; }
    void setPuppetPath(const QString &p);
    QString texturePath() const { return m_texturePath; }
    void setTexturePath(const QString &p);
    QSizeF meshSize() const { return m_meshSize; }
    void setMeshSize(const QSizeF &s) { m_meshSize = s; update(); emit changed(); }
    QVariantList animationLayers() const { return m_layers; }
    void setAnimationLayers(const QVariantList &l) { m_layers = l; emit changed(); }

signals:
    void changed();

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void itemChange(ItemChange change, const ItemChangeData &value) override;

private:
    void computeSkin(double t, std::vector<QVector3D> &out) const;

    QString m_puppetPath, m_texturePath;
    QSizeF m_meshSize;
    QVariantList m_layers;
    bool m_clampUvs = true;
    std::shared_ptr<WePuppetData::Model> m_model;
    QImage m_image;
    bool m_textureDirty = true;
    QElapsedTimer m_clock;
    double m_animTime = 0;
    QMetaObject::Connection m_frameConn;
};
