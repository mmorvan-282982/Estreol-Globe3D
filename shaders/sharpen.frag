#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// NETTETÉ (accentuation adaptée au contraste)
//
// Rôle    : fait ressortir le détail des photos, adouci par l'agrandissement et par le lissage des contours.
// Entrée  : l'image prête pour l'écran, après le lissage s'il est actif.
// Sortie  : l'image accentuée. Aucun détail n'est inventé : seuls les écarts déjà présents sont renforcés.
//
// Principe : on retire au pixel une part de ses quatre voisins. Cette part diminue là où le contraste est déjà fort, ce qui
// évite les halos blancs ou noirs autour des toits.
layout(location = 0) out vec4 oColor;
BIND(2, 0) uniform sampler2D uImage;

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy), last = textureSize(uImage, 0) - 1;
    vec3 c = texelFetch(uImage, p, 0).rgb;
    vec3 n = texelFetch(uImage, min(p + ivec2(0, 1), last), 0).rgb, s = texelFetch(uImage, max(p - ivec2(0, 1), ivec2(0)), 0).rgb;
    vec3 e = texelFetch(uImage, min(p + ivec2(1, 0), last), 0).rgb, w = texelFetch(uImage, max(p - ivec2(1, 0), ivec2(0)), 0).rgb;
    // Marge restante avant le noir ou le blanc : c'est elle qui limite l'accentuation, couleur par couleur.
    vec3 low = min(c, min(min(n, s), min(e, w))), high = max(c, max(max(n, s), max(e, w)));
    vec3 room = sqrt(clamp(min(low, 1.0 - high) / max(high, vec3(1e-3)), 0.0, 1.0));
    vec3 k = room * uAmount * 0.2;
    // Division par la somme des poids : la luminosité moyenne ne change pas.
    oColor = vec4(clamp((c - k * (n + s + e + w)) / (1.0 - 4.0 * k), 0.0, 1.0), 1.0);
}
