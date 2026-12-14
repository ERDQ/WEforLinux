#version 440
// WE genericparticle.frag REFRACT yolu: renk = vertex rengi × doku, rgb'si arkadaki görüntünün
// normal map'le kaydırılmış örneğiyle çarpılır. Normal çözme WE common_fragment.h
// DecompressNormalWithMask ile aynı (RG88: xy = gr; DXT/RGBA: x <-> alfa yer değiştirir, mask = w).
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_color;
layout(location = 2) in vec2 v_screen;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float additive;
    vec2 itemSize;
    float refractAmount;
    float normalFormat;   // 0 rgba, 1 rg88, 2 dxt/bc
};
layout(binding = 1) uniform sampler2D tex;
layout(binding = 2) uniform sampler2D normalTex;
layout(binding = 3) uniform sampler2D background;
void main() {
    vec4 al = texture(tex, v_uv);
    vec4 n = texture(normalTex, v_uv);
    vec2 nxy; float mask;
    if (normalFormat > 0.5 && normalFormat < 1.5) { nxy = n.gr * 2.0 - 1.0; mask = n.a; }
    else if (normalFormat > 1.5) { nxy = vec2(n.a, n.g) * 2.0 - vec2(0.965, 1.0); mask = n.r; }
    else { nxy = vec2(n.a, n.g) * 2.0 - 1.0; mask = n.r; }
    // WE (GLSL yolu) y'yi kırpma uzayında çeviriyor; burada ekran uv'si y-aşağı olduğundan çevrilmez
    // WE kaydırmayı partikülün sağ/yukarı vektörleriyle ekrana taşıyor (ComputeScreenRefractionTangents).
    // Dönüş bilgisi vertex'te yok; doku uzayının ekrandaki yönü türevlerden bulunur.
    vec2 sx = dFdx(v_screen) * itemSize, sy = dFdy(v_screen) * itemSize;
    vec2 ux = dFdx(v_uv), uy = dFdy(v_uv);
    float det = ux.x * uy.y - uy.x * ux.y;
    vec2 uDir = vec2(1.0, 0.0), vDir = vec2(0.0, 1.0);
    if (abs(det) > 1e-12) {
        // ekran(px) = S * inverse(U) * uv
        mat2 S = mat2(sx, sy);
        mat2 Uinv = mat2(uy.y, -ux.y, -uy.x, ux.x) / det;
        mat2 M = S * Uinv;
        if (dot(M[0], M[0]) > 1e-12) uDir = normalize(M[0]);
        if (dot(M[1], M[1]) > 1e-12) vDir = normalize(M[1]);
    }
    vec2 off = (uDir * nxy.x + vDir * nxy.y) * refractAmount * mask * v_color.a;
    vec3 bg = texture(background, clamp(v_screen + off, vec2(0.0), vec2(1.0))).rgb;
    vec4 c = v_color * al;
    c.rgb *= bg;
    float a = clamp(c.a, 0.0, 1.0) * qt_Opacity;
    fragColor = vec4(c.rgb * a, additive > 0.5 ? 0.0 : a);
}
