// SPDX-License-Identifier: MIT
// One of the three buttons in the title bar of a macOS window. Everything is
// in points from the middle of the disc, whose radius is 7. The numbers of the
// material are fitted to what macOS 27.3 draws, over light and dark, to about
// one level of 255.
#version 440

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Uniforms {
    mat4 qt_Matrix;
    float qt_Opacity;
    float extent;  // of the drawn square
    int look;      // red, yellow, green, gray; four more on dark
    int sign;      // cross, line, arrows apart, arrows together
    float inked;   // how much of the sign shows
    float pressed; // how bright the button is, 0 to 1
};

const float radius = 7.0;

struct Look {
    vec4 top;       // color and opacity at the upper edge
    vec4 bottom;    // from halfway down on
    vec4 shade;     // color of the light inside the edge, and how strong it is
    vec4 rim;       // color of the outermost line, and how strong it is
    vec3 rimShape;  // width, how fast it ends towards its tips, where it begins
    vec3 shadeShape; // how far down it lies, how soft and how wide it is
    vec4 glow;      // color of the shadow under it, and how strong it is
    vec2 glowShape; // how far down it lies, how soft it is
    vec3 ink;       // what the sign takes away
};

Look lookOf(int index)
{
    if (index == 0)
        return Look(vec4(1.058, 0.449, 0.411, 1.0), vec4(0.95, 0.439, 0.405, 0.788), vec4(0.976, 0.914, 0.908, 4.0),
                    vec4(0.769, 0.009, 0.003, 1.0), vec3(0.587, 5.0, -0.301), vec3(3.467, 2.033, 0.652),
                    vec4(0.978, 0.126, 0.071, 0.123), vec2(1.021, 1.144), vec3(0.299, 0.57, 0.63));
    if (index == 1)
        return Look(vec4(0.963, 0.686, 0.098, 0.917), vec4(0.987, 0.809, 0.204, 0.917), vec4(1.02, 0.986, 0.93, 4.0),
                    vec4(0.587, 0.13, -0.151, 1.0), vec3(0.583, 5.0, -0.239), vec3(4.206, 2.176, 1.047),
                    vec4(0.968, 0.519, 0.061, 0.125), vec2(0.964, 1.158), vec3(0.185, 0.521, 0.63));
    if (index == 2)
        return Look(vec4(0.371, 0.809, 0.156, 1.0), vec4(0.466, 0.809, 0.292, 0.712), vec4(0.887, 0.995, 0.859, 4.0),
                    vec4(0.039, 0.352, 0.001, 1.0), vec3(0.592, 5.0, -0.43), vec3(3.373, 2.016, 0.487),
                    vec4(0.22, 0.667, 0.061, 0.126), vec2(0.996, 1.094), vec3(0.5, 0.334, 0.6));
    if (index == 3)
        return Look(vec4(0.894, 0.899, 0.94, 0.305), vec4(0.879, 0.89, 0.921, 0.302), vec4(0.808, 0.805, 0.809, 0.351),
                    vec4(0.448, 0.449, 0.479, 0.529), vec3(0.685, 3.51, -1.0), vec3(3.809, 1.874, 2.009),
                    vec4(0.218, 0.361, 0.097, 0.002), vec2(1.848, 0.4), vec3(0.0));
    if (index == 4)
        return Look(vec4(0.978, 0.412, 0.376, 1.0), vec4(0.94, 0.409, 0.383, 1.0), vec4(1.002, 0.907, 0.892, 2.538),
                    vec4(1.053, 0.839, 0.804, 0.847), vec3(0.745, 5.0, -0.541), vec3(3.893, 1.804, 1.86),
                    vec4(0.0), vec2(0.0, 1.0), vec3(0.366, 0.57, 0.63));
    if (index == 5)
        return Look(vec4(0.986, 0.695, 0.049, 1.0), vec4(0.997, 0.81, 0.203, 1.0), vec4(0.996, 0.924, -0.121, 1.284),
                    vec4(1.017, 1.3, 0.875, 0.511), vec3(0.745, 2.341, 0.35), vec3(4.136, 1.7, 2.063),
                    vec4(0.0), vec2(0.0, 1.0), vec3(0.258, 0.557, 0.63));
    if (index == 6)
        return Look(vec4(0.312, 0.772, 0.195, 1.0), vec4(0.302, 0.758, 0.22, 1.0), vec4(0.57, 0.966, -0.152, 1.981),
                    vec4(0.682, 1.064, 0.582, 0.946), vec3(0.748, 3.992, -0.22), vec3(4.016, 1.375, 1.735),
                    vec4(0.0), vec2(0.0, 1.0), vec3(0.5, 0.392, 0.6));
    return Look(vec4(1.041, 1.041, 1.041, 0.184), vec4(0.943, 0.943, 0.942, 0.157), vec4(0.589, 0.589, 0.589, 4.0),
                vec4(0.721, 0.721, 0.721, 0.942), vec3(0.701, 5.0, -0.194), vec3(4.289, 2.796, 0.064),
                vec4(0.0), vec2(0.0, 1.0), vec3(0.0));
}

// Half of the complementary error function, to 0.0003.
float tail(float x)
{
    float t = abs(x);
    float d = 1.0 + t * (0.278393 + t * (0.230389 + t * (0.000972 + t * 0.078108)));
    float value = 0.5 / (d * d * d * d);
    return x < 0.0 ? 1.0 - value : value;
}

float softDisc(vec2 at, float size, float softness)
{
    return tail((length(at) - size) / (softness * 1.41421356));
}

// How much of a pixel lies inside an edge that far away.
float cover(float distance)
{
    return clamp(0.5 - distance / max(fwidth(distance), 1e-4), 0.0, 1.0);
}

float line(vec2 at, vec2 end)
{
    return length(at - end * clamp(dot(at, end) / dot(end, end), -1.0, 1.0)) - 1.0;
}

float sideDistance(vec2 at, vec2 from, vec2 to)
{
    vec2 way = to - from;
    return length(at - from - way * clamp(dot(at - from, way) / dot(way, way), 0.0, 1.0));
}

// A triangle with its right angle at `corner` and its other tips `size` away
// along the axes. That corner is rounder than the tips.
float arrow(vec2 at, vec2 corner, float size, float cornerRadius)
{
    const float tip = 0.35;
    vec2 from = at - corner - tip;
    float side = size - 3.41421356 * tip;
    float outline = min(sideDistance(from, vec2(0.0), vec2(side, 0.0)),
                        min(sideDistance(from, vec2(0.0), vec2(0.0, side)), sideDistance(from, vec2(side, 0.0), vec2(0.0, side))));
    bool inside = from.x > 0.0 && from.y > 0.0 && from.x + from.y < side;
    vec2 bend = cornerRadius + corner - at;
    float round = bend.x > 0.0 && bend.y > 0.0 ? length(bend) - cornerRadius : -radius;
    return max((inside ? -outline : outline) - tip, round);
}

float signDistance(vec2 at)
{
    if (sign == 0)
        return min(line(at, vec2(2.65, 2.65)), line(at, vec2(2.65, -2.65)));
    if (sign == 1)
        return line(at, vec2(3.0, 0.0));
    if (sign == 2)
        return min(arrow(at, vec2(-3.0), 5.12, 0.85), arrow(-at, vec2(-3.0), 5.12, 0.85));
    return min(arrow(-at, vec2(0.0), 5.12, 0.9), arrow(at, vec2(0.0), 5.12, 0.9));
}

void main()
{
    Look own = lookOf(look);
    vec2 at = (qt_TexCoord0 - 0.5) * extent;
    float away = length(at);
    float depth = radius - away;

    float way = clamp((at.y + radius) / 10.5, 0.0, 1.0);
    vec4 body = mix(own.top, own.bottom, way);
    vec3 color = body.rgb * body.a;
    float opacity = body.a;

    vec2 sunk = at - vec2(0.0, own.shadeShape.x);
    float ring = clamp((softDisc(sunk, radius, own.shadeShape.y)
                        - softDisc(sunk, radius - own.shadeShape.z, own.shadeShape.y)) * own.shade.a, 0.0, 1.0);
    color += ring * (own.shade.rgb - opacity);
    opacity += ring * (1.0 - opacity);
    color = clamp(color, 0.0, opacity);

    float along = abs(look < 4 ? at.x : at.y) / max(away, 1e-4);
    float rim = own.rim.a * cover(depth - own.rimShape.x)
        * pow(clamp((along - own.rimShape.z) / (1.0 - own.rimShape.z), 1e-6, 1.0), own.rimShape.y);
    color = mix(color, own.rim.rgb, rim);
    opacity += (1.0 - opacity) * rim;
    color = clamp(color, 0.0, 1.0);

    // The sign is dark that is taken from all that shows there. What shows
    // through the disc is taken for white, which it is in a light title bar.
    float ink = inked * cover(signDistance(at));
    color = max(vec3(0.0), color + ink * (1.0 - opacity - own.ink));
    opacity += ink * (1.0 - opacity);

    // Pressed, all of it is a third brighter in the colors of an Apple screen,
    // also what shows through. In sRGB that is more for the disc.
    float gain = 1.0 + pressed * mix(0.385, 0.333, ink);
    color = min(vec3(1.0), color * gain);
    opacity = clamp(1.0 - (1.0 - opacity) * gain, 0.0, 1.0);

    float edge = cover(-depth);
    float glow = own.glow.a * softDisc(at - vec2(0.0, own.glowShape.x), radius, own.glowShape.y);
    float rest = 1.0 - edge * opacity;
    fragColor = vec4(color * edge + clamp(own.glow.rgb, 0.0, 1.0) * glow * rest, edge * opacity + glow * rest) * qt_Opacity;
}
