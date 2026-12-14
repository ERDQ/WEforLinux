#version 440
// WE assets/shaders/downsample_quarter_bloom.frag karşılığı (LDR bloom 1. geçiş):
// 4 noktalı ortalama, en parlak kanal eşiği ne kadar aşıyorsa o kadar geçir, doygunluğu
// artır, güç ve renk tonuyla çarp.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float threshold;
    float strength;
    vec2 texel;
    vec4 tint;
};
layout(binding = 1) uniform sampler2D source;
void main() {
    vec3 c = texture(source, qt_TexCoord0 - texel).rgb
           + texture(source, qt_TexCoord0 + texel).rgb
           + texture(source, qt_TexCoord0 + vec2(-texel.x, texel.y)).rgb
           + texture(source, qt_TexCoord0 + vec2(texel.x, -texel.y)).rgb;
    c *= 0.25;
    float scale = max(max(c.r, c.g), c.b);
    c *= clamp(scale - threshold, 0.0, 1.0);
    float gray = dot(vec3(0.2989, 0.5870, 0.1140), c);
    c = -gray + c * 2.0;
    fragColor = vec4(max(vec3(0.0), c * strength * tint.rgb), 1.0);
}
