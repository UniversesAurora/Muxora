// SPDX-License-Identifier: MIT
#version 440

layout(std140, binding = 0) uniform Uniforms {
    vec2 size;    // of the target in pixels
    float spread; // of the averaged pixels
    float reduce; // 1 to only average, 0 to blur
};
layout(binding = 1) uniform sampler2D source;

layout(location = 0) out vec4 fragColor;

void main()
{
    // Row 0 of the target is row 0 of the source on every graphics API.
    vec2 uv = gl_FragCoord.xy / size;
    vec2 texel = 1.0 / vec2(textureSize(source, 0));
    if (reduce > 0.5) {
        vec2 d = spread * texel;
        fragColor = 0.25 * (textureLod(source, uv - d, 0.0) + textureLod(source, uv + d, 0.0)
                            + textureLod(source, uv + vec2(d.x, -d.y), 0.0) + textureLod(source, uv + vec2(-d.x, d.y), 0.0));
        return;
    }
    // The kernel macOS blurs each level of its glass background with.
    vec2 near = 1.960085 * texel;
    vec2 far = 3.920676 * texel;
    vec4 color = 0.105497 * textureLod(source, uv, 0.0);
    color += 0.090186 * (textureLod(source, uv + vec2(near.x, 0.0), 0.0) + textureLod(source, uv - vec2(near.x, 0.0), 0.0)
                         + textureLod(source, uv + vec2(0.0, near.y), 0.0) + textureLod(source, uv - vec2(0.0, near.y), 0.0));
    color += 0.077098 * (textureLod(source, uv + near, 0.0) + textureLod(source, uv - near, 0.0)
                         + textureLod(source, uv + vec2(near.x, -near.y), 0.0) + textureLod(source, uv + vec2(-near.x, near.y), 0.0));
    color += 0.056341 * (textureLod(source, uv + vec2(far.x, 0.0), 0.0) + textureLod(source, uv - vec2(far.x, 0.0), 0.0)
                         + textureLod(source, uv + vec2(0.0, far.y), 0.0) + textureLod(source, uv - vec2(0.0, far.y), 0.0));
    fragColor = color;
}
