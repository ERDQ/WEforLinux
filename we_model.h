// we_model.h — Wallpaper Engine 3B modelleri (.mdl, MDLV00xx) için ayrıştırıcı ve Qt Quick 3D geometrisi.
//
// .mdl düzeni (WE'nin varsayılan projelerindeki 27 dosyayla doğrulandı; MDLV 0004/0014/0017/0023/0026):
//   "MDLV00xx\0"  u32 bayraklar, u32 materyal-sayısı (alt ağ başına yol sayısı, genelde 1), u32 alt-ağ sayısı
//   her alt ağ:   materyal yolu\0 (× materyal-sayısı)
//                 sürüm >= 17: u32 0, 6×float sınır kutusu (min xyz, max xyz), u32 vertex bayrakları
//                 sürüm <  17: u32 0 (bayraklar dosya başlığındakiler)
//                 u32 vertex bayt, vertexler, u32 indeks bayt, uint16 üçgen indeksleri
//                 (sonraki alt ağdan önce sürüme göre birkaç dolgu baytı olabilir: "materials/" aranır)
//   vertex bayrakları: 1 konum(3f) | 2 normal(3f) | 4 tangent(4f, w = el yönü) | 8 uv(2f)
//                      | 32 uv + ikinci uv (4f; lightmap) | 0x800000 kemik indeks + ağırlık (8×4 bayt)
#pragma once

#include <QQuick3DGeometry>
#include <QStringList>
#include <QVector2D>
#include <QVector3D>
#include <QVector4D>
#include <memory>
#include <vector>

namespace WeModelData {

struct Vertex {
    QVector3D pos, normal;
    QVector4D tangent;
    QVector2D uv, uv2;
};

struct Submesh {
    QString material;          // "materials/..../x.json" (ilk skin)
    QStringList materials;     // skin başına materyal yolu (başlıktaki materyal sayısı kadar)
    quint32 flags = 0;
    std::vector<Vertex> vertices;
    std::vector<quint16> indices;
    QVector3D boundsMin, boundsMax;
};

struct Model {
    int version = 0;
    std::vector<Submesh> submeshes;
    QString error;
};

// Önbellekli ayrıştırıcı; başarısızsa Model::error dolu döner.
std::shared_ptr<Model> load(const QString &path);

} // namespace WeModelData

// QML: WeModelGeometry { source: "/yol/model.mdl"; submesh: 0 }
class WeModelGeometry : public QQuick3DGeometry {
    Q_OBJECT
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(int submesh READ submesh WRITE setSubmesh NOTIFY submeshChanged)
public:
    explicit WeModelGeometry(QQuick3DObject *parent = nullptr);
    QString source() const { return m_source; }
    void setSource(const QString &s);
    int submesh() const { return m_submesh; }
    void setSubmesh(int i);

signals:
    void sourceChanged();
    void submeshChanged();

private:
    void rebuild();
    QString m_source;
    int m_submesh = 0;
};
