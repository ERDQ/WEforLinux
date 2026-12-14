// we_frameclock.h — Duvar kağıdının ortak kare saati.
//
// Qt Quick animasyonları (NumberAnimation, FrameAnimation, afterAnimating) ekran tazeleme hızında
// çalışır: 180 Hz bir monitörde duvar kağıdı saniyede 180 kare çiziyor, partikül/script/puppet
// simülasyonları da 180 kez çalışıyordu (CPU 3 kat). WE'de olduğu gibi tek bir sabit hızlı saat:
// her şey bu saatle ilerler, ekrana da sadece bu hızda yeni kare gider.
// Hız: WE_FPS ortam değişkeni ya da ayarlar (render/fps), varsayılan 60.
#pragma once

#include <QObject>
#include <QTimer>
#include <QElapsedTimer>

class WeFrameClock : public QObject {
    Q_OBJECT
    Q_PROPERTY(int fps READ fps WRITE setFps NOTIFY fpsChanged)
    Q_PROPERTY(double time READ time NOTIFY tick)
public:
    static WeFrameClock *instance() {
        static WeFrameClock *c = new WeFrameClock;
        return c;
    }
    int fps() const { return m_fps; }
    void setFps(int f) {
        f = qBound(5, f, 240);
        if (f == m_fps) return;
        m_fps = f;
        m_timer.setInterval(1000 / m_fps);
        emit fpsChanged();
    }
    double time() const { return m_time; }

signals:
    void tick(double dt);   // saniye
    void fpsChanged();

private:
    WeFrameClock() {
        bool ok = false;
        const int env = qEnvironmentVariableIntValue("WE_FPS", &ok);
        m_fps = ok ? qBound(5, env, 240) : 60;
        m_timer.setTimerType(Qt::PreciseTimer);
        m_timer.setInterval(1000 / m_fps);
        connect(&m_timer, &QTimer::timeout, this, [this]() {
            const qint64 now = m_clock.elapsed();
            const double dt = m_last < 0 ? 0.0 : qMin(0.1, (now - m_last) / 1000.0);
            m_last = now;
            m_time += dt;
            emit tick(dt);
        });
        m_clock.start();
        m_timer.start();
    }
    QTimer m_timer;
    QElapsedTimer m_clock;
    qint64 m_last = -1;
    double m_time = 0;
    int m_fps = 60;
};
