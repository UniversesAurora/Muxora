// SPDX-License-Identifier: MIT
//
// The blurred shapes of glass, for glass.frag and drops.frag: how
// far each place is from the nearest edge and the direction away from it, first
// as it is and then blurred along x and along y. Blurred, two drops close to
// each other have one outline that runs smoothly from one to the other.
#version 440
#extension GL_GOOGLE_include_directive : require
#include "shape.glsl"

const int mostShapes = 8; // as in glass.glsl

layout(std140, binding = 0) uniform Uniforms {
    vec4 target; // pixels per length; number of shapes, 0 to blur; how round the light runs
    vec4 way;    // to the next pixel in the texture, spread of the blur in pixels, 1 for the last time
    vec4 shapes[2 * mostShapes];
};
layout(binding = 1) uniform sampler2D source;

layout(location = 0) out vec4 fragColor;

void main()
{
    // Row 0 of the target is row 0 of the source on every graphics API.
    int count = int(target.z);
    if (count > 0) {
        vec2 p = gl_FragCoord.xy / target.xy;
        vec3 nearest = shapeField(p, shapes[0], shapes[1], target.w);
        for (int index = 1; index < count; ++index) {
            vec3 next = shapeField(p, shapes[2 * index], shapes[2 * index + 1], target.w);
            nearest = next.x < nearest.x ? next : nearest;
        }
        fragColor = vec4(nearest, 1.0);
        return;
    }
    vec2 uv = gl_FragCoord.xy / vec2(textureSize(source, 0));
    vec3 sum = textureLod(source, uv, 0.0).xyz;
    float weights = 1.0;
    int reach = int(ceil(3.0 * way.z));
    for (int step = 1; step <= reach; ++step) {
        float weight = exp(-0.5 * float(step * step) / (way.z * way.z));
        sum += weight * (textureLod(source, uv + float(step) * way.xy, 0.0).xyz + textureLod(source, uv - float(step) * way.xy, 0.0).xyz);
        weights += 2.0 * weight;
    }
    sum /= weights;
    if (way.w > 0.5)
        sum.yz /= max(length(sum.yz), 1e-4);
    fragColor = vec4(sum, 1.0);
}
