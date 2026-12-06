#version 440
// WeParticles (we_particles.cpp) partikül vertex shader'ı
layout(location = 0) in vec2 pos;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec4 color;
layout(location = 3) in vec2 uv2;     // sprite sheet: sonraki kare
layout(location = 4) in float blend;  // iki kare arası karışım (WE SPRITESHEETBLEND)
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_color;
layout(location = 2) out vec2 v_uv2;
layout(location = 3) out float v_blend;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float additive;
};
void main() {
    v_uv = uv;
    v_color = color;
    v_uv2 = uv2;
    v_blend = blend;
    gl_Position = qt_Matrix * vec4(pos, 0.0, 1.0);
}
