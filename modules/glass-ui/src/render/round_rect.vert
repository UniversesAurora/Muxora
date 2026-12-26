// SPDX-License-Identifier: MIT
#version 440

layout(location = 0) in vec2 vertex;
layout(location = 1) in vec4 place;  // from the middle of the shape; half its size
layout(location = 2) in vec4 corner; // radius, how circular it is along x and y; width of the border
layout(location = 3) in vec4 fill;   // premultiplied, as is the next
layout(location = 4) in vec4 border;

layout(location = 0) out vec4 shape;
layout(location = 1) flat out vec4 edge;
layout(location = 2) out vec4 fillColor; // may change from side to side
layout(location = 3) flat out vec4 borderColor;

layout(std140, binding = 0) uniform Uniforms {
    mat4 matrix;
    float opacity;
};

out gl_PerVertex { vec4 gl_Position; };

void main()
{
    shape = place;
    edge = corner;
    fillColor = fill * opacity;
    borderColor = border * opacity;
    gl_Position = matrix * vec4(vertex, 0.0, 1.0);
}
