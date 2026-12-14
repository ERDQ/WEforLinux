// we_scenescript.cpp — bkz. we_scenescript.h
#include "we_scenescript.h"
#include "we_audio.h"
#include "we_media.h"
#include "we_keyframes.h"
#include "we_scenescript_base.h"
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
#include <QtMath>
#include <QMatrix4x4>
#include <functional>
#include <climits>

namespace {

// WE SceneScript ortamının JS tarafı. Vec2/Vec3 WE'deki gibi değiştirilebilir sınıflar;
// tek sayıyla kurulunca tüm bileşenler o sayı olur (new Vec3(4) -> 4,4,4), başka bir
// vektörle kurulunca kopyalanır (new Vec3(vec2) -> x,y,0).
const char *kPreamble = R"JS(
var console = { log: function(){}, warn: function(){}, error: function(){} };
function __num(v, d) { return (typeof v === 'number' && isFinite(v)) ? v : d; }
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
  // WE: setTimeout/setInterval iptal fonksiyonu döndürür
  setTimeout: function(f, ms) { var t = { f: f, t: engine.runtime + (ms || 0) / 1000, r: 0 }; __timers.push(t); return function() { __cancelTimer(t); }; },
  setInterval: function(f, ms) { var t = { f: f, t: engine.runtime + (ms || 0) / 1000, r: (ms || 16) / 1000 }; __timers.push(t); return function() { __cancelTimer(t); }; },
  openUserShortcut: function() { return false; },
  isRunningInEditor: function() { return false; }, isScreensaver: function() { return false; },
  screenResolution: new Vec2(1920, 1080), canvasSize: new Vec2(1920, 1080),
  isPortrait: function() { return engine.screenResolution.y > engine.screenResolution.x; },
  isLandscape: function() { return engine.screenResolution.x >= engine.screenResolution.y; },
  // WE: engine.registerAsset(yol) -> thisScene.createLayer(...) için varlık tutamacı; yol yeterli
  registerAsset: function(p) { return p; }
};
var __timers = [];
function __cancelTimer(t) { var i = __timers.indexOf(t); if (i >= 0) __timers.splice(i, 1); }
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
  L.getTextureAnimation = function() { return __texAnim(id); };
  // WE getEffect sahnede TANIMLI tüm efektleri görür; bizde çözülemeyen/atlanan efektler (desteklenmeyen
  // shader vb.) katman listesinde yok. Tanımlı ama çözülmemiş efekt için durum tutan bir taslak döner
  // (3055533383: getEffect('Spotlight').getMaterial() undefined'a çağrılıyordu).
  L.getEffectCount = function() { return Math.max(__host.effectCount(id), __declFx(id).length); };
  L.getEffect = function(n) {
    var cnt = __host.effectCount(id), decl = __declFx(id);
    if (typeof n === 'number') {
      if (decl.length === cnt || n >= decl.length) return (n >= 0 && n < cnt) ? __makeEffect(id, n) : undefined;
      var dn = decl[n] && decl[n].name;
      var ri = dn ? __host.effectIndex(id, String(dn)) : -1;
      return ri >= 0 ? __makeEffect(id, ri) : (decl[n] ? __fxStub(id, 'n' + n, dn || '') : undefined);
    }
    var i = __host.effectIndex(id, String(n));
    if (i >= 0 && i < cnt) return __makeEffect(id, i);
    for (var k = 0; k < decl.length; ++k)
      if (decl[k] && String(decl[k].name) === String(n)) return __fxStub(id, 'n' + k, String(n));
    return undefined;
  };
  L.getAnimation = function() { return __animStub(); };
  __addHierarchy(L, function() { return __state(id).objId; });
  __addTypeStubs(L);
  return L;
}
// Katman türüne özgü (ses, partikül, video, puppet, model) API: henüz denetlenmeyen kısımlar etkisiz vekil.
// WE'de bu metotlar her ILayer'da var; yoksa script'in geri kalanı (shared, diğer katmanlar) hiç çalışmıyor.
function __addTypeStubs(L) {
  var stub = {
    play: function() {}, stop: function() {}, pause: function() {}, isPlaying: function() { return false; },
    emitParticles: function() {},
    getVideoTexture: function() {
      return { duration: 0, rate: 1, loop: true, play: function() {}, pause: function() {}, stop: function() {},
               isPlaying: function() { return false; }, getCurrentTime: function() { return 0; },
               setCurrentTime: function() {}, addEndedCallback: function() {} };
    },
    getAnimationLayerCount: function() { return 0; },
    getAnimationLayer: function() { return __animStub(); },
    createAnimationLayer: function() { return __animStub(); },
    playSingleAnimation: function() { return __animStub(); },
    destroyAnimationLayer: function() { return true; },
    getBoneCount: function() { return 0; }, getBoneIndex: function() { return -1; },
    getBoneParentIndex: function() { return -1; },
    getBoneTransform: function() { return new Mat4(); }, setBoneTransform: function() {},
    getLocalBoneTransform: function() { return new Mat4(); }, setLocalBoneTransform: function() {},
    getLocalBoneAngles: function() { return new Vec3(); }, setLocalBoneAngles: function() {},
    getLocalBoneOrigin: function() { return new Vec3(); }, setLocalBoneOrigin: function() {},
    applyBonePhysicsImpulse: function() {}, resetBonePhysicsSimulation: function() {},
    getBlendShapeIndex: function() { return -1; }, getBlendShapeWeight: function() { return 0; },
    setBlendShapeWeight: function() {},
    getAttachmentMatrix: function() { return new Mat4(); }, getAttachmentOrigin: function() { return new Vec3(); },
    getAttachmentAngles: function() { return new Vec3(); },
    rotateObjectSpace: function() {}, lookAt: function() {}, lookAtYaw: function() {}
  };
  for (var k in stub) if (!(k in L)) L[k] = stub[k];
  if (!('volume' in L)) L.volume = 1;
  if (!('instance' in L)) L.instance = { alpha: 1, size: 1, count: 1, speed: 1, lifetime: 1, rate: 1, brightness: 1,
                                         colorn: new Vec3(1), controlpoint: [] };
}
// IEffect / IMaterial: görünürlük ve materyal değerleri (QML SceneLayerDelegate.setEffectVisible/Material)
function __fxValue(v) {
  if (v instanceof Vec4) return [v.x, v.y, v.z, v.w];
  if (v instanceof Vec3) return [v.x, v.y, v.z];
  if (v instanceof Vec2) return [v.x, v.y];
  return v;
}
function __makeMaterial(id, i) {
  var cache = {};
  return new Proxy(cache, {
    get: function(t, k) { return t[k]; },
    set: function(t, k, v) { t[k] = v; __host.setEffectMaterial(id, i, String(k), __fxValue(v)); return true; }
  });
}
// Sahnede tanımlı efektler (scene.json obje "effects"; ad ve dosya)
function __declFx(id) {
  var o = __objById(__state(id).objId);
  return (o && o.config && o.config.effects) ? o.config.effects : [];
}
var __fxStubs = {};
function __fxStub(id, key, name) {
  var k = id + ':' + key;
  if (__fxStubs[k]) return __fxStubs[k];
  var mat = {}, vis = true;
  var E = {
    getMaterial: function() { return mat; }, getMaterialCount: function() { return 1; },
    setMaterialProperty: function(p, v) { mat[p] = v; }, executeMaterialFunction: function() {},
    getAnimation: function() { return __animStub(); }, name: name
  };
  Object.defineProperty(E, 'visible', { get: function() { return vis; }, set: function(v) { vis = !!v; } });
  return (__fxStubs[k] = E);
}
function __makeEffect(id, i) {
  var mat = null;
  var E = {
    getMaterial: function() { if (!mat) mat = __makeMaterial(id, i); return mat; },
    getMaterialCount: function() { return 1; },
    setMaterialProperty: function(k, v) { E.getMaterial()[k] = v; },
    executeMaterialFunction: function() {},
    getAnimation: function() { return __animStub(); }
  };
  Object.defineProperty(E, 'visible', { get: function() { return __host.effectVisible(id, i); },
                                        set: function(v) { __host.setEffectVisible(id, i, !!v); } });
  Object.defineProperty(E, 'name', { get: function() { return __host.effectName(id, i); } });
  return E;
}
// ITextureAnimation (sprite sheet / GIF katmanı): durum C++'ta (WeSceneScripts::texAnim)
function __texAnim(id) {
  var A = {
    play: function() { __host.texAnim(id, 'play'); }, pause: function() { __host.texAnim(id, 'pause'); },
    stop: function() { __host.texAnim(id, 'stop'); }, join: function() { __host.texAnim(id, 'join'); },
    isPlaying: function() { return __host.texAnim(id, 'isPlaying') !== 0; },
    getFrame: function() { return __host.texAnim(id, 'getFrame'); },
    setFrame: function(f) { __host.texAnim(id, 'setFrame', Number(f) || 0); }
  };
  Object.defineProperty(A, 'frameCount', { get: function() { return __host.texAnim(id, 'frameCount'); } });
  Object.defineProperty(A, 'duration', { get: function() { return __host.texAnim(id, 'duration'); } });
  Object.defineProperty(A, 'rate', { get: function() { return __host.texAnim(id, 'getRate'); },
                                     set: function(v) { __host.texAnim(id, 'setRate', Number(v)); } });
  return A;
}
// IAnimation (keyframe/puppet animasyonu) — henüz denetlenmiyor; çağrılar çökmesin diye etkisiz vekil.
function __animStub() {
  return { fps: 0, frameCount: 1, duration: 0, name: '', rate: 1, blend: 1, visible: true,
           play: function() {}, pause: function() {}, stop: function() {}, isPlaying: function() { return false; },
           getFrame: function() { return 0; }, setFrame: function() {}, addEndedCallback: function() {} };
}
// ---- Obje hiyerarşisi (scene.json objects: id, parent, yerel dönüşüm). getParent/getChildren katmansa
// gerçek katmanı, değilse (gruplar) durağan değerli bir vekili döndürür.
var __sceneObjects = [];
function __objById(oid) { for (var i = 0; i < __sceneObjects.length; ++i) if (__sceneObjects[i].id === oid) return __sceneObjects[i]; return null; }
function __layerOfObj(oid) { for (var i = 0; i < __host.layerCount(); ++i) if (__state(i).objId === oid) return i; return -1; }
function __node(oid) {
  if (oid === undefined || oid < 0) return undefined;
  var li = __layerOfObj(oid);
  if (li >= 0) return __makeLayer(li);
  var o = __objById(oid);
  if (!o) return undefined;
  var N = { name: o.name, visible: o.visible, alpha: 1, color: new Vec3(1),
            parallaxDepth: new Vec2(1, 1), __orig: o.origin, __scale: o.scale,
            __ang: [o.angles[0] * __R2D, o.angles[1] * __R2D, o.angles[2] * __R2D] };
  Object.defineProperty(N, 'origin', { get: function() { return __v3(N.__orig); }, set: function(v) { N.__orig = __arr(v); } });
  Object.defineProperty(N, 'scale', { get: function() { return __v3(N.__scale); }, set: function(v) { N.__scale = __arr(v); } });
  Object.defineProperty(N, 'angles', { get: function() { return __v3(N.__ang); }, set: function(v) { N.__ang = __arr(v); } });
  N.getAnimation = function() { return __animStub(); };
  N.getTextureAnimation = function() { return __animStub(); };
  __addHierarchy(N, function() { return oid; });
  __addTypeStubs(N);
  return N;
}
// WE yerel dönüşüm: T(origin) · Rz · Ry · Rx · S (açılar derece); dünya = ebeveyn · yerel.
function __localMatrix(n) {
  var a = n.angles;
  return Mat4.fromTranslation(n.origin).rotate(a.z, new Vec3(0, 0, 1)).rotate(a.y, new Vec3(0, 1, 0))
             .rotate(a.x, new Vec3(1, 0, 0)).scale(n.scale);
}
function __addHierarchy(n, oidFn) {
  n.getParent = function() { var o = __objById(oidFn()); return o ? __node(o.parent) : undefined; };
  n.getChildren = function() {
    var oid = oidFn(), r = [];
    for (var i = 0; i < __sceneObjects.length; ++i) if (__sceneObjects[i].parent === oid && oid >= 0) { var c = __node(__sceneObjects[i].id); if (c) r.push(c); }
    return r;
  };
  n.getTransformMatrix = function() {
    var m = __localMatrix(n), p = n.getParent(), guard = 0;
    while (p && guard++ < 32) { m = __localMatrix(p).multiply(m); p = p.getParent(); }
    return m;
  };
  n.setParent = function() {};
  n.getAttachmentIndex = function() { return -1; };
}
function __makeScene(info) {
  return {
    getLayerIndex: function(l) {
      if (typeof l === 'string') { var i = __host.findLayer(l); return i >= 0 ? __host.layerIndex(i) : -1; }
      return l && l.__id !== undefined ? __host.layerIndex(l.__id) : -1;
    },
    sortLayer: function(l, i) { if (l && l.__id !== undefined) __host.sortLayer(l.__id, i); },
    // WE createLayer(yapılandırma): metin (model yolu) ya da nesne (getInitialLayerConfig çıktısı gibi:
    // image + origin/scale/angles/name/visible/alpha). Nesnede yalnız görsel modeli ve dönüşüm uygulanır.
    createLayer: function(cfg) {
      if (cfg && typeof cfg === 'object') {
        var model = cfg.image || cfg.model || cfg.particle || '';
        if (typeof model === 'object') model = model.value || '';
        var L = __makeLayer(__host.createLayer(String(model), info.wid || ''));
        if (!L) return L;
        var vec = function(v) { if (v && typeof v === 'object' && v.value !== undefined) v = v.value; return (typeof v === 'string') ? new Vec3(v) : v; };
        ['origin', 'scale', 'angles'].forEach(function(k) {
          if (cfg[k] === undefined) return;
          var raw = cfg[k], v = vec(raw);
          // Sahne yapılandırmasındaki açılar metin ve radyan; Vec3 verilmişse script açısı (derece)
          var sceneText = (typeof raw === 'string') || (raw && typeof raw === 'object' && typeof raw.value === 'string');
          if (k === 'angles' && sceneText) v = v.multiply(__R2D);
          L[k] = v;
        });
        if (cfg.name !== undefined) L.name = String(cfg.name);
        if (cfg.alpha !== undefined) L.alpha = Number(vec(cfg.alpha));
        if (cfg.visible !== undefined) { var vv = cfg.visible; if (vv && typeof vv === 'object') vv = vv.value; L.visible = vv !== false; }
        return L;
      }
      return __makeLayer(__host.createLayer(String(cfg), info.wid || ''));
    },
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
    // WE: objenin sahnedeki ilk yapılandırması (scene.json obje nesnesi; değiştirilebilir kopya)
    getInitialLayerConfig: function(l) {
      var oid = -1;
      if (l && l.__id !== undefined) oid = __state(l.__id).objId;
      else if (typeof l === 'number') oid = __state(l).objId;
      else if (typeof l === 'string') { var i = __host.findLayer(l); if (i >= 0) oid = __state(i).objId; }
      var o = __objById(oid);
      return o && o.config ? JSON.parse(JSON.stringify(o.config)) : undefined;
    },
    getLayerByID: function(sid) { var i = __layerOfObj(Number(sid)); return i >= 0 ? __makeLayer(i) : undefined; },
    getAnimation: function() { return __animStub(); },
    enumerateLayers: function() { var a = []; for (var i = 0; i < __host.layerCount(); ++i) a.push(__makeLayer(i)); return a; },
    destroyLayer: function(l) { if (l && l.__id !== undefined) __host.setProp(l.__id, 'visible', false); }
  };
}
// WE createScriptProperties kuralları: her add* değeri options.value'dur; addCombo'da ise HER ZAMAN ilk
// seçeneğin değeri (options.value yok sayılır). Sahnedeki kayıtlı değerler yalnız script'in tanımladığı
// anahtarlara yazılır; varsayılan Vec3 ise kayıtlı değer ("r g b" metni) Vec3'e çevrilir, değilse olduğu gibi.
function __makeProps(overrides) {
  var props = {}; var b = {};
  function add(o) { if (o && o.name !== undefined) props[o.name] = o.value; return b; }
  ['addCheckbox', 'addSlider', 'addText', 'addColor', 'addFile', 'addTextInput', 'addDirectory'].forEach(function(n) { b[n] = add; });
  b.addCombo = function(o) { if (o && o.name !== undefined) props[o.name] = (o.options && o.options.length) ? o.options[0].value : undefined; return b; };
  b.finish = function() {
    for (var k in overrides) {
      var v = overrides[k];
      if (v === null || v === undefined || !Object.prototype.hasOwnProperty.call(props, k)) continue;
      if (props[k] instanceof Vec3) v = Array.isArray(v) ? new Vec3(v[0], v[1], v[2]) : new Vec3(v);
      props[k] = v;
    }
    return props;
  };
  return b;
}
)JS";

// ES modül sözdizimini fonksiyon kapsamına uygun düz koda çevirir
QString toFunctionBody(QString s) {
    static const QRegularExpression starImport(R"(^\s*import\s+\*\s+as\s+(\w+)\s+from\s+['"]([^'"]+)['"]\s*;?)",
                                               QRegularExpression::MultilineOption | QRegularExpression::UseUnicodePropertiesOption);
    s.replace(starImport, "var \\1 = __modules['\\2'] || {};");
    static const QRegularExpression namedImport(R"(^\s*import\s*\{([^}]*)\}\s*from\s+['"]([^'"]+)['"]\s*;?)",
                                                QRegularExpression::MultilineOption | QRegularExpression::UseUnicodePropertiesOption);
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
    static const QRegularExpression otherImport(R"(^\s*import\b[^\n]*$)", QRegularExpression::MultilineOption | QRegularExpression::UseUnicodePropertiesOption);
    s.replace(otherImport, QString());
    // \s Unicode kipte: JS bölünmez boşluğu (U+00A0) da boşluk sayar (ör. "export\u00a0var", 3543723414)
    static const QRegularExpression exportKw(R"(\bexport\s+(?=(let|var|const|function|class|async)\b))",
                                             QRegularExpression::UseUnicodePropertiesOption);
    s.replace(exportKw, QString());
    // ES2019 parametresiz catch ("catch {"): Qt'nin JS motoru desteklemiyor
    static const QRegularExpression bareCatch(R"(\bcatch\s*\{)", QRegularExpression::UseUnicodePropertiesOption);
    s.replace(bareCatch, QStringLiteral("catch (__unusedErr) {"));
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
    m_parentOf.clear();
    m_layerOfObj.clear();
    m_objOrder.clear();
    m_hierDirty = false;
    m_started = false;
    m_runtime = 0;
    m_sortCounter = 0;
    m_engine = std::make_unique<QJSEngine>();
    m_engine->globalObject().setProperty("__host", m_engine->newQObject(this));
    const QJSValue base = m_engine->evaluate(QString::fromUtf8(kSceneScriptBaseJs), "scenescript-base");
    if (base.isError()) qWarning().noquote() << "[SCENESCRIPT] taban sınıf hatası:" << base.toString();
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
        // WE: sahne JSON'unda açılar radyan, SceneScript'te (thisLayer.angles, update(value)) derece.
        QVariantList an = toList3(g.value("angles"), {0.0, 0.0, 0.0});
        for (QVariant &x : an) x = qRadiansToDegrees(x.toDouble());
        st.props["angles"] = an;
        st.props["objId"] = g.value("objId", -1.0);
        st.props["color"] = toList3(ld.value("tint"), {1.0, 1.0, 1.0});
        st.props["size"] = g.value("size").toList().size() >= 2 ? g.value("size") : QVariant(QVariantList{1.0, 1.0});
        st.props["alpha"] = ld.value("alpha", 1.0).toDouble();
        st.props["visible"] = !ld.value("scriptHidden").toBool();
        st.props["name"] = ld.value("name");
        st.props["text"] = ld.value("text");
        for (const QVariant &fv : ld.value("spriteFrames").toList()) {
            const QVariantList f = fv.toList();
            const double d = f.size() > 4 ? std::max(0.0, f[4].toDouble()) : 0.0;
            st.tex.durations.push_back(d);
            st.tex.total += d;
        }
    }
    m_state.push_back(st);
    return int(m_layers.size() - 1);
}

void WeSceneScripts::addAnimation(QObject *item, const QString &property, const QVariantMap &data) {
    addAnimationTo(addLayer(item), property, data);
}

void WeSceneScripts::addAnimationTo(int id, const QString &property, const QVariantMap &data) {
    auto an = std::make_shared<WeKeyframes::Animation>(WeKeyframes::parse(QJsonValue::fromVariant(data)));
    if (!an->valid()) return;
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

void WeSceneScripts::addUniformBinding(QObject *effectItem, const QString &uniform, const QString &type, const QVariantMap &data,
                                       QObject *ownerLayer) {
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
    // Script: katman script'leriyle aynı sarmalayıcı. WE: efekt script'inde thisLayer efektin sahibi katman.
    const int before = int(m_scripts.size());
    m_addingEffect = true;
    addScript(ownerLayer, uniform, data.value("script").toString(), data.value("scriptProps").toMap());
    m_addingEffect = false;
    if (int(m_scripts.size()) > before) {
        m_scripts.back().target = effectItem;
        m_scripts.back().uniformType = type;
    }
}

void WeSceneScripts::setSceneObjects(const QVariantList &objects) {
    if (!m_engine) return;
    m_engine->globalObject().setProperty("__sceneObjects", m_engine->toScriptValue(objects));
    m_parentOf.clear();
    m_layerOfObj.clear();
    m_objOrder.clear();
    for (int i = 0; i < objects.size(); ++i) m_objOrder.insert(qint64(objects[i].toMap().value("id").toDouble()), i);
    for (size_t i = 0; i < m_state.size(); ++i) {
        const double oid = m_state[i].props.value("objId", -1.0).toDouble();
        if (oid >= 0) m_layerOfObj.insert(qint64(oid), int(i));
    }
    for (const QVariant &ov : objects) {
        const QVariantMap o = ov.toMap();
        const qint64 oid = qint64(o.value("id").toDouble());
        const double par = o.value("parent", -1.0).toDouble();
        if (par >= 0) m_parentOf.insert(oid, qint64(par));
        if (m_layerOfObj.contains(oid)) continue;
        // Katman olarak çizilmeyen obje (grup, ses...): sanal katman. Script'leri ve animasyonları çalışır,
        // değerleri çocuk katmanların dünya dönüşümüne yansır (propagateHierarchy).
        LayerState st;
        st.props["origin"] = toList3(o.value("origin"), {0.0, 0.0, 0.0});
        st.props["scale"] = toList3(o.value("scale"), {1.0, 1.0, 1.0});
        QVariantList an = toList3(o.value("angles"), {0.0, 0.0, 0.0});
        for (QVariant &x : an) x = qRadiansToDegrees(x.toDouble());
        st.props["angles"] = an;
        st.props["color"] = QVariantList{1.0, 1.0, 1.0};
        st.props["size"] = QVariantList{0.0, 0.0};
        st.props["alpha"] = 1.0;
        st.props["visible"] = o.value("visible", true).toBool();
        st.props["name"] = o.value("name");
        st.props["objId"] = double(oid);
        m_layers.push_back(nullptr);
        m_state.push_back(st);
        const int id = int(m_layers.size() - 1);
        m_layerOfObj.insert(oid, id);
        for (const QVariant &sv : o.value("scripts").toList()) {
            const QVariantMap sc = sv.toMap();
            addScriptTo(id, sc.value("property").toString(), sc.value("script").toString(), sc.value("scriptProps").toMap());
        }
        for (const QVariant &av : o.value("animations").toList()) {
            const QVariantMap a = av.toMap();
            addAnimationTo(id, a.value("property").toString(), a.value("data").toMap());
        }
    }
    m_hierDirty = true;
}

// Katman durumundan yerel matris: T(origin) · Rz · Ry · Rx · S (açılar derece) — WE / SceneGeom ile aynı.
static QMatrix4x4 localFromState(const QVariantMap &p) {
    const QVariantList o = p.value("origin").toList(), sc = p.value("scale").toList(), an = p.value("angles").toList();
    QMatrix4x4 m;
    if (o.size() >= 3) m.translate(o[0].toFloat(), o[1].toFloat(), o[2].toFloat());
    if (an.size() >= 3) { m.rotate(an[2].toFloat(), 0, 0, 1); m.rotate(an[1].toFloat(), 0, 1, 0); m.rotate(an[0].toFloat(), 1, 0, 0); }
    if (sc.size() >= 3) m.scale(sc[0].toFloat(), sc[1].toFloat(), sc[2].toFloat());
    return m;
}

// Script/animasyon bir atanın dönüşümünü değiştirdiyse çocuk katmanlara canlı ebeveyn matrisini
// (2B afin a b c d tx ty) "scriptParentWorld" olarak ver. Hiç değişmeyen zincire dokunulmaz (QML
// durağan yerleşimi kullanmaya devam eder).
void WeSceneScripts::propagateHierarchy() {
    if (!m_hierDirty || m_parentOf.isEmpty()) return;
    m_hierDirty = false;
    QHash<qint64, QMatrix4x4> memo;
    QHash<qint64, bool> touched;
    std::function<bool(qint64, int)> chainTouched = [&](qint64 oid, int depth) -> bool {
        auto t = touched.constFind(oid);
        if (t != touched.constEnd()) return t.value();
        const int li = m_layerOfObj.value(oid, -1);
        bool r = li >= 0 && (m_state[size_t(li)].written.contains("origin") || m_state[size_t(li)].written.contains("scale")
                             || m_state[size_t(li)].written.contains("angles"));
        if (!r && depth < 32 && m_parentOf.contains(oid)) r = chainTouched(m_parentOf.value(oid), depth + 1);
        touched.insert(oid, r);
        return r;
    };
    std::function<QMatrix4x4(qint64, int)> world = [&](qint64 oid, int depth) -> QMatrix4x4 {
        auto it = memo.constFind(oid);
        if (it != memo.constEnd()) return it.value();
        const int li = m_layerOfObj.value(oid, -1);
        QMatrix4x4 m = li >= 0 ? localFromState(m_state[size_t(li)].props) : QMatrix4x4();
        if (depth < 32 && m_parentOf.contains(oid)) m = world(m_parentOf.value(oid), depth + 1) * m;
        memo.insert(oid, m);
        return m;
    };
    // Görünürlük ebeveynden miras: gizli bir atanın çocukları da çizilmez (Katana Girl'ün vinil paneli:
    // yalnız "Vinyl Shadow" grubunun visible'ı script'e bağlı, çocuklar onunla gizlenip açılıyor).
    QHash<qint64, bool> hiddenMemo;
    std::function<bool(qint64, int)> hidden = [&](qint64 oid, int depth) -> bool {
        auto h = hiddenMemo.constFind(oid);
        if (h != hiddenMemo.constEnd()) return h.value();
        const int li = m_layerOfObj.value(oid, -1);
        bool r = li >= 0 && !m_state[size_t(li)].props.value("visible", true).toBool();
        if (!r && depth < 32 && m_parentOf.contains(oid)) r = hidden(m_parentOf.value(oid), depth + 1);
        hiddenMemo.insert(oid, r);
        return r;
    };
    for (size_t i = 0; i < m_layers.size(); ++i) {
        QObject *o = m_layers[i];
        if (!o) continue;
        const double oidD = m_state[i].props.value("objId", -1.0).toDouble();
        if (oidD < 0) continue;
        const qint64 oid = qint64(oidD);
        auto pit = m_parentOf.constFind(oid);
        if (pit == m_parentOf.constEnd()) continue;
        const bool ph = hidden(pit.value(), 0);
        if (o->property("scriptParentHidden").toBool() != ph) o->setProperty("scriptParentHidden", ph);
        if (!chainTouched(pit.value(), 0)) continue;
        const QMatrix4x4 pm = world(pit.value(), 0);
        const QVariantList pw{double(pm(0, 0)), double(pm(1, 0)), double(pm(0, 1)), double(pm(1, 1)), double(pm(0, 3)), double(pm(1, 3))};
        const QVariantList prev = o->property("scriptParentWorld").toList();
        bool same = prev.size() == 6;
        for (int k = 0; same && k < 6; ++k) same = std::abs(prev[k].toDouble() - pw[k].toDouble()) < 1e-6;
        if (!same) o->setProperty("scriptParentWorld", pw);
    }
}

void WeSceneScripts::setResolution(double screenW, double screenH, double canvasW, double canvasH) {
    if (!m_engine) return;
    QJSValue eng = m_engine->globalObject().property("engine");
    const QJSValue vec2 = m_engine->globalObject().property("Vec2");
    eng.setProperty("screenResolution", vec2.callAsConstructor({QJSValue(screenW), QJSValue(screenH)}));
    eng.setProperty("canvasSize", vec2.callAsConstructor({QJSValue(canvasW), QJSValue(canvasH)}));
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
    if (s.fxIndex >= 0) return effectVisible(s.layerId, s.fxIndex);
    if (s.target) return uniformToList(s.target->property(s.property.toUtf8()));
    return getProp(s.layerId, s.property);
}

void WeSceneScripts::applyScriptResult(Script &s, const QJSValue &r) {
    if (r.isUndefined() || r.isNull()) return;
    if (s.fxIndex >= 0) { setEffectVisible(s.layerId, s.fxIndex, r.toBool()); return; }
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
    addScriptTo(item ? addLayer(item) : -1, property, script, scriptProps);
}

void WeSceneScripts::addScriptTo(int id, const QString &property, const QString &script, const QVariantMap &scriptProps) {
    const QString label = getProp(id, "name").toString();
    const QString wrapped =
        "(function(__layerId, __props, __info) {\n"
        "  var thisLayer = __makeLayer(__layerId);\n"
        "  var thisScene = __makeScene(__info);\n"
        // Efekt script'leri için WE'nin "thisObject"i (efekt): getMaterial(i) materyal vekili döner.
        // [EKSİK] materyal alanlarına yapılan atamalar henüz shader uniform'una bağlanmıyor; çökmemesi için kabul edilir.
        "  var thisObject = (__info.fxIndex >= 0) ? __makeEffect(__layerId, __info.fxIndex) : (!__info.effect && thisLayer) || { visible: true, getMaterial: function(i) { return {}; }, getMaterialCount: function() { return 0; },\n"
        "                                  setMaterialProperty: function() {}, executeMaterialFunction: function() {}, getAnimation: function() { return __animStub(); } };\n"
        // WE: katman script'inde thisObject = script'in bağlı olduğu obje (katman)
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
    QJSValue fn = m_engine->evaluate(wrapped, QString("scenescript:%1:%2").arg(label, property));
    Script s;
    s.layerId = id;
    s.fxIndex = m_addingFxIndex;
    s.property = property;
    if (fn.isError() || !fn.isCallable()) {
        qWarning().noquote() << "[SCENESCRIPT] derlenemedi (" << label << property << "):" << fn.toString()
                             << "satır" << fn.property("lineNumber").toInt();
        if (qEnvironmentVariableIsSet("WE_SCRIPT_DUMP")) qWarning().noquote() << wrapped;
        s.failed = true;
        m_scripts.push_back(s);
        return;
    }
    QJSValue info = m_engine->newObject();
    info.setProperty("effect", m_addingEffect);   // efekt script'inde thisObject = efekt, thisLayer = sahibi katman
    info.setProperty("fxIndex", m_addingFxIndex);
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
    // WE script'leri sahnedeki obje sırasıyla başlatır/günceller: bir objenin init()'i shared'a yazdığını
    // sonraki objeler okur (Game of Life: Canvas shared.currentBrush'ı kurar, Tool Options okur).
    // Sırası bilinmeyenler (script'in oluşturduğu katmanlar) sona; aynı objede ekleme sırası korunur.
    std::stable_sort(m_scripts.begin(), m_scripts.end(), [this](const Script &a, const Script &b) {
        auto ord = [this](const Script &s) {
            const double oid = getProp(s.layerId, "objId").isValid() ? getProp(s.layerId, "objId").toDouble() : -1.0;
            return oid >= 0 ? m_objOrder.value(qint64(oid), INT_MAX) : INT_MAX;
        };
        return ord(a) < ord(b);
    });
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
    propagateHierarchy();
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
    for (size_t i = 0; i < m_state.size(); ++i) {
        TexAnim &t = m_state[i].tex;
        if (!t.detached || !t.playing || t.total <= 0 || dt <= 0) continue;
        t.time = std::fmod(t.time + dt * t.rate, t.total);
        if (t.time < 0) t.time += t.total;
        if (QObject *o = layer(int(i))) o->setProperty("scriptTexTime", t.time);
    }
    for (const Anim &a : m_anims) {
        const QVariantList v = WeKeyframes::evaluate(*static_cast<WeKeyframes::Animation *>(a.anim.get()), m_runtime, a.base);
        if (v.isEmpty()) continue;
        if (a.target) { setUniform(a.target, a.property, a.uniformType, v); continue; }
        if (a.property == "alpha") setProp(a.layerId, "alpha", v[0]);
        else {
            QVariantList v3 = v;
            while (v3.size() < 3) v3 << 0.0;
            // Keyframe açıları sahne JSON'u gibi RADYAN (pervane: 0 → 6.283 = tam tur); script
            // tarafı ve QML scriptAngles DERECE.
            if (a.property == "angles") for (QVariant &x : v3) x = qRadiansToDegrees(x.toDouble());
            setProp(a.layerId, a.property, v3);
        }
    }
    if (m_scripts.empty()) { propagateHierarchy(); return; }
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
    propagateHierarchy();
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
    QObject *o = layer(id);   // sanal katmanda (grup objesi) null: yalnız durum güncellenir
    if (id < 0 || id >= int(m_state.size())) return;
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
    if (o) o->setProperty(pn, qmlValue);
    if (name == "origin" || name == "scale" || name == "angles" || name == "visible") m_hierDirty = true;
    // JS önbelleği (C++'tan gelen değişiklikler için: animasyonlar, update() dönüşleri)
    if (m_engine && !m_inJsSet) m_engine->globalObject().property("__syncState").call({QJSValue(id), QJSValue(name), m_engine->toScriptValue(stored)});
}

static QVariantList layerEffects(QObject *o) {
    return o ? o->property("layerData").toMap().value("effects").toList() : QVariantList();
}
int WeSceneScripts::effectCount(int id) const { return int(layerEffects(layer(id)).size()); }
int WeSceneScripts::effectIndex(int id, const QString &name) const {
    const QVariantList e = layerEffects(layer(id));
    for (int i = 0; i < e.size(); ++i) if (e[i].toMap().value("fxName").toString() == name) return i;
    for (int i = 0; i < e.size(); ++i) if (e[i].toMap().value("fxName").toString().compare(name, Qt::CaseInsensitive) == 0) return i;
    return -1;
}
QString WeSceneScripts::effectName(int id, int index) const {
    return layerEffects(layer(id)).value(index).toMap().value("fxName").toString();
}
bool WeSceneScripts::effectVisible(int id, int index) const {
    if (id < 0 || id >= int(m_state.size())) return false;
    auto it = m_state[size_t(id)].fxVisible.constFind(index);
    if (it != m_state[size_t(id)].fxVisible.constEnd()) return it.value();
    return !layerEffects(layer(id)).value(index).toMap().value("fxHidden").toBool();
}
void WeSceneScripts::setEffectVisible(int id, int index, bool on) {
    QObject *o = layer(id);
    if (!o || effectVisible(id, index) == on) return;
    m_state[size_t(id)].fxVisible[index] = on;
    QMetaObject::invokeMethod(o, "setEffectVisible", Q_ARG(QVariant, index), Q_ARG(QVariant, on));
}
void WeSceneScripts::setEffectMaterial(int id, int index, const QString &key, const QVariant &value) {
    QObject *o = layer(id);
    if (!o) return;
    QVariant v = value;
    if (v.userType() == qMetaTypeId<QJSValue>()) v = v.value<QJSValue>().toVariant();
    QMetaObject::invokeMethod(o, "setEffectMaterial", Q_ARG(QVariant, index), Q_ARG(QVariant, key), Q_ARG(QVariant, v));
}
void WeSceneScripts::addEffectScript(QObject *layerItem, int index, const QString &script, const QVariantMap &scriptProps) {
    if (!layerItem) return;
    m_addingFxIndex = index;
    addScript(layerItem, QStringLiteral("effect%1.visible").arg(index), script, scriptProps);
    m_addingFxIndex = -1;
}

double WeSceneScripts::texAnim(int id, const QString &op, double arg) {
    if (id < 0 || id >= int(m_state.size())) return 0;
    TexAnim &t = m_state[size_t(id)].tex;
    const int n = int(t.durations.size());
    auto frameAt = [&](double time) {
        if (n <= 1 || t.total <= 0) return 0;
        double r = std::fmod(time, t.total);
        if (r < 0) r += t.total;
        for (int i = 0; i < n; ++i) { r -= t.durations[size_t(i)]; if (r < 0) return i; }
        return n - 1;
    };
    // Ortak saatten ayrılırken o anki konumdan devam et (QML ortak saati ~ script çalışma süresi)
    auto detach = [&]() { if (!t.detached) { t.detached = true; t.time = t.total > 0 ? std::fmod(m_runtime, t.total) : 0; } };
    auto publish = [&]() { if (QObject *o = layer(id)) o->setProperty("scriptTexTime", t.detached ? t.time : -1.0); };
    if (op == "frameCount") return std::max(1, n);
    if (op == "duration") return t.total;
    if (op == "isPlaying") return t.detached ? (t.playing ? 1 : 0) : 1;
    if (op == "getFrame") return frameAt(t.detached ? t.time : m_runtime);
    if (op == "getRate") return t.rate;
    if (op == "setRate") { detach(); t.rate = arg; publish(); return 0; }
    if (op == "play") { detach(); t.playing = true; publish(); return 0; }
    if (op == "pause") { detach(); t.playing = false; publish(); return 0; }
    if (op == "stop") { detach(); t.playing = false; t.time = 0; publish(); return 0; }
    if (op == "join") { t.detached = false; t.playing = true; t.rate = 1; publish(); return 0; }
    if (op == "setFrame") {
        // İstenen karenin başlangıç zamanı (+ küçük pay: sınırda bir önceki kare seçilmesin)
        detach();
        const int f = n > 0 ? std::clamp(int(arg), 0, n - 1) : 0;
        double start = 0;
        for (int i = 0; i < f; ++i) start += t.durations[size_t(i)];
        t.time = start + (f < n ? std::min(1e-4, t.durations[size_t(f)] * 0.5) : 0);
        publish();
        return 0;
    }
    return 0;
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
    for (size_t i = 0; i < m_state.size(); ++i)
        if (m_state[i].props.value("name").toString() == name) return int(i);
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
