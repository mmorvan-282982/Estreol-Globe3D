#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef GF_RAYS                           // variante compilée avec -DGF_RAYS, pour les cartes qui lancent des rayons
#extension GL_EXT_ray_query : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#endif
#include "common.glsl"
// TERRAIN, couleur des pixels
//
// Rôle    : superpose les images, le relief et l'eau, puis éclaire le résultat.
// Entrée  : N couches d'imagerie, le relief, et ses grandeurs dérivées (pentes, vue du ciel) calculées en amont par CUDA ou en C.
// Sortie  : une luminance, sans limite haute. L'atmosphère et l'exposition viennent ensuite, dans composite.frag.
//
// Étapes  : 1. images  2. mer, fleuves et lacs  3. analyses du relief  4. éclairage  5. lumières de la nuit
layout(location = 0) in vec3 vRel;                           // position relative à la caméra (m)
layout(location = 1) in vec3 vUp;                            // verticale du lieu
layout(location = 2) in vec2 vUv;                            // place dans la tuile, de 0 à 1
layout(location = 0) out vec4 oColor;                        // luminance ; alpha : 1, moins la part d'eau qui coule (voir temporal.frag)
layout(location = 1) out vec4 oMatter;                       // couleur propre (racine carrée) et part réfléchie
layout(location = 2) out vec2 oNormal;                       // orientation, voir screen.glsl

#include "terrain_draw.glsl"
BIND(0, 3) uniform sampler2DArray uPool[32];        // tuiles d'images, rangées par taille

BIND(0, 1) uniform sampler2D uTransmittance;       // lumière du Soleil restante après l'atmosphère, précalculée

#include "atmosphere.glsl"
#include "shadow.glsl"
#include "water.glsl"
#include "river.glsl"
#include "road.glsl"
#include "ground.glsl"
#include "screen.glsl"
#include "finetexture.glsl"

// Teinte selon l'altitude : bleus sous la mer, puis vert, jaune, brun, gris et blanc.
vec3 viridis(float t) {
    if (t < 0.25) return mix(vec3(0.267, 0.005, 0.329), vec3(0.230, 0.322, 0.546), t * 4.0);
    if (t < 0.50) return mix(vec3(0.230, 0.322, 0.546), vec3(0.128, 0.567, 0.551), (t - 0.25) * 4.0);
    if (t < 0.75) return mix(vec3(0.128, 0.567, 0.551), vec3(0.369, 0.789, 0.383), (t - 0.50) * 4.0);
    return mix(vec3(0.369, 0.789, 0.383), vec3(0.993, 0.906, 0.144), (t - 0.75) * 4.0);
}

vec3 inferno(float t) {
    if (t < 0.25) return mix(vec3(0.001, 0.000, 0.014), vec3(0.258, 0.039, 0.406), t * 4.0);
    if (t < 0.50) return mix(vec3(0.258, 0.039, 0.406), vec3(0.578, 0.148, 0.404), (t - 0.25) * 4.0);
    if (t < 0.75) return mix(vec3(0.578, 0.148, 0.404), vec3(0.865, 0.317, 0.226), (t - 0.50) * 4.0);
    return mix(vec3(0.865, 0.317, 0.226), vec3(0.988, 0.998, 0.645), (t - 0.75) * 4.0);
}

vec3 hypsometric(float h) {
    float t = clamp((h - uElevationMin) / max(uElevationMax - uElevationMin, 1.0), 0.0, 1.0);
    if (uElevationPalette == 1) return viridis(t);
    if (uElevationPalette == 2) return vec3(t);
    if (uElevationPalette == 3) return inferno(t);
    float h0 = mix(-6000.0, 5200.0, t);
    if (h0 < 0.0) return mix(vec3(0.30, 0.55, 0.75), vec3(0.01, 0.04, 0.16), clamp(-h0 / 6000.0, 0.0, 1.0));
    vec3 c = mix(vec3(0.10, 0.32, 0.10), vec3(0.62, 0.58, 0.24), smoothstep(0.0, 700.0, h0));
    c = mix(c, vec3(0.42, 0.20, 0.08), smoothstep(700.0, 2200.0, h0));
    c = mix(c, vec3(0.45, 0.42, 0.40), smoothstep(2200.0, 3600.0, h0));
    return mix(c, vec3(0.95), smoothstep(3600.0, 5200.0, h0));
}

// Couleur selon la pente en degrés, par classes : 25, 30, 35 et 45°.
vec3 slopeColor(float degrees) {
    if (degrees < 25.0) return vec3(0.12, 0.45, 0.16);
    if (degrees < 30.0) return vec3(0.90, 0.80, 0.05);
    if (degrees < 35.0) return vec3(0.95, 0.38, 0.02);
    if (degrees < 45.0) return vec3(0.80, 0.03, 0.03);
    return vec3(0.35, 0.05, 0.45);
}

void main() {
    vec2 huv = vUv * uHeightUv.xy + uHeightUv.zw;
    float h = texture(uHeightTex, huv).r;
    vec4 derived = texture(uDerivedTex, huv);

    // Repère local : verticale, est, nord. Le petit terme ajouté évite une division par zéro aux pôles.
    vec3 up = normalize(vUp);
    vec3 east = normalize(vec3(-up.y, up.x, 0.0) + vec3(0.0, 1e-7, 0.0));
    vec3 north = cross(up, east);
    vec3 view = normalize(-vRel);
    float dist = length(vRel);

    // 1. Fusion des couches d'imagerie.
    vec3 albedo = vec3(0.03, 0.06, 0.12);
    if (uHasElevation == 1 && h > 0.0) {   // terre dont aucune photo n'est arrivée : couleur approchée, d'après l'altitude et la latitude, et non un bleu de mer
        float cold = abs(up.z) + h / 9000.0;
        albedo = mix(mix(vec3(0.085, 0.115, 0.045), vec3(0.21, 0.17, 0.11), smoothstep(200.0, 2600.0, h)), vec3(0.62, 0.65, 0.68), smoothstep(0.93, 1.02, cold));
    }
    vec3 night = vec3(0.0);
    // Toutes les fusions s'écrivent c = c * m + b : ce qui se trouve au-dessus de l'eau est cumulé à part.
    vec3 overM = vec3(1.0), overB = vec3(0.0), topM = vec3(1.0), topB = vec3(0.0);   // au-dessus de la mer ; au-dessus des eaux intérieures
    vec4 fresh = vec4(0.0);             // courant, pont, distance à la rive
    float freshRange = 0.0, freshShare = 0.0;
    int freshMap = 0;                   // place de cette carte parmi les couches
    vec3 bare = albedo;                 // sol sous les eaux intérieures
    vec2 roadPlace = uWaveOrigin[7].xy + vUv * uWaveOrigin[7].z;
    float roadPixel = max(length(dFdx(roadPlace)), length(dFdy(roadPlace))) * RIPPLE_PATCH * max(length(up.xy), 0.05);
    vec2 across = dFdx(vUv), along = dFdy(vUv);
    for (int i = 0; i < uLayerCount; ++i) {
        vec4 c = texture(uPool[int(uLayers[i].tile.x)], vec3(vUv * uLayers[i].uv.xy + uLayers[i].uv.zw, uLayers[i].tile.y), uMipBias);
        vec4 info = uLayers[i].info;
        if (uFineTexture == 1 && uLayers[i].tile.z > 0.5 && c.a > 0.99) {   // photo du sol, agrandie par la vue proche
            int pool = int(uLayers[i].tile.x);
            vec2 texels = vec2(textureSize(uPool[pool], 0).xy) * uLayers[i].uv.xy;
            c.rgb = fineTexture(uPool[pool], vec3(vUv * uLayers[i].uv.xy + uLayers[i].uv.zw, uLayers[i].tile.y), c.rgb, max(length(across * texels), length(along * texels)));
        }
        float w = info.x * c.a;
        int mode = int(info.y + 0.5);
        if (mode == 5) { fresh = c; freshRange = info.z; freshShare = info.x; freshMap = i; continue; }   // fleuves et lacs : une carte, pas une image
        if (mode == 6) {                                              // routes et chemins
            c = roadSurface(int(uLayers[i].tile.x), vec3(vUv * uLayers[i].uv.xy + uLayers[i].uv.zw, uLayers[i].tile.y), i < uWaterSlot ? albedo : overB, info.z, roadPlace, roadPixel);
            w = info.x * c.a;
        } else if (mode == 4) w *= 1.0 - smoothstep(info.z, info.w, dist);   // sous-bois, tant que les arbres sont dessinés
        else if (uHasElevation == 1) w *= step(info.z, h) * step(h, info.w);
        if (mode == 3) { night += c.rgb * w; continue; }
        vec3 m = mode == 1 ? 1.0 - w + w * c.rgb : mode == 2 ? 1.0 - w * c.rgb : vec3(1.0 - w);
        vec3 b = mode == 1 ? vec3(0.0) : w * c.rgb;
        if (i < uWaterSlot) albedo = albedo * m + b;
        else { overM *= m; overB = overB * m + b; }
        if (i < uInlandSlot) bare = bare * m + b;
        else { topM *= m; topB = topB * m + b; }
    }

    // 2. Mer : là où le relief local descend sous l'altitude 0.
    float water = 0.0;
    if (uWaterSlot >= 0 && uHasElevation == 1) water = clamp(-h / max(fwidth(h), 0.02), 0.0, 1.0) * uWaterOpacity;

    // 2 bis. Fleuves, rivières et lacs. La rive est une distance, et non un masque : elle reste nette de près.
    float inland = 0.0, shore = 0.0;
    vec2 flow = vec2(0.0);
    if (uInlandSlot >= 0 && freshRange > 0.0) {
        shore = (fresh.a * 2.0 - 1.0) * freshRange;
        float pixel = max(fwidth(shore), 0.02);
        inland = clamp(shore / pixel + 0.5, 0.0, 1.0) * step(0.02, fresh.a) * (1.0 - smoothstep(0.3, 0.7, fresh.b)) * (1.0 - water) * freshShare;
        flow = (fresh.rg * 2.0 - 1.0) * 2.0;   // m/s, comme RiverImage::kFastest
        // Terre mouillée au bord.
        float damp = (1.0 - smoothstep(0.0, 1.4, -shore)) * step(shore, 0.0) * (1.0 - smoothstep(0.5, 2.0, pixel)) * (1.0 - fresh.b) * freshShare;
        albedo *= 1.0 - 0.45 * damp;
    }

    // 3. Analyses issues du relief, au-dessus de l'eau comme du sol.
    if (uHasElevation == 1) {
        float slope = degrees(atan(length(derived.xy)));
        overM *= 1.0 - uHypsometry;
        overB = mix(overB, hypsometric(h), uHypsometry);
        topM *= 1.0 - uHypsometry;
        topB = mix(topB, hypsometric(h), uHypsometry);
        overM *= 1.0 - uSlopeOverlay * (1.0 - water);
        overB = mix(overB, slopeColor(slope), uSlopeOverlay * (1.0 - water));
        if (uContours > 0.0 && h > 0.0) {
            float v = h / uContourInterval, fw = max(fwidth(v), 1e-5);
            float line = 1.0 - smoothstep(0.6, 1.4, abs(fract(v - 0.5) - 0.5) / fw);
            float major = 1.0 - smoothstep(0.9, 2.0, abs(fract(v * 0.2 - 0.5) - 0.5) / (fw * 0.2));
            // On efface les lignes quand elles deviennent plus serrées que les pixels.
            line = max(line * 0.6 * (1.0 - smoothstep(0.15, 0.45, fw)), major * (1.0 - smoothstep(0.15, 0.45, fw * 0.2)));
            overM *= 1.0 - line * uContours;
            overB = mix(overB, vec3(0.10, 0.05, 0.02), line * uContours);
            topM *= 1.0 - line * uContours;
            topB = mix(topB, vec3(0.10, 0.05, 0.02), line * uContours);
        }
    }

    // 4. Éclairage. La normale vient des pentes calculées par pixel, plus fines que les triangles.
    Ground matter = refineGround(albedo * overM + overB, length(derived.xy));
    vec2 grad = derived.xy * uExaggeration * uReliefShading - matter.slope;
    vec3 n = normalize(up - east * grad.x - north * grad.y);
    float r = R_GROUND + max(h, 0.0) * 0.001;
    float mu = dot(up, uSunDir);
    vec3 sun = sunTransmittance(uTransmittance, r, mu) * sunVisibility(max(water, inland) > 0.5 ? up : n);
    float skyView = mix(1.0, derived.z, uSkyOcclusion);
    // Le ciel éclaire moins les creux, et presque plus après le coucher du Soleil.
    float skyLevel = smoothstep(-0.12, 0.35, mu);
    vec3 sky = mix(vec3(0.05, 0.07, 0.14), vec3(0.16, 0.26, 0.45), skyLevel) * skyLevel * 0.55 + vec3(0.0010, 0.0014, 0.0024) * (1.0 - skyLevel);
    vec3 air = mix(sky, vec3(dot(sky, vec3(0.30, 0.55, 0.15))) * vec3(1.28, 1.25, 1.33), 0.55 * uIndirect);   // après un ou deux rebonds, la lumière du ciel est moins bleue
    vec3 irradiance = sun * max(dot(n, uSunDir), 0.0) + air * skyView;
    vec3 own = matter.albedo, face = n, color = own * irradiance / PI;
    float mirror = 0.0;
    if (matter.puddle > 0.0) {          // flaque : un film d'eau lisse, qui montre le ciel ; reflect.frag y ajoute la scène
        face = normalize(mix(n, up, matter.puddle));
        mirror = (0.02 + 0.98 * pow(1.0 - max(dot(up, view), 0.0), 5.0)) * matter.puddle;
        color = mix(color, skyRadiance(reflect(-view, up), up, mu), mirror);
    }

    if (water > 0.0) {
        vec3 sea = shadeWater(albedo, -h, up, east, north, view, dist, sun, sky, mu);
        vec3 above = overB * (sun * max(mu, 0.0) + sky) / PI;
        color = mix(color, sea * overM + above, water);
        own *= 1.0 - water;
        mirror = mix(mirror, gMirror, water);
        face = normalize(mix(face, gFace, water));
    }

    float flowing = 0.0;
    if (inland > 0.0) {
        Stream stream = readStream(freshMap, flow, max(shore, 0.0), h);   // sens, vitesse et chutes, déduits du gradient d'altitude
        vec3 lake = shadeInland(bare, max(shore, 0.0), stream, h, up, east, north, view, sun, sky, mu);
        flowing = inland * smoothstep(0.03, 0.3, stream.speed);
        color = mix(color, lake * topM + topB * (sun * max(mu, 0.0) + sky) / PI, inland);
        own *= 1.0 - inland;
        mirror = mix(mirror, gMirror, inland);
        face = normalize(mix(face, gFace, inland));
    }

    oMatter = vec4(sqrt(clamp(own, 0.0, 1.0)), dist < 20000.0 ? mirror : 0.0);
    oNormal = packNormal(face);

    // 5. Lumières nocturnes, seulement du côté sombre.
    float dark = 1.0 - smoothstep(-0.16, 0.02, mu);
    vec3 glow = max(night - vec3(0.03), 0.0);
    color += glow * vec3(1.0, 0.82, 0.58) * dark * 0.07;

    oColor = vec4(color, 1.0 - flowing);
}
