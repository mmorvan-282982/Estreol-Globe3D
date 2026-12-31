#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// OMBRES DE CONTACT (occlusion ambiante en espace écran)
//
// Rôle    : assombrit les endroits que le ciel éclaire mal : pied des murs, cours, rues étroites, fonds de ravin.
// Entrée  : la profondeur de l'image 3D, seule. Aucune donnée sur les bâtiments n'est nécessaire.
// Sortie  : un nombre par pixel, de 0 (très enfermé) à 1 (dégagé). Il est lissé puis appliqué par composite.frag.
//
// Principe : pour chaque pixel, on retrouve sa position dans l'espace, puis on regarde 16 points voisins à l'écran. Un voisin
// qui dépasse au-dessus de la surface cache une part du ciel.
layout(location = 0) in vec2 vNdc;                           // position à l'écran, de -1 à 1 (fournie par fullscreen.vert)
layout(location = 0) out float oOpen;

BIND(2, 0) uniform sampler2D uDepth;               // profondeur inversée : plan proche / distance, 0 pour le ciel

const float RADIUS = 10.0;              // portée de l'effet (m), de l'ordre d'une largeur de rue
const float MAX_PIXELS = 90.0;          // portée maximale à l'écran : au-delà, l'effet devient lent et bruité
const int SAMPLES = 16;

// Position d'un point de l'écran dans le repère de la caméra : x à droite, y en haut, z vers l'avant (m).
vec3 position(vec2 uv) {
    float distance_ = uNear / max(textureLod(uDepth, uv, 0.0).r, 1e-9);
    return vec3((uv * 2.0 - 1.0) * uTan * distance_, distance_);
}

// Des deux écarts autour d'un pixel, garde le plus petit : l'autre franchit peut-être le bord d'un toit.
vec3 shorter(vec3 a, vec3 b) { return abs(a.z) < abs(b.z) ? a : b; }

void main() {
    oOpen = 1.0;
    ivec2 px = ivec2(gl_FragCoord.xy);
    if (texelFetch(uDepth, px, 0).r <= 0.0) return;     // ciel
    vec2 size = vec2(textureSize(uDepth, 0)), uv = gl_FragCoord.xy / size, pixel = 1.0 / size;
    vec3 p = position(uv);

    // 1. Taille de la portée à l'écran. De loin, elle ne couvre plus que quelques pixels : l'effet s'efface.
    float reach = RADIUS / p.z * size.y / (2.0 * uTan.y);
    float strength = smoothstep(2.0, 6.0, reach);
    if (strength <= 0.0) return;
    float radius = RADIUS * min(1.0, MAX_PIXELS / reach);
    reach = min(reach, MAX_PIXELS);

    // 2. Orientation de la surface, déduite des pixels voisins, et tournée vers la caméra.
    vec3 dx = shorter(position(uv + vec2(pixel.x, 0.0)) - p, p - position(uv - vec2(pixel.x, 0.0)));
    vec3 dy = shorter(position(uv + vec2(0.0, pixel.y)) - p, p - position(uv - vec2(0.0, pixel.y)));
    vec3 n = normalize(cross(dx, dy));
    if (dot(n, p) > 0.0) n = -n;

    // 3. Seize voisins en spirale. La spirale tourne selon un motif de 4 × 4 pixels, que composite.frag moyenne exactement.
    float angle = float((px.x & 3) * 4 + (px.y & 3)) * 6.2831853 / 16.0;
    float hidden = 0.0;
    for (int k = 0; k < SAMPLES; ++k) {
        float a = float(k) * 2.39996 + angle, r = sqrt((float(k) + 0.5) / float(SAMPLES)) * reach;
        vec2 at = uv + vec2(cos(a), sin(a)) * r * pixel;
        if (any(lessThan(at, vec2(0.0))) || any(greaterThan(at, vec2(1.0)))) continue;
        vec3 v = position(at) - p;
        float d2 = dot(v, v);
        // Hauteur du voisin au-dessus de la surface, moins une tolérance qui évite de tacher les surfaces planes.
        float above = max(dot(n, v) / sqrt(max(d2, 1e-8)) - 0.12, 0.0);
        // Un voisin plus lointain que la portée n'est pas un obstacle : c'est un autre plan de l'image.
        hidden += above * max(0.0, 1.0 - d2 / (radius * radius));
    }
    oOpen = 1.0 - strength * clamp(3.4 * hidden / float(SAMPLES), 0.0, 0.8);
}
