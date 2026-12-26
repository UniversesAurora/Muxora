// SPDX-License-Identifier: MIT
//
// The distance field follows IPR, Copyright (c) 2025-2026 ktiays, MIT license
// (third_party/licenses/uiui.txt).

// The corners of macOS, whose curve starts 1.516 radii before the corner, as
// a polynomial of the angle. They are circular where a side is too short.
const float expansion = 1.516390;

float cornerQuartic(float t)
{
    return (((-0.5398552 * t + 1.8142069) * t - 1.9336953) * t + 0.3369532) * t + 0.4460091;
}

// Distance to the edge of a rounded rectangle, negative inside. `a` is the
// place from its middle, without signs, `extents` half its size and `corner`
// the radius and how circular it is along x and y.
float edgeDistance(vec2 a, vec2 extents, vec3 corner)
{
    float extent = corner.x * expansion;
    vec2 beyond = a - extents;
    vec2 q = beyond + mix(extent, corner.x, max(corner.y, corner.z));
    vec2 u = max(vec2(0.0), (beyond + extent) / extent);
    float reach = length(u);
    float high = max(u.x, u.y);
    float t = high > 0.0 ? min(u.x, u.y) / high : 0.0;
    float continuous = reach + 1.0 - 1.0 / (1.0 - t * t * clamp(reach, 0.0, 1.0) * cornerQuartic(t));
    float circular = length(max(expansion * u - (expansion - 1.0), vec2(0.0))) / expansion + 1.0 - 1.0 / expansion;
    float alongX = mix(continuous, circular, corner.y);
    float alongY = mix(continuous, circular, corner.z);
    float side = u.y > u.x ? 1.0 : -1.0;
    float contour = mix(alongX, alongY, clamp(0.5 - side + side * t, 0.0, 1.0)) - 1.0;
    return min(max(q.x, q.y), 0.0) + extent * contour;
}

// Distance to the edge of a shape as in glass.glsl and the direction away from
// it. On large glass the light runs around it rather than along its sides, by
// `roundness`.
vec3 shapeField(vec2 p, vec4 rect, vec4 corner, float roundness)
{
    vec2 local = p - rect.xy;
    vec2 signs = vec2(local.x >= 0.0 ? 1.0 : -1.0, local.y >= 0.0 ? 1.0 : -1.0);
    vec2 a = abs(local);
    vec2 q = a - rect.zw + mix(corner.x * expansion, corner.x, max(corner.y, corner.z));
    vec2 outside = max(vec2(0.0), q);
    float square = dot(outside, outside);
    vec2 direction = q.x > q.y ? vec2(1.0, 0.0) : vec2(0.0, 1.0);
    if (square > 0.0)
        direction = outside / sqrt(square);
    vec2 ellipse = vec2(a.x, rect.z * a.y / rect.w);
    if (dot(ellipse, ellipse) > 0.0)
        direction = normalize(mix(direction, normalize(ellipse), roundness));
    return vec3(edgeDistance(a, rect.zw, corner.xyz), direction * signs);
}
