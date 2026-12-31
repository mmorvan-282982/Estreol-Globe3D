#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// LUMIÈRE INDIRECTE, un rebond en espace écran
//
// Rôle    : une façade au soleil éclaire la rue d'en face, une pelouse verdit le bas d'un mur, une fenêtre allumée éclaire le trottoir.
// Entrée  : la luminance, la profondeur et l'orientation des surfaces déjà dessinées.
// Sortie  : la lumière reçue, à demi-taille, encore bruitée. composite.frag la lisse et la multiplie par la couleur de la surface.
//
// Limite  : seules les surfaces visibles à l'écran renvoient de la lumière. C'est une approximation, pas un tracé de chemins.
layout(location = 0) in vec2 vNdc;
layout(location = 0) out vec4 oLight;

BIND(2, 0) uniform sampler2D uColor;
BIND(2, 1) uniform sampler2D uDepth;
BIND(2, 4) uniform sampler2D uNormal;

#include "screen.glsl"

const float REACH = 45.0;               // portée (m) : une rue et les étages qui la bordent
const float MAX_SHARE = 0.55;           // portée maximale, en part de la hauteur de l'écran
const int SAMPLES = 28;
const float GAIN = 2.4;                 // tient lieu des rebonds suivants et de ce qui est hors de l'écran

void main() {
    oLight = vec4(0.0);
    ivec2 px = ivec2(gl_FragCoord.xy), size = textureSize(uDepth, 0), at = min(px * 2, size - 1);
    float depth = texelFetch(uDepth, at, 0).r;
    if (depth <= 0.0) return;
    vec3 p = placeAt((vec2(at) + 0.5) / vec2(size), depth);
    float focal = float(size.y) / (2.0 * uTan.y), reach = REACH / p.z * focal, strength = smoothstep(4.0, 14.0, reach);   // de loin, l'effet passe sous le pixel
    if (strength <= 0.0) return;
    vec3 n = toCamera(unpackNormal(texelFetch(uNormal, at, 0).rg));
    reach = min(reach, MAX_SHARE * float(size.y));

    float turn = pattern(px) * 6.2831853 / 16.0, start = fract(pattern(px) * 0.61803);
    vec3 sum = vec3(0.0);
    for (int k = 0; k < SAMPLES; ++k) {
        // Points resserrés près du pixel ; chacun représente la part d'écran qui l'entoure.
        float u = (float(k) + start) / float(SAMPLES), a = float(k) * 2.39996 + turn, r = u * u * reach + 1.5;
        ivec2 q = at + ivec2(vec2(cos(a), sin(a)) * r);
        if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, size))) continue;
        float d = texelFetch(uDepth, q, 0).r;
        if (d <= 0.0) continue;
        vec3 s = placeAt((vec2(q) + 0.5) / vec2(size), d), w = s - p;
        float d2 = dot(w, w);
        if (d2 > REACH * REACH * 4.0) continue;
        w /= sqrt(max(d2, 1e-6));
        float receive = dot(n, w);
        if (receive <= 0.0) continue;
        vec3 m = toCamera(unpackNormal(texelFetch(uNormal, q, 0).rg));
        float send = max(-dot(m, w), 0.0), facing = max(-dot(m, normalize(s)), 0.15);
        // Aire réelle du morceau de surface vu par ces pixels.
        float pixels = 6.2831853 * r * 2.0 * u * reach / float(SAMPLES), area = pixels * s.z * s.z / (focal * focal * facing);
        sum += texelFetch(uColor, q, 0).rgb * min(receive * send * area / (3.14159265 * d2 + area), 0.20);
    }
    // La nuit, les murs éclairés tiennent lieu de lampadaires, qui éclairent d'abord le sol.
    vec3 up = normalize(uCamKm);
    float dark = 1.0 - smoothstep(-0.12, 0.02, dot(up, uSunDir)), flat_ = smoothstep(0.7, 0.95, dot(toWorld(n), up));
    oLight = vec4(sum * strength * GAIN * (1.0 + 7.0 * dark * uNightLights * flat_), 1.0);
}
