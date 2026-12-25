// SPDX-License-Identifier: MIT
// What has scrolled under a bar, as macOS draws it there: washed over with
// the color of the window, blurred more and more towards the outer edge, and
// that mixed with one wide blur of the whole band.
#version 440

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Uniforms {
    mat4 qt_Matrix;
    float qt_Opacity;
    float nearRadius; // of the blur at the outer edge, a quarter of it at the inner one
    float wideRadius;
    float saturation;
    vec2 extent;      // of the band; the lengths above are in the same unit
    vec4 mixing;      // how much the wide blur darkens, lightens and replaces
    vec4 ground;      // under the content
    vec4 wash;        // over it, premultiplied
};
layout(binding = 1) uniform sampler2D content;

// Only of what is in the band: an edge of something just inside it would
// weigh too much if the texture went on with its last row.
vec3 blurred(vec2 at, float radius)
{
    float distance = 0.9 * radius;
    float level = max(0.0, log2(distance * float(textureSize(content, 0).y) / extent.y));
    vec4 sum = vec4(0.0);
    float weights = 0.0;
    for (int row = -2; row <= 2; ++row) {
        for (int column = -2; column <= 2; ++column) {
            vec2 way = vec2(column, row);
            vec2 uv = (at + way * distance) / extent;
            if (any(notEqual(uv, clamp(uv, 0.0, 1.0))))
                continue;
            float weight = exp(-0.405 * dot(way, way)); // half of 0.9 squared
            sum += weight * textureLod(content, uv, level);
            weights += weight;
        }
    }
    sum /= weights;
    vec3 color = sum.rgb + (1.0 - sum.a) * ground.rgb;
    return wash.rgb + (1.0 - wash.a) * color;
}

void main()
{
    vec2 at = qt_TexCoord0 * extent;
    vec3 near = blurred(at, nearRadius * mix(0.25, 1.0, smoothstep(0.0, 1.0, 1.0 - qt_TexCoord0.y)));
    vec3 wide = blurred(at, wideRadius);
    vec3 color = near + mixing.x * (min(near, wide) - near) + mixing.y * (max(near, wide) - near);
    color = mix(color, wide, mixing.z);
    float luminance = dot(color, vec3(0.2126, 0.7152, 0.0722));
    color = clamp(mix(vec3(luminance), color, saturation), 0.0, 1.0);
    fragColor = vec4(color, 1.0) * qt_Opacity;
}
