#version 440

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
};

layout(binding = 1) uniform sampler2D source;

vec3 decodePq(vec3 encoded)
{
    const float m1 = 2610.0 / 16384.0;
    const float m2 = 2523.0 / 32.0;
    const float c1 = 3424.0 / 4096.0;
    const float c2 = 2413.0 / 128.0;
    const float c3 = 2392.0 / 128.0;
    const float referenceWhiteNits = 203.0;
    vec3 normalized = pow(encoded, vec3(1.0 / m2));
    return pow(max(normalized - c1, 0.0) / (c2 - c3 * normalized), vec3(1.0 / m1))
        * (10000.0 / referenceWhiteNits);
}

vec3 encodeSrgb(vec3 linear)
{
    return mix(1.055 * pow(linear, vec3(1.0 / 2.4)) - 0.055, linear * 12.92,
               lessThanEqual(linear, vec3(0.0031308)));
}

void main()
{
    vec4 pixel = texture(source, qt_TexCoord0);
    vec3 encoded = clamp(pixel.rgb / max(pixel.a, 1e-6), 0.0, 1.0);
    vec3 bt2020 = decodePq(encoded);

    // Compress highlights before the SDR blur and tint so the backdrop keeps its detail.
    const float knee = 0.75;
    const float headroom = 1.0 - knee;
    float luminance = dot(bt2020, vec3(0.2627, 0.6780, 0.0593));
    float compressed = knee + headroom * (1.0 - exp(-max(luminance - knee, 0.0) / headroom));
    float gain = min(luminance, compressed) / max(luminance, 1e-6);
    const mat3 bt2020ToSrgb = mat3( 1.660491, -0.124551, -0.018151,
                                  -0.587641,  1.132900, -0.100579,
                                  -0.072850, -0.008349,  1.118730);
    vec3 linear = clamp(bt2020ToSrgb * (bt2020 * gain), 0.0, 1.0);
    fragColor = vec4(encodeSrgb(linear) * pixel.a, pixel.a) * qt_Opacity;
}
