// we_audio.cpp — bkz. we_audio.h
#include "we_audio.h"

#include <QStandardPaths>
#include <QCoreApplication>
#include <QDebug>
#include <QFileInfo>
#include <cmath>
#include <algorithm>

using cf = std::complex<float>;

namespace {
// WE sabitleri
constexpr int kRate = 44100;
constexpr int kN = 64 * 30;                  // FFT boyutu (rate/44100 ≥ 1 → 44.1 kHz'te 1920)
constexpr int kBins = 64 * 10;               // kullanılan bin sayısı (≈14.7 kHz'e kadar)
constexpr int kFill = kN - kN * 10 / 30;     // her analizde yazılan yeni örnek: 1280
constexpr float kExp = 0.25f;                // bant eşleme üssü
constexpr float kTilt = 0.501f;              // yüksek frekans eğimi
constexpr float kVolume = 1.0f;              // audioinputvolume 50 × 0.02

// Karışık tabanlı (2/3/5) Cooley–Tukey FFT, 1920 = 2^7·3·5. İleri yön, normalize edilmemiş (FFTS gibi).
struct MixedFft {
    int n = 0;
    std::vector<int> factors;
    std::vector<cf> tw;
    explicit MixedFft(int size) : n(size), tw(size) {
        for (int k = 0; k < n; ++k) tw[k] = std::polar(1.0f, float(-2.0 * M_PI * k / n));
        int m = n;
        for (int p : {5, 3, 2}) while (m % p == 0) { factors.push_back(p); m /= p; }
    }
    void run(const cf *in, cf *out) const { rec(in, out, n, 1, 0); }
    void rec(const cf *in, cf *out, int len, int stride, int fi) const {
        const int p = factors[fi], m = len / p;
        if (m == 1) { for (int q = 0; q < p; ++q) out[q] = in[q * stride]; }
        else for (int q = 0; q < p; ++q) rec(in + q * stride, out + q * m, m, stride * p, fi + 1);
        cf t[5];
        const int twStep = n / len, pStep = n / p;
        for (int k = 0; k < m; ++k) {
            for (int q = 0; q < p; ++q) t[q] = out[q * m + k] * tw[(q * k * twStep) % n];
            for (int s = 0; s < p; ++s) {
                cf acc = 0;
                for (int q = 0; q < p; ++q) acc += t[q] * tw[((q * s) % p) * pStep];
                out[s * m + k] = acc;
            }
        }
    }
};
const MixedFft &fft() { static const MixedFft f(kN); return f; }
}

WeAudio *WeAudio::instance() {
    static WeAudio *inst = new WeAudio(qApp);
    return inst;
}

WeAudio::WeAudio(QObject *parent) : QObject(parent) {
    for (auto &b : m_in) b.assign(kN, cf(127.f, 1.f / 127.f));   // WE: tampon başlangıcı (127, 1/127)
    m_frameTimer.setInterval(16);
    connect(&m_frameTimer, &QTimer::timeout, this, &WeAudio::frame);
    m_fakeTimer.setInterval(10);
    connect(&m_fakeTimer, &QTimer::timeout, this, &WeAudio::fakeTick);
}

void WeAudio::acquire() {
    if (m_refs++ == 0) start();
}

void WeAudio::release() {
    if (m_refs > 0 && --m_refs == 0) stop();
}

void WeAudio::start() {
    m_frameClock.start();
    m_frameTimer.start();
    if (qEnvironmentVariableIsSet("WE_AUDIO_TEST")) {
        m_fake = true;
        m_fakeTimer.start();
        qInfo().noquote() << "[AUDIO] yapay ses (WE_AUDIO_TEST)";
        return;
    }
    if (m_proc) return;
    QString exe; QStringList args;
    if (m_attempt == 0) {
        exe = QStandardPaths::findExecutable("pw-record");
        args = {"-a", "--format", "f32", "--rate", QString::number(kRate), "--channels", "2",
                "-P", "{ stream.capture.sink = true node.name = wallpaper-engine-audio }", "-"};
    }
    if (exe.isEmpty()) {
        m_attempt = 1;
        exe = QStandardPaths::findExecutable("parec");
        args = {"-d", "@DEFAULT_MONITOR@", "--format=float32le", "--rate=" + QString::number(kRate),
                "--channels=2", "--latency-msec=20"};
    }
    if (exe.isEmpty()) {
        qWarning().noquote() << "[AUDIO] pw-record / parec bulunamadı; ses tepkili wallpaper'lar sessiz kalacak";
        return;
    }
    m_proc = new QProcess(this);
    m_proc->setProcessChannelMode(QProcess::SeparateChannels);
    m_proc->setStandardErrorFile(QProcess::nullDevice());
    connect(m_proc, &QProcess::readyReadStandardOutput, this, &WeAudio::onData);
    connect(m_proc, &QProcess::finished, this, [this](int code) {
        qWarning().noquote() << "[AUDIO] yakalama kapandı, kod" << code;
        m_proc->deleteLater();
        m_proc = nullptr;
        if (m_refs > 0 && m_attempt == 0) {   // pw-record olmadıysa parec ile tekrar dene
            m_attempt = 1;
            QTimer::singleShot(500, this, [this]() { if (m_refs > 0) start(); });
        }
    });
    m_proc->start(exe, args);
    qInfo().noquote() << "[AUDIO] ses yakalama başlatıldı:" << QFileInfo(exe).fileName();
}

void WeAudio::stop() {
    m_frameTimer.stop();
    m_fakeTimer.stop();
    m_fake = false;
    if (m_proc) {
        m_proc->disconnect(this);
        m_proc->kill();
        m_proc->waitForFinished(500);
        m_proc->deleteLater();
        m_proc = nullptr;
    }
    std::fill(std::begin(m_raw), std::end(m_raw), 0.f);
    std::fill(std::begin(m_env), std::end(m_env), 0.f);
    std::fill(std::begin(m_s1), std::end(m_s1), 0.f);
    std::fill(std::begin(m_s2), std::end(m_s2), 0.f);
    for (auto &a : m_out64) std::fill(std::begin(a), std::end(a), 0.f);
    for (auto &a : m_out32) std::fill(std::begin(a), std::end(a), 0.f);
    for (auto &a : m_out16) std::fill(std::begin(a), std::end(a), 0.f);
    qInfo().noquote() << "[AUDIO] ses yakalama durduruldu";
}

void WeAudio::onData() {
    m_buf += m_proc->readAllStandardOutput();
    const int frameBytes = 2 * int(sizeof(float));
    int frames = int(m_buf.size() / frameBytes);
    if (frames <= 0) return;
    // Gecikme birikmesin: birden çok analiz bloğu biriktiyse yalnız son ikisini işle
    const int keep = 2 * kFill;
    int skip = 0;
    if (frames > keep) { skip = frames - keep; m_fill = 0; }
    feed(reinterpret_cast<const float *>(m_buf.constData()) + skip * 2, frames - skip);
    m_buf.remove(0, frames * frameBytes);
}

void WeAudio::feed(const float *s, int frames) {
    for (int i = 0; i < frames; ++i) {
        for (int ch = 0; ch < 2; ++ch) {
            const float re = s[i * 2 + ch] * 127.f + 127.f;   // WE: x·127+127, im = 1/re (asm ile doğrulandı)
            m_in[ch][m_fill] = cf(re, 1.f / re);
        }
        if (++m_fill == kFill) { analyze(); m_fill = 0; }
    }
}

void WeAudio::analyze() {
    static thread_local std::vector<cf> out(kN);
    const float scale = kVolume * 0.001f * (float(kBins) / (float(kN) * 0.5f));
    for (int ch = 0; ch < 2; ++ch) {
        fft().run(m_in[ch].data(), out.data());
        float *raw = m_raw + ch * 64;
        std::fill(raw, raw + 64, 0.f);
        int band = 0;
        for (int k = 1; k < kBins; ++k) {
            float m2 = std::norm(out[k]);
            if (!std::isfinite(m2)) m2 = 0.f;
            const float t = float(k - 1) / float(kBins - 1);
            int b = int(std::pow(t, kExp) * 64.f) & 63;      // t=1 → 64&63 = 0 (WE'de de böyle)
            band = std::min(band + 1, b);
            const float w = kTilt - std::cos(t * float(M_PI)) * (1.f - kTilt);
            const float v = w * m2;
            const float mag = v < 0.f ? 0.f : std::sqrt(v);
            raw[band] = std::max(raw[band], mag);
        }
        for (int i = 0; i < 64; ++i) raw[i] *= scale;
    }
}

void WeAudio::frame() {
    const float dt = std::min(1.f, float(m_frameClock.restart()) / 1000.f);
    // 16 grup (8'er bant; 0-7 sol, 8-15 sağ) ve tepe
    float gmax[16], peak = 0.f;
    for (int g = 0; g < 16; ++g) {
        float m = 0.f;
        for (int i = 0; i < 8; ++i) m = std::max(m, m_raw[g * 8 + i]);
        gmax[g] = m;
        peak = std::max(peak, m);
    }
    const bool silent = peak < 0.0001f;
    if (m_env[0] <= 0.0001f && !silent) std::fill(std::begin(m_env), std::end(m_env), 1.f);
    for (int g = 0; g < 16; ++g) {
        const float target = std::max(gmax[g], peak * 0.333f);
        const float d = target - m_env[g];
        if (std::fabs(d) <= 0.0001f) m_env[g] = target;
        else m_env[g] += std::min(std::fabs(d), dt) * (d > 0.f ? 1.f : -0.5f);
    }
    float out[128];
    if (silent) {
        std::fill(std::begin(out), std::end(out), 0.f);
    } else {
        const float a = std::min(dt * 20.f, 1.f);
        const float up = std::min(dt * 40.f, 1.f), down = std::max(dt * -40.f, -1.f);
        for (int i = 0; i < 128; ++i) {
            const float n = m_raw[i] / std::max(m_env[i / 8], 0.001f);
            m_s1[i] += (n - m_s1[i]) * a;
            float d = m_s1[i] - m_s2[i];
            d = d > 0.f ? std::min(d, up) : std::max(d, down);
            out[i] = m_s2[i] + d;
            m_s2[i] = out[i];
        }
    }
    for (int i = 0; i < 64; ++i) {
        m_out64[0][i] = out[i];
        m_out64[1][i] = out[64 + i];
        m_out64[2][i] = (out[i] + out[64 + i]) * 0.5f;
    }
    for (int c = 0; c < 3; ++c) {
        for (int j = 0; j < 32; ++j) m_out32[c][j] = std::max(m_out64[c][2 * j], m_out64[c][2 * j + 1]);
        for (int j = 0; j < 16; ++j) m_out16[c][j] = std::max(m_out32[c][2 * j], m_out32[c][2 * j + 1]);
    }
    static const bool dbg = qEnvironmentVariableIsSet("WE_AUDIO_DEBUG");
    if (dbg) {
        static QElapsedTimer t; if (!t.isValid()) t.start();
        if (t.elapsed() > 1000) {
            t.restart();
            QStringList v; for (float x : m_out16[2]) v << QString::number(x, 'f', 2);
            qInfo().noquote() << "[AUDIO] tepe" << peak << "zarf" << m_env[0] << m_env[7] << "| ort16:" << v.join(' ');
        }
    }
    emit updated();
}

void WeAudio::fakeTick() {
    // ~10 ms'lik yapay müzik: 2 Hz bas vuruşu (60 Hz), sürekli 440/880 Hz tonları ve hafif gürültü
    const int frames = kRate / 100;
    std::vector<float> s(frames * 2);
    for (int i = 0; i < frames; ++i, ++m_fakeSamples) {
        const double t = double(m_fakeSamples) / kRate;
        const double beat = std::exp(-8.0 * std::fmod(t, 0.5));
        const double v = 0.6 * beat * std::sin(2 * M_PI * 60 * t)
                       + 0.15 * std::sin(2 * M_PI * 440 * t) + 0.08 * std::sin(2 * M_PI * 880 * t + 1.0)
                       + 0.02 * (double((m_fakeSamples * 1103515245LL + 12345) & 0xffff) / 65535.0 - 0.5);
        s[i * 2] = float(v);
        s[i * 2 + 1] = float(v * 0.8);
    }
    feed(s.data(), frames);
}

QVector<float> WeAudio::spectrum(int n, int channel) const {
    channel = qBound(0, channel, 2);
    const float *src = n <= 16 ? m_out16[channel] : n <= 32 ? m_out32[channel] : m_out64[channel];
    const int len = n <= 16 ? 16 : n <= 32 ? 32 : 64;
    return QVector<float>(src, src + len);
}
