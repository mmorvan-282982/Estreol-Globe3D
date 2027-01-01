#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// CUMUL TEMPOREL, avec agrandissement
//
// Rôle    : remplace DLSS sur les cartes qui ne l'ont pas. Chaque image est prise avec un léger décalage ; leur cumul donne une image
//           plus fine et sans escalier, même si la scène est calculée à une taille réduite.
// Entrée  : l'image du moment, le trajet de chaque point depuis l'image précédente, et le cumul précédent.
// Sortie  : le nouveau cumul, à la taille de la fenêtre.
//
// Principe : on retrouve le point dans le cumul grâce à son trajet, on écarte ce qui ne ressemble plus à son voisinage actuel, puis
//            on y mêle une petite part de l'image du moment.
layout(location = 0) out vec4 oColor;   // couleur, puis nombre d'images cumulées / 32

BIND(2, 0) uniform sampler2D uImage;    // image du moment, à la taille de rendu
BIND(2, 1) uniform sampler2D uMotion;   // trajets, en pixels de rendu
BIND(2, 2) uniform sampler2D uPast;     // cumul précédent, à la taille de la fenêtre

// Lecture bicubique (Catmull-Rom) en cinq lectures : une lecture linéaire rendrait le cumul de plus en plus flou.
vec4 sharpRead(vec2 uv) {
    vec2 size = vec2(textureSize(uPast, 0)), p = uv * size, c = floor(p - 0.5) + 0.5, f = p - c;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f), w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2, a = (c - 1.0) / size, b = (c + w2 / w12) / size, d = (c + 2.0) / size;
    vec4 sum = textureLod(uPast, vec2(b.x, a.y), 0.0) * w12.x * w0.y + textureLod(uPast, vec2(a.x, b.y), 0.0) * w0.x * w12.y
             + textureLod(uPast, b, 0.0) * w12.x * w12.y + textureLod(uPast, vec2(d.x, b.y), 0.0) * w3.x * w12.y
             + textureLod(uPast, vec2(b.x, d.y), 0.0) * w12.x * w3.y;
    return sum / (w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y);
}

void main() {
    vec2 uv = gl_FragCoord.xy / vec2(textureSize(uPast, 0)), size = vec2(textureSize(uImage, 0));
    ivec2 last = ivec2(size) - 1;

    // 1. Couleur du moment, pesée selon la distance entre le centre de ce pixel et les points réellement calculés. La portée est celle
    //    d'un pixel de la fenêtre, plus petit qu'un pixel de rendu : c'est ce qui fait gagner en finesse d'une image à l'autre.
    float finer = float(textureSize(uPast, 0).x) / size.x;
    vec2 at = uv * size + uJitter;      // place de ce pixel dans l'image décalée
    ivec2 base = ivec2(floor(at));
    vec3 sum = vec3(0.0), mean = vec3(0.0), square = vec3(0.0);
    float weight = 1e-6, best = 0.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            ivec2 q = clamp(base + ivec2(x, y), ivec2(0), last);
            vec3 c = texelFetch(uImage, q, 0).rgb;
            vec2 d = vec2(base + ivec2(x, y)) + 0.5 - at;
            float w = exp(-3.0 * finer * finer * dot(d, d));
            sum += c * w;
            weight += w;
            best = max(best, w);
            mean += c;
            square += c * c;
        }
    vec3 now = (sum + 1e-6 * texelFetch(uImage, clamp(base, ivec2(0), last), 0).rgb) / weight;
    mean /= 9.0;
    vec3 spread = sqrt(max(square / 9.0 - mean * mean, 0.0));

    // 2. Place de ce point à l'image précédente.
    vec2 before = uv + texelFetch(uMotion, clamp(base, ivec2(0), last), 0).rg / size;
    if (uHistory == 0 || any(lessThan(before, vec2(0.0))) || any(greaterThan(before, vec2(1.0)))) { oColor = vec4(now, 1.0 / 32.0); return; }
    vec4 past = sharpRead(before);

    // 3. Un point caché à l'image précédente n'a rien à y prendre : sa couleur est ramenée dans celles du voisinage.
    vec3 kept = clamp(past.rgb, mean - 1.6 * spread - 0.004, mean + 1.6 * spread + 0.004);

    // 4. Mélange : moyenne exacte des premières images, puis part fixe. Un pixel loin de tout point calculé pèse moins.
    float count = min(past.a * 32.0 + 1.0, 32.0);
    float share = max(1.0 / count, 0.04) * clamp(best * 1.5, 0.05, 1.0);
    // L'eau qui coule n'a pas de trajet connu : son sol, lui, est immobile. Un long cumul la figerait, donc l'image du moment y pèse davantage.
    share = max(share, 0.35 * (1.0 - texelFetch(uImage, clamp(base, ivec2(0), last), 0).a));
    oColor = vec4(mix(kept, now, count < 1.5 ? 1.0 : share), count / 32.0);
}
