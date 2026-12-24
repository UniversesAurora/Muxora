// SPDX-License-Identifier: MIT
#version 440
#extension GL_GOOGLE_include_directive : require
#include "glass.glsl"

layout(location = 0) in vec2 vertex;
layout(location = 0) out vec2 position;

out gl_PerVertex { vec4 gl_Position; };

void main()
{
    position = vertex;
    gl_Position = matrix * vec4(vertex, 0.0, 1.0);
}
