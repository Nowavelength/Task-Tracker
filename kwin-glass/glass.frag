// SPDX-License-Identifier: GPL-2.0-or-later
uniform vec2 paneOrigin;
uniform vec2 paneSize;
uniform float cornerRadius;
uniform float opacity;
uniform float edgeSoftness;

const float apparentDepth = 100.0;
const float refraction = 0.60;
const float lightIntensity = 0.70;
// Screen coordinates run downwards. The brightest reflection faces the upper left.
const vec2 lightDirection = vec2(-0.70710678, -0.70710678);

float roundedDistance(vec2 p, vec2 halfSize, float radius)
{
    vec2 q = abs(p) - halfSize + radius;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - radius;
}

vec2 roundedNormal(vec2 p, vec2 halfSize, float radius)
{
    vec2 q = abs(p) - halfSize + radius;
    vec2 corner = max(q, 0.0);
    if (max(corner.x, corner.y) > 0.0001) {
        return normalize(corner) * sign(p);
    }
    return q.x > q.y ? vec2(sign(p.x), 0.0) : vec2(0.0, sign(p.y));
}

vec3 adaptBackdrop(vec3 frost)
{
    float brightness = dot(frost, vec3(0.2126, 0.7152, 0.0722));
    float highlight = max(brightness - 0.17, 0.0);
    // Keep bright backdrops luminous, with a small knee to soften their brightest areas.
    float compression = 0.04 * highlight * highlight / (0.34 + highlight);
    float scale = 1.0 - compression / max(brightness, 0.001);
    // Preserve near-black and lift the refracted middle tones to keep the material clear.
    float detailLift = 0.025 * smoothstep(0.13, 0.30, brightness) * (1.0 - smoothstep(0.43, 0.78, brightness));
    return frost * scale + vec3(detailLift);
}

void main()
{
    vec2 halfSize = paneSize * 0.5;
    vec2 local = point - paneOrigin - halfSize;
    float radius = min(cornerRadius, min(halfSize.x, halfSize.y));
    float distance = roundedDistance(local, halfSize, radius);
    float pixel = max(fwidth(distance), 0.001);
    float coverage = clamp(0.5 - distance / pixel, 0.0, 1.0);
    float rim = clamp(1.0 + distance / pixel, 0.0, 1.0);
    if (edgeSoftness > 0.0) {
        const float centerWeight = 0.56;
        const float sideWeight = 0.22;
        vec2 shift = vec2(0.0, edgeSoftness);
        vec2 distances = vec2(roundedDistance(local - shift, halfSize, radius),
                              roundedDistance(local + shift, halfSize, radius));
        vec2 pixels = max(fwidth(distances), 0.001);
        vec2 sideCoverage = clamp(0.5 - distances / pixels, 0.0, 1.0);
        vec2 sideRim = clamp(1.0 + distances / pixels, 0.0, 1.0);
        // Filter the premultiplied rim with its coverage before sampling the backdrop.
        float rimCoverage = centerWeight * coverage * rim + sideWeight * dot(sideCoverage, sideRim);
        coverage = centerWeight * coverage + sideWeight * (sideCoverage.x + sideCoverage.y);
        rim = rimCoverage / max(coverage, 0.000001);
    }
    if (coverage <= 0.0) {
        discard;
    }

    vec2 normal = roundedNormal(local, halfSize, radius);
    float depth = min(apparentDepth, 0.82 * min(halfSize.x, halfSize.y));
    // The depth limits the band where rays bend. Match the center continuously.
    float edge = clamp(1.0 + distance / depth, 0.0, 1.0);
    float offset = refraction * depth * pow(edge, 3.4);
    // A deeper bevel turns the optical normal gradually around the inside of each corner.
    float bevelRadius = max(radius, 0.8 * depth);
    vec2 opticalNormal = roundedNormal(local, halfSize, bevelRadius);
    vec2 refracted = point - opticalNormal * offset;

    // Spectral dispersion and splay are zero, so all channels follow this ray.
    vec3 frost = adaptBackdrop(frostAt(refracted, vec2(0.0, 1.0)));

    float facing = dot(normal, lightDirection);
    float reflection = 0.18 + 0.16 * max(0.0, facing) + 0.045 * max(0.0, -facing);
    vec3 result = mix(frost, vec3(1.0), lightIntensity * reflection * rim * 2.0);
    float alpha = coverage * opacity;
    fragColor = vec4(result * alpha, alpha);
}
