#version 440
// WE downsample_eighth_blur_v / blur_h_bloom karşılığı: 13 noktalı gauss, adım = step (uv).
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 step;
};
layout(binding = 1) uniform sampler2D source;
void main() {
    const float w[7] = float[7](0.171834, 0.156756, 0.119007, 0.075189, 0.039533, 0.017298, 0.006299);
    vec3 c = texture(source, qt_TexCoord0).rgb * w[0];
    for (int i = 1; i < 7; ++i) {
        c += texture(source, qt_TexCoord0 + step * float(i)).rgb * w[i];
        c += texture(source, qt_TexCoord0 - step * float(i)).rgb * w[i];
    }
    fragColor = vec4(c, 1.0);
}
