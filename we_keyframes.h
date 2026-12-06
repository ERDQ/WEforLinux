// we_keyframes.h — WE'nin özellik keyframe animasyonları.
//
// Sahnede bir özellik {"animation": {...}, "value": ...} olarak saklanır:
//   animation.c0, c1, c2 (, c3): bileşen başına keyframe listesi
//       { frame, value, back: {x, y, enabled}, front: {x, y, enabled}, ... }
//   animation.options: { fps, length (kare), mode: "loop" | "mirror" | "single", wraploop }
//   animation.relative: true ise keyframe değerleri özelliğin kendi değerine EKLENİR
// [ÇIKARIM, gerçek veriyle sınandı] back/front tutamaçları 2B kübik bezier kontrol noktaları:
//   x: komşu bölüm uzunluğuna göre normalize (±1 = standart 1/3 tutamaç), y: değer cinsinden ofset.
// Tutamacı eğim saymak (y/x) ara değerlerde binlerce birimlik taşmalar üretiyordu.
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
    double frame = 0, value = 0;
    double inX = -1, inY = 0, outX = 1, outY = 0;   // tutamaçlar (x normalize, y değer)
    bool inOn = false, outOn = false;
};

struct Animation {
    std::vector<std::vector<Key>> channels;
    double fps = 30, length = 0;
    QString mode = "loop";
    bool relative = false;
    bool valid() const { return !channels.empty() && length > 0; }
};

inline Animation parse(const QJsonValue &prop) {
    Animation a;
    if (!prop.isObject()) return a;
    const QJsonObject an = prop.toObject().value("animation").toObject();
    if (an.isEmpty()) return a;
    const QJsonObject opt = an.value("options").toObject();
    a.fps = opt.value("fps").toDouble(30);
    a.length = opt.value("length").toDouble(0);
    a.mode = opt.value("mode").toString("loop");
    a.relative = an.value("relative").toBool(false);
    for (int c = 0; c < 4; ++c) {
        const QJsonArray ks = an.value(QString("c%1").arg(c)).toArray();
        if (ks.isEmpty()) { if (c == 0) return Animation{}; break; }
        std::vector<Key> ch;
        for (const QJsonValue &kv : ks) {
            const QJsonObject k = kv.toObject();
            Key key;
            key.frame = k.value("frame").toDouble();
            key.value = k.value("value").toDouble();
            const QJsonObject b = k.value("back").toObject(), f = k.value("front").toObject();
            key.inOn = b.value("enabled").toBool(false);
            key.outOn = f.value("enabled").toBool(false);
            key.inX = b.value("x").toDouble(-1);  key.inY = b.value("y").toDouble(0);
            key.outX = f.value("x").toDouble(1);  key.outY = f.value("y").toDouble(0);
            ch.push_back(key);
        }
        std::sort(ch.begin(), ch.end(), [](const Key &x, const Key &y) { return x.frame < y.frame; });
        a.channels.push_back(std::move(ch));
    }
    if (a.length <= 0) {
        for (const auto &ch : a.channels) if (!ch.empty()) a.length = std::max(a.length, ch.back().frame);
    }
    return a;
}

inline double evalChannel(const std::vector<Key> &ch, double f) {
    if (ch.empty()) return 0;
    if (f <= ch.front().frame) return ch.front().value;
    if (f >= ch.back().frame) return ch.back().value;
    size_t i = 1;
    while (i < ch.size() && ch[i].frame < f) ++i;
    const Key &k0 = ch[i - 1], &k1 = ch[i];
    const double span = std::max(1e-9, k1.frame - k0.frame);
    if (!k0.outOn && !k1.inOn) return k0.value + (k1.value - k0.value) * (f - k0.frame) / span;
    // Kontrol noktaları (kare, değer); x'ler bölüm içinde kalacak şekilde kırpılır (x(t) monoton)
    const double x0 = k0.frame, y0 = k0.value, x3 = k1.frame, y3 = k1.value;
    const double x1 = k0.outOn ? std::clamp(x0 + k0.outX * span / 3.0, x0, x3) : x0 + span / 3.0;
    const double y1 = k0.outOn ? y0 + k0.outY : y0 + (y3 - y0) / 3.0;
    const double x2 = k1.inOn ? std::clamp(x3 + k1.inX * span / 3.0, x0, x3) : x3 - span / 3.0;
    const double y2 = k1.inOn ? y3 + k1.inY : y3 - (y3 - y0) / 3.0;
    auto bez = [](double a, double b, double c, double d, double t) {
        const double u = 1 - t;
        return u * u * u * a + 3 * u * u * t * b + 3 * u * t * t * c + t * t * t * d;
    };
    double lo = 0, hi = 1;   // x(t) = f için ikiye bölme
    for (int it = 0; it < 40; ++it) {
        const double mid = 0.5 * (lo + hi);
        if (bez(x0, x1, x2, x3, mid) < f) lo = mid; else hi = mid;
    }
    return bez(y0, y1, y2, y3, 0.5 * (lo + hi));
}

// t saniyedeki değer (bileşen listesi). base: özelliğin kendi değeri (relative için)
inline QVariantList evaluate(const Animation &a, double t, const QVariantList &base = {}) {
    double f = t * a.fps;
    const double L = std::max(1.0, a.length);
    if (a.mode == "mirror") { f = std::fmod(f, 2 * L); if (f > L) f = 2 * L - f; }
    else if (a.mode == "single") f = std::min(f, L);
    else f = std::fmod(f, L);
    QVariantList out;
    for (size_t c = 0; c < a.channels.size(); ++c) {
        double v = evalChannel(a.channels[c], f);
        if (a.relative && int(c) < base.size()) v += base[int(c)].toDouble();
        out << v;
    }
    return out;
}

} // namespace WeKeyframes
