// we_audio.h — Sistem sesinin frekans spektrumu (WE'nin ses tepkili wallpaper'ları için).
//
// WE'nin kuralı birebir:
//   1) Analiz (her 1280 örnekte bir): N=1920 kompleks FFT, girdi re = x·127+127, im = 1/re; bin 1..639
//      -> 64 bant (üs 0.25 eşlemesi, bant içinde max), yüksek frekans eğimi 0.501−0.499·cos, ölçek
//      0.001·640/960.
//   2) Her karede: 16 grupluk otomatik kazanç zarfı (+1/s yükselir, −0.5/s düşer, taban tepe/3) ile
//      normalize, üstel yumuşatma (dt·20) + eğim sınırı (dt·40). average = (L+R)/2; 32/16 = çiftlerin max'ı.
// Ham PCM: pw-record (varsayılan çıkışın monitörü, float32 44.1 kHz stereo); olmazsa parec.
// Kullanan yoksa yakalama çalışmaz: acquire()/release() referans sayar.
// WE_AUDIO_TEST=1: yakalama yerine yapay müzik (bas vuruşu + tonlar) aynı hattan geçirilir.
#pragma once

#include <QObject>
#include <QProcess>
#include <QVector>
#include <QElapsedTimer>
#include <QTimer>
#include <complex>
#include <vector>

class WeAudio : public QObject {
    Q_OBJECT
public:
    static WeAudio *instance();

    void acquire();
    void release();
    bool running() const { return m_fake || (m_proc && m_proc->state() != QProcess::NotRunning); }

    // n: 16 / 32 / 64. channel: 0 sol, 1 sağ, 2 ortalama
    QVector<float> spectrum(int n, int channel) const;

signals:
    void updated();

private:
    explicit WeAudio(QObject *parent = nullptr);
    void start();
    void stop();
    void onData();
    void feed(const float *interleaved, int frames);   // stereo float örnekler
    void analyze();                                    // WE ses iş parçacığı: ham 64 bant
    void frame();                                      // WE render döngüsü: AGC + yumuşatma
    void fakeTick();

    QProcess *m_proc = nullptr;
    int m_refs = 0;
    int m_attempt = 0;                // 0: pw-record, 1: parec
    bool m_fake = false;
    QByteArray m_buf;

    // Analiz durumu
    std::vector<std::complex<float>> m_in[2];   // N; [1280..N) hep (127, 1/127)
    int m_fill = 0;
    float m_raw[128] = {};                       // L64, R64 (iş parçacığının çıktısı)

    // Kare durumu
    QTimer m_frameTimer;
    QElapsedTimer m_frameClock;
    float m_env[16] = {};
    float m_s1[128] = {}, m_s2[128] = {};
    float m_out64[3][64] = {}, m_out32[3][32] = {}, m_out16[3][16] = {};

    // Sahte ses
    QTimer m_fakeTimer;
    double m_fakePhase = 0;
    qint64 m_fakeSamples = 0;
};
