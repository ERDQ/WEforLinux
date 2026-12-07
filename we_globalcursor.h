// we_globalcursor.h — Global imleç konumu (WE kuralı).
//
// WE (render döngüsü): her karede GetCursorPos ile GLOBAL imleç konumunu alır,
// ScreenToClient ile duvar kağıdı penceresine çevirir ve pencere boyutuna böler. İmleç bir pencerenin
// üstündeyken de duvar kağıdı fareyi izler (fare izleri, parallax, g_PointerPosition, script konumu).
// Tıklama ise ayrı: sol tuş yalnız imlecin altındaki pencere masaüstü/duvar kağıdıysa sayılır
// (WindowFromPoint) — bizde bu zaten yüzeydeki MouseArea ile oluyor.
//
// Wayland'de istemci global imleci okuyamaz; Hyprland IPC'nin "j/cursorpos" isteği kullanılır
// (mantıksal düzen koordinatı, QScreen::geometry ile aynı uzay). Hyprland yoksa valid=false kalır
// ve QML eski yola (yüzey üstündeki fare olayları) düşer. İstek asenkron, bir öncekisi bitmeden
// yenisi gönderilmez; yalnız QML poll() çağırdığında (sahne görünür ve duraklatılmamışken) çalışır.
#pragma once

#include <QObject>
#include <QLocalSocket>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFileInfo>

class WeGlobalCursor : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool valid READ valid NOTIFY changed)
    Q_PROPERTY(double x READ x NOTIFY changed)
    Q_PROPERTY(double y READ y NOTIFY changed)
public:
    static WeGlobalCursor *instance() {
        static WeGlobalCursor *c = new WeGlobalCursor;
        return c;
    }
    bool valid() const { return m_valid; }
    double x() const { return m_x; }
    double y() const { return m_y; }

    // Bir sonraki konumu iste (karede en fazla bir istek)
    Q_INVOKABLE void poll() {
        if (m_path.isEmpty() || m_sock) return;
        m_sock = new QLocalSocket(this);
        m_buf.clear();
        connect(m_sock, &QLocalSocket::connected, m_sock, [this]() { m_sock->write("j/cursorpos"); m_sock->flush(); });
        connect(m_sock, &QLocalSocket::readyRead, m_sock, [this]() { m_buf += m_sock->readAll(); });
        auto done = [this]() {
            if (!m_sock) return;
            m_buf += m_sock->readAll();
            const QJsonObject o = QJsonDocument::fromJson(m_buf).object();
            if (o.contains("x") && o.contains("y")) {
                const double nx = o.value("x").toDouble(), ny = o.value("y").toDouble();
                if (!m_valid || nx != m_x || ny != m_y) {
                    m_valid = true; m_x = nx; m_y = ny;
                    emit changed();
                }
            }
            m_sock->deleteLater();
            m_sock = nullptr;
        };
        connect(m_sock, &QLocalSocket::disconnected, this, done);
        connect(m_sock, &QLocalSocket::errorOccurred, this, [this, done](QLocalSocket::LocalSocketError) {
            if (m_sock && m_sock->state() == QLocalSocket::UnconnectedState) done();
        });
        m_sock->connectToServer(m_path);
    }

signals:
    void changed();

private:
    WeGlobalCursor() {
        const QString sig = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
        const QString rt = qEnvironmentVariable("XDG_RUNTIME_DIR");
        if (!sig.isEmpty() && !rt.isEmpty()) {
            const QString p = rt + "/hypr/" + sig + "/.socket.sock";
            if (QFileInfo::exists(p)) m_path = p;
        }
    }
    QString m_path;
    QLocalSocket *m_sock = nullptr;
    QByteArray m_buf;
    bool m_valid = false;
    double m_x = 0, m_y = 0;
};
