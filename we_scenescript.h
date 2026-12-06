// we_scenescript.h — Katman özelliklerine bağlı SceneScript'lerin çalışma ortamı.
//
// WE'de bir objenin özelliği (visible, origin, scale, angles, alpha, color) bir script'e
// bağlanabilir: script'in init() fonksiyonu bir kez, update(value) her karede çağrılır.
// Script'ler thisLayer / thisScene / engine nesneleri üzerinden sahneyi değiştirir:
//   - thisLayer.origin/scale/angles/alpha/visible/color okuma-yazma (QML katmanına yansır)
//   - thisScene.createLayer(model) ile yeni görsel katman, sortLayer/getLayerIndex ile sıralama
//   - engine.registerAudioBuffers(n) ile ses spektrumu (we_audio.cpp, WE spektrum hattı)
// Ses görselleştiricileri (çember/çubuk) bu yolla çalışır.
//
// Tek bir QJSEngine içinde her script kendi fonksiyon kapsamında çalışır. Dosya/ağ erişimi yok.
#pragma once

#include <QObject>
#include <QJSEngine>
#include <QPointer>
#include <QVariantList>
#include <QElapsedTimer>
#include <QHash>
#include <QSet>
#include <memory>
#include <vector>

class WeSceneScripts : public QObject {
    Q_OBJECT
    // createScriptLayer(model, workshopId) fonksiyonu olan QML öğesi (yeni katman fabrikası)
    Q_PROPERTY(QObject *layerFactory MEMBER m_factory)
public:
    explicit WeSceneScripts(QObject *parent = nullptr);
    ~WeSceneScripts() override;

    // QML'den
    Q_INVOKABLE void clear();
    Q_INVOKABLE int addLayer(QObject *item);
    Q_INVOKABLE void addAnimation(QObject *item, const QString &property, const QVariantMap &data);
    // Efekt (ShaderEffect) uniform'una bağlı script ya da keyframe animasyonu.
    // data: {script, scriptProps} veya {animation...}; type: float/vec2/vec3/vec4
    Q_INVOKABLE void addUniformBinding(QObject *effectItem, const QString &uniform, const QString &type, const QVariantMap &data);
    // İmleç: canvas (dünya, y yukarı) ve ekran (0..1) konumu; input.cursor* için
    Q_INVOKABLE void setCursor(double worldX, double worldY, double screenX, double screenY);
    // Fare olayı: name = cursorDown | cursorUp | cursorClick | cursorMove (WE SceneScript export'ları)
    Q_INVOKABLE void cursorEvent(const QString &name, double worldX, double worldY, double screenX, double screenY);
    Q_INVOKABLE void addScript(QObject *item, const QString &property, const QString &script, const QVariantMap &scriptProps);
    Q_INVOKABLE void start();                 // tüm init()'leri çalıştır
    // Proje özellikleri (project.json general.properties -> {ad: değer}); engine.userProperties olur ve
    // start()'ta her script'in applyUserProperties(userProperties) fonksiyonu çağrılır (WE gibi)
    Q_INVOKABLE void setUserProperties(const QVariantMap &props);
    Q_INVOKABLE void tick(double dtSeconds);  // engine.* güncelle, ses tamponlarını doldur, update()'leri çağır
    Q_INVOKABLE bool hasScripts() const { return !m_scripts.empty() || !m_anims.empty(); }

    // JS'ten (__host)
    Q_INVOKABLE QVariant getProp(int id, const QString &name) const;
    Q_INVOKABLE QVariantMap layerProps(int id) const;
    Q_INVOKABLE void setProp(int id, const QString &name, const QVariant &value);
    Q_INVOKABLE void setPropJs(int id, const QString &name, const QVariant &value);
    Q_INVOKABLE int layerIndex(int id) const;
    Q_INVOKABLE void sortLayer(int id, int index);
    Q_INVOKABLE int createLayer(const QString &model, const QString &workshopId);
    Q_INVOKABLE int findLayer(const QString &name) const;
    Q_INVOKABLE int layerCount() const { return int(m_layers.size()); }
    Q_INVOKABLE QVariantList spectrum(int n, int channel) const;
    Q_INVOKABLE void useAudio();
    void useMedia();
    void dispatchMedia(const QString &event);

private:
    struct Script {
        int layerId;
        QPointer<QObject> target;   // doluysa: efekt uniform'u (layerId kullanılmaz)
        QString uniformType;
        QString property;
        QJSValue init, update;
        QHash<QString, QJSValue> media;   // mediaPlaybackChanged vb.
        QHash<QString, QJSValue> cursor;  // cursorDown/Up/Click/Move
        QJSValue applyUserProps;
        bool failed = false;
    };
    QObject *layer(int id) const;
    void reportError(Script &s, const QJSValue &err, const char *where);
    QVariant scriptValueOf(const Script &s) const;
    void applyScriptResult(Script &s, const QJSValue &r);
    static QVariant uniformToList(const QVariant &v);
    static void setUniform(QObject *o, const QString &name, const QString &type, const QVariantList &v);

    std::unique_ptr<QJSEngine> m_engine;
    std::vector<QPointer<QObject>> m_layers;
    // Katman başına özellik önbelleği: varsayılanlar addLayer'da layerData'dan bir kez okunur,
    // script'in yazdıkları da burada tutulur (getProp her karede QML'den büyük layerData
    // haritasını kopyalıyordu; 64 çubuklu görselleştiricide GUI %90+).
    struct LayerState { QVariantMap props; QSet<QString> written; };
    std::vector<LayerState> m_state;
    std::vector<Script> m_scripts;
    struct Anim { int layerId; QString property; QVariantList base; std::shared_ptr<void> anim;
                  QPointer<QObject> target; QString uniformType; };
    std::vector<Anim> m_anims;
    QObject *m_factory = nullptr;
    bool m_audio = false;
    bool m_media = false;
    bool m_inJsSet = false;
    bool m_started = false;
    double m_runtime = 0;
    int m_sortCounter = 0;
};
