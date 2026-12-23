#version 440

layout(location = 0) in vec2 position;
layout(location = 1) in vec2 texel;
layout(location = 2) in vec4 color;

layout(location = 0) out vec2 coordinate;
layout(location = 1) out vec4 tint;
layout(location = 2) out float colored;

layout(std140, binding = 0) uniform Uniforms {
    mat4 matrix;
    vec2 atlasSize;
    float opacity;
};

void main()
{
    coordinate = texel / atlasSize;
    tint = vec4(color.rgb, 1.0) * opacity;
    colored = 1.0 - color.a;
    gl_Position = matrix * vec4(position, 0.0, 1.0);
}
