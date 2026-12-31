#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// LISSAGE DES CONTOURS (anticrénelage sur l'image finie, famille FXAA)
//
// Rôle    : supprime l'effet d'escalier sur les toits, les murs et les crêtes.
// Entrée  : l'image déjà convertie pour l'écran, lue avec un filtre linéaire.
// Sortie  : la même image, dont seuls les pixels de contour sont modifiés.
//
// Principe : un contour est un saut de luminosité. On suit ce contour des deux côtés jusqu'à ses extrémités, ce qui dit à
// quelle hauteur la vraie ligne traverse le pixel, puis on lit la couleur décalée d'autant.
layout(location = 0) out vec4 oColor;
BIND(2, 0) uniform sampler2D uImage;

const float MIN_CONTRAST = 0.04;        // en dessous, le saut est invisible
const float RELATIVE_CONTRAST = 0.125;  // part de la luminosité locale : les zones claires demandent un saut plus fort
const int STEPS = 12;                   // longueur de contour suivie de chaque côté

// Luminosité perçue : l'oeil est bien plus sensible au vert.
float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
float lumaAt(vec2 uv) { return luma(textureLod(uImage, uv, 0.0).rgb); }

void main() {
    vec2 pixel = 1.0 / vec2(textureSize(uImage, 0)), uv = gl_FragCoord.xy * pixel;
    vec3 centre = textureLod(uImage, uv, 0.0).rgb;

    // 1. Contraste local : la plupart des pixels s'arrêtent ici.
    float m = luma(centre);
    float n = lumaAt(uv + vec2(0.0, pixel.y)), s = lumaAt(uv - vec2(0.0, pixel.y));
    float e = lumaAt(uv + vec2(pixel.x, 0.0)), w = lumaAt(uv - vec2(pixel.x, 0.0));
    float high = max(m, max(max(n, s), max(e, w))), low = min(m, min(min(n, s), min(e, w)));
    float contrast = high - low;
    if (contrast < max(MIN_CONTRAST, high * RELATIVE_CONTRAST)) { oColor = vec4(centre, 1.0); return; }

    // 2. Sens du contour : horizontal si la luminosité varie surtout de haut en bas.
    float ne = lumaAt(uv + pixel), sw = lumaAt(uv - pixel);
    float nw = lumaAt(uv + vec2(-pixel.x, pixel.y)), se = lumaAt(uv + vec2(pixel.x, -pixel.y));
    float vertical = 2.0 * abs(n + s - 2.0 * m) + abs(ne + se - 2.0 * e) + abs(nw + sw - 2.0 * w);
    float horizontal = 2.0 * abs(e + w - 2.0 * m) + abs(ne + nw - 2.0 * n) + abs(se + sw - 2.0 * s);
    bool level = vertical >= horizontal;
    vec2 along = level ? vec2(pixel.x, 0.0) : vec2(0.0, pixel.y);
    vec2 across = level ? vec2(0.0, pixel.y) : vec2(pixel.x, 0.0);

    // 3. Côté du pixel où se trouve le contour : celui du plus grand saut.
    float plus = level ? n : e, minus = level ? s : w;
    float jump = abs(plus - m) >= abs(minus - m) ? plus - m : minus - m;
    if (abs(plus - m) < abs(minus - m)) across = -across;
    float edge = m + 0.5 * jump;        // luminosité à cheval sur le contour

    // 4. Suit le contour dans les deux sens, jusqu'à ce que la luminosité s'en écarte.
    vec2 start = uv + 0.5 * across;
    float left = float(STEPS), right = float(STEPS), endLeft = 0.0, endRight = 0.0;
    for (int i = 1; i <= STEPS; ++i) {
        endLeft = lumaAt(start - along * float(i)) - edge;
        if (abs(endLeft) >= 0.25 * abs(jump)) { left = float(i); break; }
    }
    for (int i = 1; i <= STEPS; ++i) {
        endRight = lumaAt(start + along * float(i)) - edge;
        if (abs(endRight) >= 0.25 * abs(jump)) { right = float(i); break; }
    }

    // 5. Décalage : une demi-maille à l'extrémité la plus proche, rien au milieu de la marche. Il ne s'applique que si le
    //    contour s'écarte bien du côté de ce pixel ; sinon, c'est le pixel d'en face qui sera corrigé.
    float nearest = left < right ? endLeft : endRight;
    float shift = (nearest < 0.0) != (m - edge < 0.0) ? 0.5 - min(left, right) / (left + right) : 0.0;

    // 6. Détails plus fins qu'un pixel, comme une antenne : on se rapproche de la moyenne des voisins.
    float mean = (2.0 * (n + s + e + w) + ne + nw + se + sw) / 12.0;
    float speck = smoothstep(0.0, 1.0, clamp(abs(mean - m) / contrast, 0.0, 1.0));
    shift = max(shift, 0.5 * speck * speck);

    oColor = vec4(textureLod(uImage, uv + shift * across, 0.0).rgb, 1.0);
}
