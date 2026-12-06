#pragma once
// SceneScript çalıştırıcı (yalnızca metin objeleri için, şimdilik).
//
// DOĞRULANDI (gerçek sahne): saat/tarih script'leri düz JavaScript'tir: ES modül
// biçimli ("export function update(value)"), bir createScriptProperties() oluşturucusu
// ve standart Date kullanırlar. QJSEngine bunları çalıştırabilir.
//
// KAPSAM DIŞI: WE'ye özgü modüller (import * as WEColor ...), thisScene/engine'in
// gerçek davranışı (burada sadece boş taslaklar var), ses verisi, kullanıcı girdisi.
// Bir script hata verirse çağıran taraf başlangıç değerini göstermeye devam eder.
//
// GÜVENLİK: QJSEngine'de dosya/ağ erişimi yoktur (console dışında uzantı kurulmaz).
// DOĞRULANMADI: sonsuz döngülü bir script'e karşı zaman aşımı yok.
#include <QJSEngine>
#include <QJSValue>
#include <QJsonDocument>
#include <QCryptographicHash>
#include <unordered_map>
#include <string>
#include <QRegularExpression>
#include <QVariantMap>
#include <QDebug>
#include <memory>

class SceneScriptRunner {
public:
    // Script'in update(initial) sonucunu döndürür. Başarısızsa initial.
    QString evalText(const QString &script, const QVariantMap &props, const QString &initial) {
        const QString key = QString::fromLatin1(QCryptographicHash::hash(
            script.toUtf8() + QJsonDocument::fromVariant(props).toJson(QJsonDocument::Compact),
            QCryptographicHash::Sha1).toHex());
        const std::string skey = key.toStdString();
        auto it = m_cache.find(skey);
        if (it == m_cache.end()) {
            auto fresh = std::make_unique<Entry>();
            fresh->engine = std::make_unique<QJSEngine>();
            fresh->ok = setup(*fresh->engine, script, props, &fresh->error);
            if (!fresh->ok) qWarning().noquote() << "[SCRIPT] metin script'i yüklenemedi:" << fresh->error;
            it = m_cache.emplace(skey, std::move(fresh)).first;
        }
        Entry *e = it->second.get();
        if (!e->ok) return initial;
        QJSValue upd = e->engine->globalObject().property("update");
        if (!upd.isCallable()) return initial;
        const QJSValue r = upd.call({QJSValue(initial)});
        if (r.isError()) {
            if (!e->warned) { e->warned = true; qWarning().noquote() << "[SCRIPT] update() hatası:" << r.toString(); }
            return initial;
        }
        return (r.isString() || r.isNumber()) ? r.toString() : initial;
    }

private:
    struct Entry { std::unique_ptr<QJSEngine> engine; bool ok = false; bool warned = false; QString error; };
    std::unordered_map<std::string, std::unique_ptr<Entry>> m_cache;

    static QString preamble() {
        return QStringLiteral(R"JS(
var console = { log: function(){}, warn: function(){}, error: function(){} };
function Vec2(x, y) { this.x = x || 0; this.y = y || 0; }
function Vec3(x, y, z) { this.x = x || 0; this.y = y || 0; this.z = z || 0; }
function Vec4(x, y, z, w) { this.x = x || 0; this.y = y || 0; this.z = z || 0; this.w = w || 0; }
var WEColor = {}; var WEMath = {};
var shared = {};
var input = { cursorPosition: new Vec2(), cursorWorldPosition: new Vec3(), cursorLeftDown: false, cursorRightDown: false };
var thisLayer = { origin: new Vec3(), scale: new Vec3(1, 1, 1), angles: new Vec3(), size: new Vec2(),
                  alpha: 1, visible: true, color: new Vec3(1, 1, 1), parallaxDepth: new Vec2(), text: '', name: '' };
var thisScene = { getLayerIndex: function(){ return 0; }, sortLayer: function(){}, createLayer: function(){ return thisLayer; },
                  getLayer: function(){ return thisLayer; }, enumerateLayers: function(){ return []; } };
var engine = { frametime: 1 / 60, runtime: 0, timeOfDay: 0, isDesktopDevice: true, isMobileDevice: false,
               isPortrait: false, isLandscape: true, userProperties: {}, AUDIO_RESOLUTION_16: 16, AUDIO_RESOLUTION_32: 32, AUDIO_RESOLUTION_64: 64,
               registerAudioBuffers: function(n) { var a = []; for (var i = 0; i < n; i++) a.push(0); return { average: a, left: a, right: a }; },
               openUserShortcut: function(){}, setTimeout: function(){}, setInterval: function(){} };
function createScriptProperties() {
  var props = {}; var b = {};
  function add(o) {
    if (o && o.name !== undefined) {
      var v = o.value;
      if (v === undefined && o.options && o.options.length) v = o.options[0].value;
      props[o.name] = v;
    }
    return b;
  }
  ['addCheckbox', 'addSlider', 'addText', 'addCombo', 'addColor', 'addFile', 'addTextInput'].forEach(function(n) { b[n] = add; });
  b.finish = function() { for (var k in __overrides) props[k] = __overrides[k]; return props; };
  return b;
}
)JS");
    }

    // ES modül sözdizimini düz script'e çevirir: "export " önekleri ve import satırları kaldırılır.
    static QString toPlainScript(QString s) {
        s.replace(QRegularExpression(R"(\bexport\s+(?=(let|var|const|function|class)\b))"), QString());
        s.replace(QRegularExpression(R"(^\s*import\b[^\n]*(\n|$))", QRegularExpression::MultilineOption), QString("\n"));
        return s;
    }

    static bool setup(QJSEngine &eng, const QString &script, const QVariantMap &props, QString *err) {
        eng.globalObject().setProperty("__overrides", eng.toScriptValue(props));
        QJSValue r = eng.evaluate(preamble(), "scenescript-preamble");
        if (r.isError()) { *err = "preamble: " + r.toString(); return false; }
        r = eng.evaluate(toPlainScript(script), "scenescript");
        if (r.isError()) { *err = r.toString(); return false; }
        return true;
    }
};
