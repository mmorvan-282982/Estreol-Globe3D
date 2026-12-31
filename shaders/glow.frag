#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// ÉCLAT, un étage de réduction
//
// Rôle    : ce qui est plus clair que le blanc de l'écran déborde un peu, comme dans un objectif : Soleil sur une vitre ou sur l'eau, fenêtres la nuit.
// Entrée  : la scène au premier étage, l'étage précédent ensuite. Sortie : la même chose, quatre fois plus petite. composite.frag additionne les étages.
layout(location = 0) out vec4 oColor;
BIND(2, 0) uniform sampler2D uImage;
BIND(2, 5) uniform sampler2D uHalf;     // image à demi-taille : distingue la scène entière des étages suivants

void main() {
    ivec2 size = textureSize(uImage, 0), at = ivec2(gl_FragCoord.xy) * 4;
    bool first = size.x > textureSize(uHalf, 0).x;
    vec3 sum = vec3(0.0);
    float weight = 0.0;
    for (int y = -2; y < 6; y += 1)
        for (int x = -2; x < 6; x += 1) {
            vec3 c = min(texelFetch(uImage, clamp(at + ivec2(x, y), ivec2(0), size - 1), 0).rgb, vec3(30.0));
            float d = length(vec2(x, y) - 1.5), w = max(0.0, 1.0 - d / 4.6);
            if (first) {                // seule la part trop claire déborde ; un point isolé et très vif est retenu, sinon il scintille
                float high = max(c.r, max(c.g, c.b)) * uExposure;
                c *= max(high - 1.1, 0.0) / max(high, 1e-4);
                w /= 1.0 + max(high - 1.1, 0.0) * 0.5;
            }
            sum += c * w;
            weight += w;
        }
    oColor = vec4(sum / max(weight, 1e-4), 1.0);
}
