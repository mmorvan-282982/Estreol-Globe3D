#version 460 core
// Recombinaison des sources : N couches d'imagerie + relief + grandeurs dérivées
// (pentes, vue du ciel) calculées en amont par CUDA ou en C.
in vec3 vRel;
in vec3 vUp;
in vec2 vUv;
layout(location = 0) out vec4 oColor;

const int MAX_LAYERS = 12;
uniform sampler2D uLayer[MAX_LAYERS];
uniform vec4 uLayerUv[MAX_LAYERS];
uniform vec4 uLayerInfo[MAX_LAYERS];    // opacité, mode, altitude min, altitude max
uniform int uLayerCount;

uniform sampler2D uHeightTex;
uniform sampler2D uDerivedTex;
uniform sampler2D uTransmittance;
uniform vec4 uHeightUv;
uniform int uHasElevation;
uniform vec3 uSunDir;
uniform float uExaggeration, uReliefShading, uSkyOcclusion;
uniform float uHypsometry, uSlopeOverlay, uContours, uContourInterval;
uniform int uWater;
uniform float uTime;

// Ombres portées : trois cascades emboîtées, vues depuis la lumière.
uniform sampler2DArrayShadow uShadowTex;
uniform mat4 uShadowMat[3];
uniform float uShadowBias[3];
uniform int uShadowCount;
uniform vec3 uShadowOffset;             // caméra - centre des cascades
uniform float uShadowStrength, uShadowSoftness;

//#include "atmosphere.glsl"

vec3 hypsometric(float h) {
    if (h < 0.0) return mix(vec3(0.30, 0.55, 0.75), vec3(0.01, 0.04, 0.16), clamp(-h / 6000.0, 0.0, 1.0));
    vec3 c = mix(vec3(0.10, 0.32, 0.10), vec3(0.62, 0.58, 0.24), smoothstep(0.0, 700.0, h));
    c = mix(c, vec3(0.42, 0.20, 0.08), smoothstep(700.0, 2200.0, h));
    c = mix(c, vec3(0.45, 0.42, 0.40), smoothstep(2200.0, 3600.0, h));
    return mix(c, vec3(0.95), smoothstep(3600.0, 5200.0, h));
}

vec3 slopeColor(float degrees) {
    if (degrees < 25.0) return vec3(0.12, 0.45, 0.16);
    if (degrees < 30.0) return vec3(0.90, 0.80, 0.05);
    if (degrees < 35.0) return vec3(0.95, 0.38, 0.02);
    if (degrees < 45.0) return vec3(0.80, 0.03, 0.03);
    return vec3(0.35, 0.05, 0.45);
}

// Vagues : somme d'ondes sur des directions fixes, atténuée avec la distance.
vec2 waveSlope(vec2 p, float dist) {
    vec2 g = vec2(0.0);
    float a = 0.9, k = 0.035;
    for (int i = 0; i < 6; ++i) {
        float ang = float(i) * 2.399;
        vec2 dir = vec2(cos(ang), sin(ang));
        float fade = clamp(1.0 - dist * k * 0.0012, 0.0, 1.0);
        g += dir * cos(dot(p, dir) * k + uTime * sqrt(9.81 * k)) * a * k * fade;
        a *= 0.55; k *= 1.9;
    }
    return g;
}

float cascade(int i, vec3 p, float angle) {
    vec3 c = (uShadowMat[i] * vec4(p, 1.0)).xyz;
    vec2 uv = c.xy * 0.5 + 0.5;
    float radius = uShadowSoftness / float(textureSize(uShadowTex, 0).x), lit = 0.0;
    // Disque de Vogel tourné par pixel : le flou devient un grain fin plutôt que des bandes.
    for (int k = 0; k < 8; ++k) {
        float a = float(k) * 2.39996 + angle, r = sqrt((float(k) + 0.5) / 8.0) * radius;
        lit += texture(uShadowTex, vec4(uv + r * vec2(cos(a), sin(a)), float(i), c.z));
    }
    return lit / 8.0;
}

// Part de lumière directe reçue, de 0 à 1.
float sunVisibility(vec3 n) {
    if (uShadowCount == 0) return 1.0;
    float angle = 6.2831853 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    vec3 base = vRel + uShadowOffset;
    float lit = 1.0, left = 1.0;
    for (int i = 0; i < uShadowCount && left > 0.0; ++i) {
        vec3 p = base + (n + uSunDir) * uShadowBias[i];
        vec3 c = (uShadowMat[i] * vec4(p, 1.0)).xyz;
        if (c.z <= 0.0 || c.z >= 1.0) continue;
        // Fondu vers la cascade suivante près du bord.
        float w = left * (1.0 - smoothstep(0.80, 0.97, max(abs(c.x), abs(c.y))));
        if (w <= 0.0) continue;
        lit -= w * (1.0 - cascade(i, p, angle));
        left -= w;
    }
    return mix(1.0, lit, uShadowStrength);
}

void main() {
    vec2 huv = vUv * uHeightUv.xy + uHeightUv.zw;
    float h = texture(uHeightTex, huv).r;
    vec4 derived = texture(uDerivedTex, huv);

    vec3 up = normalize(vUp);
    vec3 east = normalize(vec3(-up.y, up.x, 0.0) + vec3(0.0, 1e-7, 0.0));
    vec3 north = cross(up, east);
    vec3 view = normalize(-vRel);
    float dist = length(vRel);

    // 1. Fusion des couches d'imagerie.
    vec3 albedo = vec3(0.03, 0.06, 0.12);
    vec3 night = vec3(0.0);
    for (int i = 0; i < uLayerCount; ++i) {
        vec4 c = texture(uLayer[i], vUv * uLayerUv[i].xy + uLayerUv[i].zw);
        vec4 info = uLayerInfo[i];
        float w = info.x * c.a;
        if (uHasElevation == 1) w *= step(info.z, h) * step(h, info.w);
        int mode = int(info.y + 0.5);
        if (mode == 3) night += c.rgb * w;
        else if (mode == 1) albedo = mix(albedo, albedo * c.rgb, w);
        else if (mode == 2) albedo = mix(albedo, 1.0 - (1.0 - albedo) * (1.0 - c.rgb), w);
        else albedo = mix(albedo, c.rgb, w);
    }

    // 2. L'eau se déduit des deux sources : altitude négative ET couleur bleue.
    // L'altitude seule noierait les polders et les dépressions.
    float water = 0.0;
    if (uWater == 1 && uHasElevation == 1) {
        float blue = smoothstep(0.0, 0.012, albedo.b - albedo.r);
        water = (1.0 - smoothstep(-2.0, 0.5, h)) * blue;
    }

    // 3. Analyses issues du relief.
    if (uHasElevation == 1) {
        albedo = mix(albedo, hypsometric(h), uHypsometry);
        float slope = degrees(atan(length(derived.xy)));
        albedo = mix(albedo, slopeColor(slope), uSlopeOverlay * (1.0 - water));
        if (uContours > 0.0 && h > 0.0) {
            float v = h / uContourInterval, fw = max(fwidth(v), 1e-5);
            float line = 1.0 - smoothstep(0.6, 1.4, abs(fract(v - 0.5) - 0.5) / fw);
            float major = 1.0 - smoothstep(0.9, 2.0, abs(fract(v * 0.2 - 0.5) - 0.5) / (fw * 0.2));
            // On efface les lignes quand elles deviennent plus serrées que les pixels.
            line = max(line * 0.6 * (1.0 - smoothstep(0.15, 0.45, fw)), major * (1.0 - smoothstep(0.15, 0.45, fw * 0.2)));
            albedo = mix(albedo, vec3(0.10, 0.05, 0.02), line * uContours);
        }
    }

    // 4. Éclairage.
    vec2 grad = derived.xy * uExaggeration * uReliefShading * (1.0 - water);
    vec3 n = normalize(up - east * grad.x - north * grad.y);
    float r = R_GROUND + max(h, 0.0) * 0.001;
    float mu = dot(up, uSunDir);
    vec3 sun = sunTransmittance(uTransmittance, r, mu) * sunVisibility(n);
    float skyView = mix(1.0, derived.z, uSkyOcclusion * (1.0 - water));
    float skyLevel = smoothstep(-0.12, 0.35, mu);
    vec3 sky = mix(vec3(0.05, 0.07, 0.14), vec3(0.16, 0.26, 0.45), skyLevel) * skyLevel * 0.55;
    vec3 irradiance = sun * max(dot(n, uSunDir), 0.0) + sky * skyView;
    vec3 color = albedo * irradiance / PI;

    if (water > 0.0) {
        vec2 local = vec2(dot(vRel, east), dot(vRel, north));
        vec2 g = waveSlope(local, dist);
        vec3 wn = normalize(up - east * g.x - north * g.y);
        vec3 hv = normalize(view + uSunDir);
        float nh = max(dot(wn, hv), 0.0), nv = max(dot(wn, view), 0.02);
        // Au loin, les vagues non résolues deviennent de la rugosité.
        float rough = mix(0.10, 0.30, clamp(dist / 40000.0, 0.0, 1.0));
        float a2 = rough * rough * rough * rough;
        float den = nh * nh * (a2 - 1.0) + 1.0;
        float fresnel = 0.02 + 0.98 * pow(1.0 - max(dot(view, hv), 0.0), 5.0);
        float spec = a2 / (PI * den * den) * fresnel * 0.25 / max(nv, 0.15);
        float skyFresnel = 0.02 + 0.98 * pow(1.0 - nv, 5.0);
        vec3 w = color * (1.0 - skyFresnel) + sky * skyFresnel * 0.35 + sun * min(spec, 4.0) * max(dot(wn, uSunDir), 0.0);
        color = mix(color, w, water);
    }

    // 5. Lumières nocturnes, seulement du côté sombre.
    float dark = 1.0 - smoothstep(-0.16, 0.02, mu);
    vec3 glow = max(night - vec3(0.03), 0.0);
    color += glow * vec3(1.0, 0.82, 0.58) * dark * 0.07;

    oColor = vec4(color, 1.0);
}
