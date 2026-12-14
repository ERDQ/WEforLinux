// we_keyframes.h — WE'nin özellik keyframe animasyonları.
//
// Sahnede bir özellik {"animation": {...}, "value": ...} olarak saklanır:
//   animation.c0..c3: bileşen başına keyframe listesi { frame, value, back{x,y,enabled}, front{x,y,enabled}, step }
//   animation.options: { fps, length (kare), mode: "loop" | "mirror" | "single", wraploop }
//   animation.relative: true ise keyframe değerleri özelliğin kendi değerine EKLENİR
//
// Kurallar WE'den:
//   - frame tamsayıdır; kendinden önceki anahtarın karesinden büyük olmayan anahtar ATLANIR (sıralama yok).
//   - Değer yalnızca TAMSAYI karelerde hesaplanır (önbellek); aradaki zamanlar iki kare arasında doğrusal karışır.
//   - İki anahtar arası her zaman kübik bezier (tutamaç kapalıysa x=y=0 → kontrol noktası uç noktada = yumuşak geçiş).
//   - "magic", "lockangle", "locklength" motor tarafından okunmaz.
#pragma once

#include <QJsonObject>
#include <QJsonArray>
#include <QJsonValue>
#include <QVariantList>
#include <vector>
#include <cmath>
#include <algorithm>

namespace WeKeyframes {

struct Key {
    int frame = 0;
    float value = 0;
    bool backOn = false, frontOn = false, step = false;
    float backX = 0, backY = 0, frontX = 0, frontY = 0;   // kapalı tutamaç = 0
};

struct Animation {
    std::vector<std::vector<Key>> channels;
    std::vector<std::vector<float>> frames;   // kanal başına V(0..L) önbelleği
    double fps = 30;
    int length = 0;                           // kare (int(length))
    QString mode = "loop";
    bool relative = false;
    bool valid() const { return !channels.empty() && length > 0 && fps > 0; }
};

// WE: i. tamsayı karedeki değer.
inline float frameValue(const std::vector<Key> &ch, int i) {
    if (ch.empty()) return 0;
    if (i <= ch.front().frame) return ch.front().value;
    if (i >= ch.back().frame) return ch.back().value;
    size_t k = 1;
    while (k < ch.size() && ch[k].frame <= i) ++k;
    const Key &k0 = ch[k - 1], &k1 = ch[k];
    if (i == k0.frame || k1.step) return k0.value;
    const float f0 = float(k0.frame), f1 = float(k1.frame), fi = float(i);
    const float s = (f1 - f0) * 0.5f;
    const float x1 = s * k0.frontX + f0, x2 = s * k1.backX + f1;
    auto X = [&](float t) {
        const float u = 1.f - t, c = u * 3.f;
        return x1 * c * u * t + u * u * u * f0 + x2 * c * t * t + t * t * t * f1;
    };
    // İkili arama: t0 = int((i−f0)/(f1−f0)) (tamsayı bölme → 0), adım 0.999 her turda yarıya iner.
    float t = float((i - k0.frame) / (k1.frame - k0.frame));
    float stepLen = 0.999f;
    float x = X(t);
    for (int n = 0; std::fabs(x - fi) >= 0.01f; ) {
        stepLen *= 0.5f;
        t += (x <= fi) ? stepLen : -stepLen;
        if (++n > 999) break;
        x = X(t);
    }
    t = std::clamp(t, 0.f, 1.f);
    const float u = 1.f - t, c = u * 3.f;
    return c * u * t * (k0.value + k0.frontY) + u * u * u * k0.value
         + c * t * t * (k1.value + k1.backY) + t * t * t * k1.value;
}

inline Animation parse(const QJsonValue &prop) {
    Animation a;
    if (!prop.isObject()) return a;
    const QJsonObject an = prop.toObject().value("animation").toObject();
    if (an.isEmpty()) return a;
    const QJsonObject opt = an.value("options").toObject();
    a.fps = opt.value("fps").toDouble(30);
    a.length = int(opt.value("length").toDouble(0));
    a.mode = opt.value("mode").toString("loop");
    const bool wrap = opt.value("wraploop").toBool(false);
    a.relative = an.value("relative").toBool(false);
    for (int c = 0; c < 4; ++c) {
        const QJsonArray ks = an.value(QString("c%1").arg(c)).toArray();
        if (ks.isEmpty()) { if (c == 0) return Animation{}; break; }
        std::vector<Key> ch;
        for (const QJsonValue &kv : ks) {
            const QJsonObject k = kv.toObject();
            Key key;
            key.frame = int(k.value("frame").toDouble());
            if (!ch.empty() && key.frame <= ch.back().frame) continue;
            key.value = float(k.value("value").toDouble());
            key.step = k.value("step").toBool(false);
            if (!key.step) {
                const QJsonObject b = k.value("back").toObject(), f = k.value("front").toObject();
                key.backOn = b.value("enabled").toBool(false);
                key.frontOn = f.value("enabled").toBool(false);
                if (key.backOn) { key.backX = float(b.value("x").toDouble()); key.backY = float(b.value("y").toDouble()); }
                if (key.frontOn) { key.frontX = float(f.value("x").toDouble()); key.frontY = float(f.value("y").toDouble()); }
            }
            ch.push_back(key);
        }
        if (wrap && !ch.empty() && a.length > 0) {
            // wraploop: length'i aşan anahtarlar silinir; kare == length anahtarı ilk değerle kapanır.
            const Key first = ch.front();
            while (ch.size() > 1 && ch.back().frame > a.length) ch.pop_back();
            if (ch.back().frame != a.length) { Key e; e.frame = a.length; ch.push_back(e); }
            Key &last = ch.back();
            last.value = first.value;
            if (first.frontOn) { last.backOn = true; last.backX = -first.frontX; last.backY = -first.frontY; }
            else { last.backOn = false; last.backX = last.backY = 0; }
        }
        a.channels.push_back(std::move(ch));
    }
    if (a.length <= 0) {
        for (const auto &ch : a.channels) if (!ch.empty()) a.length = std::max(a.length, ch.back().frame);
    }
    for (const auto &ch : a.channels) {
        std::vector<float> v(size_t(std::max(0, a.length)) + 1);
        for (int i = 0; i <= a.length; ++i) v[size_t(i)] = frameValue(ch, i);
        a.frames.push_back(std::move(v));
    }
    return a;
}

// t saniyedeki değer (bileşen listesi). base: özelliğin kendi değeri (relative için)
inline QVariantList evaluate(const Animation &a, double t, const QVariantList &base = {}) {
    QVariantList out;
    if (!a.valid()) return out;
    const double kd = 1.0 / a.fps, dur = a.length * kd;
    // Oynatma: loop = fmod, mirror = sonda yön çevirip sekme, single = sonda durur.
    if (a.mode == "mirror") { t = std::fmod(t, 2 * dur); if (t < 0) t += 2 * dur; if (t > dur) t = 2 * dur - t; }
    else if (a.mode == "single") t = std::clamp(t, 0.0, dur);
    else { t = std::fmod(t, dur); if (t < 0) t += dur; }
    // Zaman → değer: i0 = clamp(int(t/kd), 0, L−1), i1 = min(i0+1, L), a = fmod(t,kd)/kd.
    const int i0 = std::clamp(int(t / kd), 0, std::max(0, a.length - 1));
    const int i1 = std::min(i0 + 1, a.length);
    const double w = std::fmod(t, kd) / kd;
    for (size_t c = 0; c < a.channels.size(); ++c) {
        const auto &v = a.frames[c];
        double r = v[size_t(i0)] * (1 - w) + v[size_t(i1)] * w;
        if (a.relative && int(c) < base.size()) r += base[int(c)].toDouble();
        out << r;
    }
    return out;
}

} // namespace WeKeyframes
