// we_scenescript_base.h — SceneScript'in matematik sınıfları (Vec2, Vec3, Vec4, Mat3, Mat4).
//
// WE davranışıyla aynı olacak şekilde bu proje için yazıldı (WE'nin kendi dosyası kopyalanmadı).
// Çıkarılan kurallar (WE 2.8, assets/scripts/jsclasses + lib.sceneScript.d.ts):
//  - Kurucu: metin "x y z" ayrıştırılır; vektör verilirse kopyalanır (eksik bileşenler 0);
//    tek sayı tüm bileşenlere yazılır; iki sayı verilince geri kalanlar 0 (new Vec3(1, 2) = 1 2 0);
//    Vec4(x, y, z) ise w = z alır. Argümansız: sıfır vektör.
//  - Tüm işlemler yeni nesne döndürür; sayı ya da vektör kabul eden işlemler bileşen bileşen çalışır.
//  - normalize() sıfır vektörde NaN üretir (bölme korumasız). equals() 1e-5 toleranslı ve aynı sınıf ister.
//  - Vec2.perpendicular = (y, −x); angle/angleBetween/rotate derece (angleBetween işaretli, atan2).
//  - Vec3.angleBetween işaretsiz (acos, derece); toSpherical = (r, θ = acos(y/r), φ = atan2(z, x)) derece.
//  - Matrisler sütun öncelikli dizi m[16] / m[9]; çeviri m[12..14] (Mat3'te m[6..7]).
//  - Mat4.fromEuler(x, y, z) derece; sütunlar: Rz(−z)·Ry(−y)·Rx(−x) bileşiminin devriği (WE el kuralı).
//  - Mat4.compose(t, r, s) = T · fromEuler(r) · S. translate/scale/rotate sağdan çarpar.
#pragma once

static const char *kSceneScriptBaseJs = R"JS(
var __EPS = 0.00001, __D2R = Math.PI / 180, __R2D = 180 / Math.PI;
function __cmp(v, k) { return typeof v === 'number' ? v : v[k]; }

class Vec2 { constructor(x, y) { __vinit(this, ['x', 'y'], arguments); } }
class Vec3 { constructor(x, y, z) { __vinit(this, ['x', 'y', 'z'], arguments); }
  static fromSpherical(r, theta, phi) {
    var t = theta * __D2R, p = phi * __D2R, st = Math.sin(t);
    return new Vec3(r * st * Math.cos(p), r * Math.cos(t), r * st * Math.sin(p));
  } }
class Vec4 { constructor(x, y, z, w) { __vinit(this, ['x', 'y', 'z', 'w'], arguments); } }

function __isVec(v) { return v instanceof Vec2 || v instanceof Vec3 || v instanceof Vec4; }
function __vinit(o, K, a) {
  var x = a[0];
  if (typeof x === 'string') { var p = x.split(' '); for (var i = 0; i < K.length; ++i) o[K[i]] = parseFloat(p[i]); return; }
  if (x !== null && typeof x === 'object' && (__isVec(x) || typeof x.x === 'number')) {
    for (var i = 0; i < K.length; ++i) o[K[i]] = (typeof x[K[i]] === 'number') ? x[K[i]] : 0;
    return;
  }
  if (x === undefined) { for (var i = 0; i < K.length; ++i) o[K[i]] = 0; return; }
  // Sayılar: eksik bileşen, kendinden önceki ilk verilmiş bileşene göre: hiç verilmemişse x,
  // yalnız y verilmişse 0, z verilmişse (Vec4'ün w'si) z.
  var given = 1;
  while (given < K.length && typeof a[given] === 'number') ++given;
  o[K[0]] = x;
  for (var i = 1; i < K.length; ++i) {
    if (i < given) o[K[i]] = a[i];
    else if (given === 1) o[K[i]] = x;
    else if (given >= 3) o[K[i]] = a[2];
    else o[K[i]] = 0;
  }
}

// Ortak vektör işlemleri (her sınıfa kendi bileşen listesiyle eklenir)
function __vecMethods(C, K) {
  var P = C.prototype;
  function make(f) { var r = new C(); for (var i = 0; i < K.length; ++i) r[K[i]] = f(K[i], i); return r; }
  function each(name, f) { P[name] = function(v) { var s = this; return make(function(k) { return f(s[k], __cmp(v, k)); }); }; }
  P.lengthSqr = function() { var s = 0; for (var i = 0; i < K.length; ++i) s += this[K[i]] * this[K[i]]; return s; };
  P.length = function() { return Math.sqrt(this.lengthSqr()); };
  P.distanceSqr = function(v) { var s = 0; for (var i = 0; i < K.length; ++i) { var d = this[K[i]] - v[K[i]]; s += d * d; } return s; };
  P.distance = function(v) { return Math.sqrt(this.distanceSqr(v)); };
  P.normalize = function() { return this.divide(this.length()); };
  P.copy = function() { var s = this; return make(function(k) { return s[k]; }); };
  P.equals = function(v) {
    if (!(v instanceof C)) return false;
    for (var i = 0; i < K.length; ++i) if (!(Math.abs(this[K[i]] - v[K[i]]) < __EPS)) return false;
    return true;
  };
  P.isFinite = function() { for (var i = 0; i < K.length; ++i) if (!Number.isFinite(this[K[i]])) return false; return true; };
  P.negate = function() { var s = this; return make(function(k) { return -s[k]; }); };
  each('add', function(a, b) { return a + b; });
  each('subtract', function(a, b) { return a - b; });
  each('multiply', function(a, b) { return a * b; });
  each('divide', function(a, b) { return a / b; });
  each('min', Math.min); each('max', Math.max);
  each('mod', function(a, b) { return a - b * Math.floor(a / b); });
  each('step', function(a, e) { return a < e ? 0 : 1; });
  P.dot = function(v) { var s = 0; for (var i = 0; i < K.length; ++i) s += this[K[i]] * v[K[i]]; return s; };
  P.reflect = function(n) { return this.subtract(n.multiply(2 * this.dot(n))); };
  P.project = function(v) { var d = v.lengthSqr(); return d === 0 ? new C(0) : v.multiply(this.dot(v) / d); };
  P.mix = function(v, t) { var s = this; return make(function(k) { return s[k] + (v[k] - s[k]) * __cmp(t, k); }); };
  P.clamp = function(lo, hi) { var s = this; return make(function(k) { return Math.max(__cmp(lo, k), Math.min(__cmp(hi, k), s[k])); }); };
  P.smoothStep = function(lo, hi) {
    var s = this;
    return make(function(k) { var a = __cmp(lo, k), t = Math.max(0, Math.min(1, (s[k] - a) / (__cmp(hi, k) - a))); return t * t * (3 - 2 * t); });
  };
  ['abs', 'sign', 'round', 'floor', 'ceil'].forEach(function(n) { P[n] = function() { var s = this; return make(function(k) { return Math[n](s[k]); }); }; });
  P.fract = function() { var s = this; return make(function(k) { return s[k] - Math.floor(s[k]); }); };
  P.toString = function() { var o = []; for (var i = 0; i < K.length; ++i) o.push(this[K[i]]); return o.join(' '); };
  P.toConfigString = function() { return this.toString(); };
}
__vecMethods(Vec2, ['x', 'y']); __vecMethods(Vec3, ['x', 'y', 'z']); __vecMethods(Vec4, ['x', 'y', 'z', 'w']);

Vec2.prototype.perpendicular = function() { return new Vec2(this.y, -this.x); };
Vec2.prototype.angle = function() { return Math.atan2(this.y, this.x) * __R2D; };
Vec2.prototype.angleBetween = function(v) { return Math.atan2(this.x * v.y - this.y * v.x, this.dot(v)) * __R2D; };
Vec2.prototype.rotate = function(deg) {
  var r = deg * __D2R, c = Math.cos(r), s = Math.sin(r);
  return new Vec2(c * this.x - s * this.y, s * this.x + c * this.y);
};
Vec3.prototype.cross = function(v) { return new Vec3(this.y * v.z - this.z * v.y, this.z * v.x - this.x * v.z, this.x * v.y - this.y * v.x); };
Vec3.prototype.refract = function(n, eta) {
  var d = n.dot(this), k = 1 - eta * eta * (1 - d * d);
  return k < 0 ? new Vec3(0) : this.multiply(eta).subtract(n.multiply(eta * d + Math.sqrt(k)));
};
Vec3.prototype.angleBetween = function(v) {
  var q = Math.sqrt(this.lengthSqr() * v.lengthSqr());
  return q === 0 ? 0 : Math.acos(Math.max(-1, Math.min(1, this.dot(v) / q))) * __R2D;
};
Vec3.prototype.toSpherical = function() {
  var r = this.length();
  return r === 0 ? new Vec3(0) : new Vec3(r, Math.acos(this.y / r) * __R2D, Math.atan2(this.z, this.x) * __R2D);
};

// ---- Matrisler (sütun öncelikli)
function __matInit(o, n, a) {
  var N = n * n;
  if (a && a.m && a.m.length === N && (a instanceof Mat3 || a instanceof Mat4)) { o.m = a.m.slice(); return; }
  if (Array.isArray(a) && a.length === N) { o.m = a.slice(); return; }
  if (typeof a === 'string') { var p = a.split(' ').map(parseFloat); if (p.length === N) { o.m = p; return; } }
  o.m = []; for (var i = 0; i < N; ++i) o.m.push(i % (n + 1) === 0 ? 1 : 0);
}
function __matMul(a, b, n) {
  var r = new Array(n * n);
  for (var c = 0; c < n; ++c) for (var row = 0; row < n; ++row) {
    var s = 0; for (var k = 0; k < n; ++k) s += a[k * n + row] * b[c * n + k];
    r[c * n + row] = s;
  }
  return r;
}
function __matCommon(C, n) {
  var P = C.prototype;
  C.identity = function() { return new C(); };
  P.add = function(o) { var r = new C(this); for (var i = 0; i < r.m.length; ++i) r.m[i] += o.m[i]; return r; };
  P.subtract = function(o) { var r = new C(this); for (var i = 0; i < r.m.length; ++i) r.m[i] -= o.m[i]; return r; };
  P.transpose = function() { var r = new C(); for (var i = 0; i < n; ++i) for (var j = 0; j < n; ++j) r.m[i * n + j] = this.m[j * n + i]; return r; };
  P.copy = function() { return new C(this); };
  P.equals = function(o) {
    if (!(o instanceof C)) return false;
    for (var i = 0; i < this.m.length; ++i) if (!(Math.abs(this.m[i] - o.m[i]) < __EPS)) return false;
    return true;
  };
  P.toString = function() { return this.m.join(' '); };
  P.toConfigString = function() { return this.toString(); };
}

class Mat3 { constructor(a) { __matInit(this, 3, a); } }
__matCommon(Mat3, 3);
Mat3.fromTranslation = function(v) { var r = new Mat3(); r.m[6] = v.x; r.m[7] = v.y; return r; };
Mat3.fromScale = function(v) { var r = new Mat3(); r.m[0] = __cmp(v, 'x'); r.m[4] = __cmp(v, 'y'); return r; };
Mat3.fromRotation = function(deg) { var a = deg * __D2R, c = Math.cos(a), s = Math.sin(a); return new Mat3([c, s, 0, -s, c, 0, 0, 0, 1]); };
Mat3.fromBasis = function(r, u) { return new Mat3([r.x, r.y, 0, u.x, u.y, 0, 0, 0, 1]); };
Mat3.fromMat4 = function(M) { var a = M.m; return new Mat3([a[0], a[1], a[2], a[4], a[5], a[6], a[8], a[9], a[10]]); };
Mat3.compose = function(t, rot, s) { return Mat3.fromTranslation(t).rotate(rot).scale(s); };
Mat3.prototype.right = function() { return new Vec3(this.m[0], this.m[1], this.m[2]); };
Mat3.prototype.up = function() { return new Vec3(this.m[3], this.m[4], this.m[5]); };
Mat3.prototype.forward = function() { return new Vec3(this.m[6], this.m[7], this.m[8]); };
Mat3.prototype.translation = function(v) {
  if (v instanceof Vec2) { this.m[6] = v.x; this.m[7] = v.y; return this; }
  return new Vec2(this.m[6], this.m[7]);
};
Mat3.prototype.angle = function() { return Math.atan2(this.m[0], -this.m[1]) * __R2D; };
Mat3.prototype.multiply = function(o) {
  var m = this.m;
  if (o instanceof Mat3) return new Mat3(__matMul(m, o.m, 3));
  if (o instanceof Vec3) return new Vec3(m[0] * o.x + m[3] * o.y + m[6] * o.z, m[1] * o.x + m[4] * o.y + m[7] * o.z, m[2] * o.x + m[5] * o.y + m[8] * o.z);
  if (typeof o === 'number') return new Mat3(m.map(function(e) { return e * o; }));
};
Mat3.prototype.translate = function(v) {
  var m = this.m, r = new Mat3(this);
  for (var i = 0; i < 3; ++i) r.m[6 + i] = m[i] * v.x + m[3 + i] * v.y + m[6 + i];
  return r;
};
Mat3.prototype.rotate = function(deg) {
  var a = deg * __D2R, c = Math.cos(a), s = Math.sin(a), m = this.m, r = new Mat3(this);
  for (var i = 0; i < 3; ++i) { r.m[i] = c * m[i] + s * m[3 + i]; r.m[3 + i] = -s * m[i] + c * m[3 + i]; }
  return r;
};
Mat3.prototype.scale = function(v) {
  var r = new Mat3(this), sx = __cmp(v, 'x'), sy = __cmp(v, 'y');
  for (var i = 0; i < 3; ++i) { r.m[i] *= sx; r.m[3 + i] *= sy; }
  return r;
};
Mat3.prototype.transformPoint = function(v) { var m = this.m; return new Vec2(m[0] * v.x + m[3] * v.y + m[6], m[1] * v.x + m[4] * v.y + m[7]); };
Mat3.prototype.transformDirection = function(v) { var m = this.m; return new Vec2(m[0] * v.x + m[3] * v.y, m[1] * v.x + m[4] * v.y); };
Mat3.prototype.determinant = function() {
  var m = this.m;
  return m[0] * (m[4] * m[8] - m[7] * m[5]) - m[3] * (m[1] * m[8] - m[7] * m[2]) + m[6] * (m[1] * m[5] - m[4] * m[2]);
};
Mat3.prototype.inverse = function() {
  var m = this.m, d = 1 / this.determinant();
  return new Mat3([
    (m[4] * m[8] - m[7] * m[5]) * d, -(m[1] * m[8] - m[7] * m[2]) * d, (m[1] * m[5] - m[4] * m[2]) * d,
    -(m[3] * m[8] - m[6] * m[5]) * d, (m[0] * m[8] - m[6] * m[2]) * d, -(m[0] * m[5] - m[3] * m[2]) * d,
    (m[3] * m[7] - m[6] * m[4]) * d, -(m[0] * m[7] - m[6] * m[1]) * d, (m[0] * m[4] - m[3] * m[1]) * d]);
};
Mat3.prototype.decompose = function() {
  var m = this.m, sx = Math.hypot(m[0], m[1]), sy = Math.hypot(m[3], m[4]);
  if (m[0] * m[4] - m[3] * m[1] < 0) sx = -sx;
  return { translation: new Vec2(m[6], m[7]), rotation: sx !== 0 ? Math.atan2(m[1] / sx, m[0] / sx) * __R2D : 0, scale: new Vec2(sx, sy) };
};

class Mat4 { constructor(a) { __matInit(this, 4, a); } }
__matCommon(Mat4, 4);
Mat4.fromTranslation = function(v) {
  var r = new Mat4();
  if (v instanceof Vec3) { r.m[12] = v.x; r.m[13] = v.y; r.m[14] = v.z; }
  else if (v instanceof Vec2) { r.m[12] = v.x; r.m[13] = v.y; }
  return r;
};
Mat4.fromScale = function(v) { var r = new Mat4(); r.m[0] = __cmp(v, 'x'); r.m[5] = __cmp(v, 'y'); r.m[10] = __cmp(v, 'z'); return r; };
Mat4.fromRotation = function(deg, axis) {
  var a = axis.normalize(), t = deg * __D2R, c = Math.cos(t), s = Math.sin(t), k = 1 - c, x = a.x, y = a.y, z = a.z;
  return new Mat4([c + x * x * k, x * y * k + z * s, x * z * k - y * s, 0,
                   x * y * k - z * s, c + y * y * k, y * z * k + x * s, 0,
                   x * z * k + y * s, y * z * k - x * s, c + z * z * k, 0, 0, 0, 0, 1]);
};
Mat4.fromEuler = function(x, y, z) {
  if (x instanceof Vec3) { z = x.z; y = x.y; x = x.x; }
  var cz = Math.cos(-z * __D2R), sz = Math.sin(-z * __D2R), cy = Math.cos(-y * __D2R), sy = Math.sin(-y * __D2R);
  var cx = Math.cos(-x * __D2R), sx = Math.sin(-x * __D2R);
  return new Mat4([cz * cy, -cy * sz, sy, 0,
                   cx * sz + cz * sy * sx, cz * cx - sz * sy * sx, -cy * sx, 0,
                   sz * sx - cz * cx * sy, cz * sx + cx * sz * sy, cy * cx, 0, 0, 0, 0, 1]);
};
Mat4.fromBasis = function(r, u, f) { return new Mat4([r.x, r.y, r.z, 0, u.x, u.y, u.z, 0, f.x, f.y, f.z, 0, 0, 0, 0, 1]); };
Mat4.lookAt = function(eye, center, up) {
  var f = center.subtract(eye).normalize(), s = f.cross(up).normalize(), u = s.cross(f);
  return new Mat4([s.x, u.x, -f.x, 0, s.y, u.y, -f.y, 0, s.z, u.z, -f.z, 0, -s.dot(eye), -u.dot(eye), f.dot(eye), 1]);
};
Mat4.compose = function(t, rot, s) { return Mat4.fromTranslation(t).multiply(Mat4.fromEuler(rot)).scale(s); };
Mat4.prototype.translation = function(v) {
  if (v instanceof Vec3) { this.m[12] = v.x; this.m[13] = v.y; this.m[14] = v.z; return this; }
  if (v instanceof Vec2) { this.m[12] = v.x; this.m[13] = v.y; this.m[14] = 0; return this; }
  return new Vec3(this.m[12], this.m[13], this.m[14]);
};
Mat4.prototype.right = function() { return new Vec3(this.m[0], this.m[1], this.m[2]); };
Mat4.prototype.up = function() { return new Vec3(this.m[4], this.m[5], this.m[6]); };
Mat4.prototype.forward = function() { return new Vec3(this.m[8], this.m[9], this.m[10]); };
Mat4.prototype.multiply = function(o) {
  var m = this.m;
  if (o instanceof Mat4) return new Mat4(__matMul(m, o.m, 4));
  if (o instanceof Vec4) {
    var r = [0, 0, 0, 0];
    for (var i = 0; i < 4; ++i) r[i] = m[i] * o.x + m[4 + i] * o.y + m[8 + i] * o.z + m[12 + i] * o.w;
    return new Vec4(r[0], r[1], r[2], r[3]);
  }
  if (typeof o === 'number') return new Mat4(m.map(function(e) { return e * o; }));
};
Mat4.prototype.translate = function(v) {
  var m = this.m, r = new Mat4(this), z = (v instanceof Vec2) ? 0 : v.z;
  for (var i = 0; i < 4; ++i) r.m[12 + i] = m[i] * v.x + m[4 + i] * v.y + m[8 + i] * z + m[12 + i];
  return r;
};
Mat4.prototype.rotate = function(deg, axis) { return this.multiply(Mat4.fromRotation(deg, axis)); };
Mat4.prototype.scale = function(v) {
  var r = new Mat4(this), s = [__cmp(v, 'x'), __cmp(v, 'y'), __cmp(v, 'z')];
  for (var c = 0; c < 3; ++c) for (var i = 0; i < 4; ++i) r.m[c * 4 + i] *= s[c];
  return r;
};
Mat4.prototype.transformPoint = function(v) {
  var m = this.m;
  return new Vec3(m[0] * v.x + m[4] * v.y + m[8] * v.z + m[12], m[1] * v.x + m[5] * v.y + m[9] * v.z + m[13], m[2] * v.x + m[6] * v.y + m[10] * v.z + m[14]);
};
Mat4.prototype.transformDirection = function(v) {
  var m = this.m;
  return new Vec3(m[0] * v.x + m[4] * v.y + m[8] * v.z, m[1] * v.x + m[5] * v.y + m[9] * v.z, m[2] * v.x + m[6] * v.y + m[10] * v.z);
};
// 4x4 tersi / determinant: kofaktör açılımı (3x3 alt determinantlarla)
function __det3(a, b, c, d, e, f, g, h, i) { return a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g); }
function __minor(m, row, col) {
  var v = [];
  for (var c = 0; c < 4; ++c) if (c !== col) for (var r = 0; r < 4; ++r) if (r !== row) v.push(m[c * 4 + r]);
  return __det3(v[0], v[3], v[6], v[1], v[4], v[7], v[2], v[5], v[8]);
}
Mat4.prototype.determinant = function() {
  var d = 0; for (var c = 0; c < 4; ++c) d += ((c & 1) ? -1 : 1) * this.m[c * 4] * __minor(this.m, 0, c);
  return d;
};
Mat4.prototype.inverse = function() {
  var r = new Mat4(), cof = new Array(16);
  for (var c = 0; c < 4; ++c) for (var row = 0; row < 4; ++row) cof[c * 4 + row] = (((row + c) & 1) ? -1 : 1) * __minor(this.m, row, c);
  var det = 0; for (var c = 0; c < 4; ++c) det += this.m[c * 4] * cof[c * 4];
  // tersi = ek matris / det; ek matris = kofaktörlerin devriği
  for (var c = 0; c < 4; ++c) for (var row = 0; row < 4; ++row) r.m[c * 4 + row] = cof[row * 4 + c] / det;
  return r;
};
Mat4.prototype.extractEuler = function() {
  var m = this.m, z = Math.atan2(m[1], m[0]), y = Math.atan2(-m[2], Math.hypot(m[6], m[10]));
  var s = Math.sin(z), c = Math.cos(z), x = Math.atan2(s * m[8] - c * m[9], c * m[5] - s * m[4]);
  return new Vec3(x * __R2D, y * __R2D, z * __R2D);
};
Mat4.prototype.normalMatrix = function() { return Mat3.fromMat4(this).inverse().transpose(); };
Mat4.prototype.decompose = function() {
  var m = this.m, sx = Math.hypot(m[0], m[1], m[2]), sy = Math.hypot(m[4], m[5], m[6]), sz = Math.hypot(m[8], m[9], m[10]);
  if (__det3(m[0], m[4], m[8], m[1], m[5], m[9], m[2], m[6], m[10]) < 0) sx = -sx;
  var rot = new Mat4(this), s = [sx, sy, sz];
  for (var c = 0; c < 3; ++c) if (s[c] !== 0) for (var i = 0; i < 3; ++i) rot.m[c * 4 + i] /= s[c];
  rot.m[12] = rot.m[13] = rot.m[14] = 0;
  return { translation: new Vec3(m[12], m[13], m[14]), rotation: rot.extractEuler(), scale: new Vec3(sx, sy, sz) };
};

var __global = (function() { return this; })();
__global.Vec2 = Vec2; __global.Vec3 = Vec3; __global.Vec4 = Vec4; __global.Mat3 = Mat3; __global.Mat4 = Mat4;

// Qt V4 regex lookbehind desteklemez: literal /(?<!X)Y/ derlenir ama hiç eşleşmez, new RegExp hata verir.
// WE (V8) destekler. Desenin BAŞINDAKİ tek lookbehind'i elle uygula: Y'yi ara, eşleşmenin öncesi
// (?:X)$ ile kontrol edilir. (3055533383: metindeki "\n" kaçışları satır sonuna çevrilmiyordu)
(function() {
  function lb(re) {
    if (!(re instanceof RegExp)) return null;
    var s = re.source;
    if (s.indexOf('(?<!') !== 0 && s.indexOf('(?<=') !== 0) return null;
    var d = 0, i = 0, cls = false;
    for (; i < s.length; ++i) {
      var c = s[i];
      if (c === '\\') { ++i; continue; }
      if (cls) { if (c === ']') cls = false; continue; }
      if (c === '[') { cls = true; continue; }
      if (c === '(') ++d; else if (c === ')' && --d === 0) break;
    }
    if (i >= s.length) return null;
    var fl = (re.ignoreCase ? 'i' : '') + (re.multiline ? 'm' : '') + (re.unicode ? 'u' : '');
    return { neg: s[3] === '!', pre: new RegExp('(?:' + s.slice(4, i) + ')$', fl),
             body: s.slice(i + 1), fl: fl, global: re.global };
  }
  function find(str, L, all) {
    var re = new RegExp(L.body, L.fl + 'g'), out = [], m;
    while ((m = re.exec(str))) {
      if (L.pre.test(str.slice(0, m.index)) !== L.neg) { out.push(m); if (!all) break; }
      if (m[0].length === 0) re.lastIndex++;
    }
    return out;
  }
  var oReplace = String.prototype.replace, oMatch = String.prototype.match, oTest = RegExp.prototype.test,
      oSearch = String.prototype.search;
  String.prototype.replace = function(p, r) {
    var L = lb(p);
    if (!L) return oReplace.apply(this, arguments);
    var s = String(this), ms = find(s, L, L.global), res = '', last = 0;
    var one = new RegExp(L.body, L.fl);
    for (var k = 0; k < ms.length; ++k) {
      var m = ms[k];
      res += s.slice(last, m.index);
      res += (typeof r === 'function') ? String(r.apply(null, Array.prototype.slice.call(m).concat([m.index, s])))
                                       : oReplace.call(m[0], one, r);
      last = m.index + m[0].length;
    }
    return res + s.slice(last);
  };
  if (String.prototype.replaceAll) {
    var oReplaceAll = String.prototype.replaceAll;
    String.prototype.replaceAll = function(p, r) { return lb(p) ? this.replace(p, r) : oReplaceAll.apply(this, arguments); };
  }
  String.prototype.match = function(p) {
    var L = lb(p);
    if (!L) return oMatch.apply(this, arguments);
    var ms = find(String(this), L, L.global);
    if (!ms.length) return null;
    return L.global ? ms.map(function(m) { return m[0]; }) : ms[0];
  };
  String.prototype.search = function(p) {
    var L = lb(p);
    if (!L) return oSearch.apply(this, arguments);
    var ms = find(String(this), L, false);
    return ms.length ? ms[0].index : -1;
  };
  RegExp.prototype.test = function(str) {
    var L = lb(this);
    if (!L) return oTest.apply(this, arguments);
    return find(String(str), L, false).length > 0;
  };
})();
)JS";
