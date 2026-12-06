#version 440
// genericparticle.frag karşılığı: renk = vertex rengi * doku (overbright vertex renginde).
// Qt Quick premultiplied (One, OneMinusSrcAlpha) karıştırır. Çıkışı premultiplied veriyoruz;
// additive için alfa 0 yazmak hedefi silmeden rgb*a eklenmesini sağlar (One, One ile aynı sonuç).
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_color;
layout(location = 2) in vec2 v_uv2;
layout(location = 3) in float v_blend;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float additive;
};
layout(binding = 1) uniform sampler2D tex;
void main() {
    vec4 t = texture(tex, v_uv);
    if (v_blend > 0.0) t = mix(t, texture(tex, v_uv2), v_blend);   // WE SPRITESHEETBLEND
    vec4 c = v_color * t;
    float a = clamp(c.a, 0.0, 1.0) * qt_Opacity;
    fragColor = vec4(c.rgb * a, additive > 0.5 ? 0.0 : a);
}
