#version 440

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
};

layout(binding = 1) uniform sampler2D source;

vec3 linearSrgb(vec3 srgb)
{
    return mix(pow((srgb + 0.055) / 1.055, vec3(2.4)), srgb / 12.92,
               lessThanEqual(srgb, vec3(0.04045)));
}

vec3 encodePq(vec3 linear)
{
    const float m1 = 2610.0 / 16384.0;
    const float m2 = 2523.0 / 32.0;
    const float c1 = 3424.0 / 4096.0;
    const float c2 = 2413.0 / 128.0;
    const float c3 = 2392.0 / 128.0;
    const float referenceWhiteNits = 203.0;
    vec3 normalized = pow(linear * (referenceWhiteNits / 10000.0), vec3(m1));
    return pow((c1 + c2 * normalized) / (1.0 + c3 * normalized), vec3(m2));
}

void main()
{
    // Qt Quick layers use premultiplied alpha. Color conversion needs straight RGB.
    vec4 pixel = texture(source, qt_TexCoord0);
    const mat3 srgbToBt2020 = mat3(0.627404, 0.069097, 0.016391,
                                   0.329283, 0.919540, 0.088013,
                                   0.043313, 0.011362, 0.895595);
    vec3 color = clamp(pixel.rgb / max(pixel.a, 1e-6), 0.0, 1.0);
    fragColor = vec4(encodePq(srgbToBt2020 * linearSrgb(color)) * pixel.a, pixel.a) * qt_Opacity;
}
