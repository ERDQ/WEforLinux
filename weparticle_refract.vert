#version 440
// Kırılma (REFRACT) partikülleri: weparticle.vert + ekran uv'si (arkadaki görüntüyü örneklemek için)
layout(location = 0) in vec2 pos;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec4 color;
layout(location = 3) in vec2 uv2;     // (kullanılmıyor; ortak vertex düzeni)
layout(location = 4) in float blend;
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_color;
layout(location = 2) out vec2 v_screen;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float additive;
    vec2 itemSize;
    float refractAmount;
    float normalFormat;
};
void main() {
    v_uv = uv;
    v_color = color;
    v_screen = pos / max(itemSize, vec2(1.0));
    gl_Position = qt_Matrix * vec4(pos, 0.0, 1.0);
}
