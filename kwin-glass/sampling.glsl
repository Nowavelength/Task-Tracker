// SPDX-License-Identifier: GPL-2.0-or-later

uniform sampler2D sourceTexture;
uniform vec2 textureSize;
in vec2 point;
out vec4 fragColor;

vec3 sampleAt(vec2 p)
{
    return texture(sourceTexture, vec2(p.x, textureSize.y - p.y) / textureSize).rgb;
}

// Gaussian frost with a slightly tighter spread to retain backdrop detail.
// Each linear fetch represents two adjacent one-pixel Gaussian taps.
vec3 frostAt(vec2 p, vec2 axis)
{
    const float weights[10] = float[](
        0.09769433, 0.09063596, 0.07919115, 0.06516248, 0.05049672,
        0.03685303, 0.02532955, 0.01639554, 0.00999465, 0.00336060
    );
    const float offsets[10] = float[](
        1.49435456, 3.48682980, 5.47931100, 7.47180157, 9.46430487,
        11.45682427, 13.44936309, 15.44192463, 17.43451214, 19.02187842
    );
    vec3 result = sampleAt(p) * 0.04977195;
    for (int i = 0; i < 10; ++i) {
        vec2 shift = axis * (0.92 * offsets[i]);
        result += (sampleAt(p + shift) + sampleAt(p - shift)) * weights[i];
    }
    return result;
}
