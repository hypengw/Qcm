#version 450
#extension GL_GOOGLE_include_directive : require
#include "effect_input.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
layout(set = 0, binding = 2) uniform sampler2D level3;
layout(set = 0, binding = 3) uniform sampler2D level4;
layout(set = 0, binding = 4) uniform sampler2D level5;

void main() {
    // At blur=1 and blurMax=64 only the last three pyramid levels contribute.
    vec3 value = .2 * to_srgb(texture(level3, input_uv(0, uv)).rgb)
               + .4 * to_srgb(texture(level4, input_uv(1, uv)).rgb)
               + .4 * to_srgb(texture(level5, input_uv(2, uv)).rgb);
    color = vec4(to_linear(value), 1);
}
