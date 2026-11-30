#version 450
#extension GL_GOOGLE_include_directive : require
#include "effect_input.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
layout(set = 0, binding = 2) uniform sampler2D source_image;

void main() {
    const vec2 offsets[4] = vec2[](vec2(1, .33), vec2(.33, -1), vec2(-.33, 1), vec2(-1, -.33));
    vec4 sum = vec4(0);
    for (int i = 0; i < 4; ++i) {
        vec2 sample_uv = input_uv(0, uv + offsets[i] / geometry.output_size.xy);
        sum += encode_premul_srgb(texture(source_image, sample_uv));
    }
    color = decode_premul_srgb(sum * .25);
}
