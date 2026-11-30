#ifndef QCM_EFFECT_INPUT_GLSL
#define QCM_EFFECT_INPUT_GLSL

#ifndef QCM_EFFECT_SLOTS
#define QCM_EFFECT_SLOTS 4
#endif

struct EffectInput {
    vec4 row0;
    vec4 row1;
    vec4 bounds;
    vec4 extent;
};

layout(std140, set = 0, binding = 0) uniform Geometry {
    vec4 output_size;
    EffectInput inputs[QCM_EFFECT_SLOTS];
} geometry;

vec2 input_uv(int slot, vec2 uv) {
    EffectInput input_rect = geometry.inputs[slot];
    vec3 point = vec3(uv, 1.0);
    vec2 mapped = vec2(dot(input_rect.row0.xyz, point), dot(input_rect.row1.xyz, point));
    vec2 half_texel = 0.5 * input_rect.extent.zw;
    vec2 center = 0.5 * (input_rect.bounds.xy + input_rect.bounds.zw);
    return clamp(mapped, min(input_rect.bounds.xy + half_texel, center),
                         max(input_rect.bounds.zw - half_texel, center));
}

vec3 to_linear(vec3 color) {
    return mix(pow((color + 0.055) / 1.055, vec3(2.4)), color / 12.92,
               lessThanEqual(color, vec3(0.04045)));
}

vec3 to_srgb(vec3 color) {
    return mix(1.055 * pow(max(color, 0.0), vec3(1.0 / 2.4)) - 0.055, 12.92 * color,
               lessThanEqual(color, vec3(0.0031308)));
}

vec4 encode_premul_srgb(vec4 color) {
    return color.a > 0 ? vec4(to_srgb(color.rgb / color.a) * color.a, color.a) : vec4(0);
}

vec4 decode_premul_srgb(vec4 color) {
    return color.a > 0 ? vec4(to_linear(color.rgb / color.a) * color.a, color.a) : vec4(0);
}

#endif
