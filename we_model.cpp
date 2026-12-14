// we_model.cpp — bkz. we_model.h
#include "we_model.h"

#include <QFile>
#include <QHash>
#include <QUrl>
#include <cstring>
#include <iostream>

using namespace WeModelData;

namespace {

struct Reader {
    const QByteArray &d;
    qint64 p = 0;
    bool good = true;
    explicit Reader(const QByteArray &data) : d(data) {}
    template <typename T> T get() {
        T v{};
        if (p + qint64(sizeof(T)) > d.size()) { good = false; p = d.size(); return v; }
        memcpy(&v, d.constData() + p, sizeof(T));
        p += sizeof(T);
        return v;
    }
    QString cstr() {
        const int e = d.indexOf('\0', int(p));
        if (e < 0) { good = false; p = d.size(); return QString(); }
        const QString s = QString::fromUtf8(d.constData() + p, int(e - p));
        p = e + 1;
        return s;
    }
};

int strideFor(quint32 flags) {
    int s = 12;
    if (flags & 2) s += 12;
    if (flags & 4) s += 16;
    if (flags & 8) s += 8;
    if (flags & 32) s += 16;
    if (flags & 0x800000) s += 32;
    return s;
}

} // namespace

std::shared_ptr<Model> WeModelData::load(const QString &path) {
    static QHash<QString, std::shared_ptr<Model>> cache;
    if (auto it = cache.constFind(path); it != cache.constEnd()) return it.value();
    auto model = std::make_shared<Model>();
    cache.insert(path, model);

    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) { model->error = "açılamadı: " + path; return model; }
    const QByteArray data = f.readAll();
    if (!data.startsWith("MDLV")) { model->error = "MDLV imzası yok"; return model; }
    model->version = data.mid(4, 4).toInt();
    Reader r(data);
    r.p = 9;
    const quint32 fileFlags = r.get<quint32>();
    const quint32 matCount = qMax<quint32>(1, r.get<quint32>());
    const quint32 subCount = r.get<quint32>();
    if (!r.good || subCount == 0 || subCount > 4096 || matCount > 16) { model->error = "başlık geçersiz"; return model; }

    for (quint32 s = 0; s < subCount; ++s) {
        if (s > 0) {
            const int q = data.indexOf("materials/", int(r.p));
            if (q < 0 || q - r.p > 512) { model->error = QString("alt ağ %1 bulunamadı").arg(s); break; }
            r.p = q;
        }
        Submesh sm;
        for (quint32 m = 0; m < matCount; ++m) {
            const QString mat = r.cstr();
            if (m == 0) sm.material = mat;
            sm.materials << mat;
        }
        quint32 flags = fileFlags;
        if (model->version >= 17) {
            r.get<quint32>();
            float b[6];
            for (float &x : b) x = r.get<float>();
            sm.boundsMin = QVector3D(b[0], b[1], b[2]);
            sm.boundsMax = QVector3D(b[3], b[4], b[5]);
            flags = r.get<quint32>();
        } else {
            r.get<quint32>();
        }
        sm.flags = flags;
        const quint32 vBytes = r.get<quint32>();
        const int stride = strideFor(flags);
        if (!r.good || vBytes == 0 || vBytes % stride != 0 || r.p + vBytes > data.size()) {
            model->error = QString("alt ağ %1: vertex bloğu beklenmedik (%2 bayt, bayrak %3)").arg(s).arg(vBytes).arg(flags);
            break;
        }
        const int nv = int(vBytes / stride);
        sm.vertices.resize(nv);
        QVector3D mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
        for (int i = 0; i < nv; ++i) {
            const qint64 start = r.p;
            Vertex &v = sm.vertices[i];
            // NOT: okumalar ayrı ifadelerde olmalı; QVector3D(r.get(), r.get(), r.get()) argüman
            // değerlendirme sırası tanımsız olduğundan (GCC sağdan sola) bileşenleri ters çeviriyordu.
            auto rd = [&](float *dst, int n) { for (int k = 0; k < n; ++k) dst[k] = r.get<float>(); };
            float f[4];
            rd(f, 3); v.pos = QVector3D(f[0], f[1], f[2]);
            if (flags & 2) { rd(f, 3); v.normal = QVector3D(f[0], f[1], f[2]); }
            else v.normal = QVector3D(0, 0, 1);
            if (flags & 4) { rd(f, 4); v.tangent = QVector4D(f[0], f[1], f[2], f[3]); }
            else v.tangent = QVector4D(1, 0, 0, 1);
            if (flags & 32) {
                rd(f, 4);
                v.uv = QVector2D(f[0], f[1]);
                v.uv2 = QVector2D(f[2], f[3]);
            } else if (flags & 8) {
                rd(f, 2);
                v.uv = QVector2D(f[0], f[1]);
                v.uv2 = v.uv;
            }
            r.p = start + stride;   // kemik verisi vb. atlanır (statik poz)
            mn = QVector3D(qMin(mn.x(), v.pos.x()), qMin(mn.y(), v.pos.y()), qMin(mn.z(), v.pos.z()));
            mx = QVector3D(qMax(mx.x(), v.pos.x()), qMax(mx.y(), v.pos.y()), qMax(mx.z(), v.pos.z()));
        }
        if (model->version < 17) { sm.boundsMin = mn; sm.boundsMax = mx; }
        const quint32 iBytes = r.get<quint32>();
        if (!r.good || iBytes % 6 != 0 || r.p + iBytes > data.size()) {
            model->error = QString("alt ağ %1: indeks bloğu çözülemedi").arg(s);
            break;
        }
        sm.indices.resize(iBytes / 2);
        for (quint16 &ix : sm.indices) {
            ix = r.get<quint16>();
            if (ix >= nv) { model->error = QString("alt ağ %1: indeks aralık dışı").arg(s); break; }
        }
        if (!model->error.isEmpty()) break;
        model->submeshes.push_back(std::move(sm));
    }
    if (!model->error.isEmpty())
        std::cerr << "[MODEL] " << path.toStdString() << ": " << model->error.toStdString() << std::endl;
    return model;
}

// ------------------------------------------------------------------ Qt Quick 3D geometrisi

WeModelGeometry::WeModelGeometry(QQuick3DObject *parent) : QQuick3DGeometry(parent) {}

void WeModelGeometry::setSource(const QString &s) {
    if (s == m_source) return;
    m_source = s;
    rebuild();
    emit sourceChanged();
}

void WeModelGeometry::setSubmesh(int i) {
    if (i == m_submesh) return;
    m_submesh = i;
    rebuild();
    emit submeshChanged();
}

void WeModelGeometry::rebuild() {
    clear();
    QString path = m_source;
    if (path.startsWith("file:")) path = QUrl(path).toLocalFile();
    if (path.isEmpty()) { update(); return; }
    const auto model = load(path);
    if (m_submesh < 0 || m_submesh >= int(model->submeshes.size())) { update(); return; }
    const Submesh &sm = model->submeshes[size_t(m_submesh)];

    // konum3 normal3 tangent3 binormal3 uv2 uv2 = 16 float
    constexpr int floats = 16;
    QByteArray vb;
    vb.resize(qsizetype(sm.vertices.size() * floats * sizeof(float)));
    float *o = reinterpret_cast<float *>(vb.data());
    for (const Vertex &v : sm.vertices) {
        const QVector3D t = v.tangent.toVector3D();
        const QVector3D b = QVector3D::crossProduct(v.normal, t) * (v.tangent.w() < 0 ? -1.f : 1.f);
        const float vals[floats] = {v.pos.x(), v.pos.y(), v.pos.z(), v.normal.x(), v.normal.y(), v.normal.z(),
                                    t.x(), t.y(), t.z(), b.x(), b.y(), b.z(), v.uv.x(), v.uv.y(), v.uv2.x(), v.uv2.y()};
        memcpy(o, vals, sizeof(vals));
        o += floats;
    }
    QByteArray ib(reinterpret_cast<const char *>(sm.indices.data()), qsizetype(sm.indices.size() * sizeof(quint16)));

    setVertexData(vb);
    setIndexData(ib);
    setStride(floats * sizeof(float));
    setPrimitiveType(QQuick3DGeometry::PrimitiveType::Triangles);
    setBounds(sm.boundsMin, sm.boundsMax);
    addAttribute(QQuick3DGeometry::Attribute::PositionSemantic, 0, QQuick3DGeometry::Attribute::F32Type);
    addAttribute(QQuick3DGeometry::Attribute::NormalSemantic, 12, QQuick3DGeometry::Attribute::F32Type);
    addAttribute(QQuick3DGeometry::Attribute::TangentSemantic, 24, QQuick3DGeometry::Attribute::F32Type);
    addAttribute(QQuick3DGeometry::Attribute::BinormalSemantic, 36, QQuick3DGeometry::Attribute::F32Type);
    addAttribute(QQuick3DGeometry::Attribute::TexCoord0Semantic, 48, QQuick3DGeometry::Attribute::F32Type);
    addAttribute(QQuick3DGeometry::Attribute::TexCoord1Semantic, 56, QQuick3DGeometry::Attribute::F32Type);
    addAttribute(QQuick3DGeometry::Attribute::IndexSemantic, 0, QQuick3DGeometry::Attribute::U16Type);
    update();
}
