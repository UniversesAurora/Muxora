// SPDX-License-Identifier: MIT
#version 440
#extension GL_GOOGLE_include_directive : require
#include "shape.glsl"

layout(location = 0) in vec4 shape;
layout(location = 1) flat in vec4 edge;
layout(location = 2) flat in vec4 fillColor;
layout(location = 3) flat in vec4 borderColor;
layout(location = 0) out vec4 fragColor;

void main()
{
    float distance = edgeDistance(abs(shape.xy), shape.zw, edge.xyz);
    // One pixel of the screen, whatever the item is scaled by.
    float width = max(length(vec2(dFdx(distance), dFdy(distance))), 1e-4);
    float inside = clamp(0.5 - distance / width, 0.0, 1.0);
    float within = clamp(0.5 - (distance + edge.w) / width, 0.0, 1.0);
    vec4 line = borderColor * (inside - within);
    fragColor = line + fillColor * inside * (1.0 - line.a);
}
