// we_particles.cpp — bkz. we_particles.h
#include "we_particles.h"
#include "we_performance.h"
#include <QStandardPaths>
#include <QProcess>
#include <QDir>
#include <QRegularExpression>
#include <QDebug>
#include "helpers.h"
#include "we_keyframes.h"
#include "we_frameclock.h"
#include "we_audio.h"

#include <QQuickWindow>
#include <QSGNode>
#include <QSGGeometryNode>
#include <QSGGeometry>
#include <QSGMaterial>
#include <QSGMaterialShader>
#include <QSGTexture>
#include <QSGTextureProvider>
#include <QSGDynamicTexture>
#include <QJsonDocument>
#include <QFile>
#include <QFileInfo>
#include <rhi/qshader.h>
#include <rhi/qshaderdescription.h>
#include <QColor>
#include <QHash>
#include <cmath>
#include <algorithm>
#include <QThreadPool>
#include <QSemaphore>
#include <thread>

using namespace WeParticle;

// ============================================================ JSON yardımcıları

namespace {

QJsonValue val(const QJsonObject &o, const char *key) {
    QJsonValue v = o.value(QLatin1String(key));
    // kullanıcı özelliğine bağlı değerler: {"user": "...", "value": X}
    if (v.isObject() && v.toObject().contains("value")) v = v.toObject().value("value");
    return v;
}

double num(const QJsonObject &o, const char *key, double def) {
    const QJsonValue v = val(o, key);
    if (v.isDouble()) return v.toDouble();
    if (v.isBool()) return v.toBool() ? 1 : 0;
    if (v.isString()) { bool ok; const double d = v.toString().toDouble(&ok); if (ok) return d; }
    return def;
}

// "a b c" / "a b" / sayı. Tek sayı verilirse: scalarAxis < 0 ise üç bileşene de, yoksa o eksene.
QVector3D vec3(const QJsonObject &o, const char *key, const QVector3D &def, int scalarAxis = -1) {
    const QJsonValue v = val(o, key);
    if (v.isString()) {
        const QStringList p = v.toString().split(' ', Qt::SkipEmptyParts);
        QVector3D r = def;
        for (int i = 0; i < 3 && i < p.size(); ++i) r[i] = p[i].toFloat();
        if (p.size() == 1 && scalarAxis >= 0) { r = QVector3D(); r[scalarAxis] = p[0].toFloat(); }
        return r;
    }
    if (v.isDouble()) {
        const float d = float(v.toDouble());
        if (scalarAxis < 0) return QVector3D(d, d, d);
        QVector3D r; r[scalarAxis] = d; return r;
    }
    return def;
}

// "audioprocessing*". bounds bir metin: "alt üst" (atof ile, boşluktan sonrası üst).
AudioResponse parseAudio(const QJsonObject &o) {
    AudioResponse a;
    a.mode = int(num(o, "audioprocessingmode", 0));
    a.exponent = num(o, "audioprocessingexponent", 2);
    const QJsonValue b = val(o, "audioprocessingbounds");
    if (b.isString()) {
        const QString t = b.toString().trimmed();
        const int sp = t.indexOf(' ');
        auto atof = [](const QString &x) { bool ok; const double d = x.trimmed().section(' ', 0, 0).toDouble(&ok); return ok ? d : 0.0; };
        a.lo = atof(t);
        a.hi = sp < 0 ? 0.0 : atof(t.mid(sp + 1));
    }
    int st = qBound(0, int(num(o, "audioprocessingfrequencystart", 0)), 15);
    int en = qBound(0, int(num(o, "audioprocessingfrequencyend", 1)), 15);
    if (en < st) std::swap(st, en);
    a.start = st; a.end = en;
    return a;
}

QString findFile(const QStringList &roots, const QString &rel) {
    if (rel.isEmpty()) return QString();
    if (QFileInfo(rel).isAbsolute() && QFile::exists(rel)) return rel;
    for (const QString &r : roots) {
        const QString p = r + "/" + rel;
        if (QFile::exists(p)) return p;
    }
    return QString();
}

QJsonObject readJsonObject(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

inline double lerp(double a, double b, double t) { return a + (b - a) * t; }
inline QVector3D lerp3(const QVector3D &a, const QVector3D &b, double t) { return a + (b - a) * float(t); }
inline double clamp01(double x) { return x < 0 ? 0 : (x > 1 ? 1 : x); }

// WE'nin RGB↔HSV dönüşümü: hue 0..1, doygunluk = (max−min)/max, değer = max.
QVector3D rgbToHsv(const QVector3D &c) {
    const float mx = std::max({c.x(), c.y(), c.z()}), mn = std::min({c.x(), c.y(), c.z()});
    const float d = mx - mn;
    if (d < 1e-6f || mx <= 0) return QVector3D(0, 0, mx);
    float h;
    if (c.x() >= mx) h = (c.y() - c.z()) / d;
    else if (c.y() >= mx) h = 2 + (c.z() - c.x()) / d;
    else h = 4 + (c.x() - c.y()) / d;
    h /= 6;
    if (h < 0) h += 1;
    return QVector3D(h, d / mx, mx);
}
QVector3D hsvToRgb(const QVector3D &hsv) {
    const double h6 = std::fmod(double(hsv.x()) * 6.0, 6.0), s = hsv.y(), v = hsv.z();
    const int i = int(std::floor(h6));
    const double f = h6 - i, p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
    switch (((i % 6) + 6) % 6) {
    case 0: return QVector3D(float(v), float(t), float(p));
    case 1: return QVector3D(float(q), float(v), float(p));
    case 2: return QVector3D(float(p), float(v), float(t));
    case 3: return QVector3D(float(p), float(q), float(v));
    case 4: return QVector3D(float(t), float(p), float(v));
    default: return QVector3D(float(v), float(p), float(q));
    }
}
// Override rengiyle HSV kaydırma: renk 0..1
QVector3D shiftColor(const QVector3D &c, const QVector3D &ovr, const QVector3D &ref) {
    const QVector3D a = rgbToHsv(c), o = rgbToHsv(ovr), r = rgbToHsv(ref);
    double h = a.x() + (o.x() - r.x());
    h -= std::floor(h);
    return hsvToRgb(QVector3D(float(h), float(clamp01(a.y() + o.y() - r.y())), float(clamp01(a.z() + o.z() - r.z()))));
}

// Sprite sheet karesi. WE yalnızca "randomframe" modunu tanır;
// diğer her durumda shader'a frac(yaş/ömür · sequencemultiplier) gider (genericparticle.vert:
// ComputeSpriteFrame(frac(in_ParticleLifeTime))): sheet partikülün ÖMRÜ boyunca oynar, dokunun kendi
// "duration" süresi kullanılmaz. Eskiden 1 sn'lik sheet süresiyle döngü yapılıyordu; 3-5 sn yaşayan
// sis partikülleri (fog3, 64 kare) 3-5 kat hızlı çalkalanıp "rüzgâr" gibi görünüyordu.
inline double sheetPhase(const WeParticle::Particle &p, const WeParticle::SystemDef &d) {
    const double t = (p.life > 0 ? p.age / p.life : 0) * d.sequenceMultiplier;
    return t - std::floor(t);
}

// WE'nin gürültüsü: Gustavson'ın standart simplex
// gürültüsü, Ken Perlin permütasyonu, gradyan = perm % 12 (12 küp kenarı), katkı (0.6 − r²)⁴, ×32.
// 1B: grad 1 + (h & 7), h & 8 işaret, (1 − x²)⁴, ×0.395.
const unsigned char kPerm[256] = {
    151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,
    140,36,103,30,69,142,8,99,37,240,21,10,23,190,6,148,
    247,120,234,75,0,26,197,62,94,252,219,203,117,35,11,32,
    57,177,33,88,237,149,56,87,174,20,125,136,171,168,68,175,
    74,165,71,134,139,48,27,166,77,146,158,231,83,111,229,122,
    60,211,133,230,220,105,92,41,55,46,245,40,244,102,143,54,
    65,25,63,161,1,216,80,73,209,76,132,187,208,89,18,169,
    200,196,135,130,116,188,159,86,164,100,109,198,173,186,3,64,
    52,217,226,250,124,123,5,202,38,147,118,126,255,82,85,212,
    207,206,59,227,47,16,58,17,182,189,28,42,223,183,170,213,
    119,248,152,2,44,154,163,70,221,153,101,155,167,43,172,9,
    129,22,39,253,19,98,108,110,79,113,224,232,178,185,112,104,
    218,246,97,228,251,34,242,193,238,210,144,12,191,179,162,241,
    81,51,145,235,249,14,239,107,49,192,214,31,181,199,106,157,
    184,84,204,176,115,121,50,45,127,4,150,254,138,236,205,93,
    222,114,67,29,24,72,243,141,128,195,78,66,215,61,156,180};
inline int perm(int i) { return kPerm[i & 255]; }
double simplex3(double xin, double yin, double zin) {
    static const float gx[12] = {1, -1, 1, -1, 1, -1, 1, -1, 0, 0, 0, 0};
    static const float gy[12] = {1, 1, -1, -1, 0, 0, 0, 0, 1, -1, 1, -1};
    static const float gz[12] = {0, 0, 0, 0, 1, 1, -1, -1, 1, 1, -1, -1};
    const float F3 = 1.f / 3.f, G3 = 1.f / 6.f;
    const float x = float(xin), y = float(yin), z = float(zin);
    const float s = (x + y + z) * F3;
    const int i = int(std::floor(x + s)), j = int(std::floor(y + s)), k = int(std::floor(z + s));
    const float t = float(i + j + k) * G3;
    const float x0 = x - (float(i) - t), y0 = y - (float(j) - t), z0 = z - (float(k) - t);
    int i1, j1, k1, i2, j2, k2;
    if (x0 >= y0) {
        if (y0 >= z0) { i1 = 1; j1 = 0; k1 = 0; i2 = 1; j2 = 1; k2 = 0; }
        else if (x0 >= z0) { i1 = 1; j1 = 0; k1 = 0; i2 = 1; j2 = 0; k2 = 1; }
        else { i1 = 0; j1 = 0; k1 = 1; i2 = 1; j2 = 0; k2 = 1; }
    } else {
        if (y0 < z0) { i1 = 0; j1 = 0; k1 = 1; i2 = 0; j2 = 1; k2 = 1; }
        else if (x0 < z0) { i1 = 0; j1 = 1; k1 = 0; i2 = 0; j2 = 1; k2 = 1; }
        else { i1 = 0; j1 = 1; k1 = 0; i2 = 1; j2 = 1; k2 = 0; }
    }
    const float cx[4] = {x0, x0 - i1 + G3, x0 - i2 + 2 * G3, x0 - 1 + 3 * G3};
    const float cy[4] = {y0, y0 - j1 + G3, y0 - j2 + 2 * G3, y0 - 1 + 3 * G3};
    const float cz[4] = {z0, z0 - k1 + G3, z0 - k2 + 2 * G3, z0 - 1 + 3 * G3};
    const int oi[4] = {0, i1, i2, 1}, oj[4] = {0, j1, j2, 1}, ok[4] = {0, k1, k2, 1};
    float n = 0;
    for (int c = 0; c < 4; ++c) {
        float tt = 0.6f - cx[c] * cx[c] - cy[c] * cy[c] - cz[c] * cz[c];
        if (tt < 0) continue;
        const int g = perm(i + oi[c] + perm(j + oj[c] + perm(k + ok[c]))) % 12;
        tt *= tt;
        n += tt * tt * (gx[g] * cx[c] + gy[g] * cy[c] + gz[g] * cz[c]);
    }
    return 32.0 * n;
}
double simplex1(double xin) {
    const float x = float(xin);
    const int i0 = int(std::floor(x));
    const float x0 = x - float(i0), x1 = x0 - 1.f;
    auto grad = [](int h, float v) { float g = 1.f + float(h & 7); if (h & 8) g = -g; return g * v; };
    float t0 = 1.f - x0 * x0; t0 *= t0;
    float t1 = 1.f - x1 * x1; t1 *= t1;
    return 0.395 * (t0 * t0 * grad(perm(i0), x0) + t1 * t1 * grad(perm(i0 + 1), x1));
}


} // namespace

// ============================================================ doku yükleme (+ sprite sheet)

bool WeParticlesItem::loadParticleTexture(const QString &texPath, MaterialDef &out) {
    // Aynı doku birçok sistemde kullanılıyor: çözülmüş halini önbellekle (GUI iş parçacığı).
    struct Cached { QImage image, raw; std::vector<SpriteFrame> frames; double duration; int texFlags = 0; };
    static QHash<QString, Cached> cache;
    auto it = cache.constFind(texPath);
    if (it == cache.constEnd()) {
        Cached c; c.duration = 0;
        const TexDecoder::Result r = TexDecoder::decode(texPath);
        if (!r.success || r.image.isNull()) {
            cache.insert(texPath, c);
            return false;
        }
        QImage img = r.image.convertToFormat(QImage::Format_RGBA8888);
        c.raw = img;
        c.texFlags = r.flags;
        // WE ConvertTexture0Format: R8 -> (1,1,1,r), RG88 -> (r,r,r,g). TexDecoder bunları
        // opak gri olarak açıyor; partikül dokuları için WE anlamına çevir.
        if (r.format == 9 || r.format == 8) {
            for (int y = 0; y < img.height(); ++y) {
                uchar *s = img.scanLine(y);
                for (int x = 0; x < img.width(); ++x, s += 4) {
                    if (r.format == 9) { s[3] = s[0]; s[0] = s[1] = s[2] = 255; }
                    else { s[3] = s[1]; s[1] = s[2] = s[0]; }
                }
            }
        }
        c.image = img;

        // TEXS: sprite sheet kareleri. TEXS0001: tamsayı, TEXS0002/3: float koordinatlar;
        // kare başına: imageId(int) frameTime(float) x y w (wy) (hx) h. TEXS0003'te
        // kare sayısından sonra gif genişlik/yükseklik (2 int) gelir.
        QFile f(texPath);
        if (f.open(QIODevice::ReadOnly)) {
            const QByteArray d = f.readAll();
            const int pos = d.lastIndexOf("TEXS000");
            if (pos >= 0 && pos + 13 <= d.size()) {
                const int version = d.mid(pos + 4, 4).toInt();
                qint64 p = pos + 9;
                auto rdI = [&](qint32 &v) { if (p + 4 > d.size()) return false; memcpy(&v, d.constData() + p, 4); p += 4; return true; };
                auto rdF = [&](float &v) { if (p + 4 > d.size()) return false; memcpy(&v, d.constData() + p, 4); p += 4; return true; };
                qint32 count = 0;
                if (rdI(count) && count > 0 && count < 4096) {
                    if (version >= 3) { qint32 gw, gh; rdI(gw); rdI(gh); }
                    const float iw = float(img.width()), ih = float(img.height());
                    for (int i = 0; i < count; ++i) {
                        qint32 imageId; float ft, x, y, w, wy, hx, h;
                        if (version <= 1) {
                            qint32 xi, yi, wi, a, b, hi;
                            if (!rdI(imageId) || !rdF(ft) || !rdI(xi) || !rdI(yi) || !rdI(wi) || !rdI(a) || !rdI(b) || !rdI(hi)) break;
                            x = xi; y = yi; w = wi; h = hi;
                        } else if (!rdI(imageId) || !rdF(ft) || !rdF(x) || !rdF(y) || !rdF(w) || !rdF(wy) || !rdF(hx) || !rdF(h)) break;
                        Q_UNUSED(imageId);
                        if (w <= 0 || h <= 0) continue;
                        c.frames.push_back({x / iw, y / ih, (x + w) / iw, (y + h) / ih, ft});
                        c.duration += ft;
                    }
                }
            }
        }
        it = cache.insert(texPath, c);
    }
    if (it->image.isNull()) return false;
    out.texturePath = texPath;
    out.image = it->image;
    out.rawImage = it->raw;
    out.frames = it->frames;
    out.sheetDuration = it->duration;
    out.texFlags = it->texFlags;
    if (!out.frames.empty()) {
        const SpriteFrame &f0 = out.frames.front();
        const double fw = (f0.u1 - f0.u0) * out.image.width(), fh = (f0.v1 - f0.v0) * out.image.height();
        out.textureRatio = fw > 0 ? fh / fw : 1.0;
    } else {
        out.textureRatio = double(out.image.height()) / qMax(1, out.image.width());
    }
    return true;
}

// ============================================================ özel partikül shader'ları
//
// Materyal "genericparticle" dışında bir shader kullanıyorsa (paketin kendi shaders/<ad>.vert/.frag
// dosyaları), efektlerde kullanılan ShaderTranspiler ile GLSL 440'a çevrilip qsb ile derlenir.
// WE'nin partikül vertex arayüzü korunur: köşe konumunu shader kendisi hesaplar
// (a_Position = merkez, a_TexCoordVec4 = köşe uv + dönüş.z + boyut, a_TexCoordC2 = dönüş.xy,
//  a_Color, a_TexCoordVec4C1 = hız + ömür). Uniform'lar derlenen shader'ın yansıma bilgisinden
// isimle doldurulur. Sadece sprite/spritetrail renderer'ları; rope'lar yerleşik yoldan çizilir.

namespace WeParticle {
struct CustomShader {
    struct Member { int offset = 0; int size = 0; QShaderDescription::VariableType type = QShaderDescription::Unknown; };
    QString name;
    QShader vs, fs;
    QHash<QString, Member> members;
    int blockSize = 0;
    QStringList samplers;                       // bağlama sırası: binding = index + 1
    QHash<QString, QVector<float>> constants;   // materyal/varsayılan değerleri
    QSGMaterialType type;                       // her shader kendi pipeline'ı
};
} // namespace WeParticle

namespace {

QVector<float> parseFloats(const QVariant &v) {
    QVector<float> r;
    if (v.typeId() == QMetaType::QString) {
        for (const QString &t : v.toString().split(' ', Qt::SkipEmptyParts)) r << t.toFloat();
    } else if (v.canConvert<double>()) {
        r << float(v.toDouble());
    }
    return r;
}

QVector<float> jsonFloats(const QJsonValue &vIn) {
    QJsonValue v = vIn;
    if (v.isObject() && v.toObject().contains("value")) v = v.toObject().value("value");
    if (v.isBool()) return {v.toBool() ? 1.f : 0.f};
    return parseFloats(v.toVariant());
}

QImage whiteImage() {
    QImage img(4, 4, QImage::Format_RGBA8888);
    img.fill(Qt::white);
    return img;
}

std::shared_ptr<CustomShader> buildCustomShader(const QStringList &roots, const QString &shaderName,
                                                const QJsonObject &pass, const QMap<QString, int> &extraCombos,
                                                const QJsonObject &userProps, QString *err) {
    const QString vPath = findFile(roots, "shaders/" + shaderName + ".vert");
    const QString fPath = findFile(roots, "shaders/" + shaderName + ".frag");
    if (vPath.isEmpty() || fPath.isEmpty()) { *err = "shader dosyası yok: " + shaderName; return nullptr; }
    QFile vf(vPath), ff(fPath);
    if (!vf.open(QIODevice::ReadOnly) || !ff.open(QIODevice::ReadOnly)) { *err = "shader okunamadı"; return nullptr; }
    QString vert = QString::fromUtf8(vf.readAll()), frag = QString::fromUtf8(ff.readAll());

    // GLSL ES precision niteleyicileri ("uniform lowp vec3 ...") çeviricinin uniform taramasını bozuyor
    static const QRegularExpression precRe(R"(\b(lowp|mediump|highp)\s+)");
    vert.remove(precRe);
    frag.remove(precRe);

    // Vertex girdileri: bildirimleri kaldır, isimleri we_in_* yap (çevirici a_Position'ı efekt
    // anlamında yeniden yazıyor); çeviriden sonra sabit konumlarla geri eklenir.
    static const QHash<QString, QPair<int, QString>> knownInputs = {
        {"a_Position", {0, "vec3"}}, {"a_TexCoordVec4", {1, "vec4"}}, {"a_TexCoordC2", {2, "vec2"}},
        {"a_Color", {3, "vec4"}}, {"a_TexCoordVec4C1", {4, "vec4"}},
    };
    static const QRegularExpression attrRe(R"(attribute\s+(?:float|vec2|vec3|vec4)\s+(\w+)\s*;)");
    QStringList attrs;
    for (auto it = attrRe.globalMatch(vert); it.hasNext();) {
        const QString n = it.next().captured(1);
        if (!attrs.contains(n)) attrs << n;
    }
    vert.remove(attrRe);
    for (const QString &n : attrs) vert.replace(QRegularExpression("\\b" + n + "\\b"), "we_in_" + n);

    QMap<QString, int> combos = extraCombos;
    const QJsonObject mc = pass.value("combos").toObject();
    for (auto it = mc.begin(); it != mc.end(); ++it) combos[it.key()] = it.value().toInt();

    QStringList includeDirs;
    for (const QString &r : roots) includeDirs << r + "/shaders";
    auto tr = ShaderTranspiler::transpile(vert, frag, combos, includeDirs);
    if (!tr.success) { *err = "çeviri: " + tr.error; return nullptr; }

    // Çeviri sonrası: efekt girdilerini ve WE_POS/WE_MVP tanımlarını partikül anlamıyla değiştir
    QString v = tr.vertGlsl, f = tr.fragGlsl;
    static const QRegularExpression qtInputsRe(R"(layout\(location = [01]\) in (vec4 qt_Vertex|vec2 qt_MultiTexCoord0);\n)");
    static const QRegularExpression wePosRe(R"(#define WE_POS [^\n]*\n)");
    static const QRegularExpression weMvpRe(R"(#define WE_MVP [^\n]*\n)");
    v.remove(qtInputsRe);
    v.remove(wePosRe);
    QString inputs = "#define WE_MVP (qt_Matrix * we_LocalToItem)\n";
    for (const QString &n : attrs) {
        if (!v.contains(QRegularExpression("\\bwe_in_" + n + "\\b"))) continue;   // devre dışı #if bloğunda kalmış
        if (!knownInputs.contains(n)) { *err = "bilinmeyen vertex girdisi: " + n; return nullptr; }
        inputs += QString("layout(location = %1) in %2 we_in_%3;\n").arg(knownInputs[n].first).arg(knownInputs[n].second, n);
    }
    if (weMvpRe.match(v).hasMatch()) v.replace(weMvpRe, inputs);
    else { *err = "WE_MVP tanımı bulunamadı"; return nullptr; }
    const QString blockExtra = "    vec2 we_ItemSize;\n    mat4 we_LocalToItem;\n    float we_Additive;\n";
    v.replace("    vec2 we_ItemSize;\n", blockExtra);
    f.replace("    vec2 we_ItemSize;\n", blockExtra);
    // Karıştırma: Qt Quick premultiplied (One, OneMinusSrcAlpha) karıştırır. WE translucent =
    // (SrcAlpha, 1-SrcAlpha), additive = (SrcAlpha, One). Çıkışı premultiplied yap; additive'de
    // alfa 0 yazmak hedefi silmeden eklenmesini sağlar.
    static const QRegularExpression mainRe(R"(\bvoid\s+main\s*\(\s*\))");
    f.replace(mainRe, "void we_user_main()");
    f += "\nvoid main() {\n    we_user_main();\n    float we_a = clamp(fragColor.a, 0.0, 1.0) * qt_Opacity;\n"
         "    fragColor = vec4(fragColor.rgb * we_a, we_Additive > 0.5 ? 0.0 : we_a);\n}\n";

    QString qe;
    const QString vq = ShaderTranspiler::compileWithQsb(v, "pvert", &qe);
    if (vq.isEmpty()) { *err = "VERT " + qe.left(600); return nullptr; }
    const QString fq = ShaderTranspiler::compileWithQsb(f, "pfrag", &qe);
    if (fq.isEmpty()) { *err = "FRAG " + qe.left(600); return nullptr; }
    auto loadQsb = [](const QString &path) { QFile q(path); q.open(QIODevice::ReadOnly); return QShader::fromSerialized(q.readAll()); };

    auto cs = std::make_shared<CustomShader>();
    cs->name = shaderName;
    cs->vs = loadQsb(vq);
    cs->fs = loadQsb(fq);
    if (!cs->vs.isValid() || !cs->fs.isValid()) { *err = "qsb yüklenemedi"; return nullptr; }
    for (const QShader *sh : {&cs->vs, &cs->fs}) {
        for (const QShaderDescription::UniformBlock &b : sh->description().uniformBlocks()) {
            if (b.binding != 0) continue;
            cs->blockSize = qMax(cs->blockSize, b.size);
            for (const QShaderDescription::BlockVariable &m : b.members)
                cs->members.insert(QString::fromUtf8(m.name), {m.offset, m.size, m.type});
        }
    }
    cs->samplers = tr.samplerNames;

    // Sabit değerler: shader varsayılanları < materyal constantshadervalues < usershadervalues
    for (auto it = tr.uniformDefaultByName.constBegin(); it != tr.uniformDefaultByName.constEnd(); ++it)
        cs->constants.insert(it.key(), parseFloats(it.value()));
    auto uniformFor = [&](const QString &key) {
        return tr.uniformNameByMaterialKey.value(key, key.startsWith("g_") ? key : QString());
    };
    const QJsonObject csv = pass.value("constantshadervalues").toObject();
    for (auto it = csv.begin(); it != csv.end(); ++it) {
        const QString u = uniformFor(it.key());
        if (!u.isEmpty()) cs->constants.insert(u, jsonFloats(it.value()));
    }
    // usershadervalues: { "<kullanıcı özelliği>": "<materyal anahtarı>" }
    const QJsonObject usv = pass.value("usershadervalues").toObject();
    for (auto it = usv.begin(); it != usv.end(); ++it) {
        const QString u = uniformFor(it.value().toString());
        const QJsonValue prop = userProps.value(it.key());
        if (!u.isEmpty() && prop.isObject()) cs->constants.insert(u, jsonFloats(prop.toObject().value("value")));
    }
    return cs;
}

} // namespace

// ============================================================ preset ayrıştırma

static std::shared_ptr<SystemDef> loadSystemDef(const QStringList &roots, const QString &presetRel,
                                                const QJsonObject &userProps, bool ortho, int depth = 0) {
    const QString path = findFile(roots, presetRel);
    if (path.isEmpty() || depth > 6) {
        qWarning().noquote() << "[PARTICLES] preset bulunamadı:" << presetRel;
        return nullptr;
    }
    const QJsonObject j = readJsonObject(path);
    auto def = std::make_shared<SystemDef>();
    def->presetPath = path;
    def->ortho = ortho;
    const bool d2 = ortho;
    // Override renk kaydırmasının referansı: preset'in "colorn"u; yoksa ilk colorrandom'ın
    // min/max ortalaması /255 (varsayılan min "0 0 0", max "255 255 255"); o da yoksa beyaz.
    // Ör. gri duman (min 146, max 114) → referans ~0.51 gri; override "1 1 1" ile değer +0.49 kayar → beyaz pus.
    if (j.contains("colorn")) def->presetColor = vec3(j, "colorn", QVector3D(1, 1, 1));
    else {
        def->presetColor = QVector3D(1, 1, 1);
        for (const QJsonValue &v : j.value("initializer").toArray()) {
            const QJsonObject o = v.toObject();
            if (o.value("name").toString() != "colorrandom") continue;
            const QVector3D mn = vec3(o, "min", QVector3D(0, 0, 0)), mx = vec3(o, "max", QVector3D(255, 255, 255));
            def->presetColor = ((mx - mn) * 0.5f + mn) / 255.0f;
            break;
        }
    }
    def->maxCount = int(num(j, "maxcount", 1000));
    def->startTime = num(j, "starttime", 0);
    def->flags = int(num(j, "flags", 0));
    def->sequenceMultiplier = num(j, "sequencemultiplier", 1);
    const QString am = j.value("animationmode").toString();
    if (am == "randomframe") def->animMode = SystemDef::RandomFrame;
    else if (am == "once") def->animMode = SystemDef::Once;

    for (const QJsonValue &v : j.value("emitter").toArray()) {
        const QJsonObject e = v.toObject();
        EmitterDef ed;
        ed.kind = e.value("name").toString() == "boxrandom" ? EmitterDef::Box : EmitterDef::Sphere;
        ed.rate = num(e, "rate", 5);
        ed.origin = vec3(e, "origin", QVector3D());
        ed.directions = vec3(e, "directions", ed.kind == EmitterDef::Box && !d2 ? QVector3D(1, 1, 1) : QVector3D(1, 1, 0));
        ed.sign = vec3(e, "sign", QVector3D());
        ed.distMin = vec3(e, "distancemin", QVector3D());
        // WE varsayılanı: 2B'de küre 256, kutu "256 256 0"; 3B'de 1 / "1 1 1"
        ed.distMax = vec3(e, "distancemax", ed.kind == EmitterDef::Box ? (d2 ? QVector3D(256, 256, 0) : QVector3D(1, 1, 1))
                                                                         : (d2 ? QVector3D(256, 256, 256) : QVector3D(1, 1, 1)));
        ed.cone = num(e, "cone", 0);
        ed.speedMin = num(e, "speedmin", 0);
        ed.speedMax = num(e, "speedmax", 0);
        ed.instantaneous = int(num(e, "instantaneous", 0));
        ed.delay = num(e, "delay", 0);
        ed.duration = num(e, "duration", 0);
        ed.controlPoint = e.contains("controlpoint") ? int(num(e, "controlpoint", 0)) : -1;
        ed.audio = parseAudio(e);
        def->emitters.push_back(ed);
    }
    for (const QJsonValue &v : j.value("initializer").toArray()) {
        InitializerDef id{v.toObject().value("name").toString(), v.toObject(), {}};
        {
            using IK = InitializerDef;
            const QJsonObject &o = id.json;
            const QString &n = id.name;
            id.ex = num(o, "exponent", 1);
            auto sc = [&](double a0, double b0) { id.a = QVector3D(float(num(o, "min", a0)), 0, 0); id.b = QVector3D(float(num(o, "max", b0)), 0, 0); };
            if (n == "lifetimerandom") { id.kind = IK::Lifetime; sc(0, 1); }
            else if (n == "sizerandom") { id.kind = IK::Size; sc(d2 ? 5 : 0.001, d2 ? 50 : 1); }
            else if (n == "alpharandom") { id.kind = IK::Alpha; sc(0.05, 1); }
            else if (n == "colorrandom") {
                id.kind = IK::Color;
                id.a = vec3(o, "min", QVector3D(0, 0, 0)) / 255.0f; id.b = vec3(o, "max", QVector3D(255, 255, 255)) / 255.0f;
            } else if (n == "velocityrandom") {
                id.kind = IK::Velocity;
                id.a = vec3(o, "min", d2 ? QVector3D(-32, -32, 0) : QVector3D(-1, -1, -1));
                id.b = vec3(o, "max", d2 ? QVector3D(32, 32, 0) : QVector3D(1, 1, 1));
            } else if (n == "rotationrandom") {
                id.kind = IK::Rotation;
                id.a = vec3(o, "min", QVector3D(), 2); id.b = vec3(o, "max", QVector3D(0, 0, float(2 * M_PI)), 2);
            } else if (n == "angularvelocityrandom") {
                id.kind = IK::AngularVelocity;
                id.a = vec3(o, "min", QVector3D(0, 0, -5), 2); id.b = vec3(o, "max", QVector3D(0, 0, 5), 2);
            } else if (n == "turbulentvelocityrandom") {
                id.kind = IK::TurbulentVelocity;
                id.fwd = vec3(o, "forward", QVector3D(0, 1, 0));
                id.axis = vec3(o, "right", QVector3D(0, 0, 1));
                if (id.axis.lengthSquared() > 1e-12f) id.axis.normalize();
                id.t[0] = num(o, "scale", 1); id.t[1] = num(o, "timescale", 1); id.t[2] = num(o, "offset", 0);
                id.t[3] = num(o, "phasemin", 0); id.t[4] = num(o, "phasemax", 0.1);
                id.t[5] = num(o, "speedmin", d2 ? 100 : 0.5); id.t[6] = num(o, "speedmax", d2 ? 250 : 1);
            }
        }
        if (id.name == "turbulentvelocityrandom") id.audio = parseAudio(id.json);
        def->initializers.push_back(id);
    }
    for (const QJsonValue &v : j.value("operator").toArray()) {
        const QJsonObject o = v.toObject();
        OperatorDef od;
        od.name = o.value("name").toString();
        od.json = o;
        const QString &n = od.name;
        using K = OperatorDef;
        if (n == "movement") { od.kind = K::Movement; od.v0 = vec3(o, "gravity", QVector3D()); od.p[0] = num(o, "drag", 0); }
        else if (n == "angularmovement") { od.kind = K::AngularMovement; od.v0 = vec3(o, "force", QVector3D(), 2); od.p[0] = num(o, "drag", 0); }
        else if (n == "alphafade") { od.kind = K::AlphaFade; od.p[0] = num(o, "fadeintime", 0.5); od.p[1] = num(o, "fadeouttime", 0.5); }
        else if (n == "sizechange" || n == "alphachange") {
            od.kind = n == "sizechange" ? K::SizeChange : K::AlphaChange;
            od.p[0] = num(o, "starttime", 0); od.p[1] = num(o, "endtime", 1);
            od.p[2] = num(o, "startvalue", 1); od.p[3] = num(o, "endvalue", 0);
        } else if (n == "colorchange") {
            od.kind = K::ColorChange; od.p[0] = num(o, "starttime", 0); od.p[1] = num(o, "endtime", 1);
            od.v0 = vec3(o, "startvalue", QVector3D(1, 1, 1)); od.v1 = vec3(o, "endvalue", QVector3D(1, 1, 1));
        } else if (n == "oscillatealpha" || n == "oscillatesize") {
            // Varsayılanlar WE'nin kendi varsayılan doldurucusundan: frequencymin 1, frequencymax 10
            // (oscillateposition: 1 ve 5), scalemin alpha 0 / size 0.8, phasemax 2π (0x40c90fdb).
            od.kind = n == "oscillatealpha" ? K::OscillateAlpha : K::OscillateSize;
            od.p[0] = num(o, "frequencymin", 1); od.p[1] = num(o, "frequencymax", 10);
            od.p[2] = num(o, "phasemin", 0); od.p[3] = num(o, "phasemax", 2 * M_PI);
            od.p[4] = num(o, "scalemin", n == "oscillatealpha" ? 0 : 0.8); od.p[5] = num(o, "scalemax", 1);
        } else if (n == "oscillateposition") {
            od.kind = K::OscillatePosition; od.mask = vec3(o, "mask", QVector3D(1, 1, 0));
            od.p[0] = num(o, "frequencymin", 1); od.p[1] = num(o, "frequencymax", 5);
            od.p[2] = num(o, "scalemin", 0); od.p[3] = num(o, "scalemax", 10);
            od.p[4] = num(o, "phasemin", 0); od.p[5] = num(o, "phasemax", 2 * M_PI);
        } else if (n == "turbulence") {
            // WE varsayılanları: 2B timescale 20, scale 0.01, hız 500..1000, mask "1 1 0";
            // 3B timescale 1, scale 0.5, hız 1..5, mask "1 1 1". (76 preset'in 41'i timescale vermiyor.)
            od.kind = K::Turbulence; od.p[0] = num(o, "scale", d2 ? 0.01 : 0.5); od.p[1] = num(o, "timescale", d2 ? 20 : 1);
            od.p[2] = num(o, "speedmin", d2 ? 500 : 1); od.p[3] = num(o, "speedmax", d2 ? 1000 : 5);
            od.mask = vec3(o, "mask", d2 ? QVector3D(1, 1, 0) : QVector3D(1, 1, 1));
            od.p[4] = num(o, "phasemin", 0); od.p[5] = num(o, "phasemax", 0);
        } else if (n == "vortex") {
            od.kind = K::Vortex; od.cp = int(num(o, "controlpoint", 0)); od.v0 = vec3(o, "offset", QVector3D());
            QVector3D ax = vec3(o, "axis", QVector3D(0, 0, 1));
            od.v1 = ax.lengthSquared() < 1e-6f ? QVector3D(0, 0, 1) : ax.normalized();
            od.p[0] = num(o, "distanceinner", 0); od.p[1] = num(o, "distanceouter", 1000);
            od.p[2] = num(o, "speedinner", 1000); od.p[3] = num(o, "speedouter", 0);
        } else if (n == "controlpointattract") {
            // WE: offset "0 0 0", scale 512, threshold 512,
            // deletethreshold 15, flags 0.
            od.kind = K::ControlPointAttract; od.cp = int(num(o, "controlpoint", 0)); od.v0 = vec3(o, "offset", QVector3D());
            // (3B: scale 20, threshold 5, deletethreshold 0.5)
            od.p[0] = num(o, "threshold", d2 ? 512 : 5); od.p[1] = num(o, "scale", d2 ? 512 : 20);
            od.p[2] = num(o, "deletethreshold", d2 ? 15 : 0.5); od.p[3] = num(o, "flags", 0);
        } else if (n == "capvelocity") { od.kind = K::CapVelocity; od.p[0] = num(o, "maxspeed", d2 ? 100 : 1); }
        else if (n == "reducemovementnearcontrolpoint") {
            // WE (operatör tip 13; varsayılanlar 2B 100/350, 3B 0.5/1; reduction 0/0; controlpoint ≥7 → 7)
            od.kind = K::ReduceMovement; od.cp = qMin(7, int(num(o, "controlpoint", 0)));
            od.p[0] = num(o, "distanceinner", d2 ? 100 : 0.5); od.p[1] = num(o, "distanceouter", d2 ? 350 : 1);
            od.p[2] = num(o, "reductioninner", 0); od.p[3] = num(o, "reductionouter", 0);
        }
        {
            // Yaş penceresi: blendinstart = min(bis, bie − 0.0001); blendoutend = max(boe, bos + 0.0001)
            const double bis = num(o, "blendinstart", 0), bie = num(o, "blendinend", 0);
            const double bos = num(o, "blendoutstart", 1), boe = num(o, "blendoutend", 1);
            od.win[0] = qMin(bis, bie - 0.0001); od.win[1] = bie; od.win[2] = bos; od.win[3] = qMax(boe, bos + 0.0001);
        }
        if (od.kind == K::Turbulence || od.kind == K::Vortex) od.audio = parseAudio(o);
        od.cp = qBound(0, od.cp, 7);
        def->operators.push_back(od);
    }

    const QJsonArray renderers = j.value("renderer").toArray();
    if (j.contains("renderer") && j.value("renderer").isArray() && renderers.isEmpty()) def->invisible = true;
    if (!renderers.isEmpty()) {
        const QJsonObject r = renderers.first().toObject();
        const QString rn = r.value("name").toString();
        if (rn == "spritetrail") def->renderer = SystemDef::SpriteTrail;
        else if (rn == "rope") def->renderer = SystemDef::Rope;
        else if (rn == "ropetrail") def->renderer = SystemDef::RopeTrail;
        // WE varsayılanları (WE'nin varsayılan doldurucularından): spritetrail length 0.05 (hız çarpanı),
        // ropetrail length 1.0 (izin süresi, saniye), rope subdivision 4, ropetrail segments 4 / subdivision 1
        def->trailLength = num(r, "length", rn == "ropetrail" ? 1.0 : 0.05);
        def->trailMaxLength = num(r, "maxlength", 10);
        def->trailMinLength = num(r, "minlength", 0);
        def->ropeSegments = qBound(2, int(num(r, "segments", 10)), 64);
        def->subdivision = int(num(r, "subdivision", rn == "rope" ? 4 : (rn == "ropetrail" ? 1 : 0)));
    }

    for (const QJsonValue &v : j.value("controlpoint").toArray()) {
        const QJsonObject c = v.toObject();
        const int id = int(num(c, "id", 0));
        if (id < 0 || id > 7) continue;
        def->cpOffset[id] = vec3(c, "offset", QVector3D());
        def->cpFlags[id] = int(num(c, "flags", 0));
    }

    // Materyal: blend modu, overbright ve doku
    const QString matPath = findFile(roots, j.value("material").toString());
    const QJsonObject mat = readJsonObject(matPath);
    const QJsonObject pass = mat.value("passes").toArray().first().toObject();
    const QString blending = pass.value("blending").toString("translucent");
    def->material.additive = blending == "additive";
    def->material.opaque = blending == "disabled";
    def->material.overbright = num(pass.value("constantshadervalues").toObject(), "ui_editor_properties_overbright", 1.0);
    def->refract = num(pass.value("combos").toObject(), "REFRACT", 0) != 0;
    if (def->refract) {
        def->material.refractAmount = num(pass.value("constantshadervalues").toObject(), "ui_editor_properties_refract_amount", 0.05);
        const QString nrel = pass.value("textures").toArray().at(1).toString();
        const QString np = nrel.isEmpty() ? QString() : findFile(roots, "materials/" + nrel + ".tex");
        const TexDecoder::Result nr = np.isEmpty() ? TexDecoder::Result() : TexDecoder::decode(np);
        if (nr.success && !nr.image.isNull()) {
            def->material.normalImage = nr.image.convertToFormat(QImage::Format_RGBA8888);
            def->material.normalFormat = nr.format == 8 ? 1 : (nr.format == 4 || nr.format == 6 || nr.format == 7) ? 2 : 0;
        } else {
            // Normal map yok: WE genericparticle'da NORMALMAP kapalıyken kırılma kayması 0'dır; partikül
            // arkasındaki görüntüyü kaydırmadan (overbright ile) çarpar. Kaymayı sıfırlayan nötr doku:
            // x = a, y = g -> 0.5 (kayma 0), maske r = 0.
            QImage flat(4, 4, QImage::Format_RGBA8888);
            flat.fill(QColor(0, 128, 0, 128));
            def->material.normalImage = flat;
            def->material.normalFormat = 0;
        }
    }
    const QString texRel = pass.value("textures").toArray().first().toString();
    QString texPath;
    if (!texRel.isEmpty()) {
        texPath = findFile(roots, "materials/" + texRel + ".tex");
        if (texPath.isEmpty()) texPath = findFile(roots, texRel + ".tex");
    }
    if (texPath.isEmpty() || !WeParticlesItem::loadParticleTexture(texPath, def->material)) {
        // WE'de doku yoksa "util/white" kullanılır: yumuşak kenarsız beyaz kare.
        // Kare yerine yumuşak bir disk daha az göze batar.
        if (!texRel.isEmpty()) qWarning().noquote() << "[PARTICLES] doku çözülemedi:" << texRel << "(" << presetRel << ")";
        QImage img(64, 64, QImage::Format_RGBA8888);
        for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) {
            const double dx = (x + 0.5) / 32.0 - 1, dy = (y + 0.5) / 32.0 - 1;
            const int a = int(255 * clamp01(1.0 - std::sqrt(dx * dx + dy * dy)));
            img.setPixel(x, y, qRgba(255, 255, 255, a));
        }
        def->material.image = img;
        def->material.rawImage = img;
        def->material.textureRatio = 1.0;
    }

    // Paketin kendi partikül shader'ı (genericparticle dışı): çevir + derle. Başarısız olursa
    // yerleşik yol kullanılır (uyarı loglanır). WE_PARTICLE_NO_CUSTOM=1 ile kapatılabilir.
    const QString shaderName = pass.value("shader").toString("genericparticle");
    if (shaderName != "genericparticle" && shaderName != "genericropeparticle"
        && (def->renderer == SystemDef::Sprite || def->renderer == SystemDef::SpriteTrail)
        && !qEnvironmentVariableIsSet("WE_PARTICLE_NO_CUSTOM")) {
        const QMap<QString, int> combos = {
            {"SPRITESHEET", def->material.frames.empty() ? 0 : 1}, {"THICKFORMAT", 1},
            {"TRAILRENDERER", def->renderer == SystemDef::SpriteTrail ? 1 : 0},
            {"GS_ENABLED", 0}, {"HLSL_GS40_DISABLED", 0},
        };
        QString err;
        def->material.custom = buildCustomShader(roots, shaderName, pass, combos, userProps, &err);
        if (!def->material.custom) {
            qWarning().noquote() << "[PARTICLES] özel shader kullanılamadı (" << shaderName << "):" << err
                                 << "-> yerleşik genericparticle yolu";
        } else {
            // Ek dokular (g_Texture1..): materyaldeki sıradaki dokular, yoksa beyaz
            const QJsonArray texs = pass.value("textures").toArray();
            for (int i = 1; i < def->material.custom->samplers.size(); ++i) {
                QImage img;
                const QString rel = i < texs.size() ? texs.at(i).toString() : QString();
                if (!rel.isEmpty()) {
                    QString tp = findFile(roots, "materials/" + rel + ".tex");
                    MaterialDef tmp;
                    if (!tp.isEmpty() && WeParticlesItem::loadParticleTexture(tp, tmp)) img = tmp.rawImage;
                }
                def->material.extraImages.push_back(img.isNull() ? whiteImage() : img);
            }
            qInfo().noquote() << "[PARTICLES] özel shader:" << shaderName << "(" << presetRel << ")";
        }
    }

    for (const QJsonValue &v : j.value("children").toArray()) {
        const QJsonObject c = v.toObject();
        ChildDef cd;
        const QString t = c.value("type").toString();
        if (t == "eventfollow") cd.type = ChildDef::EventFollow;
        else if (t == "eventspawn") cd.type = ChildDef::EventSpawn;
        else if (t == "eventdeath") cd.type = ChildDef::EventDeath;
        cd.origin = vec3(c, "origin", QVector3D());
        cd.scale = vec3(c, "scale", QVector3D(1, 1, 1));
        cd.angleZ = vec3(c, "angles", QVector3D()).z();
        cd.probability = num(c, "probability", 1.0);
        cd.maxCount = c.contains("maxcount") ? int(num(c, "maxcount", -1)) : -1;
        cd.def = loadSystemDef(roots, c.value("name").toString(), userProps, ortho, depth + 1);
        if (cd.def) {
            // Çocuk tanımındaki maxcount (genelde editör varsayılanı 10) çocuğun partikül sınırı DEĞİL
            // (büyük ihtimalle eşzamanlı çocuk örneği sayısı). Pac-Man'de aynı tasarımlı iki hayaletten
            // yalnızca birinde bu alan var: sınır sayılınca parıltısı 10 kat (dolu disk) ya da izi
            // 10 partiküle kısılıyordu; WE'de iki hayalet aynı görünüyor. Partikül sınırına dokunulmaz.
            def->children.push_back(cd);
        }
    }
    return def;
}

// ============================================================ item

WeParticlesItem::WeParticlesItem(QQuickItem *parent) : QQuickItem(parent), m_rng(QRandomGenerator::global()->generate()) {
    setFlag(ItemHasContents, true);
    m_clock.start();
}

WeParticlesItem::~WeParticlesItem() {
    if (m_audioAcquired) WeAudio::instance()->release();
}

// Sistem ağacında ses tepkili bir bileşen varsa ses yakalamayı aç (yoksa kapat).
void WeParticlesItem::updateAudioUse() {
    bool uses = false;
    for (const SystemRuntime &rt : m_runtimes) {
        const SystemDef &d = *rt.def;
        for (const EmitterDef &e : d.emitters) uses |= e.audio.active();
        for (const InitializerDef &i : d.initializers) uses |= i.audio.active();
        for (const OperatorDef &o : d.operators) uses |= o.audio.active();
    }
    if (uses && !m_audioAcquired) WeAudio::instance()->acquire();
    if (!uses && m_audioAcquired) WeAudio::instance()->release();
    m_audioAcquired = uses;
    if (!uses) std::fill(&m_audio16[0][0], &m_audio16[0][0] + 48, 0.f);
}

// WE: bant aralığının tepesi -> sınırlar arasında smoothstep -> üs. Sonuç 0..1.
// Sınırlar eşitse bölüm inf/NaN olur; WE'nin karşılaştırma sırasıyla NaN/+inf -> 1, -inf -> 0.
double WeParticlesItem::audioFactor(const AudioResponse &a) const {
    float v = 0;
    const int ch = a.mode == 1 ? 0 : a.mode == 2 ? 1 : 2;   // 3: (L+R)·0.5 = ortalama kanal
    if (a.active())
        for (int i = a.start; i <= a.end; ++i) v = qMax(v, m_audio16[ch][i]);
    const double t = (double(v) - a.lo) / (a.hi - a.lo);
    double c;
    if (!(t < 1.0)) c = 1.0;
    else if (!(0.0 <= t)) c = 0.0;
    else c = t;
    const float s = float(c);
    const float r = std::pow((3.f - (s + s)) * s * s, float(a.exponent));
    if (r < 1.f) return r < 0.f ? 0.0 : double(r);
    return 1.0;
}

bool WeParticlesItem::hasRefract() const {
    for (const auto &rt : m_runtimes) if (rt.def->refract && !rt.def->material.normalImage.isNull()) return true;
    return false;
}

void WeParticlesItem::setRunning(bool r) {
    if (r == m_running) return;
    m_running = r;
    m_lastMs = -1;
    emit runningChanged();
    if (r) update();
}

void WeParticlesItem::setConfig(const QVariantMap &c) {
    m_config = c;
    rebuild();
    emit configChanged();
}

void WeParticlesItem::itemChange(ItemChange change, const ItemChangeData &value) {
    if (change == ItemSceneChange) {
        QObject::disconnect(m_frameConn);
        if (value.window)
            m_frameConn = connect(WeFrameClock::instance(), &WeFrameClock::tick, this, &WeParticlesItem::onFrame);
        m_texturesDirty = true;
    }
    QQuickItem::itemChange(change, value);
}

void WeParticlesItem::rebuild() {
    m_runtimes.clear();
    m_texturesDirty = true;
    m_roots = m_config.value("roots").toStringList();
    m_canvasW = m_config.value("canvasW", 1920).toDouble();
    m_canvasH = m_config.value("canvasH", 1080).toDouble();
    const QVariantList ml = m_config.value("matrix").toList();
    if (ml.size() == 16) {
        float m[16];
        for (int i = 0; i < 16; ++i) m[i] = ml[i].toFloat();
        m_objectMatrix = QMatrix4x4(m).transposed();   // sütun-ana -> QMatrix4x4(satır-ana) kurucu
    } else {
        m_objectMatrix.setToIdentity();
    }
    m_objectMatrixBase = m_objectMatrix;
    m_originAnim = m_config.value("originAnimation").toMap();
    m_originAnimParsed.reset();
    m_animTime = 0;

    const QVariantMap ov = m_config.value("override").toMap();
    m_override = {};
    auto ovNum = [&](const char *k, double &dst) { if (ov.contains(k)) { bool ok; double d = ov.value(k).toDouble(&ok); if (ok) dst = d; } };
    ovNum("rate", m_override.rate); ovNum("lifetime", m_override.lifetime); ovNum("size", m_override.size);
    ovNum("speed", m_override.speed); ovNum("alpha", m_override.alpha); ovNum("count", m_override.count);
    ovNum("brightness", m_override.brightness);
    // WE: instanceoverride'da "color" (0-255) varsa /255 ile "colorn"a çevrilip onun yerine geçer
    // (WE'nin sahne yükleyicisinde gözlemlendi); yoksa "colorn" (0-1) kullanılır.
    for (const char *ck : {"color", "colorn"}) {
        if (!ov.contains(ck)) continue;
        const QStringList p = ov.value(ck).toString().split(' ', Qt::SkipEmptyParts);
        if (p.size() < 3) continue;
        const float k = QByteArray(ck) == "color" ? 1.f / 255.f : 1.f;
        m_override.color = QVector3D(p[0].toFloat() * k, p[1].toFloat() * k, p[2].toFloat() * k);
        m_override.hasColor = true;
        break;
    }

    for (int i = 0; i < 8; ++i) {
        const QString k = QString("controlpoint%1").arg(i);
        if (!ov.contains(k)) continue;
        const QStringList p = ov.value(k).toString().split(' ', Qt::SkipEmptyParts);
        if (p.size() >= 2) {
            m_override.hasCp[i] = true;
            m_override.cp[i] = QVector3D(p[0].toFloat(), p[1].toFloat(), p.size() > 2 ? p[2].toFloat() : 0.f);
        }
    }

    // Kullanıcı özellikleri (materyal usershadervalues -> project.json general.properties)
    m_userProps = {};
    if (m_config.contains("userProps"))   // uygulama tarafından çözülmüş güncel değerler (preset dahil)
        m_userProps = QJsonObject::fromVariantMap(m_config.value("userProps").toMap());
    else for (const QVariant &pj : m_config.value("projectJson").toList()) {
        QFile f(pj.toString());
        if (!f.open(QIODevice::ReadOnly)) continue;
        m_userProps = QJsonDocument::fromJson(f.readAll()).object().value("general").toObject().value("properties").toObject();
        break;
    }
    {
        const QString skip = qEnvironmentVariable("WE_PARTICLE_SKIP");
        const QString preset = m_config.value("presetPath").toString();
        for (const QString &k : skip.split(',', Qt::SkipEmptyParts))
            if (preset.contains(k.trimmed())) { update(); return; }
    }
    auto root = loadSystemDef(m_roots, m_config.value("presetPath").toString(), m_userProps,
                              m_config.value("ortho", true).toBool());
    if (!root) { update(); return; }

    // Sistem ağacını düzleştir: her sistem bir runtime, children ebeveyn indeksini bilir
    std::function<void(std::shared_ptr<SystemDef>, int, const ChildDef *)> add =
        [&](std::shared_ptr<SystemDef> def, int parent, const ChildDef *cd) {
        SystemRuntime rt;
        rt.def = def;
        rt.parentIndex = parent;
        if (cd) {
            rt.childType = cd->type;
            rt.childProbability = cd->probability;
            rt.local.translate(cd->origin);
            rt.local.rotate(float(cd->angleZ * 180.0 / M_PI), 0, 0, 1);
            rt.local.scale(cd->scale);
        }
        rt.emitAccum.assign(def->emitters.size(), 0.0);
        const int idx = int(m_runtimes.size());
        m_runtimes.push_back(rt);
        if (parent >= 0) m_runtimes[parent].childIndices.push_back(idx);
        for (const ChildDef &c : def->children) add(c.def, idx, &c);
    };
    add(root, -1, nullptr);
    updateAudioUse();

    // starttime: sistemi o kadar ileri sarılmış başlat (WE "prewarm")
    // Eskiden 20 s ile sınırlıydı; uzun starttime'lı sistemler (ör. PS5: 100 s, yavaş türbülansla
    // yayılan toz) kümeler hâlinde kalıyordu. Uzun ısıtmada adım büyütülür (işlemci yükü sınırlı kalsın).
    const double warm = qMin(root->startTime, 120.0);
    const double wdt = warm > 30.0 ? 1.0 / 10.0 : 1.0 / 30.0;
    // starttime simülasyon zamanıdır: step() dt'yi rate ile çarptığından gerçek adım wdt/rate
    const double simRate = qMax(0.01, m_override.rate);
    for (double t = 0; t < warm; t += wdt) step(wdt / simRate);
    m_lastMs = -1;
    update();
}

void WeParticlesItem::onFrame(double dt) {
    if (!m_running || m_runtimes.empty() || !isVisible() || weItemPaused(this)) return;
    // Keyframe'li origin: animasyon değeri ile kayıtlı değer arasındaki fark kadar dünya ötelemesi
    if (!m_originAnim.isEmpty()) {
        m_animTime += dt;
        if (!m_originAnimParsed)
            m_originAnimParsed = std::make_shared<WeKeyframes::Animation>(WeKeyframes::parse(QJsonValue::fromVariant(m_originAnim)));
        const WeKeyframes::Animation &an = *m_originAnimParsed;
        if (an.valid()) {
            const QStringList bp = m_originAnim.value("value").toString().split(' ', Qt::SkipEmptyParts);
            QVariantList base;
            for (const QString &x : bp) base << x.toDouble();
            const QVariantList v = WeKeyframes::evaluate(an, m_animTime, base);
            QVector3D delta;
            for (int i = 0; i < 3 && i < v.size() && i < base.size(); ++i) delta[i] = float(v[i].toDouble() - base[i].toDouble());
            QMatrix4x4 t;
            t.translate(delta);
            m_objectMatrix = t * m_objectMatrixBase;
        }
    }
    if (dt > 0) step(dt);
    update();
}

QMatrix4x4 WeParticlesItem::systemMatrix(int index) const {
    QMatrix4x4 m = m_runtimes[index].local;
    for (int p = m_runtimes[index].parentIndex; p >= 0; p = m_runtimes[p].parentIndex) m = m_runtimes[p].local * m;
    return m_objectMatrix * m;
}

QVector3D WeParticlesItem::mouseLocal(const SystemRuntime &rt) const {
    const int idx = int(&rt - m_runtimes.data());
    const double s = width() / qMax(1.0, m_canvasW);
    if (m_mouseX < 0 || s <= 0) return QVector3D();
    const QVector3D world(float(m_mouseX / s), float(m_canvasH - m_mouseY / s), 0);
    return systemMatrix(idx).inverted().map(world);
}

QVector3D WeParticlesItem::controlPoint(const SystemRuntime &rt, int id) const {
    if (id < 0 || id > 7) return QVector3D();
    const SystemDef &d = *rt.def;
    const int fl = d.cpFlags[id];
    if (fl & 1) return mouseLocal(rt);                       // imleci takip et
    const QVector3D off = (rt.parentIndex < 0 && m_override.hasCp[id]) ? m_override.cp[id] : d.cpOffset[id];
    if (fl & 2) {                                            // dünya uzayında ofset
        const int idx = int(&rt - m_runtimes.data());
        return systemMatrix(idx).inverted().map(off);
    }
    return off;
}

// ------------------------------------------------------------ üretim

// Operator'ların kullandığı kontrol noktası: dünya uzaylı sistemde partiküller dünya uzayında
// yaşadığı için kontrol noktası da dünyaya çevrilir.
QVector3D WeParticlesItem::controlPointSim(const SystemRuntime &rt, int id) const {
    const QVector3D cp = controlPoint(rt, id);
    if (!(rt.def->flags & 1)) return cp;
    return systemMatrix(int(&rt - m_runtimes.data())).map(cp);
}

void WeParticlesItem::emitParticle(SystemRuntime &rt, int ei, const QVector3D *at) {
    const SystemDef &d = *rt.def;
    const int cap = qMax(1, int(std::lround(d.maxCount * m_override.count)));
    if (int(rt.particles.size()) >= cap) return;

    Particle p;
    p.serial = rt.nextSerial++;
    for (float &s : p.seed) s = float(rnd());

    QVector3D pos;
    if (ei >= 0 && ei < int(d.emitters.size())) {
        const EmitterDef &e = d.emitters[ei];
        pos = e.origin;
        if (e.controlPoint >= 0) pos += controlPoint(rt, e.controlPoint);
        QVector3D off;   // emitter merkezine göre konum
        if (e.kind == EmitterDef::Sphere) {
            // WE: θ = 2π·u, c = −cos(cone·π), z = u·(1−c)+c, ρ = ∛u (hacimce düzgün);
            // p = (ρ·z, ρ·√(1−z²)·sinθ, ρ·√(1−z²)·cosθ) ∘ directions (koni ekseni +x);
            // konum = (distancemin + (distancemax−distancemin)·|p|) · p/|p|  (eksen başına).
            // "directions" küreyi elipsoide uzatır (|p| 1'i aşabilir): 6 1 4 → yatayda 6, derinlikte 4 kat geniş şerit.
            // Eskiden mesafe düz rastgeleydi (∛ yok): partiküller merkeze yığılıyordu.
            const double th = 2 * M_PI * rnd();
            const double c = -std::cos(e.cone * M_PI);
            const double z = rnd() * (1 - c) + c;
            const double rho = std::cbrt(rnd());
            const double sxy = std::sqrt(qMax(0.0, 1 - z * z));
            QVector3D pp = QVector3D(float(rho * z), float(rho * sxy * std::sin(th)), float(rho * sxy * std::cos(th))) * e.directions;
            const float len = pp.length();
            QVector3D unit = len > 1e-12f ? pp / len : QVector3D();
            for (int i = 0; i < 3; ++i) if (e.sign[i] != 0) unit[i] = std::abs(unit[i]) * (e.sign[i] > 0 ? 1 : -1);
            for (int i = 0; i < 3; ++i) off[i] = float((e.distMin[i] + (e.distMax[i] - e.distMin[i]) * len) * unit[i]);
        } else {
            for (int i = 0; i < 3; ++i) {
                double v = lerp(e.distMin[i], e.distMax[i], rnd());
                const double sg = e.sign[i] != 0 ? (e.sign[i] > 0 ? 1 : -1) : (rnd() < 0.5 ? -1 : 1);
                off[i] = float(v * sg * e.directions[i]);
            }
        }
        pos += off;
        // WE (küre ve kutu): hız = lerp(speedmin, speedmax, u) · normalize(konum ofseti); ofset ~0 ise rastgele yön.
        // Eskiden kutuda hız hiç uygulanmıyordu.
        if (e.speedMax != 0 || e.speedMin != 0) {
            QVector3D dir = off;
            if (dir.lengthSquared() < 1e-8f) dir = QVector3D(float(rnd() * 2 - 1), float(rnd() * 2 - 1), float(rnd() * 2 - 1)) * e.directions;
            if (dir.lengthSquared() > 1e-12f) dir.normalize();
            p.vel += dir * float(lerp(e.speedMin, e.speedMax, rnd()));
        }
    }
    if (at) pos += *at;
    p.pos = pos;

    applyInitializers(rt, p);

    p.life = qMax(0.01, p.life * m_override.lifetime);
    p.baseSize *= m_override.size;
    p.baseAlpha *= m_override.alpha;
    p.vel *= float(m_override.speed);
    // Renk initializer'ı yoksa override taban renk olur; colorrandom varsa kaydırma orada yapıldı.
    // (hsvcolorrandom/colorlist bağlamaları çözülmedi: onlarda eski davranış — doğrudan değiştirme.)
    if (m_override.hasColor && rt.parentIndex < 0) {
        bool shifted = false;
        for (const InitializerDef &in : d.initializers) if (in.name == "colorrandom") { shifted = true; break; }
        if (!shifted) p.baseColor = m_override.color;
    }
    p.size = p.baseSize; p.alpha = p.baseAlpha; p.color = p.baseColor;
    if (d.animMode == SystemDef::RandomFrame && !d.material.frames.empty())
        p.frame = int(rnd() * d.material.frames.size()) % int(d.material.frames.size());

    // Doğduğu karede de operator'lar uygulanmış olsun (yoksa alphafade'li partikül ilk karede
    // tam opak görünüp "flaş" yapıyordu)
    // Preset bayrağı 1 = dünya uzayı: partikül objenin dönüşümüyle (origin/açı/ölçek) üretilir,
    // sonra dünyada yaşar. Objenin ölçeği partikül BOYUTUNU büyütmez; hız sadece döndürülür.
    if (d.flags & 1) {
        const QMatrix4x4 W = systemMatrix(int(&rt - m_runtimes.data()));
        p.pos = W.map(p.pos);
        QMatrix4x4 R;
        for (int c = 0; c < 3; ++c) {
            QVector4D col = W.column(c);
            const float l = col.toVector3D().length();
            R.setColumn(c, l > 1e-6f ? QVector4D(col.toVector3D() / l, 0) : QVector4D(0, 0, 0, 0));
        }
        p.vel = R.mapVector(p.vel);
    }

    applyOperators(rt, p, 0.0);

    rt.spawnedThisStep.push_back(p.pos);
    rt.particles.push_back(std::move(p));
}

void WeParticlesItem::applyInitializers(SystemRuntime &rt, Particle &p) {
    // WE: ömür 1, renk/alfa sistemin taban değeri; sizerandom/alpharandom/colorrandom
    // mevcut değeri ÇARPAR, rotationrandom/angularvelocityrandom EKLER, lifetimerandom atar.
    // Varsayılanlar 2B/3B'ye göre.
    const bool d2 = rt.def->ortho;
    p.life = 1; p.baseAlpha = 1; p.baseColor = QVector3D(1, 1, 1);
    double sizeMul = 1; bool hasSize = false;
    for (const InitializerDef &in : rt.def->initializers) {
        const double ex = in.ex;
        auto r = [&]() { return ex == 1 ? rnd() : std::pow(rnd(), ex); };
        // Hızlı yol: yüklemede ayrıştırılmış parametreler (davranış aşağıdaki JSON yoluyla aynı)
        switch (in.kind) {
        case InitializerDef::Lifetime: p.life = qMax(0.001, lerp(in.a.x(), in.b.x(), r())); continue;
        case InitializerDef::Size: sizeMul *= lerp(in.a.x(), in.b.x(), r()); hasSize = true; continue;
        case InitializerDef::Alpha: p.baseAlpha *= lerp(in.a.x(), in.b.x(), r()); continue;
        case InitializerDef::Color: {
            QVector3D a = in.a, b = in.b;
            if (m_override.hasColor && rt.parentIndex < 0) {
                a = shiftColor(a, m_override.color, rt.def->presetColor);
                b = shiftColor(b, m_override.color, rt.def->presetColor);
            }
            p.baseColor *= lerp3(a, b, r());
            continue;
        }
        case InitializerDef::Velocity:
            for (int i = 0; i < 3; ++i) p.vel[i] += float(lerp(in.a[i], in.b[i], r()));
            continue;
        case InitializerDef::Rotation:
            for (int i = 0; i < 3; ++i) p.rot[i] += float(lerp(in.a[i], in.b[i], r()));
            continue;
        case InitializerDef::AngularVelocity:
            for (int i = 0; i < 3; ++i) p.angVel[i] += float(lerp(in.a[i], in.b[i], r()));
            continue;
        case InitializerDef::TurbulentVelocity: {
            const double phRange = (in.t[4] - in.t[3]) * (in.audio.active() ? audioFactor(in.audio) : 1.0);
            const double phase = (rnd() * phRange + in.t[3] + rt.time) * in.t[1];
            const double ang = simplex1(phase) * M_PI * in.t[0] + in.t[2];
            QVector3D dir = in.fwd;
            if (in.axis.lengthSquared() > 1e-12f) {
                const float c = float(std::cos(ang)), sn = float(std::sin(ang));
                dir = in.fwd * c + QVector3D::crossProduct(in.axis, in.fwd) * sn + in.axis * (QVector3D::dotProduct(in.axis, in.fwd) * (1 - c));
            }
            p.vel += dir * float(lerp(in.t[5], in.t[6], rnd()));
            continue;
        }
        case InitializerDef::Other: break;
        }
        const QJsonObject &j = in.json;
        const QString &n = in.name;
        if (n == "lifetimerandom") {
            // varsayılan 0..1; ömür en az 0.001
            p.life = qMax(0.001, lerp(num(j, "min", 0), num(j, "max", 1), r()));
        } else if (n == "sizerandom") {
            // varsayılan 2B 5..50, 3B 0.001..1; çarpar
            sizeMul *= lerp(num(j, "min", d2 ? 5 : 0.001), num(j, "max", d2 ? 50 : 1), r());
            hasSize = true;
        } else if (n == "alpharandom") {
            // varsayılan 0.05..1; çarpar
            p.baseAlpha *= lerp(num(j, "min", 0.05), num(j, "max", 1), r());
        } else if (n == "colorrandom") {
            // varsayılan "0 0 0".."255 255 255" (538 preset'in 85'i max vermiyor: WE'de min ile beyaz arası);
            // üç kanal için TEK r (exponent uygulanır); çarpar
            QVector3D a = vec3(j, "min", QVector3D(0, 0, 0)) / 255.0f, b = vec3(j, "max", QVector3D(255, 255, 255)) / 255.0f;
            if (m_override.hasColor && rt.parentIndex < 0) {
                a = shiftColor(a, m_override.color, rt.def->presetColor);
                b = shiftColor(b, m_override.color, rt.def->presetColor);
            }
            p.baseColor *= lerp3(a, b, r());
        } else if (n == "hsvcolorrandom") {
            const double h = lerp(num(j, "huemin", 0), num(j, "huemax", 360), rnd());
            const double s = lerp(num(j, "saturationmin", 1), num(j, "saturationmax", 1), rnd());
            const double v = lerp(num(j, "valuemin", 1), num(j, "valuemax", 1), rnd());
            const QColor c = QColor::fromHsvF(float(std::fmod(std::fmod(h, 360.0) + 360.0, 360.0) / 360.0), float(clamp01(s)), float(clamp01(v)));
            p.baseColor = QVector3D(c.redF(), c.greenF(), c.blueF());
        } else if (n == "velocityrandom") {
            const QVector3D a = vec3(j, "min", d2 ? QVector3D(-32, -32, 0) : QVector3D(-1, -1, -1));
            const QVector3D b = vec3(j, "max", d2 ? QVector3D(32, 32, 0) : QVector3D(1, 1, 1));
            for (int i = 0; i < 3; ++i) p.vel[i] += float(lerp(a[i], b[i], r()));
        } else if (n == "rotationrandom") {
            const QVector3D a = vec3(j, "min", QVector3D(), 2), b = vec3(j, "max", QVector3D(0, 0, float(2 * M_PI)), 2);
            for (int i = 0; i < 3; ++i) p.rot[i] += float(lerp(a[i], b[i], r()));   // WE: ekler
        } else if (n == "angularvelocityrandom") {
            const QVector3D a = vec3(j, "min", QVector3D(0, 0, -5), 2), b = vec3(j, "max", QVector3D(0, 0, 5), 2);
            for (int i = 0; i < 3; ++i) p.angVel[i] += float(lerp(a[i], b[i], r()));   // WE: ekler
        } else if (n == "turbulentvelocityrandom") {
            // WE:
            //   faz = (rnd·(phasemax−phasemin)·ses + phasemin + zaman)·timescale
            //   açı = simplex1(faz)·π·scale + offset
            //   hız += (forward, right ekseni etrafında açı kadar döndürülmüş) · lerp(speedmin, speedmax, rnd)
            // Varsayılanlar: forward "0 1 0", right "0 0 1", scale/timescale 1, offset 0, faz 0..0.1.
            const QVector3D fwd = vec3(j, "forward", QVector3D(0, 1, 0));
            QVector3D axis = vec3(j, "right", QVector3D(0, 0, 1));
            const double scale = num(j, "scale", 1), ts = num(j, "timescale", 1), off = num(j, "offset", 0);
            const double phMin = num(j, "phasemin", 0), phMax = num(j, "phasemax", 0.1);
            const double phRange = (phMax - phMin) * (in.audio.active() ? audioFactor(in.audio) : 1.0);
            const double phase = (rnd() * phRange + phMin + rt.time) * ts;
            const double ang = simplex1(phase) * M_PI * scale + off;
            QVector3D dir = fwd;
            if (axis.lengthSquared() > 1e-12f) {
                axis.normalize();
                const float c = float(std::cos(ang)), sn = float(std::sin(ang));
                dir = fwd * c + QVector3D::crossProduct(axis, fwd) * sn + axis * (QVector3D::dotProduct(axis, fwd) * (1 - c));
            }
            p.vel += dir * float(lerp(num(j, "speedmin", d2 ? 100 : 0.5), num(j, "speedmax", d2 ? 250 : 1), rnd()));
        } else if (n == "positionoffsetrandom") {
            const double dist = num(j, "distance", 0);
            const double a = rnd() * 2 * M_PI;
            p.pos += QVector3D(float(std::cos(a)), float(std::sin(a)), 0) * float(dist * rnd());
        } else if (n == "mapsequencebetweencontrolpoints") {
            const int count = qMax(2, int(num(j, "count", 10)));
            const QVector3D a = controlPoint(rt, int(num(j, "controlpointstart", 0)));
            const QVector3D b = controlPoint(rt, int(num(j, "controlpointend", 1)));
            const quint64 k = rt.sequenceCounter++;
            int idx;
            if (j.value("limitbehavior").toString() == "mirror") {
                const int period = 2 * (count - 1);
                idx = int(k % period); if (idx >= count) idx = period - idx;
            } else idx = int(k % count);
            const double t = double(idx) / (count - 1);
            QVector3D pos = lerp3(a, b, t);
            const double arc = num(j, "arcamount", 0);
            if (arc != 0) {
                const QVector3D ab = b - a;
                const QVector3D perp = QVector3D(-ab.y(), ab.x(), 0);
                pos += perp * float(arc * std::sin(M_PI * t));
            }
            p.pos = pos;
        } else if (n == "mapsequencearoundcontrolpoint") {
            const int count = qMax(1, int(num(j, "count", 10)));
            const QVector3D cp = controlPoint(rt, int(num(j, "controlpoint", 0)));
            const double ang = 2 * M_PI * double(rt.sequenceCounter++ % count) / count;
            const double rad = qMax(1.0, double((p.pos - cp).length()));
            const QVector3D dir(float(std::cos(ang)), float(std::sin(ang)), 0);
            p.pos = cp + dir * float(rad);
            p.vel += QVector3D(-dir.y(), dir.x(), 0) * float(lerp(num(j, "speedmin", 0), num(j, "speedmax", 0), rnd()));
        }
    }
    // sizerandom yoksa eski varsayılan (WE'nin başlangıç boyutu 0.5 ile bizim ölçeğimizin ilişkisi çözülmedi)
    p.baseSize = hasSize ? sizeMul : 20;
}

// ------------------------------------------------------------ operator'lar

void WeParticlesItem::applyOperators(SystemRuntime &rt, Particle &p, double dt) {
    const double f = clamp01(p.age / p.life);
    double sizeMul = 1, alphaMul = 1;
    QVector3D colorMul(1, 1, 1);
    p.osc = QVector3D();
    const QVector3D prevPos = p.pos;
    const float r = p.seed[0];   // WE: partikül başına TEK rastgele sayı (oscillate*, turbulence)
    bool moves = false, rotates = false;
    double drag = 0, angDrag = 0;
    QVector3D gravity, angForce;

    using K = OperatorDef;
    for (size_t oi = 0; oi < rt.def->operators.size(); ++oi) {
        const OperatorDef &op = rt.def->operators[oi];
        const double *q = op.p;
        switch (op.kind) {
        case K::Movement: moves = true; gravity += op.v0; drag += q[0]; break;
        case K::AngularMovement: rotates = true; angForce += op.v0; angDrag += q[0]; break;
        case K::AlphaFade:
            if (q[0] > 0 && f < q[0]) alphaMul *= f / q[0];
            if (f > q[1] && q[1] < 1) alphaMul *= 1.0 - (f - q[1]) / (1.0 - q[1]);
            break;
        case K::SizeChange: case K::AlphaChange: {
            const double t = q[1] > q[0] ? clamp01((f - q[0]) / (q[1] - q[0])) : (f >= q[0] ? 1 : 0);
            // WE: "size" override sizechange'in startvalue/endvalue'sunu da çarpar
            if (op.kind == K::SizeChange) sizeMul *= lerp(q[2], q[3], t) * m_override.size;
            else alphaMul *= lerp(q[2], q[3], t);
            break;
        }
        case K::ColorChange: {
            const double t = q[1] > q[0] ? clamp01((f - q[0]) / (q[1] - q[0])) : (f >= q[0] ? 1 : 0);
            colorMul *= lerp3(op.v0, op.v1, t);
            break;
        }
        case K::OscillateAlpha: case K::OscillateSize: {
            // WE (tip 8/9): A = (r·fazAralığı + phasemin + yaş)·(r·frekansAralığı + frequencymin)
            //   çarpan = scalemin + r·scaleAralığı·(sin A + 1)/2   — genlik de r ile ölçeklenir.
            const double fr = q[0] + r * (q[1] - q[0]), ph = q[2] + r * (q[3] - q[2]);
            const double sv = (std::sin((p.age + ph) * fr) + 1.0) * 0.5;
            (op.kind == K::OscillateAlpha ? alphaMul : sizeMul) *= q[4] + r * (q[5] - q[4]) * sv;
            break;
        }
        case K::OscillatePosition: {
            // WE konumu her karede artımlı değiştirir: Δ = (sin A(yaş) − sin A(yaş−dt))·amp.
            // Toplamı doğumdan bu yana sin A(yaş) − sin A(0) olduğundan ofset olarak tutulur (doğumda sıçrama yok).
            //   A(t) = freq·(t + faz); x ve z aynı dalga, y'nin zamanı 2π·r kaydırılmış. freq/faz/amp aynı r'den.
            // "speed" override frequencymin/max'ı çarpar.
            const double fr = (q[0] + r * (q[1] - q[0])) * m_override.speed, amp = q[2] + r * (q[3] - q[2]), ph = q[4] + r * (q[5] - q[4]);
            const double dx = amp * (std::sin(fr * (p.age + ph)) - std::sin(fr * ph));
            const double phy = ph + 2 * M_PI * r;
            const double dy = amp * (std::sin(fr * (p.age + phy)) - std::sin(fr * phy));
            p.osc += QVector3D(float(dx * op.mask.x()), float(dy * op.mask.y()), float(dx * op.mask.z()));
            break;
        }
        case K::Turbulence: {
            // WE: faz = r·(phasemax−phasemin) + zaman·timescale (phasemin
            // kullanılmıyor), hız = lerp(speedmin, speedmax, r)·ses, P = (konum + faz)·scale;
            //   vel.x += snoise(Px,Py,Pz)·dt·mask.x·hız, vel.y += snoise(Pz,Px,Py)·..., vel.z += snoise(Py,Pz,Px)·...
            // "speed" override speedmin/max'ı çarpar.
            double sp = lerp(q[2], q[3], r) * m_override.speed;
            if (op.audio.active()) sp *= oi < rt.opAudio.size() ? rt.opAudio[oi] : audioFactor(op.audio);
            const double ph = r * (q[5] - q[4]) + rt.time * q[1];
            const double px = (p.pos.x() + ph) * q[0], py = (p.pos.y() + ph) * q[0], pz = (p.pos.z() + ph) * q[0];
            const float k = float(dt * sp * op.window(f));   // WE pencereli varyant: kuvvet × w
            if (op.mask.x() != 0) p.vel.setX(p.vel.x() + float(simplex3(px, py, pz)) * k * op.mask.x());
            if (op.mask.y() != 0) p.vel.setY(p.vel.y() + float(simplex3(pz, px, py)) * k * op.mask.y());
            if (op.mask.z() != 0) p.vel.setZ(p.vel.z() + float(simplex3(py, pz, px)) * k * op.mask.z());
            break;
        }
        case K::Vortex: {
            const QVector3D r = p.pos - (rt.cpSim[op.cp] + op.v0);
            QVector3D tan = QVector3D::crossProduct(op.v1, r);
            if (tan.lengthSquared() > 1e-6f) {
                tan.normalize();
                const double dist = r.length();
                const double t = q[1] > q[0] ? clamp01((dist - q[0]) / (q[1] - q[0])) : 0;
                const double au = !op.audio.active() ? 1.0 : oi < rt.opAudio.size() ? rt.opAudio[oi] : audioFactor(op.audio);   // WE: hız × ses
                p.vel += tan * float(lerp(q[2], q[3], t) * m_override.speed * au * dt);   // speed override: speedinner/outer
            }
            break;
        }
        case K::ControlPointAttract: {
            // WE: kuvvet mesafeyle doğrusal azalır: k = (1 − mesafe/threshold)·scale·dt;
            // flags & 2: k ≤ mesafe (noktayı aşmaz). flags & 1 aşağıda (hareketten sonra).
            const QVector3D d = (rt.cpSim[op.cp] + op.v0) - p.pos;
            const double dist = d.length();
            if (dist > 1.17549435e-38 && dist < q[0]) {
                double k = (1.0 - dist / q[0]) * q[1] * m_override.speed * dt * op.window(f);   // speed override: scale; × yaş penceresi
                if ((int(q[3]) & 2) && dist < k) k = dist;
                p.vel += d / float(dist) * float(k);
            }
            break;
        }
        case K::ReduceMovement: {
            // WE: d = |konum − cp|; t = clamp((d − inner)/(outer − inner)); k = clamp((t·(rOut − rIn) + rIn)·w, 0, 1);
            // hız ·= (1 − k) her karede (dt ile ölçeklenmez).
            const double d = (p.pos - rt.cpSim[op.cp]).length();
            const double t = q[1] > q[0] ? clamp01((d - q[0]) / (q[1] - q[0])) : (d >= q[0] ? 1 : 0);
            const double k = qBound(0.0, (t * (q[3] - q[2]) + q[2]) * op.window(f), 1.0);
            p.vel *= float(1.0 - k);
            break;
        }
        case K::CapVelocity: {
            const double l = p.vel.length();
            if (l > q[0] && l > 0) p.vel *= float(q[0] / l);
            break;
        }
        default: break;
        }
    }

    // Hareket: WE'de "movement" operator'ü yoksa partikül hızına göre hareket ETMEZ.
    // WE: v' = v + g·dt; konum sürtünmeden ÖNCEKİ hızla ilerler; sonra v = v'·(1 − min(drag·dt, 0.9999999)).
    if (moves) {
        p.vel += gravity * float(dt);
        p.pos += p.vel * float(dt);
        if (drag > 0) p.vel *= float(1.0 - qMin(drag * dt, 0.9999999));
    }
    // controlpointattract flags & 1: bu karedeki yol (önceki → şimdiki konum)
    // noktaya deletethreshold'dan yakın geçtiyse partikül ölür.
    for (const OperatorDef &op : rt.def->operators) {
        if (op.kind != K::ControlPointAttract || !(int(op.p[3]) & 1) || dt <= 0) continue;
        const QVector3D c = rt.cpSim[op.cp] + op.v0;
        const QVector3D seg = p.pos - prevPos;
        const float len = seg.length();
        float t = 0;
        if (len > 0) t = qBound(0.f, QVector3D::dotProduct(c - prevPos, seg / len), len);
        const QVector3D closest = prevPos + (len > 0 ? seg / len * t : QVector3D());
        if ((c - closest).lengthSquared() <= float(op.p[2] * op.p[2])) p.age = p.life;
    }
    if (rotates) {
        p.angVel += angForce * float(dt);
        if (angDrag > 0) p.angVel *= float(qMax(0.0, 1.0 - angDrag * dt));
        p.rot += p.angVel * float(dt);
    }
    p.size = p.baseSize * sizeMul;
    p.alpha = p.baseAlpha * alphaMul;
    p.color = p.baseColor * colorMul;
}

// ------------------------------------------------------------ adım

void WeParticlesItem::step(double dt) {
    // WE: instanceoverride "rate" sistemin SİMÜLASYON HIZIDIR: dt ·= max(rate, 0.01).
    // Ör. A Lonely Winter dumanı rate 0.2: 5 kat yavaş yaşar ve hareket eder, emitter çevresinde yoğun,
    // neredeyse duran bir bulut olur. Eskiden rate üretim çarpanı sanılıyordu (duman seyrek ve görünmezdi).
    dt *= qMax(0.01, m_override.rate);
    if (m_audioAcquired) {
        WeAudio *au = WeAudio::instance();
        for (int c = 0; c < 3; ++c) {
            const QVector<float> v = au->spectrum(16, c);
            for (int i = 0; i < 16; ++i) m_audio16[c][i] = i < v.size() ? v[i] : 0.f;
        }
    }
    for (int i = 0; i < int(m_runtimes.size()); ++i) {
        m_runtimes[i].spawnedThisStep.clear();
        m_runtimes[i].diedThisStep.clear();
    }
    // Ebeveynler çocuklardan önce (düzleştirme sırası zaten öyle)
    static const bool prof = qEnvironmentVariableIsSet("WE_PARTICLE_PROF");
    QElapsedTimer pt;
    if (prof) pt.start();
    for (int i = 0; i < int(m_runtimes.size()); ++i) stepSystem(i, dt);
    if (prof) {
        m_profSimNs += pt.nsecsElapsed();
        ++m_profSimN;
    }
}

void WeParticlesItem::stepSystem(int index, double dt) {
    SystemRuntime &rt = m_runtimes[index];
    const SystemDef &d = *rt.def;
    rt.time += dt;
    // Çizilmeyen (REFRACT) sistem: simülasyon da gereksiz. Ör. bir yağmur sistemi 10000
    // partikülle CPU'nun büyük kısmını yiyordu. Alt sistemi varsa (olay kaynağı) yine çalışsın.
    if (d.refract && d.material.normalImage.isNull() && rt.childIndices.empty()) return;
    for (int c = 0; c < 8; ++c) rt.cpSim[c] = controlPointSim(rt, c);

    // Ses çarpanları karede bir (eskiden her partikül için ayrı pow hesaplanıyordu)
    rt.opAudio.resize(d.operators.size());
    for (size_t oi = 0; oi < d.operators.size(); ++oi)
        rt.opAudio[oi] = d.operators[oi].audio.active() ? audioFactor(d.operators[oi].audio) : 1.0;

    // Var olan partiküller. Faz 1: yaşlandır + operator'ler. Partiküller birbirinden bağımsız (operator'ler
    // yalnızca kendi partikülüne yazar, rastgele sayı çekmez); büyük sistemlerde iş parçacıklarına bölünür
    // (Scarlet Girl: 25000 partikül, türbülans 2 simplex/partikül — tek çekirdekte kareyi aşıyordu).
    const size_t n0 = rt.particles.size();
    std::vector<char> &dead = rt.deadScratch;
    dead.assign(n0, 0);
    auto phase1 = [&](size_t b, size_t e) {
        for (size_t i = b; i < e; ++i) {
            Particle &p = rt.particles[i];
            p.age += dt;
            if (p.age >= p.life) { dead[i] = 1; continue; }
            applyOperators(rt, p, dt);
        }
    };
    static const int nThreads = qBound(1, int(std::thread::hardware_concurrency()), 16);
    if (n0 >= 2048 && nThreads > 1) {
        const int chunks = nThreads;
        const size_t per = (n0 + size_t(chunks) - 1) / size_t(chunks);
        QSemaphore done;
        int started = 0;
        for (int c = 1; c < chunks; ++c) {
            const size_t b = size_t(c) * per, e = qMin(n0, b + per);
            if (b >= e) break;
            QThreadPool::globalInstance()->start([&phase1, &done, b, e] { phase1(b, e); done.release(); });
            ++started;
        }
        phase1(0, qMin(n0, per));
        done.acquire(started);
    } else {
        phase1(0, n0);
    }
    // Faz 2 (sıralı): ölenleri çıkar (eski sırayla: sondakiyle yer değiştir), ropetrail geçmişi
    for (size_t k = 0; k < rt.particles.size();) {
        Particle &p = rt.particles[k];
        if (dead[k]) {
            QVector3D at = p.pos;
            if (p.followIndex >= 0 && rt.parentIndex >= 0) {
                const auto &pp = m_runtimes[rt.parentIndex].particles;
                if (p.followIndex < int(pp.size()) && pp[p.followIndex].serial == p.followSerial) at += pp[p.followIndex].pos;
            }
            rt.diedThisStep.push_back(at);
            rt.particles[k] = std::move(rt.particles.back());
            rt.particles.pop_back();
            dead[k] = dead.back();
            dead.pop_back();
            continue;
        }
        if (d.renderer == SystemDef::RopeTrail) {
            // İz, son "length" saniyedeki konumlar (eskiden sabit 10 kare ≈ 0.17 s)
            p.trail.push_back(p.pos);
            p.trailT.push_back(rt.time);
            size_t drop = 0;
            while (drop + 2 < p.trail.size() && (rt.time - p.trailT[drop] > d.trailLength || p.trail.size() - drop > 256)) ++drop;
            if (drop) {
                p.trail.erase(p.trail.begin(), p.trail.begin() + long(drop));
                p.trailT.erase(p.trailT.begin(), p.trailT.begin() + long(drop));
            }
        }
        ++k;
    }

    const bool isChild = rt.parentIndex >= 0;
    SystemRuntime *parent = isChild ? &m_runtimes[rt.parentIndex] : nullptr;

    // eventfollow: izlenen ebeveyn partikül hâlâ yaşıyor mu? Ölmüşse son konumda bırak.
    if (isChild && rt.childType == ChildDef::EventFollow) {
        for (Particle &p : rt.particles) {
            if (p.followIndex < 0) continue;
            const auto &pp = parent->particles;
            bool alive = p.followIndex < int(pp.size()) && pp[p.followIndex].serial == p.followSerial;
            if (!alive) {
                // indeksler swap-remove ile kayabiliyor: seri numarasıyla yeniden bul
                int found = -1;
                for (int q = 0; q < int(pp.size()); ++q) if (pp[q].serial == p.followSerial) { found = q; break; }
                if (found >= 0) { p.followIndex = found; alive = true; }
            }
            if (!alive) { p.followIndex = -1; /* göreli konum kalır; aşağıda mutlak yapılamaz, son bilinen yok */ }
        }
    }

    // Olay tabanlı çocuklar: ebeveynin bu adımda doğan/ölen partiküllerinde patlama
    if (isChild && (rt.childType == ChildDef::EventSpawn || rt.childType == ChildDef::EventDeath)) {
        const auto &events = rt.childType == ChildDef::EventSpawn ? parent->spawnedThisStep : parent->diedThisStep;
        for (const QVector3D &at : events) {
            if (rnd() > rt.childProbability) continue;
            for (int ei = 0; ei < qMax(1, int(d.emitters.size())); ++ei) {
                const int n = d.emitters.empty() ? 1 : qMax(1, d.emitters[ei].instantaneous > 0 ? d.emitters[ei].instantaneous : int(std::ceil(d.emitters[ei].rate * 0.1)));
                for (int c = 0; c < n; ++c) emitParticle(rt, d.emitters.empty() ? -1 : ei, &at);
            }
        }
        return;
    }

    // Sürekli üretim
    for (int ei = 0; ei < int(d.emitters.size()); ++ei) {
        const EmitterDef &e = d.emitters[ei];
        if (rt.time < e.delay) continue;
        const double active = rt.time - e.delay;
        if (e.instantaneous > 0 && active - dt <= 0) {
            for (int c = 0; c < e.instantaneous; ++c) emitParticle(rt, ei, nullptr);
        }
        if (e.duration > 0 && active > e.duration) continue;
        if (e.instantaneous > 0 && e.rate <= 0) continue;

        // WE: instanceoverride "count" emitter rate'ini çarpar;
        // "rate" ise simülasyon hızıdır (dt'yi çarpar, bkz. step()).
        double rate = e.rate * m_override.count;
        if (e.audio.active()) rate *= audioFactor(e.audio);   // WE: rate × ses (her karede)
        if (isChild && rt.childType == ChildDef::EventFollow) {
            // her ebeveyn partikül kendi emitter'ı gibi davranır
            const int alive = int(parent->particles.size());
            if (alive == 0) continue;
            rate *= alive;
            rt.emitAccum[ei] += rate * dt;
            int n = int(rt.emitAccum[ei]);
            rt.emitAccum[ei] -= n;
            n = qMin(n, d.maxCount);
            for (int c = 0; c < n; ++c) {
                const int pi = int(rt.sequenceCounter++ % quint64(alive));
                const size_t before = rt.particles.size();
                if (d.flags & 1) {
                    // Dünya uzaylı eventfollow çocuğu: partikül ebeveynin O ANKİ konumunda doğar, sonra
                    // dünyada kendi başına yaşar (ebeveyni izlemez). Pac-Man izleri (rope, flags 1):
                    // ebeveynle birlikte kaydırılınca iz katı bir dikdörtgen gibi taşınıyor, kıvrılmıyordu.
                    const Particle &pp = parent->particles[pi];
                    const QVector3D at = pp.pos + pp.osc;
                    emitParticle(rt, ei, &at);
                    continue;
                }
                emitParticle(rt, ei, nullptr);
                if (rt.particles.size() > before) {
                    Particle &np = rt.particles.back();
                    np.followIndex = pi;
                    np.followSerial = parent->particles[pi].serial;
                }
            }
            continue;
        }
        rt.emitAccum[ei] += rate * dt;
        int n = int(rt.emitAccum[ei]);
        rt.emitAccum[ei] -= n;
        // Çok yüksek rate (ör. 999999, maxcount:1 "lider" tekniği): sadece boşluğu doldur
        n = qMin(n, d.maxCount);
        for (int c = 0; c < n; ++c) emitParticle(rt, ei, nullptr);
    }
}

// ============================================================ çizim (scene graph)

namespace {

// u2/v2: sprite sheet'in SONRAKİ karesinin uv'si, blend: iki kare arası karışım (WE SPRITESHEETBLEND)
struct Vertex { float x, y, u, v, r, g, b, a, u2, v2, blend; };

// Qt Quick, createTextureFromImage'e verilen düz (straight) alfalı görüntüyü yüklerken önceden
// çarpılmış (premultiplied) biçime çeviriyor. WE shader'ları ve bizim partikül shader'larımız düz
// değer bekliyor: aksi halde alfa iki kez uygulanıyor (yarı saydam partiküller soluk) ve alfa
// kanalında veri taşıyan normal map'ler (x bileşeni) bozuluyordu. Baytlar olduğu gibi kalsın
// diye görüntü "zaten premultiplied" olarak etiketlenir; GPU'ya dönüştürülmeden gider.
static QImage straightForUpload(const QImage &img) {
    QImage out = img.format() == QImage::Format_RGBA8888 ? img : img.convertToFormat(QImage::Format_RGBA8888);
    out.reinterpretAsFormat(QImage::Format_RGBA8888_Premultiplied);
    return out;
}

// Sprite partikül boyut çarpanı (bkz. çizimdeki açıklama). Ölçüm: WE "Scale Test" sahnesi.
constexpr float kSpriteSizeScale = 0.5f;

const QSGGeometry::AttributeSet &vertexAttributes() {
    static QSGGeometry::Attribute attrs[] = {
        QSGGeometry::Attribute::createWithAttributeType(0, 2, QSGGeometry::FloatType, QSGGeometry::PositionAttribute),
        QSGGeometry::Attribute::createWithAttributeType(1, 2, QSGGeometry::FloatType, QSGGeometry::TexCoordAttribute),
        QSGGeometry::Attribute::createWithAttributeType(2, 4, QSGGeometry::FloatType, QSGGeometry::ColorAttribute),
        QSGGeometry::Attribute::createWithAttributeType(3, 2, QSGGeometry::FloatType, QSGGeometry::TexCoord1Attribute),
        QSGGeometry::Attribute::createWithAttributeType(4, 1, QSGGeometry::FloatType, QSGGeometry::TexCoord2Attribute),
    };
    static QSGGeometry::AttributeSet set = {5, sizeof(Vertex), attrs};
    return set;
}

class ParticleMaterial : public QSGMaterial {
public:
    // RequiresFullMatrix: Qt'nin batch renderer'ı küçük düğümleri tek bir "merged batch"te
    // birleştiriyor; vertex sayısı her karede değişen (3 -> 20000) partikül düğümlerinde bu
    // grup yeniden kurulmuyor ve sistem hiç çizilmiyordu. Birleştirmeyi kapat.
    ParticleMaterial() { setFlag(Blending, true); setFlag(RequiresFullMatrix, true); }
    ~ParticleMaterial() override { delete texture; }
    QSGMaterialType *type() const override { static QSGMaterialType t; return &t; }
    QSGMaterialShader *createShader(QSGRendererInterface::RenderMode) const override;
    int compare(const QSGMaterial *other) const override {
        const auto *o = static_cast<const ParticleMaterial *>(other);
        if (texture != o->texture) return texture < o->texture ? -1 : 1;
        return int(additive) - int(o->additive);
    }
    QSGTexture *texture = nullptr;
    bool additive = false;
};

class ParticleShader : public QSGMaterialShader {
public:
    ParticleShader() {
        setShaderFileName(VertexStage, QStringLiteral(":/shaders/weparticle.vert.qsb"));
        setShaderFileName(FragmentStage, QStringLiteral(":/shaders/weparticle.frag.qsb"));
    }
    bool updateUniformData(RenderState &state, QSGMaterial *newMat, QSGMaterial *) override {
        QByteArray *buf = state.uniformData();
        if (state.isMatrixDirty()) memcpy(buf->data(), state.combinedMatrix().constData(), 64);
        const float op = state.opacity();
        memcpy(buf->data() + 64, &op, 4);
        const float add = static_cast<ParticleMaterial *>(newMat)->additive ? 1.0f : 0.0f;
        memcpy(buf->data() + 68, &add, 4);
        return true;
    }
    void updateSampledImage(RenderState &state, int binding, QSGTexture **texture, QSGMaterial *newMat, QSGMaterial *) override {
        if (binding != 1) return;
        auto *m = static_cast<ParticleMaterial *>(newMat);
        if (m->texture) m->texture->commitTextureOperations(state.rhi(), state.resourceUpdateBatch());
        *texture = m->texture;
    }
};

QSGMaterialShader *ParticleMaterial::createShader(QSGRendererInterface::RenderMode) const { return new ParticleShader; }

// ---- özel shader yolu

// WE partikül vertex düzeni (genericparticle.vert, GS kapalı): köşe konumunu shader hesaplar
struct CustomVertex {
    float pos[3];      // a_Position: partikül merkezi (sistem yerel uzayı)
    float tv4[4];      // a_TexCoordVec4: köşe uv.xy, dönüş.z, boyut
    float c2[2];       // a_TexCoordC2: dönüş.xy
    float col[4];      // a_Color
    float c1[4];       // a_TexCoordVec4C1: hız.xyz, ömür (sprite sheet karesi için)
};

const QSGGeometry::AttributeSet &customAttributes() {
    static QSGGeometry::Attribute attrs[] = {
        QSGGeometry::Attribute::createWithAttributeType(0, 3, QSGGeometry::FloatType, QSGGeometry::PositionAttribute),
        QSGGeometry::Attribute::createWithAttributeType(1, 4, QSGGeometry::FloatType, QSGGeometry::TexCoordAttribute),
        QSGGeometry::Attribute::createWithAttributeType(2, 2, QSGGeometry::FloatType, QSGGeometry::TexCoord1Attribute),
        QSGGeometry::Attribute::createWithAttributeType(3, 4, QSGGeometry::FloatType, QSGGeometry::ColorAttribute),
        QSGGeometry::Attribute::createWithAttributeType(4, 4, QSGGeometry::FloatType, QSGGeometry::TexCoord2Attribute),
    };
    static QSGGeometry::AttributeSet set = {5, sizeof(CustomVertex), attrs};
    return set;
}

class CustomParticleMaterial : public QSGMaterial {
public:
    explicit CustomParticleMaterial(std::shared_ptr<CustomShader> s) : shader(std::move(s)) {
        setFlag(Blending, true);
        setFlag(RequiresFullMatrix, true);
        staging.fill(0, shader->blockSize);
    }
    ~CustomParticleMaterial() override { qDeleteAll(textures); }
    QSGMaterialType *type() const override { return &shader->type; }
    QSGMaterialShader *createShader(QSGRendererInterface::RenderMode) const override;
    int compare(const QSGMaterial *other) const override { return this == other ? 0 : (this < other ? -1 : 1); }

    // Yansıma bilgisine göre isimle yaz (shader'da olmayan uniform sessizce atlanır)
    void put(const QString &name, const float *v, int n) {
        auto it = shader->members.constFind(name);
        if (it == shader->members.constEnd()) return;
        const CustomShader::Member &m = it.value();
        if (m.type == QShaderDescription::Mat3) {            // std140: 3 sütun, her biri vec4 hizalı
            for (int c = 0; c < 3 && c * 3 + 2 < n; ++c)
                if (m.offset + c * 16 + 12 <= staging.size()) memcpy(staging.data() + m.offset + c * 16, v + c * 3, 12);
            return;
        }
        const int bytes = qMin(m.size, n * 4);
        if (m.offset + bytes <= staging.size()) memcpy(staging.data() + m.offset, v, bytes);
    }
    void put(const QString &name, std::initializer_list<float> v) { put(name, v.begin(), int(v.size())); }
    void putMat4(const QString &name, const QMatrix4x4 &m) { put(name, m.constData(), 16); }
    void putMat3(const QString &name, const QMatrix4x4 &m) {
        const float a[9] = {m(0, 0), m(1, 0), m(2, 0), m(0, 1), m(1, 1), m(2, 1), m(0, 2), m(1, 2), m(2, 2)};
        put(name, a, 9);
    }

    std::shared_ptr<CustomShader> shader;
    std::vector<QSGTexture *> textures;   // index i -> binding i+1
    QByteArray staging;                   // her karede updatePaintNode'da doldurulur
    QMatrix4x4 toItem;                    // canvas -> item (g_ViewProjectionMatrix için)
};

class CustomParticleShader : public QSGMaterialShader {
public:
    explicit CustomParticleShader(const std::shared_ptr<CustomShader> &s) {
        setShader(VertexStage, s->vs);
        setShader(FragmentStage, s->fs);
    }
    bool updateUniformData(RenderState &state, QSGMaterial *newMat, QSGMaterial *) override {
        auto *m = static_cast<CustomParticleMaterial *>(newMat);
        QByteArray *buf = state.uniformData();
        memcpy(buf->data(), m->staging.constData(), qMin(buf->size(), m->staging.size()));
        auto writeAt = [&](const char *name, const void *src, int bytes) {
            auto it = m->shader->members.constFind(QLatin1String(name));
            if (it != m->shader->members.constEnd() && it->offset + bytes <= buf->size())
                memcpy(buf->data() + it->offset, src, bytes);
        };
        writeAt("qt_Matrix", state.combinedMatrix().constData(), 64);
        const float op = state.opacity();
        writeAt("qt_Opacity", &op, 4);
        const QMatrix4x4 vp = state.combinedMatrix() * m->toItem;
        writeAt("g_ViewProjectionMatrix", vp.constData(), 64);
        return true;
    }
    void updateSampledImage(RenderState &state, int binding, QSGTexture **texture, QSGMaterial *newMat, QSGMaterial *) override {
        auto *m = static_cast<CustomParticleMaterial *>(newMat);
        const int i = binding - 1;
        if (i < 0 || i >= int(m->textures.size()) || !m->textures[i]) return;
        m->textures[i]->commitTextureOperations(state.rhi(), state.resourceUpdateBatch());
        *texture = m->textures[i];
    }
};

QSGMaterialShader *CustomParticleMaterial::createShader(QSGRendererInterface::RenderMode) const {
    return new CustomParticleShader(shader);
}

// ---- REFRACT: arkadaki görüntüyü normal map'le kaydırarak örnekleyen materyal
class RefractMaterial : public QSGMaterial {
public:
    RefractMaterial() { setFlag(Blending, true); setFlag(RequiresFullMatrix, true); }
    ~RefractMaterial() override { delete texture; delete normal; }
    QSGMaterialType *type() const override { static QSGMaterialType t; return &t; }
    QSGMaterialShader *createShader(QSGRendererInterface::RenderMode) const override;
    int compare(const QSGMaterial *other) const override { return this == other ? 0 : (this < other ? -1 : 1); }
    QSGTexture *texture = nullptr, *normal = nullptr;
    QSGTexture *background = nullptr;   // sahibi değil (ShaderEffectSource katmanı)
    bool additive = false;
    float itemW = 1, itemH = 1, amount = 0.05f, normalFormat = 0;
};

class RefractShader : public QSGMaterialShader {
public:
    RefractShader() {
        setShaderFileName(VertexStage, QStringLiteral(":/shaders/weparticle_refract.vert.qsb"));
        setShaderFileName(FragmentStage, QStringLiteral(":/shaders/weparticle_refract.frag.qsb"));
    }
    bool updateUniformData(RenderState &state, QSGMaterial *newMat, QSGMaterial *) override {
        auto *m = static_cast<RefractMaterial *>(newMat);
        QByteArray *buf = state.uniformData();
        if (state.isMatrixDirty()) memcpy(buf->data(), state.combinedMatrix().constData(), 64);
        const float vals[6] = {state.opacity(), m->additive ? 1.f : 0.f, m->itemW, m->itemH, m->amount, m->normalFormat};
        memcpy(buf->data() + 64, vals, sizeof(float) * 2);       // qt_Opacity, additive
        memcpy(buf->data() + 72, vals + 2, sizeof(float) * 2);   // itemSize (vec2, 8 hizalı)
        memcpy(buf->data() + 80, vals + 4, sizeof(float) * 2);   // refractAmount, normalFormat
        return true;
    }
    void updateSampledImage(RenderState &state, int binding, QSGTexture **texture, QSGMaterial *newMat, QSGMaterial *) override {
        auto *m = static_cast<RefractMaterial *>(newMat);
        QSGTexture *t = binding == 1 ? m->texture : binding == 2 ? m->normal : binding == 3 ? m->background : nullptr;
        if (!t) return;
        t->commitTextureOperations(state.rhi(), state.resourceUpdateBatch());
        *texture = t;
    }
};

QSGMaterialShader *RefractMaterial::createShader(QSGRendererInterface::RenderMode) const { return new RefractShader; }

} // namespace

QSGNode *WeParticlesItem::updatePaintNode(QSGNode *old, UpdatePaintNodeData *) {
    static const bool prof = qEnvironmentVariableIsSet("WE_PARTICLE_PROF");
    QElapsedTimer pt;
    if (prof) pt.start();
    QSGNode *res = updatePaintNodeImpl(old);
    if (prof) {
        m_profPaintNs += pt.nsecsElapsed();
        if (++m_profPaintN % 120 == 0) {
            int np = 0;
            for (const SystemRuntime &rt : m_runtimes) np += int(rt.particles.size());
            qInfo().noquote() << "[PARTICLE-PROF]" << (m_runtimes.empty() ? QString() : QFileInfo(m_runtimes[0].def->presetPath).fileName())
                              << "partikül" << np
                              << "sim ms/adım" << QString::number(m_profSimN ? m_profSimNs / 1e6 / m_profSimN : 0, 'f', 2)
                              << "geometri ms/kare" << QString::number(m_profPaintNs / 1e6 / m_profPaintN, 'f', 2);
            m_profSimNs = m_profPaintNs = 0; m_profSimN = 0; m_profPaintN = 0;
        }
    }
    return res;
}

QSGNode *WeParticlesItem::updatePaintNodeImpl(QSGNode *old) {
    QSGNode *root = old;
    if (m_texturesDirty && root) { delete root; root = nullptr; }
    if (!window() || m_runtimes.empty() || width() <= 0) { delete root; return nullptr; }

    if (!root) {
        root = new QSGNode;
        for (const SystemRuntime &rt : m_runtimes) {
            auto *node = new QSGGeometryNode;
            if (rt.def->refract && !rt.def->material.normalImage.isNull()) {
                auto *geom = new QSGGeometry(vertexAttributes(), 0, 0, QSGGeometry::UnsignedIntType);
                geom->setDrawingMode(QSGGeometry::DrawTriangles);
                geom->setVertexDataPattern(QSGGeometry::StreamPattern);
                geom->setIndexDataPattern(QSGGeometry::StreamPattern);
                node->setGeometry(geom);
                node->setFlag(QSGNode::OwnsGeometry);
                auto *mat = new RefractMaterial;
                mat->additive = rt.def->material.additive;
                // WE dokuları mipmap'li örnekliyor: küçük damlalarda normal map'in ortalaması alınır.
                // Mipmap'siz örnekleme her damlada rastgele büyük kaydırmalar (benek/bulanık leke) üretiyordu.
                mat->texture = window()->createTextureFromImage(straightForUpload(rt.def->material.image), QQuickWindow::TextureHasMipmaps);
                mat->normal = window()->createTextureFromImage(straightForUpload(rt.def->material.normalImage), QQuickWindow::TextureHasMipmaps);
                for (QSGTexture *t : {mat->texture, mat->normal}) if (t) {
                    t->setFiltering(QSGTexture::Linear);
                    t->setMipmapFiltering(QSGTexture::Linear);
                    t->setHorizontalWrapMode(QSGTexture::ClampToEdge);
                    t->setVerticalWrapMode(QSGTexture::ClampToEdge);
                }
                mat->amount = float(rt.def->material.refractAmount);
                if (qEnvironmentVariableIsSet("WE_REFRACT_SCALE")) mat->amount *= qEnvironmentVariable("WE_REFRACT_SCALE").toFloat();
                mat->normalFormat = float(rt.def->material.normalFormat);
                node->setMaterial(mat);
                node->setFlag(QSGNode::OwnsMaterial);
                root->appendChildNode(node);
                continue;
            }
            if (const auto &cs = rt.def->material.custom) {
                auto *geom = new QSGGeometry(customAttributes(), 0, 0, QSGGeometry::UnsignedIntType);
                geom->setDrawingMode(QSGGeometry::DrawTriangles);
                geom->setVertexDataPattern(QSGGeometry::StreamPattern);
                geom->setIndexDataPattern(QSGGeometry::StreamPattern);
                node->setGeometry(geom);
                node->setFlag(QSGNode::OwnsGeometry);
                auto *mat = new CustomParticleMaterial(cs);
                for (int i = 0; i < cs->samplers.size(); ++i) {
                    const QImage &img = i == 0 ? rt.def->material.rawImage
                                               : rt.def->material.extraImages[size_t(i - 1)];
                    const bool nearest = i == 0 && (rt.def->material.texFlags & 1) != 0;
                    QSGTexture *t = window()->createTextureFromImage(straightForUpload(img.isNull() ? whiteImage() : img),
                                                                     nearest ? QQuickWindow::CreateTextureOptions() : QQuickWindow::TextureHasMipmaps);
                    if (t) {
                        t->setFiltering(nearest ? QSGTexture::Nearest : QSGTexture::Linear);
                        t->setMipmapFiltering(nearest ? QSGTexture::None : QSGTexture::Linear);
                        t->setHorizontalWrapMode(QSGTexture::Repeat);
                        t->setVerticalWrapMode(QSGTexture::Repeat);
                    }
                    mat->textures.push_back(t);
                }
                node->setMaterial(mat);
                node->setFlag(QSGNode::OwnsMaterial);
                root->appendChildNode(node);
                continue;
            }
            auto *geom = new QSGGeometry(vertexAttributes(), 0, 0, QSGGeometry::UnsignedIntType);
            geom->setDrawingMode(QSGGeometry::DrawTriangles);
            geom->setVertexDataPattern(QSGGeometry::StreamPattern);
            geom->setIndexDataPattern(QSGGeometry::StreamPattern);
            node->setGeometry(geom);
            node->setFlag(QSGNode::OwnsGeometry);
            auto *mat = new ParticleMaterial;
            mat->additive = rt.def->material.additive;
            QImage texImg = rt.def->material.image;
            if (qEnvironmentVariableIsSet("WE_PARTICLE_FLAT")) { texImg = QImage(8, 8, QImage::Format_RGBA8888); texImg.fill(Qt::white); mat->additive = false; }
            // TEXI bayrağı 1 = NoInterpolation: piksel sanatı en yakın piksel ile örneklenir (Pac-Man,
            // hayaletler). Doğrusal + mipmap ile büyütülünce kenarlar bulanıklaşıyordu.
            const bool nearest = (rt.def->material.texFlags & 1) != 0;
            mat->texture = window()->createTextureFromImage(straightForUpload(texImg),
                                                            nearest ? QQuickWindow::CreateTextureOptions() : QQuickWindow::TextureHasMipmaps);
            if (mat->texture) {
                mat->texture->setFiltering(nearest ? QSGTexture::Nearest : QSGTexture::Linear);
                mat->texture->setMipmapFiltering(nearest ? QSGTexture::None : QSGTexture::Linear);
                mat->texture->setHorizontalWrapMode(QSGTexture::ClampToEdge);
                mat->texture->setVerticalWrapMode(QSGTexture::ClampToEdge);
            }
            node->setMaterial(mat);
            node->setFlag(QSGNode::OwnsMaterial);
            root->appendChildNode(node);
        }
        m_texturesDirty = false;
    }

    // canvas (y yukarı) -> item pikseli (y aşağı)
    const float s = float(width() / qMax(1.0, m_canvasW));
    QMatrix4x4 toItem;
    toItem.translate(0, float(m_canvasH) * s);
    toItem.scale(s, -s, 1);

    // Kare başına geometri tamponları yeniden kullanılır (render iş parçacığı; her karede yeniden ayırmak
    // 25000 partikülde ~5 MB'lık ayırma/serbest bırakma demekti)
    static thread_local std::vector<Vertex> verts;
    static thread_local std::vector<quint32> idx;
    verts.clear(); idx.clear();
    int ni = 0;
    for (QSGNode *n = root->firstChild(); n; n = n->nextSibling(), ++ni) {
        auto *node = static_cast<QSGGeometryNode *>(n);
        const SystemRuntime &rt = m_runtimes[ni];
        const SystemDef &d = *rt.def;
        const MaterialDef &md = d.material;
        // yerel -> dünya (canvas, y yukarı, z derinlik); dünya uzaylı sistemde partiküller zaten dünyada
        const QMatrix4x4 W = (d.flags & 1) ? QMatrix4x4() : systemMatrix(ni);
        const QMatrix4x4 M = toItem * W;
        // Preset bayrağı 4 = perspektif: WE'nin sahne kamerası canvas merkezine bakar, z=0 düzlemi
        // ortografik görüntüyle birebir örtüşür (fov 50°). Yakındaki (z>0) partikül büyür ve merkezden
        // uzaklaşır; kameranın arkasındakiler çizilmez.
        const bool persp = (d.flags & 4) != 0;
        const double camD = (m_canvasH * 0.5) / std::tan(50.0 * M_PI / 360.0);
        bool culled = false;
        const float bright = float(md.overbright * m_override.brightness);

        if (d.refract && !md.normalImage.isNull()) {
            // Arkadaki görüntü: QML'in verdiği ShaderEffectSource'un katmanı (her karede güncellenir)
            auto *rm = static_cast<RefractMaterial *>(node->material());
            QSGTexture *bg = nullptr;
            if (m_bgTexture && m_bgTexture->isTextureProvider()) {
                if (QSGTextureProvider *tp = m_bgTexture->textureProvider()) bg = tp->texture();
            }
            if (auto *dyn = qobject_cast<QSGDynamicTexture *>(bg)) dyn->updateTexture();
            rm->background = bg;
            rm->itemW = float(width());
            rm->itemH = float(height());
            node->markDirty(QSGNode::DirtyMaterial);
        }
        if (d.refract && (md.normalImage.isNull() || !static_cast<RefractMaterial *>(node->material())->background)) {
            QSGGeometry *g = node->geometry();
            g->allocate(3, 3);
            memset(g->vertexData(), 0, size_t(3 * g->sizeOfVertex()));
            quint32 *ix = static_cast<quint32 *>(g->indexData()); ix[0] = 0; ix[1] = 1; ix[2] = 2;
            node->markDirty(QSGNode::DirtyGeometry);
            continue;
        }

        if (md.custom) {
            auto *cm = static_cast<CustomParticleMaterial *>(node->material());
            cm->staging.fill(0, md.custom->blockSize);
            for (auto it = md.custom->constants.constBegin(); it != md.custom->constants.constEnd(); ++it)
                cm->put(it.key(), it.value().constData(), int(it.value().size()));
            cm->toItem = toItem;
            cm->put("we_ItemSize", {float(width()), float(height())});
            cm->putMat4("we_LocalToItem", M);
            cm->put("we_Additive", {md.additive ? 1.f : 0.f});
            cm->putMat4("g_ModelMatrix", W);
            cm->putMat4("g_ModelMatrixInverse", W.inverted());
            cm->put("g_OrientationRight", {1, 0, 0});
            cm->put("g_OrientationUp", {0, 1, 0});
            cm->put("g_OrientationForward", {0, 0, 1});
            cm->put("g_ViewRight", {1, 0, 0});
            cm->put("g_ViewUp", {0, 1, 0});
            cm->put("g_EyePosition", {float(m_canvasW * 0.5), float(m_canvasH * 0.5), float(camD)});
            cm->put("g_Time", {float(rt.time)});
            cm->put("g_Daytime", {0.5f});
            cm->put("g_PointerPosition", {float(m_mouseX / qMax(1.0, width())), float(m_mouseY / qMax(1.0, height()))});
            cm->put("g_RenderVar0", {float(d.trailLength), float(d.trailMaxLength), float(d.trailMinLength), 0});
            if (!md.frames.empty()) {
                const SpriteFrame &f0 = md.frames.front();
                cm->put("g_RenderVar1", {f0.u1 - f0.u0, f0.v1 - f0.v0, float(md.frames.size()), float(md.textureRatio)});
            }
            for (int ti = 0; ti < md.custom->samplers.size(); ++ti) {
                const QImage &img = ti == 0 ? md.rawImage : md.extraImages[size_t(ti - 1)];
                const float w = float(qMax(1, img.width())), h = float(qMax(1, img.height()));
                cm->put(QString("g_Texture%1Resolution").arg(ti), {w, h, w, h});
                cm->put(QString("g_Texture%1Texel").arg(ti), {1.f / w, 1.f / h});
            }
            node->markDirty(QSGNode::DirtyMaterial);

            static thread_local std::vector<CustomVertex> cv;
            static thread_local std::vector<quint32> ci;
            cv.clear(); ci.clear();
            cv.reserve(rt.particles.size() * 4);
            for (const Particle &p : rt.particles) {
                QVector3D c = p.pos + p.osc;
                if (p.followIndex >= 0 && rt.parentIndex >= 0) {
                    const auto &pp = m_runtimes[rt.parentIndex].particles;
                    if (p.followIndex < int(pp.size()) && pp[p.followIndex].serial == p.followSerial) c += pp[p.followIndex].pos;
                }
                double life = clamp01(p.age / p.life);
                if (!md.frames.empty()) {
                    if (d.animMode == SystemDef::RandomFrame) life = (p.frame + 0.5) / md.frames.size();
                    else life = sheetPhase(p, d);
                }
                const float br = float(m_override.brightness);
                const quint32 b = quint32(cv.size());
                for (const auto &uv : {std::pair<float, float>{0, 0}, {1, 0}, {1, 1}, {0, 1}}) {
                    cv.push_back({{c.x(), c.y(), c.z()},
                                  {uv.first, uv.second, p.rot.z(), float(p.size) * kSpriteSizeScale},
                                  {p.rot.x(), p.rot.y()},
                                  {float(p.color.x()) * br, float(p.color.y()) * br, float(p.color.z()) * br, float(qBound(0.0, p.alpha, 1.0))},
                                  {p.vel.x(), p.vel.y(), p.vel.z(), float(life)}});
                }
                ci.insert(ci.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
            }
            if (cv.empty()) {   // boş geometri bırakma (bkz. aşağıdaki not)
                cv.assign(3, CustomVertex{});
                ci.assign({0, 1, 2});
            }
            QSGGeometry *g = node->geometry();
            g->allocate(int(cv.size()), int(ci.size()));
            memcpy(g->vertexData(), cv.data(), cv.size() * sizeof(CustomVertex));
            memcpy(g->indexData(), ci.data(), ci.size() * sizeof(quint32));
            node->markDirty(QSGNode::DirtyGeometry);
            continue;
        }

        verts.clear(); idx.clear();

        // Sonraki kareye uv farkı ve karışım (pushV bunları her köşeye yazar; sprite dışı yollarda 0)
        float nextDu = 0, nextDv = 0, frameBlend = 0;
        // WE ComputeSpriteFrame + SPRITESHEETBLEND:
        // kare = floor(t·N), sonraki = min(N−1, kare+1), karışım = frac(t·N). Sheet ömre yayıldığından kare hızı
        // düşük olabiliyor (BloodMoon sisi saniyede ~4 kare); karışım olmadan sis takılarak "kare kare" oynuyordu.
        auto frameUV = [&](const Particle &p, float &u0, float &v0, float &u1, float &v1) {
            u0 = 0; v0 = 0; u1 = 1; v1 = 1;
            nextDu = nextDv = frameBlend = 0;
            const int nf = int(md.frames.size());
            if (nf == 0) return;
            int fi = 0;
            if (d.animMode == SystemDef::RandomFrame) fi = p.frame;
            else {
                const double tf = sheetPhase(p, d) * nf;
                fi = int(std::floor(tf));
                const int nx = qMin(nf - 1, fi + 1);
                const SpriteFrame &a = md.frames[qBound(0, fi, nf - 1)], &b = md.frames[size_t(nx)];
                nextDu = b.u0 - a.u0; nextDv = b.v0 - a.v0;
                frameBlend = float(tf - std::floor(tf));
            }
            const SpriteFrame &f = md.frames[qBound(0, fi, nf - 1)];
            u0 = f.u0; v0 = f.v0; u1 = f.u1; v1 = f.v1;
        };
        static const bool flat = qEnvironmentVariableIsSet("WE_PARTICLE_FLAT");
        // 3B sahne: kamera eksenlerinin sistemin yerel uzayındaki karşılıkları (kare bunlarla kurulur)
        QVector3D camRightL, camUpL;
        if (m_scene3D) {
            QMatrix4x4 lin = W; lin.setColumn(3, QVector4D(0, 0, 0, 1));
            const QMatrix4x4 inv = lin.inverted();
            camRightL = inv.mapVector(m_camRight).normalized();
            camUpL = inv.mapVector(m_camUp).normalized();
        }
        // Hızlı yol (2B, perspektifsiz): M afin; QMatrix4x4::map (tam 4x4 + bölme) yerine 6 çarpma
        const float a00 = M(0, 0), a01 = M(0, 1), a02 = M(0, 2), a03 = M(0, 3);
        const float a10 = M(1, 0), a11 = M(1, 1), a12 = M(1, 2), a13 = M(1, 3);
        const bool affineFast = !m_scene3D && !persp;
        auto pushV = [&](const QVector3D &local, float u, float v, const Particle &p, float alphaMul = 1.f) {
            QVector3D w;
            if (affineFast) {
                const float lx = local.x(), ly = local.y(), lz = local.z();
                w = QVector3D(a00 * lx + a01 * ly + a02 * lz + a03, a10 * lx + a11 * ly + a12 * lz + a13, 0);
            } else if (m_scene3D) {
                // dünya -> GL kırpma -> item pikseli
                const QVector4D clip = m_viewProj * QVector4D(W.map(local), 1.f);
                if (clip.w() <= 1e-4f) { culled = true; w = QVector3D(); }
                else {
                    const float nx = clip.x() / clip.w(), ny = clip.y() / clip.w();
                    w = QVector3D(float((nx + 1) * 0.5 * width()), float((1 - ny) * 0.5 * height()), 0);
                }
            } else if (persp) {
                QVector3D wd = W.map(local);
                const double den = camD - wd.z();
                if (den < 1.0) { culled = true; wd.setZ(0); }
                const double f = den < 1.0 ? 1.0 : camD / den;
                wd.setX(float(m_canvasW * 0.5 + (wd.x() - m_canvasW * 0.5) * f));
                wd.setY(float(m_canvasH * 0.5 + (wd.y() - m_canvasH * 0.5) * f));
                wd.setZ(0);
                w = toItem.map(wd);
            } else {
                w = M.map(local);
            }
            verts.push_back({w.x(), w.y(), u, v,
                             float(p.color.x()) * bright, float(p.color.y()) * bright, float(p.color.z()) * bright,
                             flat ? 1.f : float(qBound(0.0, p.alpha, 1.0)) * alphaMul,
                             u + nextDu, v + nextDv, frameBlend});
        };
        auto quad = [&](quint32 b) { idx.insert(idx.end(), {b, b + 1, b + 2, b, b + 2, b + 3}); };

        // Görünmez sistem ("renderer": []): simülasyon sürer (çocuklar onu izler) ama çizilmez
        static const std::vector<Particle> kNoParticles;
        const auto &ps = d.invisible ? kNoParticles : rt.particles;
        // Bir partikülün takip ettiği ebeveyn partikülün konumu (eventfollow)
        auto followPos = [&](const SystemRuntime &r, const Particle &p) -> QVector3D {
            if (p.followIndex < 0 || r.parentIndex < 0) return QVector3D();
            const auto &pp = m_runtimes[r.parentIndex].particles;
            if (p.followIndex < int(pp.size()) && pp[p.followIndex].serial == p.followSerial) return pp[p.followIndex].pos + pp[p.followIndex].osc;
            return QVector3D();
        };
        auto parentOffset = [&](const Particle &p) -> QVector3D {
            if (p.followIndex >= 0) return followPos(rt, p);
            // Statik çocuk, ebeveyni eventfollow çocuğuysa: WE'de eventfollow çocuğu takip ettiği partikülle
            // hareket eden bir sistem örneği gibi; onun statik çocukları da bu hareketi miras alır
            // (Pac-Man: hayalet gövdesinin gözleri). Ebeveynin (ilk) partikülünün tam konumu kullanılır.
            if (rt.parentIndex >= 0 && rt.childType == ChildDef::Static) {
                const SystemRuntime &prt = m_runtimes[rt.parentIndex];
                if (prt.childType == ChildDef::EventFollow && !prt.particles.empty()) {
                    const Particle &q = prt.particles.front();
                    return q.pos + q.osc + followPos(prt, q);
                }
            }
            return QVector3D();
        };

        if (d.renderer == SystemDef::Rope && ps.size() >= 2) {
            // Partikülleri doğum sırasıyla birleştiren şerit. "subdivision" (WE varsayılanı 4): ardışık iki
            // partikül arasına Catmull-Rom eğrisiyle o kadar ara nokta eklenir; boyut/renk/alfa doğrusal.
            std::vector<const Particle *> order;
            for (const Particle &p : ps) order.push_back(&p);
            std::sort(order.begin(), order.end(), [](const Particle *a, const Particle *b) { return a->serial < b->serial; });
            // Aynı adımda aynı noktada doğup aynı hızla giden partiküller hep üst üste kalır: şeridin yönü
            // orada tanımsızlaşıp enine bir çizgi bırakıyordu. Öncekiyle çakışan noktayı atla.
            {
                std::vector<const Particle *> uniq;
                for (const Particle *q : order) {
                    const QVector3D c = q->pos + q->osc + parentOffset(*q);
                    if (!uniq.empty()) {
                        const Particle &l = *uniq.back();
                        if ((l.pos + l.osc + parentOffset(l) - c).lengthSquared() < 0.25f) continue;
                    }
                    uniq.push_back(q);
                }
                order.swap(uniq);
            }
            const int n = int(order.size());
            auto posOf = [&](int k) { const Particle &q = *order[qBound(0, k, n - 1)]; return q.pos + q.osc + parentOffset(q); };
            const int sub = qBound(0, d.subdivision, 16);
            struct RP { QVector3D c; Particle attr; };
            std::vector<RP> pts;
            pts.reserve(size_t(n * (sub + 1)));
            for (int i = 0; i < n; ++i) {
                pts.push_back({posOf(i), *order[i]});
                if (i == n - 1 || sub == 0) continue;
                const QVector3D p0 = posOf(i - 1), p1 = posOf(i), p2 = posOf(i + 1), p3 = posOf(i + 2);
                const Particle &a = *order[i], &b = *order[i + 1];
                for (int k = 1; k <= sub; ++k) {
                    const float t = float(k) / float(sub + 1), t2 = t * t, t3 = t2 * t;
                    const QVector3D c = 0.5f * ((2.f * p1) + (-p0 + p2) * t + (2.f * p0 - 5.f * p1 + 4.f * p2 - p3) * t2
                                                + (-p0 + 3.f * p1 - 3.f * p2 + p3) * t3);
                    Particle m = a;
                    m.size = a.size + (b.size - a.size) * t;
                    m.alpha = a.alpha + (b.alpha - a.alpha) * t;
                    m.color = a.color + (b.color - a.color) * t;
                    pts.push_back({c, m});
                }
            }
            const int np = int(pts.size());
            for (int i = 0; i < np; ++i) {
                const QVector3D c = pts[size_t(i)].c;
                QVector3D t = pts[size_t(qMin(np - 1, i + 1))].c - pts[size_t(qMax(0, i - 1))].c;
                if (t.lengthSquared() < 1e-6f) t = QVector3D(1, 0, 0);
                t.normalize();
                const QVector3D nrm(-t.y(), t.x(), 0);
                // genericropeparticle.vert: "New particles are at the end of the array", uv = 1 - konum/(n-1):
                // en eski partikül v=1, en yeni v=0 (Pac-Man: parlak uç karakterin hemen arkasında)
                const float u = np > 1 ? 1.f - float(i) / (np - 1) : 0;
                const Particle &p = pts[size_t(i)].attr;
                // Toplam genişlik = partikül boyutu (yarı genişlik boyut/2; sprite kenarı = boyut/2 ile aynı
                // kural). WE karesinde ölçüldü: Pac-Man izi (size 140) ekranda ~140 px.
                const float hw = float(p.size) * 0.5f;
                // Işın dokuları dikey (ör. beam_2 32x128): u şeridin enine, v boyuna
                pushV(c + nrm * hw, 0, u, p);
                pushV(c - nrm * hw, 1, u, p);
                if (i > 0) {
                    const quint32 b = quint32(verts.size() - 4);
                    idx.insert(idx.end(), {b, b + 1, b + 3, b, b + 3, b + 2});
                }
            }
        } else if (d.renderer == SystemDef::RopeTrail) {
            for (const Particle &p : ps) {
                const QVector3D off = parentOffset(p) + p.osc;
                const int n = int(p.trail.size());
                if (n < 2) continue;
                const quint32 start = quint32(verts.size());
                for (int i = 0; i < n; ++i) {
                    const QVector3D c = p.trail[i] + off;
                    QVector3D t = p.trail[qMin(n - 1, i + 1)] - p.trail[qMax(0, i - 1)];
                    if (t.lengthSquared() < 1e-6f) t = QVector3D(1, 0, 0);
                    t.normalize();
                    const QVector3D nrm(-t.y(), t.x(), 0);
                    const float k = float(i) / (n - 1);       // 0 = kuyruk, 1 = baş
                    const float hw = float(p.size) * 0.5f * k;   // yarı genişlik = boyut/2 (bkz. rope)
                    pushV(c + nrm * hw, 0, k, p, k);
                    pushV(c - nrm * hw, 1, k, p, k);
                    if (i > 0) {
                        const quint32 b = start + quint32(2 * (i - 1));
                        idx.insert(idx.end(), {b, b + 1, b + 3, b, b + 3, b + 2});
                    }
                }
            }
        } else {
            verts.reserve(ps.size() * 4);
            idx.reserve(ps.size() * 6);
            const float ratio = float(md.textureRatio);
            for (const Particle &p : ps) {
                if (p.alpha <= 0.001 || p.size <= 0) continue;
                const QVector3D c = p.pos + p.osc + parentOffset(p);
                QVector3D right, up;
                // WE'de sprite'ın kenarı "size"ın yarısı: WE içinde ölçülen test sahnesinde (size 200 ve 12,
                // ölçek 1) kareler 100 ve 6 piksel çıktı. Ölçek x/y/z'ye ayrı ayrı uygulanıyor (aynı testte doğrulandı).
                const float sz = float(p.size) * kSpriteSizeScale;
                if (d.renderer == SystemDef::SpriteTrail) {
                    // common_particles.h ComputeParticleTrailTangents: up = hız yönü * uzunluk.
                    // WE izi göz yönüyle çapraz çarpımdan kuruyor; perspektifli sistemde z hızı (kameraya
                    // doğru) ekranda merkezden dışa doğru bir harekettir: hızın EKRAN izdüşümü kullanılır.
                    QVector3D vel = p.vel;
                    if (persp) {
                        auto proj = [&](const QVector3D &l) {
                            const QVector3D wd = W.map(l);
                            const double den = qMax(1.0, camD - wd.z()), f = camD / den;
                            return QVector3D(float(m_canvasW * 0.5 + (wd.x() - m_canvasW * 0.5) * f),
                                             float(m_canvasH * 0.5 + (wd.y() - m_canvasH * 0.5) * f), 0);
                        };
                        const float h = 0.01f;
                        const QVector3D sv = (proj(c + p.vel * h) - proj(c)) / h;          // canvas px/s
                        QMatrix4x4 lin = W; lin.setColumn(3, QVector4D(0, 0, 0, 1));
                        vel = lin.inverted().mapVector(sv);                               // tekrar yerel uzaya
                        vel.setZ(0);
                    }
                    const float vl = vel.length();
                    const QVector3D vd = vl > 1e-4f ? vel / vl : QVector3D(0, 1, 0);
                    if (m_scene3D) {
                        // 3B: genişlik bakış yönü x hız (WE ComputeParticleTrailTangents), yerel uzayda
                        const QVector3D viewDirL = QVector3D::crossProduct(camRightL, camUpL);
                        QVector3D r3 = QVector3D::crossProduct(viewDirL, vd);
                        right = r3.lengthSquared() > 1e-10f ? r3.normalized() : camRightL;
                    } else
                    right = QVector3D(vd.y(), -vd.x(), 0);
                    const double len = qMax(d.trailMinLength, qMin(vl * d.trailLength, d.trailMaxLength));
                    up = vd * float(len);
                } else {
                    const float cz = std::cos(p.rot.z()), sz2 = std::sin(p.rot.z());
                    if (m_scene3D) {           // kameraya bakan kare (WE: g_OrientationRight/Up)
                        right = camRightL * cz + camUpL * sz2;
                        up = camUpL * cz - camRightL * sz2;
                    } else {
                        right = QVector3D(cz, sz2, 0);
                        up = QVector3D(-sz2, cz, 0);
                    }
                    // x/y dönüşleri (3B takla) ortografik izdüşümde en/boy kısalması olarak görünür
                    right *= std::abs(std::cos(p.rot.y()));
                    up *= std::abs(std::cos(p.rot.x()));
                }
                float u0, v0, u1, v1;
                frameUV(p, u0, v0, u1, v1);
                const quint32 b = quint32(verts.size());
                culled = false;
                // ComputeParticlePosition: p + size*right*(u-0.5) - size*up*(v-0.5)*ratio
                pushV(c - right * (sz * 0.5f) + up * (sz * 0.5f * ratio), u0, v0, p);
                pushV(c + right * (sz * 0.5f) + up * (sz * 0.5f * ratio), u1, v0, p);
                pushV(c + right * (sz * 0.5f) - up * (sz * 0.5f * ratio), u1, v1, p);
                pushV(c - right * (sz * 0.5f) - up * (sz * 0.5f * ratio), u0, v1, p);
                if (culled) verts.resize(b); else quad(b);
                nextDu = nextDv = frameBlend = 0;
            }
        }

        static const bool dbg = qEnvironmentVariableIsSet("WE_PARTICLE_DEBUG");
        if (dbg && rt.time > 1.0 && std::fmod(rt.time, 1.0) < 0.02) {
            QString first;
            if (!ps.empty()) {
                const Particle &p0 = ps.front();
                const QVector3D w = M.map(p0.pos);
                first = QString("ilk: yerel(%1,%2) item(%3,%4) boyut %5 alfa %6 renk(%7,%8,%9)")
                            .arg(p0.pos.x()).arg(p0.pos.y()).arg(w.x()).arg(w.y()).arg(p0.size).arg(p0.alpha)
                            .arg(p0.color.x()).arg(p0.color.y()).arg(p0.color.z());
            }
            qInfo().noquote() << "[PARTICLES]" << QFileInfo(d.presetPath).fileName() << "t" << rt.time
                              << "parçacık" << ps.size() << "vertex" << verts.size() << "item" << width() << "x" << height()
                              << "doku" << md.image.size() << (md.additive ? "additive" : "translucent") << first;
            for (size_t vi = 0; vi < qMin<size_t>(4, verts.size()); ++vi)
                qInfo().noquote() << "   v" << vi << verts[vi].x << verts[vi].y << "uv" << verts[vi].u << verts[vi].v << "rgba" << verts[vi].r << verts[vi].g << verts[vi].b << verts[vi].a;
            int maxA = 0, maxR = 0;
            for (int yy = 0; yy < md.image.height(); yy += 4) for (int xx = 0; xx < md.image.width(); xx += 4) { const QRgb px = md.image.pixel(xx, yy); maxA = qMax(maxA, qAlpha(px)); maxR = qMax(maxR, qRed(px)); }
            qInfo().noquote() << "   doku maxA" << maxA << "maxR" << maxR << md.texturePath << "kare" << md.frames.size();
            qInfo().noquote() << "   idx" << idx.size() << "doku piksel(16,64)" << Qt::hex << md.image.pixel(16, qMin(64, md.image.height() - 1));
        }
        // ÖNEMLİ: geometri hiç boş kalmamalı. Qt'nin batch renderer'ı 0 vertex'le başlayan bir
        // düğümü sonradan dolsa bile çizmiyordu (starttime'ı olmayan her sistem — şimşek, girdap,
        // rope... — tamamen görünmezdi). Partikül yoksa görünmez, dejenere bir üçgen bırak.
        if (verts.empty() || idx.empty()) {
            verts.assign(3, Vertex{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
            idx.assign({0, 1, 2});
        }
        QSGGeometry *g = node->geometry();
        g->allocate(int(verts.size()), int(idx.size()));
        if (!verts.empty()) memcpy(g->vertexData(), verts.data(), verts.size() * sizeof(Vertex));
        if (!idx.empty()) memcpy(g->indexData(), idx.data(), idx.size() * sizeof(quint32));
        node->markDirty(QSGNode::DirtyGeometry);
    }
    return root;
}
