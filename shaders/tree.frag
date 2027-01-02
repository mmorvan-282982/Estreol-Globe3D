#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef GF_RAYS                           // variante compilée avec -DGF_RAYS, pour les cartes qui lancent des rayons
#extension GL_EXT_ray_query : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#endif
#include "common.glsl"
// ARBRES, couleur des pixels
//
// Rôle    : découpe les feuilles dans leur support plat, puis les éclaire avec le même Soleil, le même ciel et les mêmes ombres que le terrain.
// Sortie  : une luminance, comme terrain.frag. L'exposition et l'atmosphère viennent ensuite, dans composite.frag.
// Principe : une feuille renvoie une partie de la lumière et en laisse passer une autre, plus jaune. C'est ce qui fait briller un
//            feuillage à contre-jour.
layout(location = 0) in vec3 vUv;
layout(location = 1) in vec3 vRel;
layout(location = 2) in vec3 vNormal;
layout(location = 3) in vec3 vTint;
layout(location = 4) in vec2 vLight;
layout(location = 0) out vec4 oColor;
layout(location = 1) out vec4 oMatter;
layout(location = 2) out vec2 oNormal;

#include "tree_draw.glsl"
BIND(0, 1) uniform sampler2D uTransmittance;   // lumière du Soleil restante après l'atmosphère, précalculée
BIND(2, 0) uniform sampler2DArray uLeaves;     // dessins : clarté, transparence, part de bois, présence

#include "atmosphere.glsl"
#include "shadow.glsl"
#include "tree_cut.glsl"
#include "screen.glsl"

void main() {
    // 1. Découpe des feuilles.
    vec4 t = leaves(vUv);
    if (t.a <= 0.0) discard;

    if (vUv.z > WATER - 0.5) {          // rizière inondée : eau peu profonde, qui montre la boue de face et le ciel en vue rasante ; reflect.frag y ajoute la scène
        vec3 ray = normalize(vRel);
        float mu = dot(uUp, uSunDir), level = smoothstep(-0.12, 0.35, mu), fresnel = 0.03 + 0.97 * pow(1.0 - max(dot(-ray, uUp), 0.0), 5.0);
        vec3 light = mix(vec3(0.05, 0.07, 0.14), vec3(0.16, 0.26, 0.45), level) * level * 0.55, mud = vec3(0.085, 0.072, 0.045);
        vec3 sunny = sunTransmittance(uTransmittance, length(uCamKm), mu) * sunVisibility(uUp);
        vec3 r = reflect(ray, uUp);
        oMatter = vec4(sqrt(mud * 0.5), fresnel);
        oNormal = packNormal(uUp);
        oColor = vec4(mix(mud * (sunny * max(mu, 0.0) + light) / PI, light * mix(2.2, 1.2, max(dot(r, uUp), 0.0)) / PI, fresnel) + sunny * pow(max(dot(r, uSunDir), 0.0), 700.0) * 4.0 * fresnel, 1.0);
        return;
    }

    // 2. Matière : feuille ou bois.
    float bright = t.r * 1.275;
    vec3 albedo = mix(vTint, uBark.rgb, t.b) * bright;
    float through = t.g * (1.0 - t.b);

    // 3. Soleil : lumière renvoyée, douce car un feuillage n'est pas une surface lisse, et lumière traversante.
    vec3 n = normalize(vNormal), ray = normalize(vRel);
    float mu = dot(uUp, uSunDir), facing = dot(n, uSunDir), inside = mix(0.55, 1.0, vLight.x);
    float altitude = max(0.0, (length(uCamKm) - R_GROUND) * 1000.0 + dot(vRel, uUp));
    vec3 sun = sunTransmittance(uTransmittance, R_GROUND + altitude * 0.001, mu) * sunVisibility(n) * inside;
    float back = 0.30 + 0.90 * pow(max(dot(ray, uSunDir), 0.0), 4.0);
    vec3 direct = albedo * max(facing * 0.70 + 0.30, 0.0) + albedo * vec3(1.35, 1.20, 0.55) * through * back * max(0.55 - 0.45 * facing, 0.0);

    // 4. Ciel, vu d'autant moins qu'on est au cœur du feuillage, et un peu de lumière renvoyée par le sol.
    float skyLevel = smoothstep(-0.12, 0.35, mu);
    vec3 sky = mix(vec3(0.05, 0.07, 0.14), vec3(0.16, 0.26, 0.45), skyLevel) * skyLevel * 0.80;   // un peu plus que sur un mur : les feuilles se renvoient la lumière
    float open = mix(0.25, 1.0, vLight.x) * (0.68 + 0.32 * dot(n, uUp));
    sky = mix(sky, vec3(dot(sky, vec3(0.30, 0.55, 0.15))) * vec3(1.28, 1.25, 1.33), 0.55 * uIndirect);   // après un ou deux rebonds, moins bleue
    vec3 ambient = sky * mix(1.0, open, uSkyOcclusion) + sun * max(mu, 0.0) * 0.06 * (1.0 - vLight.y);

    oMatter = vec4(sqrt(clamp(albedo, 0.0, 1.0)), 0.0);
    oNormal = packNormal(n);
    oColor = vec4((sun * direct + ambient * albedo) / PI, 1.0);
}
