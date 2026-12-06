// we_performance.cpp — bkz. we_performance.h
#include "we_performance.h"
#include "we_frameclock.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QSettings>
#include <QDebug>
#include <memory>

WePerformance::WePerformance(QObject *parent) : QObject(parent) {
    QSettings s("wallpaper-engine", "settings");
    m_rules.fullscreen = qBound(0, s.value("performance/fullscreen", m_rules.fullscreen).toInt(), 2);
    m_rules.maximized = qBound(0, s.value("performance/maximized", m_rules.maximized).toInt(), 2);
    m_rules.focused = qBound(0, s.value("performance/focused", m_rules.focused).toInt(), 2);
    m_rules.displayOff = s.value("performance/displayOff", m_rules.displayOff).toBool();
    m_timer.setInterval(500);
    connect(&m_timer, &QTimer::timeout, this, &WePerformance::poll);
    connect(WeFrameClock::instance(), &WeFrameClock::fpsChanged, this, &WePerformance::fpsChanged);
}

void WePerformance::start() {
    m_started = true;
    rulesUpdated();
}

int WePerformance::fps() const { return WeFrameClock::instance()->fps(); }

void WePerformance::setFps(int f) {
    if (f == fps()) return;
    WeFrameClock::instance()->setFps(f);
    QSettings("wallpaper-engine", "settings").setValue("render/fps", fps());
}

void WePerformance::setRule(int &field, int value, const char *key) {
    value = qBound(0, value, 2);
    if (field == value) return;
    field = value;
    QSettings("wallpaper-engine", "settings").setValue(key, value);
    emit rulesChanged();
    rulesUpdated();
}

void WePerformance::setPauseOnDisplayOff(bool on) {
    if (m_rules.displayOff == on) return;
    m_rules.displayOff = on;
    QSettings("wallpaper-engine", "settings").setValue("performance/displayOff", on);
    emit rulesChanged();
    rulesUpdated();
}

void WePerformance::rulesUpdated() {
    if (!m_started) return;
    if (m_rules.any()) {
        if (!m_timer.isActive()) m_timer.start();
        poll();
    } else {
        m_timer.stop();
        setActions({});
    }
}

QString WePerformance::findSocket() {
    const QString base = qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr";
    const QString sig = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    if (!sig.isEmpty()) {
        const QString p = base + "/" + sig + "/.socket.sock";
        if (QFileInfo::exists(p)) return p;
    }
    // Otomatik başlatmada değişken olmayabilir: en yeni örneğin soketi
    const QFileInfoList dirs = QDir(base).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);
    for (const QFileInfo &d : dirs) {
        const QString p = d.absoluteFilePath() + "/.socket.sock";
        if (QFileInfo::exists(p)) return p;
    }
    return {};
}

void WePerformance::request(const QByteArray &cmd, std::function<void(bool, const QByteArray &)> done) {
    auto *sock = new QLocalSocket(this);
    auto data = std::make_shared<QByteArray>();
    auto finished = std::make_shared<bool>(false);
    auto finish = [sock, data, finished, done](bool ok) {
        if (*finished) return;
        *finished = true;
        *data += sock->readAll();
        sock->disconnect();
        sock->abort();
        sock->deleteLater();
        done(ok && !data->isEmpty(), *data);
    };
    connect(sock, &QLocalSocket::connected, sock, [sock, cmd]() { sock->write(cmd); });
    connect(sock, &QLocalSocket::readyRead, sock, [sock, data]() { *data += sock->readAll(); });
    // Hyprland yanıtı yazıp bağlantıyı kapatır
    connect(sock, &QLocalSocket::disconnected, sock, [finish]() { finish(true); });
    connect(sock, &QLocalSocket::errorOccurred, sock, [finish](QLocalSocket::LocalSocketError e) {
        finish(e == QLocalSocket::PeerClosedError);
    });
    QTimer::singleShot(1000, sock, [finish]() { finish(false); });
    sock->connectToServer(m_socket);
}

void WePerformance::poll() {
    if (m_busy) return;
    if (m_socket.isEmpty()) m_socket = findSocket();
    if (m_socket.isEmpty()) { setAvailable(false); setActions({}); return; }
    m_busy = true;
    auto fail = [this]() {
        m_busy = false;
        m_socket.clear();   // Hyprland yeniden başlamış olabilir
        setAvailable(false);
        setActions({});
    };
    request("j/monitors", [this, fail](bool ok, const QByteArray &mon) {
        const QJsonDocument md = QJsonDocument::fromJson(mon);
        if (!ok || !md.isArray()) { fail(); return; }
        request("j/clients", [this, fail, md](bool ok2, const QByteArray &cl) {
            const QJsonDocument cd = QJsonDocument::fromJson(cl);
            if (!ok2 || !cd.isArray()) { fail(); return; }
            m_busy = false;
            setAvailable(true);
            if (m_rules.any())
                setActions(evaluate(md.array(), cd.array(), m_rules, QCoreApplication::applicationPid()));
        });
    });
}

QVariantMap WePerformance::evaluate(const QJsonArray &monitors, const QJsonArray &clients,
                                    const Rules &rules, qint64 ownPid) {
    QVariantMap out;
    for (const QJsonValue &mv : monitors) {
        const QJsonObject m = mv.toObject();
        const int monitorId = m.value("id").toInt(-1);
        const int workspace = m.value("activeWorkspace").toObject().value("id").toInt();
        const int special = m.value("specialWorkspace").toObject().value("id").toInt();   // 0: açık değil
        int action = Keep;
        if (rules.displayOff && !m.value("dpmsStatus").toBool(true)) action = Pause;
        for (const QJsonValue &cv : clients) {
            const QJsonObject c = cv.toObject();
            if (c.value("monitor").toInt(-2) != monitorId) continue;
            if (!c.value("mapped").toBool(true) || c.value("hidden").toBool()) continue;
            if (qint64(c.value("pid").toDouble()) == ownPid) continue;
            const int ws = c.value("workspace").toObject().value("id").toInt();
            if (ws != workspace && !(special != 0 && ws == special)) continue;
            // Hyprland: 0 yok, 1 ekranı kaplamış (maximize), 2 tam ekran, 3 ikisi
            const int fs = c.value("fullscreen").toInt();
            if (fs >= 2) action = qMax(action, rules.fullscreen);
            else if (fs == 1) action = qMax(action, rules.maximized);
            if (c.value("focusHistoryID").toInt(-1) == 0) action = qMax(action, rules.focused);
        }
        out.insert(m.value("name").toString(), action);
    }
    return out;
}

void WePerformance::setActions(const QVariantMap &a) {
    if (a == m_actions) return;
    static const char *names[] = {"sürdür", "sustur", "duraklat"};
    QStringList log;
    for (auto it = a.begin(); it != a.end(); ++it)
        log << it.key() + ": " + QString::fromUtf8(names[qBound(0, it.value().toInt(), 2)]);
    qInfo().noquote() << "[PERF]" << (log.isEmpty() ? QStringLiteral("kurallar kapalı") : log.join(", "));
    m_actions = a;
    emit actionsChanged();
}

void WePerformance::setAvailable(bool a) {
    if (a == m_available) return;
    m_available = a;
    if (!a) qWarning().noquote() << "[PERF] Hyprland soketine ulaşılamadı; pencere kuralları etkisiz";
    emit availabilityChanged();
}
