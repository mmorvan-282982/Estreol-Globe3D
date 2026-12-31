#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// COMPOSITION, dernière étape de la lumière
//
// Rôle    : ajoute les ombres de contact, le ciel, les étoiles et l'atmosphère, puis convertit le tout en couleurs d'écran.
// Entrée  : la luminance et la profondeur de la scène 3D.
// Sortie  : une image prête à afficher, que smooth.frag et sharpen.frag peuvent encore améliorer.
layout(location = 0) in vec2 vNdc;                           // position à l'écran, de -1 à 1
layout(location = 0) out vec4 oColor;
layout(location = 1) out vec2 oMotion;  // trajet du point visible depuis l'image précédente, en pixels de rendu

BIND(2, 0) uniform sampler2D uColor;               // luminance du sol, de l'eau et des bâtiments
BIND(2, 1) uniform sampler2D uDepth;               // profondeur inversée : plan proche / distance, 0 pour le ciel
BIND(0, 1) uniform sampler2D uTransmittance;       // table de transmittance.comp
BIND(2, 2) uniform sampler2D uContact;             // ombres de contact de contact.frag, encore bruitées

#include "atmosphere.glsl"

// Nombre pseudo-aléatoire de 0 à 1, toujours le même pour un même point.
float hash(vec3 p) {
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.x + p.y) * p.z);
}

// Étoiles : le ciel est découpé en petits cubes, dont un sur deux cents contient une étoile. Leur position est inventée.
vec3 stars(vec3 d) {
    vec3 q = d * 220.0, cell = floor(q);
    float s = hash(cell);
    if (s < 0.995) return vec3(0.0);
    vec3 centre = cell + 0.3 + 0.4 * vec3(hash(cell + 1.7), hash(cell + 5.1), hash(cell + 9.4));
    float b = smoothstep(0.22, 0.0, length(q - centre)) * (s - 0.995) * 200.0;
    return b * b * mix(vec3(1.0, 0.75, 0.5), vec3(0.65, 0.8, 1.0), hash(cell + 3.3)) * 0.12;
}

// Distances d'entrée et de sortie d'un rayon dans une sphère ; entrée > sortie si le rayon passe à côté.
vec2 sphere(vec3 o, vec3 d, float radius) {
    float b = dot(o, d), c = dot(o, o) - radius * radius, q = b * b - c;
    if (q < 0.0) return vec2(1.0, -1.0);
    q = sqrt(q);
    return vec2(-b - q, -b + q);
}

// Ombre de contact lissée. Moyenne de 4 × 4 pixels, taille du motif de contact.frag, donc le bruit disparaît exactement. Les
// voisins d'une autre distance sont ignorés, sans quoi l'ombre d'un mur déborderait sur le ciel ou sur la rue.
float contact(ivec2 px, float depth) {
    ivec2 last = textureSize(uContact, 0) - 1;
    float sum = 0.0, weight = 0.0;
    for (int y = -2; y < 2; ++y)
        for (int x = -2; x < 2; ++x) {
            ivec2 q = clamp(px + ivec2(x, y), ivec2(0), last);
            float w = max(0.001, 1.0 - 25.0 * abs(texelFetch(uDepth, q, 0).r / depth - 1.0));
            sum += w * texelFetch(uContact, q, 0).r;
            weight += w;
        }
    return sum / weight;
}

// Courbe de film ACES (approximation de Narkowicz) : ramène des luminances sans limite entre 0 et 1, sans brûler les blancs.
vec3 aces(vec3 x) { return clamp(x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }

void main() {
    // 1. Pixel, et rayon qui part de l'oeil dans sa direction.
    ivec2 px = ivec2(gl_FragCoord.xy);
    vec3 color = texelFetch(uColor, px, 0).rgb;
    float depth = texelFetch(uDepth, px, 0).r;
    // La scène est dessinée avec un petit décalage quand les images sont cumulées : le rayon doit viser le point vraiment calculé.
    vec2 ndc = vNdc - uJitter * vec2(2.0, -2.0) / vec2(textureSize(uDepth, 0));
    vec3 ray = uForward + ndc.x * uRight + ndc.y * uCamUp;   // composante avant = 1
    bool ground = depth > 0.0;
    vec3 dir = normalize(ray);

    // 1 bis. Où ce point se trouvait-il à l'image précédente ? Rien ne bouge dans la scène sauf la caméra, donc sa position suffit ;
    // le ciel est à l'infini et ne suit que la rotation. DLSS et temporal.frag s'en servent pour cumuler les images.
    vec4 was = uPrevViewProj * (ground ? vec4(ray * (uNear / depth) + uCamDelta, 1.0) : vec4(ray, 0.0));
    vec2 previous = was.w > 0.0 ? was.xy / was.w : ndc;
    oMotion = (previous - ndc) * vec2(0.5, -0.5) * vec2(textureSize(uDepth, 0));

    // 2. Sol et bâtiments : ombres de contact. Ciel : étoiles, disque du Soleil et son halo.
    if (ground && uContactShadows == 1) color *= contact(px, depth);
    if (!ground) {
        float c = dot(dir, uSunDir);
        color = (uStars == 1 ? stars(dir) : vec3(0.0)) + vec3(60.0) * smoothstep(0.999986, 0.999991, c)
              + vec3(1.0, 0.9, 0.75) * 0.02 * pow(max(c, 0.0), 1500.0);
    }

    // 3. Atmosphère : la lumière du sol s'affaiblit en route, et l'air éclairé par le Soleil ajoute son voile bleu.
    if (uAtmosphere == 1) {
        // Passage dans l'espace où l'ellipsoïde est une sphère.
        vec3 squash = vec3(1.0, 1.0, ELLIPSOID_K);
        vec3 o = uCamKm * squash, d = dir * squash;
        float k = length(d);
        d /= k;
        vec3 sunDir = normalize(uSunDir * squash);

        // Partie du rayon située dans l'air : de t0 à t1, arrêtée par le sol.
        vec2 shell = sphere(o, d, R_TOP);
        float t0 = max(shell.x, 0.0), t1 = shell.y;
        if (ground) t1 = min(t1, uNearKm / depth * length(ray) * k);
        else {
            vec2 g = sphere(o, d, R_GROUND);
            if (g.x > 0.0 && g.y > g.x) { t1 = min(t1, g.x); color = vec3(0.0); }
        }
        if (t1 > t0) {
            const int STEPS = 32;
            // Part de lumière diffusée vers l'oeil, selon l'angle avec le Soleil : air pur (R) et poussières (M).
            float cosSun = dot(d, sunDir);
            float phaseR = 3.0 / (16.0 * PI) * (1.0 + cosSun * cosSun);
            const float g = 0.8;
            float phaseM = 3.0 / (8.0 * PI) * (1.0 - g * g) * (1.0 + cosSun * cosSun)
                         / ((2.0 + g * g) * pow(1.0 + g * g - 2.0 * g * cosSun, 1.5));
            // Départ décalé d'un pixel à l'autre : un grain invisible remplace des bandes visibles.
            float jitter = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) * 0.5 + 0.25;
            bool inside = shell.x <= 0.0;
            // trans : part de lumière qui survit jusqu'à l'oeil ; light : voile accumulé.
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

    // 4. Exposition, courbe de film, puis codage pour l'écran (gamma 2,2).
    color = pow(aces(color * uExposure), vec3(1.0 / 2.2));
    // Tramage : supprime les bandes dans les dégradés du ciel.
    if (uTemporal == 0) color += (hash(vec3(gl_FragCoord.xy, 1.0)) - 0.5) / 255.0;
    oColor = vec4(color, 1.0);
}
