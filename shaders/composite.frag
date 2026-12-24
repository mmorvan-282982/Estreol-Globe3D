#version 460 core
in vec2 vNdc;
layout(location = 0) out vec4 oColor;

uniform sampler2D uColor;
uniform sampler2D uDepth;
uniform sampler2D uTransmittance;
uniform vec3 uCamKm, uRight, uUp, uForward, uSunDir;
uniform float uNearKm, uExposure;
uniform int uAtmosphere, uStars;

//#include "atmosphere.glsl"

float hash(vec3 p) {
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.x + p.y) * p.z);
}

vec3 stars(vec3 d) {
    vec3 q = d * 220.0, cell = floor(q);
    float s = hash(cell);
    if (s < 0.995) return vec3(0.0);
    vec3 centre = cell + 0.3 + 0.4 * vec3(hash(cell + 1.7), hash(cell + 5.1), hash(cell + 9.4));
    float b = smoothstep(0.22, 0.0, length(q - centre)) * (s - 0.995) * 200.0;
    return b * b * mix(vec3(1.0, 0.75, 0.5), vec3(0.65, 0.8, 1.0), hash(cell + 3.3)) * 0.12;
}

vec2 sphere(vec3 o, vec3 d, float radius) {
    float b = dot(o, d), c = dot(o, o) - radius * radius, q = b * b - c;
    if (q < 0.0) return vec2(1.0, -1.0);
    q = sqrt(q);
    return vec2(-b - q, -b + q);
}

vec3 aces(vec3 x) { return clamp(x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }

void main() {
    ivec2 px = ivec2(gl_FragCoord.xy);
    vec3 color = texelFetch(uColor, px, 0).rgb;
    float depth = texelFetch(uDepth, px, 0).r;
    vec3 ray = uForward + vNdc.x * uRight + vNdc.y * uUp;   // composante avant = 1
    bool ground = depth > 0.0;
    vec3 dir = normalize(ray);

    if (!ground) {
        float c = dot(dir, uSunDir);
        color = (uStars == 1 ? stars(dir) : vec3(0.0)) + vec3(60.0) * smoothstep(0.999986, 0.999991, c)
              + vec3(1.0, 0.9, 0.75) * 0.02 * pow(max(c, 0.0), 1500.0);
    }

    if (uAtmosphere == 1) {
        // Passage dans l'espace où l'ellipsoïde est une sphère.
        vec3 squash = vec3(1.0, 1.0, ELLIPSOID_K);
        vec3 o = uCamKm * squash, d = dir * squash;
        float k = length(d);
        d /= k;
        vec3 sunDir = normalize(uSunDir * squash);

        vec2 shell = sphere(o, d, R_TOP);
        float t0 = max(shell.x, 0.0), t1 = shell.y;
        if (ground) t1 = min(t1, uNearKm / depth * length(ray) * k);
        else {
            vec2 g = sphere(o, d, R_GROUND);
            if (g.x > 0.0 && g.y > g.x) { t1 = min(t1, g.x); color = vec3(0.0); }
        }
        if (t1 > t0) {
            const int STEPS = 32;
            float cosSun = dot(d, sunDir);
            float phaseR = 3.0 / (16.0 * PI) * (1.0 + cosSun * cosSun);
            const float g = 0.8;
            float phaseM = 3.0 / (8.0 * PI) * (1.0 - g * g) * (1.0 + cosSun * cosSun)
                         / ((2.0 + g * g) * pow(1.0 + g * g - 2.0 * g * cosSun, 1.5));
            float jitter = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) * 0.5 + 0.25;
            bool inside = shell.x <= 0.0;
            vec3 trans = vec3(1.0), light = vec3(0.0);
            float prev = 0.0;
            for (int i = 0; i < STEPS; ++i) {
                float s = float(i + 1) / float(STEPS);
                // Échantillons resserrés là où l'air est dense : près de l'oeil, ou du sol.
                if (inside) s *= s;
                else if (ground) s = 1.0 - (1.0 - s) * (1.0 - s);
                float dt = (s - prev) * (t1 - t0);
                vec3 p = o + d * (t0 + (prev + (s - prev) * jitter) * (t1 - t0));
                prev = s;
                float r = length(p);
                vec3 sr, ext; float sm;
                atmosphereAt(r - R_GROUND, sr, sm, ext);
                float mu = dot(p, sunDir) / r;
                vec3 sun = sunTransmittance(uTransmittance, r, mu);
                // Diffusion multiple : terme isotrope approché, pas un calcul exact.
                float ms = 0.010 * smoothstep(-0.12, 0.3, mu);
                vec3 src = sr * (phaseR * sun + ms) + sm * (phaseM * sun + ms);
                vec3 seg = exp(-ext * dt);
                light += trans * (src - src * seg) / max(ext, vec3(1e-7));
                trans *= seg;
            }
            color = color * trans + light;
        }
    }

    color = pow(aces(color * uExposure), vec3(1.0 / 2.2));
    // Tramage : supprime les bandes dans les dégradés du ciel.
    color += (hash(vec3(gl_FragCoord.xy, 1.0)) - 0.5) / 255.0;
    oColor = vec4(color, 1.0);
}
