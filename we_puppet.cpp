// we_puppet.cpp — bkz. we_puppet.h
#include "we_puppet.h"
#include "we_performance.h"
#include "we_frameclock.h"

#include <QQuickWindow>
#include <QSGGeometryNode>
#include <QSGTextureMaterial>
#include <QSGTexture>
#include <QFile>
#include <QFileInfo>
#include <QUrl>
#include <QHash>
#include <QDebug>
#include <cmath>
#include <cstring>

using namespace WePuppetData;

namespace {

class Reader {
public:
    explicit Reader(const QByteArray &d) : m_d(d) {}
    bool ok() const { return m_ok; }
    qint64 pos() const { return m_p; }
    void seek(qint64 p) { if (p < 0 || p > m_d.size()) m_ok = false; else m_p = p; }
    template <typename T> T get() {
        T v{};
        if (m_p + qint64(sizeof(T)) > m_d.size()) { m_ok = false; return v; }
        memcpy(&v, m_d.constData() + m_p, sizeof(T));
        m_p += sizeof(T);
        return v;
    }
    QString cstr() {
        const int e = m_d.indexOf('\0', m_p);
        if (e < 0) { m_ok = false; return {}; }
        const QString s = QString::fromUtf8(m_d.constData() + m_p, int(e - m_p));
        m_p = e + 1;
        return s;
    }
    bool tag(const char *prefix) {   // "MDLS" vb. + 4 hane sürüm + \0
        if (m_p + 9 > m_d.size() || memcmp(m_d.constData() + m_p, prefix, 4) != 0) return false;
        m_version = QByteArray(m_d.constData() + m_p + 4, 4).toInt();
        m_p += 9;
        return true;
    }
    int version() const { return m_version; }
    const QByteArray &data() const { return m_d; }
private:
    const QByteArray &m_d;
    qint64 m_p = 0;
    bool m_ok = true;
    int m_version = 0;
};

QMatrix4x4 trsMatrix(const QVector3D &t, const QVector3D &anglesRad, const QVector3D &s) {
    QMatrix4x4 m;
    m.translate(t);
    m.rotate(float(anglesRad.z() * 180.0 / M_PI), 0, 0, 1);
    m.rotate(float(anglesRad.y() * 180.0 / M_PI), 0, 1, 0);
    m.rotate(float(anglesRad.x() * 180.0 / M_PI), 1, 0, 0);
    m.scale(s);
    return m;
}

} // namespace

std::shared_ptr<Model> WePuppetData::loadMdl(const QString &path) {
    // Aynı .mdl birden çok katmanda/yeniden yüklemede kullanılabilir: önbellek
    static QHash<QString, std::shared_ptr<Model>> cache;
    if (auto it = cache.constFind(path); it != cache.constEnd()) return it.value();

    auto model = std::make_shared<Model>();
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) { model->error = "açılamadı: " + path; return model; }
    const QByteArray data = f.readAll();
    Reader r(data);

    // --- MDLV: ağ
    if (!r.tag("MDLV")) { model->error = "MDLV imzası yok"; return model; }
    r.get<quint32>(); r.get<quint32>(); r.get<quint32>();
    r.cstr();                                   // materyal yolu (katman zaten biliyor)
    // Materyal yolundan sonra sıfırlarla dolu bir alan ve ardından ikinci bir bayrak geliyor;
    // vertex bloğunun başını bulmak için sıfır olmayan ilk u32'yi (bayrak2) ara.
    // MDLV13+: sıfırlardan sonraki ilk u32 doğrudan vertex bloğunun boyutu ve vertex 52 bayt
    // (konum 3 + kemik 4×u32 + ağırlık 4 + uv 2; normal/tanjant yok). Sekiro (2588988876): 1092 bayt =
    // 21 vertex. Eskiden ilk sıfır olmayan değer bayrak sayılıyor, ilk konum (-960) boyut okunuyordu.
    const bool v13 = r.version() >= 13;
    quint32 vBytes = 0;
    {
        int guard = 0;
        quint32 first = 0;
        while (r.ok() && (first = r.get<quint32>()) == 0 && guard++ < 64) {}
        if (!r.ok() || guard >= 64) { model->error = "MDLV başlığı çözülemedi"; return model; }
        vBytes = v13 ? first : r.get<quint32>();
    }
    const int stride = v13 ? 52 : 80;
    if (vBytes == 0 || vBytes % stride != 0 || r.pos() + vBytes > data.size()) {
        model->error = QString("beklenmeyen vertex bloğu (%1 bayt, MDLV%2)").arg(vBytes).arg(r.version());
        return model;
    }
    const int nv = int(vBytes / stride);
    model->vertices.resize(nv);
    for (int i = 0; i < nv; ++i) {
        Vertex &v = model->vertices[i];
        const float x = r.get<float>(), y = r.get<float>(), z = r.get<float>();
        v.pos = QVector3D(x, y, z);
        if (!v13) for (int k = 0; k < 7; ++k) r.get<float>();   // normal(3) + tangent(4)
        for (int k = 0; k < 4; ++k) v.bones[k] = int(r.get<quint32>());
        float wsum = 0;
        for (int k = 0; k < 4; ++k) { v.weights[k] = r.get<float>(); wsum += v.weights[k]; }
        if (wsum > 1e-6f) for (float &w : v.weights) w /= wsum;
        else { v.weights[0] = 1; v.bones[0] = 0; }
        const float u = r.get<float>(), vv = r.get<float>();
        v.uv = QVector2D(u, vv);
    }
    const quint32 iBytes = r.get<quint32>();
    if (!r.ok() || iBytes % 6 != 0) { model->error = "indeks bloğu çözülemedi"; return model; }
    model->indices.resize(iBytes / 2);
    for (auto &ix : model->indices) {
        ix = r.get<quint16>();
        if (ix >= nv) { model->error = "indeks aralık dışı"; return model; }
    }

    // --- MDLS: iskelet (MDLV'nin kalanını atla)
    const int sPos = data.indexOf("MDLS", int(r.pos()));
    if (sPos < 0) { model->error = "MDLS yok"; return model; }
    r.seek(sPos);
    r.tag("MDLS");
    r.get<quint32>();                            // bölüm sonu
    const quint32 nb = r.get<quint32>();
    if (nb == 0 || nb > 1024) { model->error = "kemik sayısı geçersiz"; return model; }
    model->bones.resize(nb);
    for (quint32 b = 0; b < nb; ++b) {
        r.cstr();                                // ad
        r.get<quint32>();                        // bayrak
        model->bones[b].parent = r.get<qint32>();
        const quint32 msz = r.get<quint32>();
        if (msz != 64) { model->error = "kemik matrisi boyutu beklenmedik"; return model; }
        float m[16];
        for (float &x : m) x = r.get<float>();
        model->bones[b].bindLocal = QMatrix4x4(m).transposed();   // sütun-ana -> QMatrix4x4
        r.cstr();                                // fizik/simülasyon json'u (kullanılmıyor)
    }
    if (!r.ok()) { model->error = "MDLS kısa"; return model; }
    // Dünya bind matrisleri ve tersleri (ebeveyn her zaman önce gelir; gelmezse yine de güvenli)
    std::vector<QMatrix4x4> bindWorld(nb);
    for (quint32 b = 0; b < nb; ++b) {
        const int p = model->bones[b].parent;
        bindWorld[b] = (p >= 0 && quint32(p) < b) ? bindWorld[p] * model->bones[b].bindLocal : model->bones[b].bindLocal;
    }
    model->inverseBind.resize(nb);
    for (quint32 b = 0; b < nb; ++b) model->inverseBind[b] = bindWorld[b].inverted();

    // --- MDLA: animasyonlar (isteğe bağlı)
    const int aPos = data.indexOf("MDLA", int(r.pos()));
    if (aPos >= 0) {
        r.seek(aPos);
        r.tag("MDLA");
        r.get<quint32>();
        const quint32 na = r.get<quint32>();
        for (quint32 a = 0; a < na && a < 256 && r.ok(); ++a) {
            Animation an;
            an.id = int(r.get<quint32>());
            r.get<qint32>();
            an.name = r.cstr();
            an.mode = r.cstr();
            an.fps = r.get<float>();
            an.length = qMax(1, int(r.get<quint32>()));
            r.get<quint32>();
            const quint32 tb = r.get<quint32>();
            an.tracks.resize(nb);
            for (quint32 b = 0; b < tb && r.ok(); ++b) {
                r.get<quint32>();
                const quint32 bytes = r.get<quint32>();
                const quint32 nf = bytes / 36;
                std::vector<Frame> fr(nf);
                for (Frame &x : fr) {
                    const float px = r.get<float>(), py = r.get<float>(), pz = r.get<float>();
                    const float ax = r.get<float>(), ay = r.get<float>(), az = r.get<float>();
                    const float sx = r.get<float>(), sy = r.get<float>(), sz = r.get<float>();
                    x = {QVector3D(px, py, pz), QVector3D(ax, ay, az), QVector3D(sx, sy, sz)};
                }
                if (b < nb) an.tracks[b] = std::move(fr);
            }
            if (r.ok()) model->animations.push_back(std::move(an));
        }
    }
    cache.insert(path, model);
    return model;
}

// ============================================================ item

WePuppetItem::WePuppetItem(QQuickItem *parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
    m_clock.start();
}

static QString localPath(const QString &p) {
    return p.startsWith("file:") ? QUrl(p).toLocalFile() : p;
}

void WePuppetItem::setPuppetPath(const QString &p) {
    if (p == m_puppetPath) return;
    m_puppetPath = p;
    m_model = p.isEmpty() ? nullptr : loadMdl(localPath(p));
    if (m_model && !m_model->error.isEmpty())
        qWarning().noquote() << "[PUPPET] .mdl okunamadı:" << p << "-" << m_model->error;
    else if (m_model)
        qInfo().noquote() << "[PUPPET]" << QFileInfo(localPath(p)).fileName() << ":" << m_model->vertices.size() << "vertex,"
                          << m_model->bones.size() << "kemik," << m_model->animations.size() << "animasyon";
    update();
    emit changed();
}

void WePuppetItem::setTexturePath(const QString &p) {
    if (p == m_texturePath) return;
    m_texturePath = p;
    m_image = QImage(localPath(p));
    m_textureDirty = true;
    update();
    emit changed();
}

void WePuppetItem::itemChange(ItemChange change, const ItemChangeData &value) {
    if (change == ItemSceneChange) {
        QObject::disconnect(m_frameConn);
        if (value.window)
            m_frameConn = connect(WeFrameClock::instance(), &WeFrameClock::tick, this, [this](double dt) {
                if (weItemPaused(this)) return;
                m_animTime += dt;
                if (m_model && !m_model->animations.empty() && isVisible()) update();
            });
        m_textureDirty = true;
    }
    QQuickItem::itemChange(change, value);
}

// Kemiklerin t anındaki dünya matrisleri -> skin; out: deforme vertex konumları (ağ uzayı)
void WePuppetItem::computeSkin(double t, std::vector<QVector3D> &out) const {
    const Model &m = *m_model;
    const int nb = int(m.bones.size());

    // Etkin animasyon katmanları: ağırlıklı karışım (additive katmanlar şimdilik normal sayılır)
    struct Active { const Animation *anim; double rate, weight; };
    std::vector<Active> act;
    for (const QVariant &lv : m_layers) {
        const QVariantMap l = lv.toMap();
        if (l.contains("visible") && !l.value("visible").toBool()) continue;
        const int id = l.value("animation").toInt();
        for (const Animation &a : m.animations)
            if (a.id == id) { act.push_back({&a, l.value("rate", 1.0).toDouble(), l.value("blend", 1.0).toDouble()}); break; }
    }

    std::vector<QMatrix4x4> world(nb);
    for (int b = 0; b < nb; ++b) {
        QMatrix4x4 local = m.bones[b].bindLocal;
        if (!act.empty()) {
            QVector3D pos, ang, scl;
            double wsum = 0;
            for (const Active &a : act) {
                const auto &tr = a.anim->tracks[size_t(b)];
                if (tr.empty()) continue;
                // Kare dizisi length+1 kare içeriyor (son kare = döngünün kapanışı)
                double f = t * a.rate * a.anim->fps;
                const int L = qMax(1, qMin(a.anim->length, int(tr.size()) - 1 > 0 ? int(tr.size()) - 1 : 1));
                if (a.anim->mode == "mirror") {
                    f = std::fmod(f, 2.0 * L);
                    if (f > L) f = 2.0 * L - f;
                } else if (a.anim->mode == "single") {
                    f = qBound(0.0, f, double(L));
                } else {
                    f = std::fmod(f, double(L));
                }
                const int f0 = qBound(0, int(std::floor(f)), int(tr.size()) - 1);
                const int f1 = qMin(int(tr.size()) - 1, f0 + 1);
                const float k = float(f - std::floor(f));
                const Frame &a0 = tr[size_t(f0)], &a1 = tr[size_t(f1)];
                pos += (a0.pos + (a1.pos - a0.pos) * k) * float(a.weight);
                ang += (a0.angles + (a1.angles - a0.angles) * k) * float(a.weight);
                scl += (a0.scale + (a1.scale - a0.scale) * k) * float(a.weight);
                wsum += a.weight;
            }
            if (wsum > 1e-6) local = trsMatrix(pos / float(wsum), ang / float(wsum), scl / float(wsum));
        }
        const int p = m.bones[b].parent;
        world[b] = (p >= 0 && p < b) ? world[p] * local : local;
    }
    std::vector<QMatrix4x4> skin(nb);
    for (int b = 0; b < nb; ++b) skin[b] = world[b] * m.inverseBind[b];

    out.resize(m.vertices.size());
    for (size_t i = 0; i < m.vertices.size(); ++i) {
        const Vertex &v = m.vertices[i];
        QVector3D acc;
        for (int k = 0; k < 4; ++k) {
            if (v.weights[k] <= 0) continue;
            const int bi = v.bones[k] < nb ? v.bones[k] : 0;
            acc += skin[bi].map(v.pos) * v.weights[k];
        }
        out[i] = acc;
    }
}

QSGNode *WePuppetItem::updatePaintNode(QSGNode *old, UpdatePaintNodeData *) {
    auto *node = static_cast<QSGGeometryNode *>(old);
    if (!m_model || !m_model->error.isEmpty() || m_image.isNull() || !window() || width() <= 0) {
        delete node;
        return nullptr;
    }
    if (!node) {
        node = new QSGGeometryNode;
        auto *g = new QSGGeometry(QSGGeometry::defaultAttributes_TexturedPoint2D(),
                                  int(m_model->vertices.size()), int(m_model->indices.size()),
                                  QSGGeometry::UnsignedShortType);
        g->setDrawingMode(QSGGeometry::DrawTriangles);
        g->setVertexDataPattern(QSGGeometry::DynamicPattern);
        memcpy(g->indexData(), m_model->indices.data(), m_model->indices.size() * sizeof(quint16));
        node->setGeometry(g);
        node->setFlag(QSGNode::OwnsGeometry);
        auto *mat = new QSGTextureMaterial;
        node->setMaterial(mat);
        node->setFlag(QSGNode::OwnsMaterial);
        m_textureDirty = true;
    }
    auto *mat = static_cast<QSGTextureMaterial *>(node->material());
    if (m_textureDirty) {
        delete mat->texture();
        QSGTexture *tex = window()->createTextureFromImage(m_image);
        tex->setFiltering(QSGTexture::Linear);
        const auto wrap = m_clampUvs ? QSGTexture::ClampToEdge : QSGTexture::Repeat;
        tex->setHorizontalWrapMode(wrap);
        tex->setVerticalWrapMode(wrap);
        mat->setTexture(tex);
        mat->setFlag(QSGMaterial::Blending, true);
        m_textureDirty = false;
        node->markDirty(QSGNode::DirtyMaterial);
    }

    std::vector<QVector3D> pos;
    computeSkin(m_animTime, pos);

    // ağ uzayı (merkez orijin, y yukarı, piksel) -> item pikseli
    const double mw = m_meshSize.width() > 0 ? m_meshSize.width() : m_image.width();
    const double mh = m_meshSize.height() > 0 ? m_meshSize.height() : m_image.height();
    const float sx = float(width() / mw), sy = float(height() / mh);
    auto *v = node->geometry()->vertexDataAsTexturedPoint2D();
    for (size_t i = 0; i < pos.size(); ++i) {
        v[i].x = float(width() * 0.5) + pos[i].x() * sx;
        v[i].y = float(height() * 0.5) - pos[i].y() * sy;
        v[i].tx = m_model->vertices[i].uv.x();
        v[i].ty = m_model->vertices[i].uv.y();
    }
    node->markDirty(QSGNode::DirtyGeometry);
    return node;
}
