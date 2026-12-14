#version 440
// WE combine.frag: sahne + bloom. Sahne zaten altta çizili; bloom'u alfa 0 ile yazınca Qt'nin
// premultiplied karıştırması (One, OneMinusSrcAlpha) bunu toplama dönüştürür.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
};
layout(binding = 1) uniform sampler2D source;
void main() {
    fragColor = vec4(texture(source, qt_TexCoord0).rgb * qt_Opacity, 0.0);
}
