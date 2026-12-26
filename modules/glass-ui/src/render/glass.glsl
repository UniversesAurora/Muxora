// SPDX-License-Identifier: MIT
// The uniforms of glass.vert and glass.frag, filled by glass_material.cpp.
// Lengths are device independent pixels of the glass item, colors straight
// and gamma-encoded, distances negative inside the glass.

const int mostShapes = 8;

layout(std140, binding = 0) uniform Uniforms {
    mat4 matrix;
    vec4 sourceX;       // factors of x, y and 1 for the texture coordinate
    vec4 sourceY;
    vec4 detail;        // pixels per length that blurs count in, the level they start from, opacity of the item;
                        // opacity of the highlight
    vec4 refraction;    // inner amount and height, outer amount and height
    vec4 outer;         // opacity, distance; blur radius, radius of the fill
    vec4 blurDistances;
    vec4 blurOpacities;
    vec4 fill;          // darken, lighten, normal; how round the light runs
    vec4 face[3];
    vec4 faceStyle;     // opacity, greatest luminance; aberration angle as cosine and sine
    vec4 bleed[3];
    vec4 bleedStyle;    // reach, radius, opacity, 1 when it darkens
    vec4 ring;          // width, radius, offset, opacity
    vec4 shadow;        // offset, radius, opacity
    vec4 rim;           // amount, cosine of the spread, bias, height
    vec4 rimStyle;      // offset; mask of the ring; lens amount and height
    vec4 highlight;     // height, cosine of the spread, height and cosine of the soft light
    vec4 highlightMatrix[3];
    vec4 tint[3];
    vec4 effects;       // opacity of the tint, aberration amount and height, number of shapes
    vec4 light;         // where it was pressed, half the size of the glare, index of the pressed shape
    vec4 lightStyle;    // opacity over all of the shape, of the glare, gain of the glare; levels from `source` to `blurred`
    vec4 arrow;         // tip of the pointer of a popover, and the way it points; no way without one
    vec4 blank;         // the glass where nothing is behind it, premultiplied
    vec4 veil;          // lies over the source, premultiplied
    vec4 ground;        // lies under it, premultiplied
    vec4 extent;        // of the item where the shapes are blurred, else 0
    vec4 shapes[2 * mostShapes]; // middle and half the size; corner radius, how circular it is along x and y, brightness
};
