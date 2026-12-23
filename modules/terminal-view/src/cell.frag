#version 440

layout(location = 0) in vec2 coordinate;
layout(location = 1) in vec4 tint;
layout(location = 2) in float colored;
// The second one says how much of what is below goes away, for each channel.
layout(location = 0, index = 0) out vec4 result;
layout(location = 0, index = 1) out vec4 hidden;

layout(binding = 1) uniform sampler2D atlas;

// The atlas holds how much a plain glyph covers of each part of a pixel, to
// which the tint gives the colour, or the premultiplied colour of a coloured
// glyph, which comes with a white tint.
void main()
{
    vec4 texel = texture(atlas, coordinate);
    result = texel * tint;
    hidden = mix(texel, vec4(texel.a), colored) * tint.a;
}
