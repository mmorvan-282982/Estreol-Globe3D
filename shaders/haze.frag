#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// BRUME ET RAYONS DE LUMIÈRE
//
// Rôle    : ajoute l'air un peu trouble des derniers kilomètres, près du sol. Le Soleil n'y passe pas partout : entre les arbres, les immeubles et
//           les crêtes, l'ombre y découpe des rayons.
// Entrée  : la profondeur et les trois cartes d'ombre.
// Sortie  : la lumière ajoutée et la part de lumière qui traverse, à demi-taille, encore bruitées. composite.frag les lisse.
layout(location = 0) in vec2 vNdc;
layout(location = 0) out vec4 oHaze;

BIND(0, 1) uniform sampler2D uTransmittance;
BIND(0, 2) uniform sampler2DArrayShadow uShadowTex;
BIND(2, 1) uniform sampler2D uDepth;

#include "atmosphere.glsl"
#include "screen.glsl"

const float FAR = 9000.0;               // au-delà, l'atmosphère de composite.frag suffit (m)
const float LAYER = 90.0;               // épaisseur de la couche trouble (m)
const int STEPS = 24;

// Part de Soleil en un point : la plus fine des cartes qui le contient.
float lit(vec3 rel) {
    vec3 base = rel + uShadowOffset;
    for (int i = 0; i < uShadowCount; ++i) {
        vec3 c = (uShadowMat[i] * vec4(base, 1.0)).xyz;
        if (max(abs(c.x), abs(c.y)) > 0.97 || c.z <= 0.0 || c.z >= 1.0) continue;
        return texture(uShadowTex, vec4(c.xy * 0.5 + 0.5, float(i), c.z));
    }
    return 1.0;
}

void main() {
    ivec2 px = ivec2(gl_FragCoord.xy), size = textureSize(uDepth, 0), at = min(px * 2, size - 1);
    float depth = texelFetch(uDepth, at, 0).r;
    vec3 p = placeAt((vec2(at) + 0.5) / vec2(size), max(depth, uNear / 1e6)), ray = toWorld(normalize(p)), up = normalize(uCamKm);
    float end = min(length(p), FAR), eye = max(dot(uShadowOffset, up), 0.0), climb = dot(ray, up), mu = dot(up, uSunDir), c = dot(ray, uSunDir);
    vec3 sun = sunTransmittance(uTransmittance, length(uCamKm), mu);
    float level = smoothstep(-0.12, 0.35, mu);
    vec3 sky = mix(vec3(0.05, 0.07, 0.14), vec3(0.16, 0.26, 0.45), level) * level * 0.55;
    const float g = 0.70;               // les gouttelettes renvoient surtout vers l'avant : les rayons se voient face au Soleil
    float phase = mix(1.0, (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * c, 1.5), 0.75) / (4.0 * PI);
    float thick = 3.2e-4 * uHaze, start = (pattern(px) + 0.5) / 16.0, before = 0.0, trans = 1.0;
    vec3 light = vec3(0.0);
    for (int i = 0; i < STEPS; ++i) {
        float s = float(i + 1) / float(STEPS), t = end * s * s, dt = t - before, m = before + dt * start;
        before = t;
        float density = thick * exp(-max(eye + climb * m, 0.0) / LAYER), keep = exp(-density * dt);
        if (density < 1e-8) continue;
        float shade = mix(1.0, lit(ray * m), uShadowStrength);
        light += trans * (1.0 - keep) * (sun * shade * phase + sky / (2.0 * PI));
        trans *= keep;
    }
    oHaze = vec4(light, trans);
}
