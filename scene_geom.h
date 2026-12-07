#pragma once
#include <QtMath>
// Wallpaper Engine scene.json geometri yardımcıları.
//
// Kaynaklar: Wallpaper Engine'in kendi çalıştırılabilirinin incelenmesi ve
// gerçek workshop sahnelerinin taranması. Güvenilirlik notları her bölümde.
#include <QJsonValue>
#include <QRegularExpression>
#include <QJsonObject>
#include <QJsonArray>
#include <QMatrix4x4>
#include <QVector3D>
#include <QHash>
#include <cmath>
#include <QString>
#include <QStringList>

namespace SceneGeom {

// DOĞRULANMADI (tek örnek): WE koordinatlarında Y yukarı doğru artıyor.
// Örnek: alignment=bottom, origin=(1280,0), size=2560x1440 sahne 2560x1440.
// Ortalanmış katmanlarda fark görünmez. Sahneler WE'dekinden ters duruyorsa
// bunu false yap; eski (Y aşağı) davranışa döner.
inline const bool kYUp       = !qEnvironmentVariableIsSet("WE_GEOM_YDOWN");
// Hata ayıklama anahtarları: bozulan bir wallpaper'da hangi kuralın sorumlu olduğunu
// bulmak için uygulamayı bu değişkenlerden biriyle başlat (hepsi isteğe bağlı).
inline const bool kNoAlign   = qEnvironmentVariableIsSet("WE_GEOM_NO_ALIGN");
inline const bool kNoScale   = qEnvironmentVariableIsSet("WE_GEOM_NO_SCALE");
inline const bool kNoRot     = qEnvironmentVariableIsSet("WE_GEOM_NO_ROT");
inline const bool kNoParent  = qEnvironmentVariableIsSet("WE_GEOM_NO_PARENT");

// Uygulanmakta olan wallpaper'ın kullanıcı özellikleri: ad -> güncel değer
// (project.json general.properties varsayılanları, üstüne preset/kullanıcı değerleri).
// WallpaperManager wallpaper'ı çözmeden önce doldurur.
inline QJsonObject &userProps() { static QJsonObject p; return p; }

inline QString propString(const QJsonValue &v) {
    if (v.isBool()) return v.toBool() ? "1" : "0";
    if (v.isDouble()) return QString::number(v.toDouble());
    return v.toString().trimmed();
}

// DOĞRULANDI (veri): alanlar ham değer ya da {"user":..,"script":..,"value":..}
// sarmalayıcısı olabilir. Sarmalayıcıda her zaman "value" var.
//  - "user": "ad"  -> değer kullanıcı özelliğinden gelir (kayıtlı "value"nun türüne çevrilir)
//  - "user": {"name": ad, "condition": c} -> (özellik == c) (ör. combo'ya bağlı görünürlük)
//  - "script" henüz çalıştırılmıyor: kayıtlı "value" kullanılır
inline QJsonValue unwrap(const QJsonValue &v) {
    if (!v.isObject()) return v;
    const QJsonObject o = v.toObject();
    const QJsonValue stored = o.value("value");
    const QJsonValue user = o.value("user");
    const QJsonObject &props = userProps();
    if (user.isString() && props.contains(user.toString())) {
        const QJsonValue pv = props.value(user.toString());
        if (stored.isBool()) {
            if (pv.isBool()) return pv;
            const QString s = propString(pv);
            return QJsonValue(s == "1" || s.compare("true", Qt::CaseInsensitive) == 0);
        }
        if (stored.isDouble()) return pv.isDouble() ? pv : QJsonValue(propString(pv).toDouble());
        if (stored.isString()) return QJsonValue(propString(pv));
        return pv;
    }
    if (user.isObject()) {
        const QJsonObject u = user.toObject();
        const QString name = u.value("name").toString();
        if (props.contains(name) && u.contains("condition")) {
            const bool match = propString(props.value(name)) == propString(u.value("condition"));
            return stored.isBool() || stored.isUndefined() ? QJsonValue(match) : stored;
        }
    }
    if (o.contains("value")) return stored;
    return v;
}

// DOĞRULANDI (veri, tek örnek): script'li "visible" alanının "value"su yalnızca
// script çalışmadan önceki başlangıç değeridir. Ses görselleştirici gibi kontrol
// katmanları init() içinde "thisLayer.visible = false" yazarak kendini gizler.
// SceneScript'i çalıştırmadığımız için bu kalıbı metinden yakalıyoruz.
// Sadece init() gövdesine bakılır (update() içindeki koşullu atamalar sayılmaz).
inline bool initHidesLayer(const QString &script) {
    static const QRegularExpression initRe(R"(function\s+init\s*\()");
    static const QRegularExpression nextFnRe(R"(\n\s*(export\s+)?function\s)");
    static const QRegularExpression hideRe(R"(thisLayer\.visible\s*=\s*false)");
    const auto m = initRe.match(script);
    if (!m.hasMatch()) return false;
    const qsizetype start = m.capturedStart();
    const auto n = nextFnRe.match(script, m.capturedEnd());
    const QString body = script.mid(start, n.hasMatch() ? n.capturedStart() - start : -1);
    return hideRe.match(body).hasMatch();
}

inline bool getBool(const QJsonObject &o, const QString &key, bool def) {
    if (!o.contains(key)) return def;
    const QJsonValue raw = o.value(key);
    if (key == QLatin1String("visible") && raw.isObject()) {
        const QJsonValue sc = raw.toObject().value("script");
        if (sc.isString() && initHidesLayer(sc.toString())) return false;
    }
    const QJsonValue v = unwrap(raw);
    return v.isBool() ? v.toBool() : def;
}

// "x y z" biçimli string'i okur. Başarısızsa false döner.
inline bool getVec(const QJsonObject &o, const QString &key, double out[3]) {
    if (!o.contains(key)) return false;
    const QJsonValue v = unwrap(o.value(key));
    if (!v.isString()) return false;
    const QStringList p = v.toString().split(' ', Qt::SkipEmptyParts);
    if (p.isEmpty()) return false;
    for (int i = 0; i < 3 && i < p.size(); ++i) out[i] = p[i].toDouble();
    return true;
}

// Sayısal alan (ham değer, string ya da sarmalayıcı). Okunamazsa def.
inline double getNumber(const QJsonObject &o, const QString &key, double def) {
    if (!o.contains(key)) return def;
    const QJsonValue v = unwrap(o.value(key));
    if (v.isDouble()) return v.toDouble();
    if (v.isString()) { bool ok = false; const double d = v.toString().toDouble(&ok); if (ok) return d; }
    return def;
}

inline QString getString(const QJsonObject &o, const QString &key, const QString &def = QString()) {
    if (!o.contains(key)) return def;
    const QJsonValue v = unwrap(o.value(key));
    return v.isString() ? v.toString() : def;
}

// "r g b" (0..1 float) -> "#rrggbb". Okunamazsa def (varsayılan beyaz).
// DOĞRULANMADI: 1'in üstündeki (HDR) değerler burada 1'e kırpılıyor.
inline QString colorHex(const QJsonObject &o, const QString &key, const QString &def = QStringLiteral("#ffffff")) {
    double c[3] = {1, 1, 1};
    if (!getVec(o, key, c)) return def;
    auto b = [](double x) { return qBound(0, int(std::lround(x * 255.0)), 255); };
    return QString("#%1%2%3").arg(b(c[0]), 2, 16, QLatin1Char('0'))
                              .arg(b(c[1]), 2, 16, QLatin1Char('0'))
                              .arg(b(c[2]), 2, 16, QLatin1Char('0'));
}

struct Rect { double xFrac, yFrac, wFrac, hFrac, rotation; bool mirrorX = false; };

// Origin -> sol/alt kenar kaymasının çarpanları. [ÇIKARIM] origin katmanın
// alignment noktasıdır (bottom = alt orta, topleft = sol üst köşe vb.).
// Enum adları koddan, kaymanın yönü tek örnekle destekleniyor.
inline void alignFactors(const QString &a, double &fx, double &fy) {
    fx = 0.5; fy = 0.5;                       // center / bilinmeyen
    if (a.contains("left"))        fx = 0.0;
    else if (a.contains("right"))  fx = 1.0;
    if (a.startsWith("top"))          fy = 1.0;
    else if (a.startsWith("bottom"))  fy = 0.0;
}

// Sahne objelerinin dünya matrisleri.
// DOĞRULANDI (koddan, iki yerden): local = T(origin) * Rz*Ry*Rx * S (açılar derece
//   -> radyan), world = parent.world * local, özyinelemeli. Ebeveynin scale'i
//   çocuğa da geçer. QMatrix4x4'ün translate/rotate/scale çağrıları sağdan
//   çarptığı için aşağıdaki sıra aynı sonucu verir.
// DOĞRULANDI (koddan): "parent" sayısal bir obje id'sidir.
// ATLANDI: attachment indeksi, ebeveynden görünürlük miras alma.
class World {
public:
    World(const QJsonArray &objects, double canvasW, double canvasH)
        : m_w(canvasW), m_h(canvasH) {
        for (const QJsonValue &v : objects) {
            const QJsonObject o = v.toObject();
            const QJsonValue id = unwrap(o.value("id"));
            if (id.isDouble()) m_byId.insert(qint64(id.toDouble()), o);
        }
    }

    // Objenin dünya matrisi. Kendi origin'i yoksa ve ebeveyni de yoksa canvas
    // merkezi varsayılır (ekranı kaplayan util katmanlar için eski davranış).
    QMatrix4x4 matrix(const QJsonObject &obj, int depth = 0) const {
        const bool hasParent = !kNoParent && obj.contains("parent") && unwrap(obj.value("parent")).isDouble();
        // Canvas merkezi varsayılanı SADECE çizilen objenin kendisi için (depth 0, ebeveynsiz).
        // Bir ebeveyn/ata origin'siz ise (0,0,0) sayılır, yoksa çocuklar canvas merkezi kadar kayar.
        const bool useCenter = (depth == 0 && !hasParent);
        QMatrix4x4 local = localMatrix(obj, useCenter ? QVector3D(float(m_w / 2), float(m_h / 2), 0)
                                                      : QVector3D(0, 0, 0));
        if (!hasParent || depth > 32) return local;                       // 32: döngü koruması
        const qint64 pid = qint64(unwrap(obj.value("parent")).toDouble());
        auto it = m_byId.constFind(pid);
        if (it == m_byId.constEnd()) return local;                        // ebeveyn bulunamadı
        return matrix(it.value(), depth + 1) * local;
    }

    // Ebeveynin dünya matrisi (ebeveyn yoksa false). Script'in yazdığı yerel dönüşümü dünyaya taşımak için.
    bool parentMatrix(const QJsonObject &obj, QMatrix4x4 &out) const {
        if (kNoParent || !obj.contains("parent") || !unwrap(obj.value("parent")).isDouble()) return false;
        auto it = m_byId.constFind(qint64(unwrap(obj.value("parent")).toDouble()));
        if (it == m_byId.constEnd()) return false;
        out = matrix(it.value(), 1);
        return true;
    }

    // En üst ata (ebeveyni olmayan); obje kökse kendisi. WE kamera parallax'ı kökün origin/parallaxDepth'ini kullanır.
    QJsonObject root(const QJsonObject &obj) const {
        QJsonObject cur = obj;
        for (int depth = 0; depth < 32; ++depth) {
            const QJsonValue pv = unwrap(cur.value("parent"));
            if (kNoParent || !pv.isDouble()) break;
            auto it = m_byId.constFind(qint64(pv.toDouble()));
            if (it == m_byId.constEnd()) break;
            cur = it.value();
        }
        return cur;
    }

    // Atalarından biri gizli mi (WE: görünürlük ebeveynden miras). scripted: atanın visible'ı script'e bağlı
    // ve kayıtlı değeri false ise true döner ama bunu çalışma zamanı (WeSceneScripts) yönetir.
    bool ancestorHidden(const QJsonObject &obj, bool *scripted = nullptr) const {
        QJsonObject cur = obj;
        for (int depth = 0; depth < 32; ++depth) {
            const QJsonValue pv = unwrap(cur.value("parent"));
            if (!pv.isDouble()) return false;
            auto it = m_byId.constFind(qint64(pv.toDouble()));
            if (it == m_byId.constEnd()) return false;
            cur = it.value();
            const QJsonValue vv = cur.value("visible");
            const QJsonValue v = unwrap(vv);
            if (v.isBool() && !v.toBool()) {
                if (scripted) *scripted = vv.isObject() && vv.toObject().value("script").isString();
                return true;
            }
        }
        return false;
    }

    // Katmanın QML (Y aşağı) uzayındaki dikdörtgeni + dönüşü.
    Rect layerRect(const QJsonObject &obj) const {
        double w = m_w, h = m_h, s[3] = {0, 0, 0};
        if (getVec(obj, "size", s) && s[0] > 0 && s[1] > 0) { w = s[0]; h = s[1]; }

        const QJsonValue av = unwrap(obj.value("alignment"));
        double fx, fy;
        alignFactors((!kNoAlign && av.isString()) ? av.toString() : QString("center"), fx, fy);

        const QMatrix4x4 W = matrix(obj);
        // Quad merkezinin yerel konumu (origin alignment noktasında, Y yukarı)
        const QVector3D c = W.map(QVector3D(float((0.5 - fx) * w), float((0.5 - fy) * h), 0));
        const double sx = W.column(0).toVector3D().length();
        const double sy = W.column(1).toVector3D().length();
        const double ew = w * sx, eh = h * sy;
        // Negatif ölçek (ayna): 2x2 determinant < 0 ise x'te aynalı say; açı aynalanmamış eksenden.
        // Eskiden -1 x ölçeği 180° dönüş gibi çıkıyor, katman dikeyde de ters çiziliyordu.
        const double det2 = double(W(0, 0)) * double(W(1, 1)) - double(W(0, 1)) * double(W(1, 0));
        const bool mirror = det2 < 0;
        const double sg = mirror ? -1.0 : 1.0;
        // Z dönüşü: WE'de Y yukarı + saat yönü tersi pozitif. QML: saat yönü pozitif.
        const double ang = std::atan2(double(W(1, 0)) * sg, double(W(0, 0)) * sg) * 180.0 / M_PI;

        const double cy = kYUp ? double(c.y()) : (m_h - double(c.y()));
        const double left = double(c.x()) - ew / 2.0;
        const double top  = m_h - cy - eh / 2.0;
        return { left / m_w, top / m_h, ew / m_w, eh / m_h, kYUp ? -ang : ang, mirror };
    }

    // Obje origin'inin dünya konumu, WE uzayında (Y yukarı). Parçacıklar için.
    void worldOrigin(const QJsonObject &obj, double &x, double &y) const {
        const QVector3D p = matrix(obj).map(QVector3D(0, 0, 0));
        x = p.x(); y = p.y();
    }

private:
    static QMatrix4x4 localMatrix(const QJsonObject &obj, const QVector3D &defOrigin) {
        double o[3] = {defOrigin.x(), defOrigin.y(), defOrigin.z()};
        double a[3] = {0, 0, 0}, s[3] = {1, 1, 1};
        getVec(obj, "origin", o);
        if (!kNoRot)   getVec(obj, "angles", a);
        if (!kNoScale) getVec(obj, "scale", s);
        QMatrix4x4 m;
        m.translate(float(o[0]), float(o[1]), float(o[2]));
        // WE açıları radyan (ör. 3.142 = 180°); QMatrix4x4::rotate derece bekler. Eskiden doğrudan
        // verilip döndürülmüş katmanlar neredeyse hiç dönmüyordu (Razer Bedroom'un 35°'lik ışık şeritleri).
        m.rotate(float(qRadiansToDegrees(a[2])), 0, 0, 1);      // Rz
        m.rotate(float(qRadiansToDegrees(a[1])), 0, 1, 0);      // Ry
        m.rotate(float(qRadiansToDegrees(a[0])), 1, 0, 0);      // Rx
        m.scale(float(s[0]), float(s[1]), float(s[2]));
        return m;
    }

    double m_w, m_h;
    QHash<qint64, QJsonObject> m_byId;
};

} // namespace SceneGeom
