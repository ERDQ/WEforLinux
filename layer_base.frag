#version 440
// Katmanın temel görseli (WE genericimage2): rgb *= brightness, renk *= tint.
// additive=1: colorBlendMode 9/31 — çıkış alfa 0 ile yazılır, Qt'nin premultiplied
// karıştırması bunu arkadaki görüntüye toplama dönüştürür.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float brightness;
    float additive;
    vec4 tint;
};
layout(binding = 1) uniform sampler2D source;
void main() {
    vec4 c = texture(source, qt_TexCoord0);          // premultiplied (Qt dokuları)
    c.rgb *= brightness * tint.rgb;
    c *= qt_Opacity;
    fragColor = additive > 0.5 ? vec4(c.rgb, 0.0) : c;
}
