// SPDX-License-Identifier: MIT
//
// The optics of Liquid Glass. Follows the glass and distance field shaders of
// IPR, Copyright (c) 2025-2026 ktiays, MIT license
// (third_party/licenses/uiui.txt).
#version 440
#extension GL_GOOGLE_include_directive : require
#include "glass.glsl"

layout(binding = 1) uniform sampler2D source;  // what is behind
layout(binding = 2) uniform sampler2D blurred; // the same, softer from level to level

layout(location = 0) in vec2 position;
layout(location = 0) out vec4 fragColor;

const vec3 luma = vec3(0.2126, 0.7152, 0.0722);
const float small = 1e-6;

float saturate(float value) { return clamp(value, 0.0, 1.0); }
vec3 saturate(vec3 value) { return clamp(value, vec3(0.0), vec3(1.0)); }

vec3 apply(vec4 rows[3], vec3 color)
{
    vec4 c = vec4(color, 1.0);
    return vec3(dot(rows[0], c), dot(rows[1], c), dot(rows[2], c));
}

// --- Shape -----------------------------------------------------------------

// The corners of macOS, whose curve starts 1.516 radii before the corner, as
// a polynomial of the angle. They are circular where a side is too short.
const float expansion = 1.516390;

float cornerQuartic(float t)
{
    return (((-0.5398552 * t + 1.8142069) * t - 1.9336953) * t + 0.3369532) * t + 0.4460091;
}

// Distance to the edge and the direction away from it.
vec3 shapeField(vec2 p, vec4 rect, vec4 corner)
{
    vec2 local = p - rect.xy;
    vec2 signs = vec2(local.x >= 0.0 ? 1.0 : -1.0, local.y >= 0.0 ? 1.0 : -1.0);
    vec2 a = abs(local);
    float extent = corner.x * expansion;
    vec2 beyond = a - rect.zw;
    vec2 q = beyond + mix(extent, corner.x, max(corner.y, corner.z));
    vec2 u = max(vec2(0.0), (beyond + extent) / extent);
    float reach = length(u);
    float high = max(u.x, u.y);
    float t = high > 0.0 ? min(u.x, u.y) / high : 0.0;
    float continuous = reach + 1.0 - 1.0 / (1.0 - t * t * saturate(reach) * cornerQuartic(t));
    float circular = length(max(expansion * u - (expansion - 1.0), vec2(0.0))) / expansion + 1.0 - 1.0 / expansion;
    float alongX = mix(continuous, circular, corner.y);
    float alongY = mix(continuous, circular, corner.z);
    float side = u.y > u.x ? 1.0 : -1.0;
    float contour = mix(alongX, alongY, saturate(0.5 - side + side * t)) - 1.0;

    vec2 outside = max(vec2(0.0), q);
    float square = dot(outside, outside);
    vec2 direction = q.x > q.y ? vec2(1.0, 0.0) : vec2(0.0, 1.0);
    if (square > 0.0)
        direction = outside / sqrt(square);
    // On large glass the light runs around it rather than along its sides.
    vec2 ellipse = vec2(a.x, rect.z * a.y / rect.w);
    if (dot(ellipse, ellipse) > 0.0)
        direction = normalize(mix(direction, normalize(ellipse), fill.w));
    return vec3(min(max(q.x, q.y), 0.0) + extent * contour, direction * signs);
}

// Joins two shapes where their edges face each other closer than `reach`.
vec3 merge(vec3 a, vec3 b, float reach)
{
    vec2 apart = a.yz - b.yz;
    float k = reach * min(1.0, 0.25 * dot(apart, apart));
    vec3 nearer = a.x <= b.x ? a : b;
    if (k <= 1e-5)
        return nearer;
    float h = max(k - abs(a.x - b.x), 0.0) / k;
    float share = 0.5 * h * h;
    return vec3(nearer.x - k * h * h * h / 6.0, mix(b.yz, a.yz, a.x <= b.x ? 1.0 - share : share));
}

// A right angle with a round tip that flares out into the edge it stands on.
vec3 withArrow(vec3 body, vec2 p)
{
    const float roundness = 2.0;
    const float flare = 6.0;
    vec2 across = vec2(-arrow.w, arrow.z);
    vec2 local = p - arrow.xy;
    float side = dot(local, across);
    float depth = -dot(local, arrow.zw) - roundness * 1.4142136;
    vec2 beyond = vec2(abs(side), -depth);
    // Nearer to one of the two sides, or to the tip.
    bool atSide = depth + abs(side) > 0.0;
    float distance = (atSide ? (beyond.x + beyond.y) * 0.7071068 : length(beyond)) - roundness;
    // It ends a little inside the body.
    vec2 towards = arrow.xy - shapes[0].xy;
    distance = max(distance, depth - (abs(dot(towards, arrow.zw)) - dot(shapes[0].zw, abs(arrow.zw))) - flare);
    vec2 away = atSide ? vec2(side < 0.0 ? -0.7071068 : 0.7071068, 0.7071068) : vec2(side, -depth) / max(length(beyond), small);
    vec3 pointer = vec3(distance, away.x * across + away.y * arrow.zw);
    float h = max(flare - abs(body.x - distance), 0.0) / flare;
    float share = 0.5 * h * h;
    vec2 normal = mix(pointer.yz, body.yz, body.x <= distance ? 1.0 - share : share);
    return vec3(min(body.x, distance) - flare * h * h * h / 6.0, normal);
}

vec3 field(vec2 p)
{
    vec3 result = shapeField(p, shapes[0], shapes[1]);
    if (arrow.z != 0.0 || arrow.w != 0.0)
        result = withArrow(result, p);
    int count = int(effects.w);
    for (int index = 1; index < count; ++index)
        result = merge(shapeField(p, shapes[2 * index], shapes[2 * index + 1]), result, detail.w);
    return result;
}

// --- What is behind --------------------------------------------------------

vec2 sourcePoint(vec2 p) { return vec2(dot(sourceX.xyz, vec3(p, 1.0)), dot(sourceY.xyz, vec3(p, 1.0))); }

float levelOf(float radius)
{
    float texels = 1.6 * radius * detail.x;
    return log2(texels < 2.0 ? 0.5 * texels + 1.0 : texels);
}

// Levels below 0 lie between `source` and the first level of `blurred`.
vec4 behind(vec2 p, float level)
{
    vec2 uv = sourcePoint(p);
    level += detail.y;
    if (level >= 0.0)
        return textureLod(blurred, uv, level);
    vec4 sharp = textureLod(source, uv, 0.0);
    return level <= -lightStyle.w ? sharp : mix(textureLod(blurred, uv, 0.0), sharp, -level / lightStyle.w);
}

vec3 straight(vec4 color) { return color.rgb / max(color.a, small); }

// How far a bevel bends at a depth: `amount` at the edge, nothing at `height`.
float bend(float depth, float amount, float height)
{
    if (amount == 0.0 || height <= 0.0)
        return 0.0;
    float u = saturate(depth / height);
    return amount * (1.0 - sqrt(max(0.0, u * (2.0 - u))));
}

float layeredRadius(float distance)
{
    vec4 d = blurDistances;
    vec4 o = blurOpacities;
    float opacity = o.x;
    if (distance >= d.w)
        opacity = o.w;
    else if (distance >= d.z)
        opacity = mix(o.z, o.w, (distance - d.z) / max(d.w - d.z, small));
    else if (distance >= d.y)
        opacity = mix(o.y, o.z, (distance - d.y) / max(d.z - d.y, small));
    else if (distance > d.x)
        opacity = mix(o.x, o.y, (distance - d.x) / max(d.y - d.x, small));
    return outer.z * opacity;
}

vec3 dispersed(vec2 p, vec2 offset, float level)
{
    vec4 a = behind(p - offset, level);
    vec4 b = behind(p - 0.5 * offset, level);
    vec4 c = behind(p, level);
    vec4 d = behind(p + 0.5 * offset, level);
    vec4 e = behind(p + offset, level);
    return straight(a) * vec3(0.0, 0.0, 0.65) + straight(b) * vec3(0.0, 0.25, 0.35)
        + straight(c) * vec3(0.0, 0.5, 0.0) + straight(d) * vec3(0.35, 0.25, 0.0) + straight(e) * vec3(0.65, 0.0, 0.0);
}

// --- Layers ----------------------------------------------------------------

vec3 faceTone(vec3 color)
{
    // The brighter, the more is held back: white comes out as faceStyle.y.
    color *= 1.0 - (1.0 - faceStyle.y) * saturate(dot(color, luma));
    return apply(face, color);
}

// `solid` tells how much there is behind.
vec3 faceColor(float distance, vec2 normal, out float solid)
{
    float depth = -distance;
    float inner = bend(depth, refraction.x, refraction.y);
    vec2 bent = position + (inner + bend(depth, rimStyle.z, rimStyle.w)) * normal;
    float level = levelOf(layeredRadius(distance + inner));
    vec3 color;
    float aberration = bend(depth, effects.y, effects.z);
    if (aberration > 0.0) {
        vec2 tangent = vec2(-normal.y, normal.x);
        color = dispersed(bent, aberration * (tangent * faceStyle.z + normal * faceStyle.w), level);
    } else {
        color = straight(behind(bent, level));
    }
    solid = behind(bent, level).a;

    if (fill.x + fill.y + fill.z > 0.0) {
        vec3 soft = straight(behind(position, levelOf(outer.w)));
        vec3 mixed = fill.y * max(color, soft) + fill.x * min(color, soft) + (1.0 - fill.x - fill.y) * color;
        color = mix(mixed, soft, fill.z);
    }
    float edge = outer.x * smoothstep(outer.y, 0.0, distance);
    if (edge > 0.0) {
        float shift = bend(depth, refraction.z, refraction.w);
        color = mix(color, straight(behind(position + shift * normal, levelOf(layeredRadius(distance + shift)))), edge);
    }
    color = mix(color, faceTone(color), faceStyle.x);

    if (bleedStyle.z > 0.0) {
        float band = 1.0 - smoothstep(0.0, 1.0, distance);
        vec3 around = straight(behind(position + bend(depth, bleedStyle.x, bleedStyle.x) * normal, levelOf(bleedStyle.y)));
        float tone = saturate(dot(color, luma));
        tone = bleedStyle.w > 0.5 ? tone : 1.0 - tone;
        color = mix(color, apply(bleed, around), band * tone * tone * tone * bleedStyle.z);
    }
    return mix(color, saturate(apply(tint, color)), effects.x);
}

// 1 well inside, 0 well outside, a Gaussian in between.
float falloff(float z)
{
    float a = abs(clamp(z, -2.0, 2.0));
    float t = 1.0 / (1.0 + 0.3275911 * a);
    float tail = ((((1.061405429 * t - 1.453152027) * t + 1.421413741) * t - 0.284496736) * t + 0.254829592) * t * exp(-a * a);
    float error = z >= 0.0 ? 1.0 - tail : tail - 1.0;
    return saturate(0.5 - 0.5023498 * error);
}

float ringOpacity(float coverage)
{
    if (ring.w <= 0.0)
        return 0.0;
    float distance = field(position - vec2(0.0, ring.z)).x / (ring.y * 1.4142136);
    float band = saturate(falloff(distance) - falloff(distance + ring.x / (ring.y * 1.4142136)));
    return ring.w * band * mix(1.0, coverage, rimStyle.y);
}

// Gives the light of a lobe its curve: even at an amount of 0.5.
float shaped(float value, float amount)
{
    return value / max((1.0 - value) * (1.0 / amount - 2.0) + 1.0, 1e-4);
}

// The outline darkens at the sides, less towards the top and the bottom,
// where the lobes of both sides add up...
float rimOpacity(float distance, float width, vec2 normal, float coverage)
{
    if (rim.w <= 0.0)
        return 0.0;
    float envelope = saturate(-(distance + rimStyle.x) / width + 0.5) * (1.0 - coverage);
    float lobes = (max(normal.x - rim.y, 0.0) + max(-normal.x - rim.y, 0.0)) / max(1.0 - rim.y, small);
    return envelope * shaped(saturate(lobes), rim.x);
}

// ...where the light falls on it: a sharp line and a soft glow below it. They
// add up to more than the highlight alone, as they do in macOS.
float lobe(float depth, float width, float height, float cosine, float facing, float amount, bool sharp)
{
    if (height <= 0.0)
        return 0.0;
    float t = saturate(depth / height);
    float radial = sharp ? 1.0 - 0.75 * t : 1.0 - t;
    float edges = saturate(depth / width + 0.5) * saturate((height - depth) / width + 0.5);
    float value = radial * edges * saturate((facing - cosine) / max(1.0 - cosine, 1e-4));
    return shaped(value, amount);
}

float highlightOpacity(float distance, float width, vec2 normal)
{
    float facing = abs(normal.y);
    return lobe(-distance, width, highlight.x, highlight.y, facing, 0.5, true)
         + lobe(-distance, width, highlight.z, highlight.w, facing, 0.075, false);
}

// Light under the pointer: an even square and a glare that burns out.
vec3 lit(vec3 color)
{
    vec2 from = position - light.xy;
    if (lightStyle.x > 0.0) {
        vec2 inside = saturate(vec3(light.z - abs(from) + 0.5, 0.0)).xy;
        vec3 brighter = mix(vec3(dot(color, luma)), color, 1.2) + 0.05;
        color += lightStyle.x * inside.x * inside.y * (brighter - color);
    }
    if (lightStyle.y > 0.0) {
        float glare = 0.256 * exp(-dot(from, from) / (3.88 * light.w * light.w));
        color += lightStyle.y * glare * (lightStyle.z * mix(vec3(dot(color, luma)), color, 1.5) - color);
    }
    return saturate(color);
}

void main()
{
    vec3 here = field(position);
    float distance = here.x;
    float width = max(fwidth(distance), 1e-4);
    float coverage = saturate(0.5 - distance / width);

    vec4 color = vec4(0.0);
    if (coverage < 1.0 && shadow.w > 0.0)
        color.a = shadow.w * falloff(field(position - shadow.xy).x / shadow.z);
    if (coverage > 0.0) {
        float solid;
        vec3 below = faceColor(distance, here.yz, solid);
        color = mix(color, mix(blank, vec4(below, 1.0), solid), coverage);
    }
    float dark = ringOpacity(coverage);
    color = vec4(color.rgb * (1.0 - dark), color.a + (1.0 - color.a) * dark);

    float outline = rimOpacity(distance, width, here.yz, coverage);
    if (outline > small) {
        // Outside the glass the line is made of what is behind it.
        vec4 there = textureLod(source, sourcePoint(position), 0.0);
        vec3 plain = straight(there);
        // It takes on the tone of the glass, but only where that is darker.
        vec3 toned = mix(plain, min(plain, faceTone(plain)), faceStyle.x * outline);
        vec3 full = toned * (1.0 - color.a) + color.rgb;
        full *= 1.0 + rim.z * outline * (3.0 - 2.0 * full);
        float darker = 1.0 + 2.0 * rim.z * outline;
        float alpha = color.a + (1.0 - color.a) * outline;
        // Where nothing is, only the darkening is left.
        color = mix(vec4(color.rgb * darker, 1.0 - (1.0 - color.a) * darker),
                    vec4(full - (1.0 - alpha) * plain, alpha), there.a);
    }
    if (coverage > 0.0) {
        float bright = highlightOpacity(distance, width, here.yz);
        vec3 glass = straight(color);
        if (bright > 0.0)
            glass = saturate(mix(glass, apply(highlightMatrix, glass), bright));
        if (lightStyle.x + lightStyle.y > 0.0)
            glass = mix(glass, lit(glass), coverage);
        // Nothing to brighten: as light over whatever shows through.
        float light = min(bright, 1.0) * max(highlightMatrix[0].w, 0.0) * (1.0 - color.a);
        color = vec4(glass * color.a + light, color.a + light);
    }
    fragColor = vec4(clamp(color.rgb, vec3(0.0), vec3(color.a)), color.a) * detail.z;
}
