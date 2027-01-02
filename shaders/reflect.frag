#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef GF_RAYS                           // variante compilée avec -DGF_RAYS, pour les cartes qui lancent des rayons
#extension GL_EXT_ray_query : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#endif
#include "common.glsl"
// REFLETS DE LA SCÈNE, suivis à l'écran
//
// Rôle    : montre arbres, ponts et façades dans l'eau, les vitres et les flaques. Le ciel y est déjà, dessiné avec la surface.
// Entrée  : l'image, la profondeur, l'orientation, et la part réfléchie laissée dans l'alpha de la matière.
// Sortie  : la couleur vue dans le miroir et sa sûreté, nulle quand le rayon ne rencontre rien. composite.frag lisse le tout et applique la part réfléchie.
//
// Limite  : ce qui est hors de l'écran ou caché ne peut pas se refléter ; le reflet s'efface alors vers celui du ciel.
layout(location = 0) in vec2 vNdc;
layout(location = 0) out vec4 oMirror;

BIND(2, 0) uniform sampler2D uColor;
BIND(2, 1) uniform sampler2D uDepth;
BIND(2, 3) uniform sampler2D uMatter;
BIND(2, 4) uniform sampler2D uNormal;

#include "screen.glsl"
#ifdef GF_RAYS
BIND(0, 1) uniform sampler2D uTransmittance;
#include "atmosphere.glsl"
#include "rays.glsl"
#include "raylight.glsl"
#endif

const int STEPS = 40;

// Suit le rayon à l'écran ; sans effet sur oMirror s'il ne rencontre rien.
void follow(ivec2 px, ivec2 size, vec3 p, vec3 n, vec3 r) {
    float far = min(p.z * 2.0 + 60.0, 4000.0), before = 0.0, start = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    p += n * p.z * 0.0006;              // décollé de sa propre surface
    for (int i = 0; i < STEPS; ++i) {
        float s = (float(i) + 0.3 + 0.7 * start) / float(STEPS), t = far * s * s;
        vec3 q = p + r * t;
        if (q.z < uNear) return;
        vec2 uv = onScreen(q);
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return;
        float there = uNear / max(textureLod(uDepth, uv, 0.0).r, 1e-9), behind = q.z - there;
        if (behind > 0.0 && behind < max((t - before) * 1.6, 0.4)) {
            // Dichotomie entre les deux derniers pas.
            float a = before, b = t;
            for (int k = 0; k < 6; ++k) {
                float m = 0.5 * (a + b);
                vec3 w = p + r * m;
                if (w.z > uNear / max(textureLod(uDepth, onScreen(w), 0.0).r, 1e-9)) b = m; else a = m;
            }
            uv = onScreen(p + r * b);
            // Un rayon rasant retombe d'abord sur sa propre surface, dont le relief n'est que dessiné : on continue.
            vec3 met = placeAt(uv, textureLod(uDepth, uv, 0.0).r) - p;
            if (dot(met, n) < 0.05 + 0.05 * length(met)) { before = t; continue; }
            ivec2 hit = clamp(ivec2(uv * vec2(size)), ivec2(0), size - 1);
            vec2 edge = smoothstep(vec2(0.0), vec2(0.08), uv) * smoothstep(vec2(0.0), vec2(0.08), 1.0 - uv);
            // Une surface vue de dos ne peut pas donner sa couleur.
            float back = 1.0 - smoothstep(0.0, 0.35, dot(toCamera(unpackNormal(texelFetch(uNormal, hit, 0).rg)), r));
            oMirror = vec4(min(texelFetch(uColor, hit, 0).rgb, vec3(4.0)), edge.x * edge.y * back);
            return;
        }
        before = t;
    }
}

void main() {
    oMirror = vec4(0.0);
    ivec2 px = ivec2(gl_FragCoord.xy), size = textureSize(uDepth, 0);
    float share = texelFetch(uMatter, px, 0).a, depth = texelFetch(uDepth, px, 0).r;
    if (share < 0.015 || depth <= 0.0) return;
    vec3 p = placeAt((vec2(px) + 0.5) / vec2(size), depth), view = normalize(p), n = toCamera(unpackNormal(texelFetch(uNormal, px, 0).rg)), r = reflect(view, n);
    if (dot(r, n) < 0.0) return;
    follow(px, size, p, n, r);
#ifdef GF_RAYS
    // Ce que l'écran ne montre pas : façade vue de dos, immeuble hors du cadre. L'écran garde la priorité, car lui seul a les arbres.
    if (oMirror.a < 0.98) {
        vec3 up = normalize(uCamKm), from = liftOff(toWorld(p), toWorld(n)), dir = normalize(toWorld(r));
        Hit h;
        if (meet(from, dir, 3000.0, HOUSES | GROUND, h)) oMirror = vec4(mix(min(radianceAt(from, dir, h, up), vec3(4.0)), oMirror.rgb, oMirror.a), 1.0);
    }
#endif
}
