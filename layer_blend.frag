#version 440
// Katman karışım modları (WE colorBlendMode 1..32). WE'nin mod numaraları ve adları
// (Darken, Multiply, ColorBurn, ..., Phoenix, Reflect, Glow) bilinen "glsl-blend" formül
// setiyle örtüşüyor; formüller burada standart tanımlarından yeniden yazıldı.
//   A = katmanın arkasındaki görüntü (WE _rt_FullFrameBuffer), B = katmanın kendi çıktısı
//   sonuç = mix(A, f(A, B), opaklık), opaklık = katmanın alfası
// Çıkış katmanın dikdörtgeninde opak (arkadaki görüntünün yerine geçer).
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float mode;
};
layout(binding = 1) uniform sampler2D source;       // katman (premultiplied)
layout(binding = 2) uniform sampler2D background;   // arkadaki görüntü

float burn(float a, float b) { return b <= 0.0 ? 0.0 : max(1.0 - (1.0 - a) / b, 0.0); }
float dodge(float a, float b) { return b >= 1.0 ? 1.0 : min(a / (1.0 - b), 1.0); }
float overlayF(float a, float b) { return a < 0.5 ? 2.0 * a * b : 1.0 - 2.0 * (1.0 - a) * (1.0 - b); }
float softLight(float a, float b) {
    return b < 0.5 ? 2.0 * a * b + a * a * (1.0 - 2.0 * b) : sqrt(a) * (2.0 * b - 1.0) + 2.0 * a * (1.0 - b);
}
float vivid(float a, float b) { return b < 0.5 ? burn(a, 2.0 * b) : dodge(a, 2.0 * (b - 0.5)); }
float linearLight(float a, float b) {
    return b < 0.5 ? max(a + 2.0 * b - 1.0, 0.0) : min(a + 2.0 * (b - 0.5), 1.0);
}
float pinLight(float a, float b) { return b < 0.5 ? min(a, 2.0 * b) : max(a, 2.0 * (b - 0.5)); }
float reflectF(float a, float b) { return b >= 1.0 ? 1.0 : min(a * a / (1.0 - b), 1.0); }

float lum(vec3 c) { return dot(c, vec3(0.3, 0.59, 0.11)); }
vec3 clipColor(vec3 c) {
    float l = lum(c), n = min(min(c.r, c.g), c.b), x = max(max(c.r, c.g), c.b);
    if (n < 0.0) c = l + (c - l) * l / max(l - n, 1e-5);
    if (x > 1.0) c = l + (c - l) * (1.0 - l) / max(x - l, 1e-5);
    return c;
}
vec3 setLum(vec3 c, float l) { return clipColor(c + (l - lum(c))); }
float sat(vec3 c) { return max(max(c.r, c.g), c.b) - min(min(c.r, c.g), c.b); }
vec3 setSat(vec3 c, float s) {
    float mx = max(max(c.r, c.g), c.b), mn = min(min(c.r, c.g), c.b);
    return mx > mn ? (c - mn) * s / (mx - mn) : vec3(0.0);
}

#define PER(f) vec3(f(A.r, B.r), f(A.g, B.g), f(A.b, B.b))

vec3 blendOp(int m, vec3 A, vec3 B) {
    if (m == 1) return min(A, B);
    if (m == 2) return A * B;
    if (m == 3) return PER(burn);
    if (m == 4 || m == 20) return max(A + B - 1.0, 0.0);
    if (m == 6) return max(A, B);
    if (m == 7) return 1.0 - (1.0 - A) * (1.0 - B);
    if (m == 8) return PER(dodge);
    if (m == 9) return min(A + B, 1.0);
    if (m == 11) return PER(overlayF);
    if (m == 12) return PER(softLight);
    if (m == 13) return vec3(overlayF(B.r, A.r), overlayF(B.g, A.g), overlayF(B.b, A.b));
    if (m == 14) return PER(vivid);
    if (m == 15) return PER(linearLight);
    if (m == 16) return PER(pinLight);
    if (m == 17) return step(0.5, PER(vivid));
    if (m == 18) return abs(A - B);
    if (m == 19) return A + B - 2.0 * A * B;
    if (m == 21) return PER(reflectF);
    if (m == 22) return vec3(reflectF(B.r, A.r), reflectF(B.g, A.g), reflectF(B.b, A.b));
    if (m == 23) return min(A, B) - max(A, B) + 1.0;
    if (m == 24) return (A + B) * 0.5;
    if (m == 25) return 1.0 - abs(1.0 - A - B);
    if (m == 26) return setLum(setSat(B, sat(A)), lum(A));     // hue
    if (m == 27) return setLum(setSat(A, sat(B)), lum(A));     // saturation
    if (m == 28 || m == 30) return setLum(B, lum(A));          // color (tint: [YAKLAŞIK] color gibi)
    if (m == 29) return setLum(A, lum(B));                     // luminosity
    return B;
}

void main() {
    vec4 s = texture(source, qt_TexCoord0);
    vec3 B = s.a > 1e-5 ? s.rgb / s.a : vec3(0.0);   // premultiplied -> düz renk
    float op = s.a;
    vec4 bg = texture(background, qt_TexCoord0);
    vec3 A = bg.a > 1e-5 ? bg.rgb / bg.a : vec3(0.0);
    int m = int(mode + 0.5);
    vec3 r;
    if (m == 5) r = min(A, B);                 // mix'siz modlar (WE common_blending ile aynı)
    else if (m == 10) r = max(A, B);
    else if (m == 31) r = A + B * op;
    else if (m == 32) r = mix(A, A + A * B, op);
    else r = mix(A, blendOp(m, A, B), op);
    // m==5/10'da opaklık uygulanmıyor; katmanın tamamen şeffaf olduğu yerde arka plan kalsın
    if ((m == 5 || m == 10) && op <= 1e-5) r = A;
    fragColor = vec4(clamp(r, 0.0, 1.0) * bg.a, bg.a) * qt_Opacity;
}
