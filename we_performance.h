// we_performance.h — Performans ayarları (WE'nin "Performance" sekmesi gibi): başka bir pencere tam
// ekran / ekranı kaplamış / odaktayken ya da ekran kapalıyken o monitörün duvar kağıdı sürdürülür,
// susturulur veya duraklatılır. FPS sınırı da buradan ayarlanır (ortak kare saati, we_frameclock.h).
//
// Pencere durumu Hyprland'ın IPC soketinden (j/monitors, j/clients) okunur; tüm kurallar "sürdür"
// ise hiç sorgu yapılmaz. Hyprland yoksa kurallar etkisizdir (FPS sınırı yine çalışır).
#pragma once

#include <QObject>
#include <QVariantMap>
#include <QJsonArray>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>
#include <functional>

// Öğenin duvar kağıdı penceresi duraklatılmış mı (WallpaperOutput.qml: "wePaused")
inline bool weItemPaused(const QQuickItem *item) {
    const QQuickWindow *w = item ? item->window() : nullptr;
    return w && w->property("wePaused").toBool();
}

class WePerformance : public QObject {
    Q_OBJECT
    Q_PROPERTY(int fps READ fps WRITE setFps NOTIFY fpsChanged)
    Q_PROPERTY(int fullscreenAction READ fullscreenAction WRITE setFullscreenAction NOTIFY rulesChanged)
    Q_PROPERTY(int maximizedAction READ maximizedAction WRITE setMaximizedAction NOTIFY rulesChanged)
    Q_PROPERTY(int focusedAction READ focusedAction WRITE setFocusedAction NOTIFY rulesChanged)
    Q_PROPERTY(bool pauseOnDisplayOff READ pauseOnDisplayOff WRITE setPauseOnDisplayOff NOTIFY rulesChanged)
    // Ekran adı -> o anki eylem (Action)
    Q_PROPERTY(QVariantMap actions READ actions NOTIFY actionsChanged)
    Q_PROPERTY(bool windowRulesAvailable READ windowRulesAvailable NOTIFY availabilityChanged)
public:
    enum Action { Keep = 0, Mute = 1, Pause = 2 };
    struct Rules {
        int fullscreen = Pause;
        int maximized = Keep;
        int focused = Keep;
        bool displayOff = true;
        bool any() const { return fullscreen || maximized || focused || displayOff; }
    };

    explicit WePerformance(QObject *parent = nullptr);

    // Pencere izlemeyi başlatır (render testinde çağrılmaz)
    void start();

    int fps() const;
    void setFps(int f);
    int fullscreenAction() const { return m_rules.fullscreen; }
    int maximizedAction() const { return m_rules.maximized; }
    int focusedAction() const { return m_rules.focused; }
    bool pauseOnDisplayOff() const { return m_rules.displayOff; }
    void setFullscreenAction(int a) { setRule(m_rules.fullscreen, a, "performance/fullscreen"); }
    void setMaximizedAction(int a) { setRule(m_rules.maximized, a, "performance/maximized"); }
    void setFocusedAction(int a) { setRule(m_rules.focused, a, "performance/focused"); }
    void setPauseOnDisplayOff(bool on);
    QVariantMap actions() const { return m_actions; }
    bool windowRulesAvailable() const { return m_available; }

    // hyprctl'in monitors/clients JSON'undan ekran başına eylem; ownPid: kendi pencerelerimiz sayılmaz
    static QVariantMap evaluate(const QJsonArray &monitors, const QJsonArray &clients,
                                const Rules &rules, qint64 ownPid);

signals:
    void fpsChanged();
    void rulesChanged();
    void actionsChanged();
    void availabilityChanged();

private:
    void setRule(int &field, int value, const char *key);
    void rulesUpdated();
    void poll();
    void request(const QByteArray &cmd, std::function<void(bool, const QByteArray &)> done);
    void setActions(const QVariantMap &a);
    void setAvailable(bool a);
    static QString findSocket();

    Rules m_rules;
    QVariantMap m_actions;
    QTimer m_timer;
    QString m_socket;
    bool m_started = false;
    bool m_busy = false;
    bool m_available = true;
};
