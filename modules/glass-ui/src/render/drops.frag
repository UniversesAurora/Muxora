// SPDX-License-Identifier: MIT
//
// What is on the drops of a menu that comes out of its button: its rows and
// the symbol of the button, one over the other. The outline that the drops
// have together, see field.frag, cuts them off and bends them like the rim of
// a lens. The bend follows IPR, Copyright (c) 2025-2026 ktiays, MIT license
// (third_party/licenses/uiui.txt).
#version 440

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

// Lengths are those of the item, blurs those of what is blurred.
layout(std140, binding = 0) uniform Uniforms {
    mat4 qt_Matrix;
    float qt_Opacity;
    float menuScale;
    float menuShown;
    float menuBlur;
    float buttonScale;
    float buttonShown;
    float buttonBlur;
    float lensScale;  // of everything, about the middle of the menu
    float lensHeight; // how far inwards the rim reaches
    float lensAmount; // how much it bends at the edge
    vec2 extent;      // of the item
    vec2 menuSize;    // at rest
    vec2 symbolSize;
    vec4 menuRect;    // where the drops are
    vec4 buttonRect;
};
layout(binding = 1) uniform sampler2D field;
layout(binding = 2) uniform sampler2D rows;
layout(binding = 3) uniform sampler2D symbol;

// A Gaussian of `spread`, of a picture with nothing around it.
vec4 blurred(sampler2D picture, vec2 size, vec2 at, float spread)
{
    float distance = 0.9 * spread;
    float detail = float(textureSize(picture, 0).x) / size.x;
    float pixel = max(length(dFdx(at)), length(dFdy(at)));
    float level = max(0.0, log2(detail * max(distance, pixel)));
    if (spread == 0.0) {
        vec2 uv = at / size;
        return all(equal(uv, clamp(uv, 0.0, 1.0))) ? textureLod(picture, uv, level) : vec4(0.0);
    }
    vec4 sum = vec4(0.0);
    float weights = 0.0;
    for (int row = -2; row <= 2; ++row) {
        for (int column = -2; column <= 2; ++column) {
            vec2 way = vec2(column, row);
            vec2 uv = (at + way * distance) / size;
            float weight = exp(-0.405 * dot(way, way)); // half of 0.9 squared
            weights += weight;
            if (all(equal(uv, clamp(uv, 0.0, 1.0))))
                sum += weight * textureLod(picture, uv, level);
        }
    }
    return sum / weights;
}

void main()
{
    vec2 p = qt_TexCoord0 * extent;
    vec3 here = texture(field, qt_TexCoord0).xyz;
    float depth = -here.x;
    float width = max(fwidth(depth), 1e-4);
    float coverage = clamp(depth / width + 0.5, 0.0, 1.0);

    float outwards = 1.0 - clamp(depth / max(lensHeight, 1e-4), 0.0, 1.0);
    float bend = lensAmount * (1.0 - sqrt(1.0 - outwards * outwards));
    vec2 middle = menuRect.xy + menuRect.zw / 2.0;
    p = middle + (p + bend * here.yz - middle) / lensScale;

    // The rows hang from the top of their drop, the symbol is in the middle.
    vec2 onMenu = (p - vec2(middle.x, menuRect.y)) / menuScale + vec2(menuSize.x / 2.0, 0.0);
    vec2 onButton = (p - buttonRect.xy - buttonRect.zw / 2.0) / buttonScale + symbolSize / 2.0;
    vec4 below = buttonShown > 0.0 ? buttonShown * blurred(symbol, symbolSize, onButton, buttonBlur) : vec4(0.0);
    vec4 above = menuShown > 0.0 ? menuShown * blurred(rows, menuSize, onMenu, menuBlur) : vec4(0.0);
    fragColor = (above + (1.0 - above.a) * below) * coverage * qt_Opacity;
}
