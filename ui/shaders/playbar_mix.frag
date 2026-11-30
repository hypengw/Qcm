#version 450
#extension GL_GOOGLE_include_directive : require
#define QCM_EFFECT_SLOTS 8
#include "effect_input.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
layout(std140, set = 0, binding = 1) uniform Weights {
    vec4 first;
    vec4 second;
} weights;
layout(set = 0, binding = 2) uniform sampler2D backdrop;
layout(set = 0, binding = 3) uniform sampler2D level1;
layout(set = 0, binding = 4) uniform sampler2D level2;
layout(set = 0, binding = 5) uniform sampler2D level3;
layout(set = 0, binding = 6) uniform sampler2D level4;

void main() {
    vec4 sum = weights.first.x * encode_premul_srgb(texture(backdrop, input_uv(0, uv)))
             + weights.first.y * encode_premul_srgb(texture(level1, input_uv(1, uv)))
             + weights.first.z * encode_premul_srgb(texture(level2, input_uv(2, uv)))
             + weights.first.w * encode_premul_srgb(texture(level3, input_uv(3, uv)))
             + weights.second.x * encode_premul_srgb(texture(level4, input_uv(4, uv)));
    color = decode_premul_srgb(sum);
}
