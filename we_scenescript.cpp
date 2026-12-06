// we_scenescript.cpp — bkz. we_scenescript.h
#include "we_scenescript.h"
#include "we_audio.h"
#include "we_media.h"
#include "we_keyframes.h"
#include <QJsonValue>
#include <QVector2D>
#include <QVector3D>
#include <QVector4D>

#include <QRegularExpression>
#include <QDebug>
#include <QDateTime>
#include <QVariantMap>
#include <algorithm>
#include <cmath>

namespace {

// WE SceneScript ortamının JS tarafı. Vec2/Vec3 WE'deki gibi değiştirilebilir sınıflar;
// tek sayıyla kurulunca tüm bileşenler o sayı olur (new Vec3(4) -> 4,4,4), başka bir
// vektörle kurulunca kopyalanır (new Vec3(vec2) -> x,y,0).
const char *kPreamble = R"JS(
var console = { log: function(){}, warn: function(){}, error: function(){} };
function __num(v, d) { return (typeof v === 'number' && isFinite(v)) ? v : d; }
class Vec2 {
  constructor(x, y) {
    if (x !== null && typeof x === 'object') { this.x = __num(x.x, 0); this.y = __num(x.y, 0); }
    else if (y === undefined) { this.x = __num(x, 0); this.y = this.x; }
    else { this.x = __num(x, 0); this.y = __num(y, 0); }
  }
  copy() { return new Vec2(this.x, this.y); }
  add(v) { return typeof v === 'number' ? new Vec2(this.x + v, this.y + v) : new Vec2(this.x + v.x, this.y + v.y); }
  subtract(v) { return typeof v === 'number' ? new Vec2(this.x - v, this.y - v) : new Vec2(this.x - v.x, this.y - v.y); }
  multiply(v) { return typeof v === 'number' ? new Vec2(this.x * v, this.y * v) : new Vec2(this.x * v.x, this.y * v.y); }
  divide(v) { return typeof v === 'number' ? new Vec2(this.x / v, this.y / v) : new Vec2(this.x / v.x, this.y / v.y); }
  length() { return Math.sqrt(this.x * this.x + this.y * this.y); }
  lengthSqr() { return this.x * this.x + this.y * this.y; }
  normalize() { var l = this.length() || 1; return new Vec2(this.x / l, this.y / l); }
  dot(v) { return this.x * v.x + this.y * v.y; }
  mix(v, t) { return new Vec2(this.x + (v.x - this.x) * t, this.y + (v.y - this.y) * t); }
  perpendicular() { return new Vec2(-this.y, this.x); }
  toString() { return this.x + ' ' + this.y; }
}
class Vec3 {
  constructor(x, y, z) {
    if (x !== null && typeof x === 'object') { this.x = __num(x.x, 0); this.y = __num(x.y, 0); this.z = __num(x.z, 0); }
    else if (y === undefined) { this.x = __num(x, 0); this.y = this.x; this.z = this.x; }
    else { this.x = __num(x, 0); this.y = __num(y, 0); this.z = __num(z, 0); }
  }
  copy() { return new Vec3(this.x, this.y, this.z); }
  add(v) { return typeof v === 'number' ? new Vec3(this.x + v, this.y + v, this.z + v) : new Vec3(this.x + v.x, this.y + v.y, this.z + __num(v.z, 0)); }
  subtract(v) { return typeof v === 'number' ? new Vec3(this.x - v, this.y - v, this.z - v) : new Vec3(this.x - v.x, this.y - v.y, this.z - __num(v.z, 0)); }
  multiply(v) { return typeof v === 'number' ? new Vec3(this.x * v, this.y * v, this.z * v) : new Vec3(this.x * v.x, this.y * v.y, this.z * __num(v.z, 1)); }
  divide(v) { return typeof v === 'number' ? new Vec3(this.x / v, this.y / v, this.z / v) : new Vec3(this.x / v.x, this.y / v.y, this.z / __num(v.z, 1)); }
  length() { return Math.sqrt(this.x * this.x + this.y * this.y + this.z * this.z); }
  lengthSqr() { return this.x * this.x + this.y * this.y + this.z * this.z; }
  normalize() { var l = this.length() || 1; return new Vec3(this.x / l, this.y / l, this.z / l); }
  dot(v) { return this.x * v.x + this.y * v.y + this.z * v.z; }
  cross(v) { return new Vec3(this.y * v.z - this.z * v.y, this.z * v.x - this.x * v.z, this.x * v.y - this.y * v.x); }
  mix(v, t) { return new Vec3(this.x + (v.x - this.x) * t, this.y + (v.y - this.y) * t, this.z + (v.z - this.z) * t); }
  toString() { return this.x + ' ' + this.y + ' ' + this.z; }
}
class Vec4 { constructor(x, y, z, w) { this.x = __num(x, 0); this.y = __num(y, this.x); this.z = __num(z, this.x); this.w = __num(w, this.x); } }
// class bildirimleri global nesneye eklenmez; script'ler ayrı evaluate() çağrılarında çalıştığı için
// açıkça global yap
var __global = (function() { return this; })(); __global.Vec2 = Vec2; __global.Vec3 = Vec3; __global.Vec4 = Vec4;
function __v3(a) { return a ? new Vec3(a[0], a[1], a[2]) : new Vec3(); }
function __v2(a) { return a ? new Vec2(a[0], a[1]) : new Vec2(); }
function __arr(v) { return (typeof v === 'number') ? [v, v, v] : [__num(v.x, 0), __num(v.y, 0), __num(v.z, 0)]; }
var __modules = {
  WEVector: {
    angleVector2: function(a) { var r = a * Math.PI / 180; return new Vec2(Math.cos(r), Math.sin(r)); },
    vectorAngle2: function(v) { return Math.atan2(v.y, v.x) * 180 / Math.PI; }
  },
  WEMath: {
    deg2rad: Math.PI / 180, rad2deg: 180 / Math.PI,
    lerp: function(a, b, t) { return a + (b - a) * t; }, mix: function(a, b, t) { return a + (b - a) * t; },
    clamp: function(v, a, b) { return Math.min(Math.max(v, a), b); },
    smoothStep: function(a, b, v) { var t = Math.min(Math.max((v - a) / (b - a), 0), 1); return t * t * (3 - 2 * t); }
  },
  WEColor: {
    hsv2rgb: function(c) { var h = (c.x % 1 + 1) % 1, s = c.y, v = c.z, i = Math.floor(h * 6), f = h * 6 - i,
      p = v * (1 - s), q = v * (1 - f * s), t = v * (1 - (1 - f) * s), m = [[v,t,p],[q,v,p],[p,v,t],[p,q,v],[t,p,v],[v,p,q]][i % 6];
      return new Vec3(m[0], m[1], m[2]); },
    rgb2hsv: function(c) { var r = c.x, g = c.y, b = c.z, mx = Math.max(r, g, b), mn = Math.min(r, g, b), d = mx - mn, h = 0;
      if (d > 0) { if (mx === r) h = ((g - b) / d) % 6; else if (mx === g) h = (b - r) / d + 2; else h = (r - g) / d + 4; h /= 6; if (h < 0) h += 1; }
      return new Vec3(h, mx > 0 ? d / mx : 0, mx); },
    normalizeColor: function(c) { return new Vec3(c.x / 255, c.y / 255, c.z / 255); },
    expandColor: function(c) { return new Vec3(c.x * 255, c.y * 255, c.z * 255); }
  }
};
var shared = {};
var MediaPlaybackEvent = { PLAYBACK_STOPPED: 0, PLAYBACK_PLAYING: 1, PLAYBACK_PAUSED: 2 };
var input = { cursorWorldPosition: new Vec3(), cursorScreenPosition: new Vec2(), cursorLeftDown: false };
var __audioBuffers = [];
var engine = {
  frametime: 1 / 60, runtime: 0, timeOfDay: 0, isDesktopDevice: function() { return true; },
  isMobileDevice: function() { return false; }, isWallpaper: function() { return true; },
  AUDIO_RESOLUTION_16: 16, AUDIO_RESOLUTION_32: 32, AUDIO_RESOLUTION_64: 64, userProperties: {},
  registerAudioBuffers: function(n) {
    n = (n === 16 || n === 32) ? n : 64;
    var b = { resolution: n, left: new Array(n).fill(0), right: new Array(n).fill(0), average: new Array(n).fill(0) };
    __audioBuffers.push(b); __host.useAudio(); return b;
  },
  setTimeout: function(f, ms) { __timers.push({ f: f, t: engine.runtime + (ms || 0) / 1000, r: 0 }); },
  setInterval: function(f, ms) { __timers.push({ f: f, t: engine.runtime + (ms || 0) / 1000, r: (ms || 16) / 1000 }); },
  openUserShortcut: function() {},
  // WE: engine.registerAsset(yol) -> thisScene.createLayer(...) için varlık tutamacı; yol yeterli
  registerAsset: function(p) { return p; }
};
var __timers = [];
// WE SceneScript localStorage: get/set/delete/clear, konum (LOCATION_GLOBAL/LOCATION_SCREEN) parametresi
// yok sayılır. Bellek içi; oturum boyunca saklanır.
var localStorage = (function() {
  var d = {};
  return {
    LOCATION_GLOBAL: 0, LOCATION_SCREEN: 1,
    get: function(k) { return Object.prototype.hasOwnProperty.call(d, k) ? d[k] : undefined; },
    set: function(k, v) { d[k] = v; },
    delete: function(k) { delete d[k]; },
    clear: function() { d = {}; }
  };
})();
function __fillAudio() {
  for (var i = 0; i < __audioBuffers.length; ++i) {
    var b = __audioBuffers[i], n = b.resolution;
    var l = __host.spectrum(n, 0), r = __host.spectrum(n, 1), a = __host.spectrum(n, 2);
    for (var k = 0; k < n; ++k) { b.left[k] = l[k]; b.right[k] = r[k]; b.average[k] = a[k]; }
  }
}
function __runTimers() {
  for (var i = __timers.length - 1; i >= 0; --i) {
    var t = __timers[i];
    if (engine.runtime >= t.t) { try { t.f(); } catch (e) {} if (t.r > 0) t.t += t.r; else __timers.splice(i, 1); }
  }
}
// Katman durumu JS tarafında önbellekli: okumalar C++'a gitmez, yazmalar sadece değer değişince
// gider (64 çubuklu görselleştiricide saniyede ~40 bin JS<->C++ çağrısı GUI'yi tıkıyordu).
// C++ tarafı (animasyonlar, update() dönüşleri) değiştirdiğinde __syncState ile güncellenir.
var __layerState = {};
function __state(id) { var s = __layerState[id]; if (!s) { s = __host.layerProps(id); __layerState[id] = s; } return s; }
function __syncState(id, p, v) { var s = __layerState[id]; if (s) s[p] = v; }
function __sameArr(a, b) { return a && b && a.length === b.length && a[0] === b[0] && a[1] === b[1] && a[2] === b[2]; }
function __makeLayer(id) {
  if (id < 0) return null;
  var L = { __id: id };
  ['origin', 'scale', 'angles', 'color'].forEach(function(p) {
    Object.defineProperty(L, p, { get: function() { return __v3(__state(id)[p]); },
                                  set: function(v) { var a = __arr(v), s = __state(id); if (__sameArr(s[p], a)) return; s[p] = a; __host.setPropJs(id, p, a); } });
  });
  ['alpha', 'visible', 'name', 'text'].forEach(function(p) {
    Object.defineProperty(L, p, { get: function() { return __state(id)[p]; },
                                  set: function(v) { var s = __state(id); if (s[p] === v) return; s[p] = v; __host.setPropJs(id, p, v); } });
  });
  Object.defineProperty(L, 'size', { get: function() { return __v2(__state(id).size); }, set: function() {} });
  // Kabul edilen ama henüz uygulanmayan özellikler
  var extra = { parallaxDepth: new Vec2(1, 1), alignment: 'center', perspective: false };
  Object.keys(extra).forEach(function(p) { var v = extra[p]; Object.defineProperty(L, p, { get: function() { return v; }, set: function(n) { v = n; } }); });
  L.getTextureAnimation = function() { return { play: function() {}, pause: function() {}, stop: function() {}, setFrame: function() {}, frameCount: 1 }; };
  L.getAnimation = function() { return null; };
  return L;
}
function __makeScene(info) {
  return {
    getLayerIndex: function(l) {
      if (typeof l === 'string') { var i = __host.findLayer(l); return i >= 0 ? __host.layerIndex(i) : -1; }
      return l && l.__id !== undefined ? __host.layerIndex(l.__id) : -1;
    },
    sortLayer: function(l, i) { if (l && l.__id !== undefined) __host.sortLayer(l.__id, i); },
    createLayer: function(path) { return __makeLayer(__host.createLayer(String(path), info.wid || '')); },
    getLayer: function(name) {
      var id = typeof name === 'number' ? name : __host.findLayer(String(name));
      if (id >= 0) return __makeLayer(id);
      // Katman olarak çizilmeyen objeler (ses, 3B model...): script'ler bunları çağırınca
      // (ör. .play()) çökmesin diye etkisiz bir vekil döner.
      if (typeof name !== 'string') return null;
      return { name: name, visible: true, alpha: 1, origin: new Vec3(), scale: new Vec3(1, 1, 1), angles: new Vec3(),
               color: new Vec3(1, 1, 1), play: function() {}, stop: function() {}, pause: function() {},
               isPlaying: function() { return false; }, getTextureAnimation: function() { return null; } };
    },
    getLayerCount: function() { return __host.layerCount(); },
    enumerateLayers: function() { var a = []; for (var i = 0; i < __host.layerCount(); ++i) a.push(__makeLayer(i)); return a; },
    destroyLayer: function(l) { if (l && l.__id !== undefined) __host.setProp(l.__id, 'visible', false); }
  };
}
function __makeProps(overrides) {
  var props = {}; var b = {};
  function add(o) {
    if (o && o.name !== undefined) {
      var v = o.value;
      if (v === undefined && o.options && o.options.length) v = o.options[0].value;
      if (typeof v === 'string' && /^-?[\d.]+( -?[\d.]+){2}$/.test(v.trim())) { var p = v.trim().split(/\s+/).map(Number); v = new Vec3(p[0], p[1], p[2]); }
      props[o.name] = v;
    }
    return b;
  }
  ['addCheckbox', 'addSlider', 'addText', 'addCombo', 'addColor', 'addFile', 'addTextInput', 'addDirectory'].forEach(function(n) { b[n] = add; });
  b.finish = function() { for (var k in overrides) { var v = overrides[k]; if (v !== null && v !== undefined) props[k] = v; } return props; };
  return b;
}
)JS";

// ES modül sözdizimini fonksiyon kapsamına uygun düz koda çevirir
QString toFunctionBody(QString s) {
    static const QRegularExpression starImport(R"(^\s*import\s+\*\s+as\s+(\w+)\s+from\s+['"]([^'"]+)['"]\s*;?)",
                                               QRegularExpression::MultilineOption);
    s.replace(starImport, "var \\1 = __modules['\\2'] || {};");
    static const QRegularExpression namedImport(R"(^\s*import\s*\{([^}]*)\}\s*from\s+['"]([^'"]+)['"]\s*;?)",
                                                QRegularExpression::MultilineOption);
    QRegularExpressionMatch m;
    while ((m = namedImport.match(s)).hasMatch()) {
        QString repl;
        for (QString part : m.captured(1).split(',', Qt::SkipEmptyParts)) {
            part = part.trimmed();
            const QStringList ab = part.split(QRegularExpression(R"(\s+as\s+)"));
            const QString src = ab.value(0).trimmed(), dst = ab.value(ab.size() - 1).trimmed();
            if (!dst.isEmpty()) repl += QString("var %1 = (__modules['%2'] || {})['%3'];").arg(dst, m.captured(2), src);
        }
        s.replace(m.capturedStart(), m.capturedLength(), repl);
    }
    static const QRegularExpression otherImport(R"(^\s*import\b[^\n]*$)", QRegularExpression::MultilineOption);
    s.replace(otherImport, QString());
    static const QRegularExpression exportKw(R"(\bexport\s+(?=(let|var|const|function|class|async)\b))");
    s.replace(exportKw, QString());
    return s;
}

QVariantList toList3(const QVariant &v, const QVariantList &def) {
    const QVariantList l = v.toList();
    return l.size() >= 3 ? l : def;
}

} // namespace

WeSceneScripts::WeSceneScripts(QObject *parent) : QObject(parent) { clear(); }

WeSceneScripts::~WeSceneScripts() {
    if (m_audio) WeAudio::instance()->release();
    if (m_media) WeMedia::instance()->release();
}

// ---- medya (playerctl) olayları
void WeSceneScripts::useMedia() {
    if (m_media) return;
    m_media = true;
    WeMedia *m = WeMedia::instance();
    m->acquire();
    connect(m, &WeMedia::playbackChanged, this, [this]() { dispatchMedia("mediaPlaybackChanged"); });
    connect(m, &WeMedia::propertiesChanged, this, [this]() { dispatchMedia("mediaPropertiesChanged"); });
    connect(m, &WeMedia::thumbnailChanged, this, [this]() { dispatchMedia("mediaThumbnailChanged"); });
    connect(m, &WeMedia::timelineChanged, this, [this]() { dispatchMedia("mediaTimelineChanged"); });
}

void WeSceneScripts::dispatchMedia(const QString &event) {
    if (!m_started) return;
    const QVariantMap st = WeMedia::instance()->state();
    QJSValue ev = m_engine->newObject();
    auto vec3 = [this](const QVariant &v) {
        const QVariantList l = v.toList();
        return m_engine->globalObject().property("Vec3").callAsConstructor(
            {QJSValue(l.value(0).toDouble()), QJSValue(l.value(1).toDouble()), QJSValue(l.value(2).toDouble())});
    };
    if (event == "mediaPlaybackChanged") ev.setProperty("state", st.value("state").toInt());
    else if (event == "mediaPropertiesChanged") {
        for (const char *k : {"title", "artist", "albumTitle", "albumArtist"}) ev.setProperty(QLatin1String(k), st.value(k).toString());
        ev.setProperty("subTitle", ""); ev.setProperty("genres", ""); ev.setProperty("contentType", "music");
    } else if (event == "mediaThumbnailChanged") {
        ev.setProperty("hasThumbnail", st.value("hasThumbnail").toBool());
        for (const char *k : {"primaryColor", "secondaryColor", "tertiaryColor", "textColor", "highContrastColor"})
            ev.setProperty(QLatin1String(k), vec3(st.value(k)));
    } else if (event == "mediaTimelineChanged") {
        ev.setProperty("position", st.value("position").toDouble());
        ev.setProperty("duration", st.value("duration").toDouble());
    }
    for (Script &s : m_scripts) {
        auto it = s.media.constFind(event);
        if (s.failed || it == s.media.constEnd()) continue;
        QJSValue h = it.value();
        const QJSValue r = h.call({ev});
        if (r.isError()) reportError(s, r, "medya olayı");
    }
}

void WeSceneScripts::clear() {
    if (m_audio) { WeAudio::instance()->release(); m_audio = false; }
    if (m_media) { WeMedia::instance()->release(); m_media = false; QObject::disconnect(WeMedia::instance(), nullptr, this, nullptr); }
    m_scripts.clear();
    m_anims.clear();
    m_layers.clear();
    m_state.clear();
    m_started = false;
    m_runtime = 0;
    m_sortCounter = 0;
    m_engine = std::make_unique<QJSEngine>();
    m_engine->globalObject().setProperty("__host", m_engine->newQObject(this));
    const QJSValue r = m_engine->evaluate(QString::fromUtf8(kPreamble), "scenescript-preamble");
    if (r.isError()) qWarning().noquote() << "[SCENESCRIPT] önsöz hatası:" << r.toString();
}

QObject *WeSceneScripts::layer(int id) const {
    return (id >= 0 && id < int(m_layers.size())) ? m_layers[size_t(id)].data() : nullptr;
}

int WeSceneScripts::addLayer(QObject *item) {
    for (size_t i = 0; i < m_layers.size(); ++i) if (m_layers[i] == item) return int(i);
    m_layers.push_back(item);
    LayerState st;
    if (item) {
        const QVariantMap ld = item->property("layerData").toMap();
        const QVariantMap g = ld.value("geom").toMap();
        st.props["origin"] = toList3(g.value("origin"), {0.0, 0.0, 0.0});
        st.props["scale"] = toList3(g.value("scale"), {1.0, 1.0, 1.0});
        st.props["angles"] = toList3(g.value("angles"), {0.0, 0.0, 0.0});
        st.props["color"] = toList3(ld.value("tint"), {1.0, 1.0, 1.0});
        st.props["size"] = g.value("size").toList().size() >= 2 ? g.value("size") : QVariant(QVariantList{1.0, 1.0});
        st.props["alpha"] = ld.value("alpha", 1.0).toDouble();
        st.props["visible"] = !ld.value("scriptHidden").toBool();
        st.props["name"] = ld.value("name");
        st.props["text"] = ld.value("text");
    }
    m_state.push_back(st);
    return int(m_layers.size() - 1);
}

void WeSceneScripts::addAnimation(QObject *item, const QString &property, const QVariantMap &data) {
    auto an = std::make_shared<WeKeyframes::Animation>(WeKeyframes::parse(QJsonValue::fromVariant(data)));
    if (!an->valid()) return;
    const int id = addLayer(item);
    QVariantList base;
    const QVariant stored = data.value("value");
    if (stored.typeId() == QMetaType::QString) for (const QString &x : stored.toString().split(' ', Qt::SkipEmptyParts)) base << x.toDouble();
    else base << stored.toDouble();
    m_anims.push_back({id, property, base, an});
}

QVariant WeSceneScripts::uniformToList(const QVariant &v) {
    switch (v.typeId()) {
    case QMetaType::QVector2D: { const QVector2D x = v.value<QVector2D>(); return QVariantList{x.x(), x.y(), 0.0}; }
    case QMetaType::QVector3D: { const QVector3D x = v.value<QVector3D>(); return QVariantList{x.x(), x.y(), x.z()}; }
    case QMetaType::QVector4D: { const QVector4D x = v.value<QVector4D>(); return QVariantList{x.x(), x.y(), x.z(), x.w()}; }
    default: return v.toDouble();
    }
}

void WeSceneScripts::setUniform(QObject *o, const QString &name, const QString &type, const QVariantList &v) {
    auto c = [&](int i) { return float(v.value(i).toDouble()); };
    if (type == "vec2") o->setProperty(name.toUtf8(), QVector2D(c(0), c(1)));
    else if (type == "vec3") o->setProperty(name.toUtf8(), QVector3D(c(0), c(1), c(2)));
    else if (type == "vec4") o->setProperty(name.toUtf8(), QVector4D(c(0), c(1), c(2), v.size() > 3 ? c(3) : 1.f));
    else o->setProperty(name.toUtf8(), double(c(0)));
}

void WeSceneScripts::addUniformBinding(QObject *effectItem, const QString &uniform, const QString &type, const QVariantMap &data) {
    if (!effectItem) return;
    if (data.contains("animation")) {
        auto an = std::make_shared<WeKeyframes::Animation>(WeKeyframes::parse(QJsonValue::fromVariant(data.value("animation"))));
        if (!an->valid()) return;
        QVariantList base;
        const QVariant stored = data.value("animation").toMap().value("value");
        if (stored.typeId() == QMetaType::QString) for (const QString &x : stored.toString().split(' ', Qt::SkipEmptyParts)) base << x.toDouble();
        else base << stored.toDouble();
        Anim a{-1, uniform, base, an};
        a.target = effectItem;
        a.uniformType = type;
        m_anims.push_back(a);
        return;
    }
    // Script: katman script'leriyle aynı sarmalayıcı; thisLayer yok (efekt değeri)
    const int before = int(m_scripts.size());
    addScript(nullptr, uniform, data.value("script").toString(), data.value("scriptProps").toMap());
    if (int(m_scripts.size()) > before) {
        m_scripts.back().target = effectItem;
        m_scripts.back().uniformType = type;
    }
}

void WeSceneScripts::setCursor(double wx, double wy, double sx, double sy) {
    if (!m_engine) return;
    QJSValue in = m_engine->globalObject().property("input");
    QJSValue v3 = m_engine->globalObject().property("Vec3").callAsConstructor({QJSValue(wx), QJSValue(wy), QJSValue(0)});
    QJSValue v2 = m_engine->globalObject().property("Vec2").callAsConstructor({QJSValue(sx), QJSValue(sy)});
    in.setProperty("cursorWorldPosition", v3);
    in.setProperty("cursorScreenPosition", v2);
}

void WeSceneScripts::cursorEvent(const QString &name, double wx, double wy, double sx, double sy) {
    if (!m_engine || !m_started) return;
    setCursor(wx, wy, sx, sy);
    QJSValue in = m_engine->globalObject().property("input");
    if (name == "cursorDown") in.setProperty("cursorLeftDown", true);
    else if (name == "cursorUp") in.setProperty("cursorLeftDown", false);
    QJSValue ev = m_engine->newObject();
    ev.setProperty("worldPosition", in.property("cursorWorldPosition"));
    ev.setProperty("screenPosition", in.property("cursorScreenPosition"));
    for (Script &s : m_scripts) {
        auto it = s.cursor.constFind(name);
        if (s.failed || it == s.cursor.constEnd()) continue;
        QJSValue h = it.value();
        const QJSValue r = h.call({ev});
        if (r.isError()) reportError(s, r, name.toUtf8().constData());
    }
}

QVariant WeSceneScripts::scriptValueOf(const Script &s) const {
    if (s.target) return uniformToList(s.target->property(s.property.toUtf8()));
    return getProp(s.layerId, s.property);
}

void WeSceneScripts::applyScriptResult(Script &s, const QJSValue &r) {
    if (r.isUndefined() || r.isNull()) return;
    QVariantList v;
    if (r.isObject() && r.hasProperty("x")) {
        v = {r.property("x").toNumber(), r.property("y").toNumber(), r.hasProperty("z") ? r.property("z").toNumber() : 0.0};
        if (r.hasProperty("w")) v << r.property("w").toNumber();
    } else if (r.isNumber() || r.isBool()) {
        v = {r.toNumber()};
    }
    if (s.target) { if (!v.isEmpty()) setUniform(s.target, s.property, s.uniformType, v); return; }
    if (!v.isEmpty() && v.size() >= 3) setProp(s.layerId, s.property, QVariantList{v[0], v[1], v[2]});
    else setProp(s.layerId, s.property, r.toVariant());
}

void WeSceneScripts::addScript(QObject *item, const QString &property, const QString &script, const QVariantMap &scriptProps) {
    const int id = item ? addLayer(item) : -1;
    const QString wrapped =
        "(function(__layerId, __props, __info) {\n"
        "  var thisLayer = __makeLayer(__layerId);\n"
        "  var thisScene = __makeScene(__info);\n"
        // Efekt script'leri için WE'nin "thisObject"i (efekt): getMaterial(i) materyal vekili döner.
        // [EKSİK] materyal alanlarına yapılan atamalar henüz shader uniform'una bağlanmıyor; çökmemesi için kabul edilir.
        "  var thisObject = { visible: true, getMaterial: function(i) { return {}; } };\n"
        "  var createScriptProperties = function() { return __makeProps(__props); };\n"
        + toFunctionBody(script) +
        "\n  __info.wid = (typeof __workshopId !== 'undefined') ? String(__workshopId) : '';\n"
        "  var __f = function(n) { try { return (typeof eval(n) === 'function') ? eval(n) : null; } catch (e) { return null; } };\n"
        "  return { init: (typeof init === 'function') ? init : null, update: (typeof update === 'function') ? update : null,\n"
        "           mediaPlaybackChanged: __f('mediaPlaybackChanged'), mediaPropertiesChanged: __f('mediaPropertiesChanged'),\n"
        "           mediaThumbnailChanged: __f('mediaThumbnailChanged'), mediaTimelineChanged: __f('mediaTimelineChanged'),\n"
        "           mediaStatusChanged: __f('mediaStatusChanged'),\n"
        "           cursorDown: __f('cursorDown'), cursorUp: __f('cursorUp'), cursorClick: __f('cursorClick'),\n"
        "           cursorMove: __f('cursorMove'), applyUserProperties: __f('applyUserProperties') };\n"
        "})";
    QJSValue fn = m_engine->evaluate(wrapped, QString("scenescript:%1:%2").arg(item ? item->property("objectName").toString() : QString(), property));
    Script s;
    s.layerId = id;
    s.property = property;
    if (fn.isError() || !fn.isCallable()) {
        qWarning().noquote() << "[SCENESCRIPT] derlenemedi (" << property << "):" << fn.toString();
        s.failed = true;
        m_scripts.push_back(s);
        return;
    }
    QJSValue info = m_engine->newObject();
    const QJSValue r = fn.call({QJSValue(id), m_engine->toScriptValue(scriptProps), info});
    if (r.isError()) {
        qWarning().noquote() << "[SCENESCRIPT] yüklenemedi (" << property << "):" << r.toString()
                             << "satır" << r.property("lineNumber").toInt();
        s.failed = true;
    } else {
        s.init = r.property("init");
        s.update = r.property("update");
        for (const char *ev : {"mediaPlaybackChanged", "mediaPropertiesChanged", "mediaThumbnailChanged",
                               "mediaTimelineChanged", "mediaStatusChanged"}) {
            const QJSValue h = r.property(QLatin1String(ev));
            if (h.isCallable()) s.media.insert(QLatin1String(ev), h);
        }
        if (!s.media.isEmpty()) useMedia();
        s.applyUserProps = r.property("applyUserProperties");
        for (const char *ev : {"cursorDown", "cursorUp", "cursorClick", "cursorMove"}) {
            const QJSValue h = r.property(QLatin1String(ev));
            if (h.isCallable()) s.cursor.insert(QLatin1String(ev), h);
        }
    }
    m_scripts.push_back(s);
}

void WeSceneScripts::reportError(Script &s, const QJSValue &err, const char *where) {
    if (s.failed) return;
    s.failed = true;
    qWarning().noquote() << "[SCENESCRIPT]" << where << "hatası (" << s.property << "):" << err.toString()
                         << "satır" << err.property("lineNumber").toInt();
}

static QJSValue propValue(QJSEngine &eng, const QVariant &v) {
    const QVariantList l = v.toList();
    if (l.size() >= 3) {
        QJSValue ctor = eng.globalObject().property("Vec3");
        return ctor.callAsConstructor({QJSValue(l[0].toDouble()), QJSValue(l[1].toDouble()), QJSValue(l[2].toDouble())});
    }
    if (v.typeId() == QMetaType::Bool) return QJSValue(v.toBool());
    if (v.canConvert<double>() && v.typeId() != QMetaType::QString) return QJSValue(v.toDouble());
    return QJSValue(v.toString());
}

void WeSceneScripts::setUserProperties(const QVariantMap &props) {
    if (!m_engine) return;
    QJSValue eng = m_engine->globalObject().property("engine");
    eng.setProperty("userProperties", m_engine->toScriptValue(props));
}

void WeSceneScripts::start() {
    if (m_started) return;
    m_started = true;
    for (Script &s : m_scripts) {
        if (s.failed || !s.init.isCallable()) continue;
        const QJSValue r = s.init.call({propValue(*m_engine, scriptValueOf(s))});
        if (r.isError()) reportError(s, r, "init()");
        else applyScriptResult(s, r);
    }
    // WE açılışta mevcut proje özellikleriyle applyUserProperties(userProperties) çağırır
    const QJSValue up = m_engine->globalObject().property("engine").property("userProperties");
    for (Script &s : m_scripts) {
        if (s.failed || !s.applyUserProps.isCallable()) continue;
        QJSValue h = s.applyUserProps;
        const QJSValue r = h.call({up});
        if (r.isError()) reportError(s, r, "applyUserProperties()");
    }
    qInfo().noquote() << "[SCENESCRIPT]" << m_scripts.size() << "script başlatıldı," << m_layers.size() << "katman";
    if (m_media) {   // başlangıç durumu (WE de script'e mevcut medyayı bildiriyor)
        dispatchMedia("mediaStatusChanged");
        dispatchMedia("mediaPropertiesChanged");
        dispatchMedia("mediaThumbnailChanged");
        dispatchMedia("mediaPlaybackChanged");
    }
}

void WeSceneScripts::tick(double dt) {
    if (!m_started || (m_scripts.empty() && m_anims.empty())) return;
    dt = std::clamp(dt, 0.0, 0.25);
    m_runtime += dt;
    for (const Anim &a : m_anims) {
        const QVariantList v = WeKeyframes::evaluate(*static_cast<WeKeyframes::Animation *>(a.anim.get()), m_runtime, a.base);
        if (v.isEmpty()) continue;
        if (a.target) { setUniform(a.target, a.property, a.uniformType, v); continue; }
        if (a.property == "alpha") setProp(a.layerId, "alpha", v[0]);
        else {
            QVariantList v3 = v;
            while (v3.size() < 3) v3 << 0.0;
            setProp(a.layerId, a.property, v3);
        }
    }
    if (m_scripts.empty()) return;
    QJSValue eng = m_engine->globalObject().property("engine");
    eng.setProperty("frametime", dt);
    eng.setProperty("runtime", m_runtime);
    const QTime now = QTime::currentTime();
    eng.setProperty("timeOfDay", (now.msecsSinceStartOfDay() / 1000.0) / 86400.0);
    if (m_audio) m_engine->globalObject().property("__fillAudio").call();
    m_engine->globalObject().property("__runTimers").call();
    for (Script &s : m_scripts) {
        if (s.failed || !s.update.isCallable()) continue;
        const QJSValue r = s.update.call({propValue(*m_engine, scriptValueOf(s))});
        if (r.isError()) reportError(s, r, "update()");
        else applyScriptResult(s, r);
    }
}

// ---- katman özellikleri: QML SceneLayerDelegate'in script* özelliklerine yazılır,
// okunurken önce script değeri, yoksa sahnedeki başlangıç değeri (layerData.geom) döner.
QVariantMap WeSceneScripts::layerProps(int id) const {
    return (id >= 0 && id < int(m_state.size())) ? m_state[size_t(id)].props : QVariantMap();
}

QVariant WeSceneScripts::getProp(int id, const QString &name) const {
    if (id < 0 || id >= int(m_state.size())) return {};
    return m_state[size_t(id)].props.value(name);
}

void WeSceneScripts::setPropJs(int id, const QString &name, const QVariant &value) {
    m_inJsSet = true;
    setProp(id, name, value);
    m_inJsSet = false;
}

void WeSceneScripts::setProp(int id, const QString &name, const QVariant &valueIn) {
    QObject *o = layer(id);
    if (!o || id >= int(m_state.size())) return;
    // JS dizileri QJSValue sarmalı olarak gelir; QML 'var' özelliği için düz QVariantList'e çevir
    QVariant value = valueIn;
    if (value.userType() == qMetaTypeId<QJSValue>()) value = value.value<QJSValue>().toVariant();
    static const QHash<QString, const char *> propName = {
        {"origin", "scriptOrigin"}, {"scale", "scriptScale"}, {"angles", "scriptAngles"}, {"color", "scriptColor"},
        {"alpha", "scriptAlpha"}, {"visible", "scriptVisible"}, {"text", "scriptText"}};
    const char *pn = propName.value(name, nullptr);
    if (!pn) return;
    QVariant stored = value, qmlValue = value;
    if (name == "visible") { stored = value.toBool(); qmlValue = value.toBool() ? 1 : 0; }
    else if (name == "alpha") { stored = qmlValue = qBound(0.0, value.toDouble(), 1.0); }
    else if (name == "text") { stored = qmlValue = value.toString(); }
    LayerState &st = m_state[size_t(id)];
    // Değişmeyen değeri yeniden yazma (her atama QML bağlamalarını yeniden hesaplatıyor)
    const auto same = [](const QVariant &a, const QVariant &b) {
        const QVariantList la = a.toList(), lb = b.toList();
        if (!la.isEmpty() || !lb.isEmpty()) {
            if (la.size() != lb.size()) return false;
            for (int i = 0; i < la.size(); ++i) if (std::abs(la[i].toDouble() - lb[i].toDouble()) > 1e-6) return false;
            return true;
        }
        return a == b;
    };
    if (st.written.contains(name) && same(st.props.value(name), stored)) return;
    st.written.insert(name);
    st.props[name] = stored;
    o->setProperty(pn, qmlValue);
    // JS önbelleği (C++'tan gelen değişiklikler için: animasyonlar, update() dönüşleri)
    if (m_engine && !m_inJsSet) m_engine->globalObject().property("__syncState").call({QJSValue(id), QJSValue(name), m_engine->toScriptValue(stored)});
}

int WeSceneScripts::layerIndex(int id) const {
    QObject *o = layer(id);
    if (!o) return -1;
    const double z = o->property("z").toDouble();
    int idx = 0;
    for (const auto &l : m_layers) if (l && l != o && l->property("z").toDouble() < z) ++idx;
    return idx;
}

void WeSceneScripts::sortLayer(int id, int index) {
    QObject *o = layer(id);
    if (!o) return;
    // WE: katmanı çizim sırasında "index" konumuna taşı. Oradaki katmanın hemen üstüne koy;
    // aynı yere taşınan katmanlar sırasını korusun diye küçük artan ofset.
    std::vector<double> zs;
    for (const auto &l : m_layers) if (l && l != o) zs.push_back(l->property("z").toDouble());
    std::sort(zs.begin(), zs.end());
    const double base = zs.empty() ? 0 : zs[size_t(qBound(0, index, int(zs.size()) - 1))];
    o->setProperty("z", base + 0.0001 * (++m_sortCounter));
    if (m_factory) QMetaObject::invokeMethod(m_factory, "placeScriptLayer", Q_ARG(QVariant, QVariant::fromValue(o)));
}

int WeSceneScripts::createLayer(const QString &model, const QString &workshopId) {
    if (!m_factory) return -1;
    QVariant ret;
    QMetaObject::invokeMethod(m_factory, "createScriptLayer", Q_RETURN_ARG(QVariant, ret),
                              Q_ARG(QVariant, model), Q_ARG(QVariant, workshopId));
    QObject *item = ret.value<QObject *>();
    return item ? addLayer(item) : -1;
}

int WeSceneScripts::findLayer(const QString &name) const {
    for (size_t i = 0; i < m_layers.size(); ++i)
        if (m_layers[i] && m_layers[i]->property("layerData").toMap().value("name").toString() == name) return int(i);
    return -1;
}

QVariantList WeSceneScripts::spectrum(int n, int channel) const {
    QVariantList out;
    for (float v : WeAudio::instance()->spectrum(n, channel)) out << double(v);
    return out;
}

void WeSceneScripts::useAudio() {
    if (m_audio) return;
    m_audio = true;
    WeAudio::instance()->acquire();
}
