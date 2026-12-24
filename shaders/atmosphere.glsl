// Atmosphère terrestre. Unités : kilomètres. Diffusion de Rayleigh, de Mie et
// absorption par l'ozone ; la transmittance vers l'espace est précalculée.
const float PI = 3.14159265359;
const float R_GROUND = 6378.137;
const float R_TOP = 6478.137;
const float ELLIPSOID_K = 6378.137 / 6356.7523142;   // ramène l'ellipsoïde à une sphère
const vec3 BETA_R = vec3(5.802, 13.558, 33.1) * 1e-3;
const float BETA_M = 3.996e-3;
const float BETA_M_EXT = 4.44e-3;
const vec3 BETA_O = vec3(0.650, 1.881, 0.085) * 1e-3;

void atmosphereAt(float h, out vec3 scatR, out float scatM, out vec3 extinction) {
    h = max(h, 0.0);
    scatR = BETA_R * exp(-h / 8.0);
    float m = exp(-h / 1.2);
    scatM = BETA_M * m;
    extinction = scatR + BETA_M_EXT * m + BETA_O * max(0.0, 1.0 - abs(h - 25.0) / 15.0);
}

// Paramétrisation de Bruneton : résolution concentrée près de l'horizon.
const float H_MAX = sqrt(R_TOP * R_TOP - R_GROUND * R_GROUND);

vec2 transmittanceUv(float r, float mu) {
    r = clamp(r, R_GROUND, R_TOP);
    float rho = sqrt(max(0.0, r * r - R_GROUND * R_GROUND));
    float d = max(0.0, -r * mu + sqrt(max(0.0, r * r * (mu * mu - 1.0) + R_TOP * R_TOP)));
    float dMin = R_TOP - r, dMax = rho + H_MAX;
    return vec2((d - dMin) / max(1e-4, dMax - dMin), rho / H_MAX);
}

// Transmittance vers le Soleil, nulle quand la Terre le masque.
vec3 sunTransmittance(sampler2D lut, float r, float mu) {
    r = max(r, R_GROUND);
    float horizon = -sqrt(max(0.0, 1.0 - (R_GROUND / r) * (R_GROUND / r)));
    float visible = smoothstep(-0.012, 0.012, mu - horizon);
    return visible * textureLod(lut, transmittanceUv(r, mu), 0.0).rgb;
}
