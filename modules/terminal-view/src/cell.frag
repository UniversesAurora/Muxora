#version 440

layout(location = 0) in vec2 coordinate;
layout(location = 1) in vec4 tint;
layout(location = 0) out vec4 result;

layout(binding = 1) uniform sampler2D atlas;

// The atlas holds premultiplied colour. A plain glyph is white, so the tint
// gives it its colour; a coloured one comes with a white tint.
void main()
{
    result = texture(atlas, coordinate) * tint;
}
