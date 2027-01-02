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
BIND(2, 3) uniform sampler2D uMatter;              // couleur propre des surfaces
BIND(2, 4) uniform sampler2D uNormal;              // leur orientation
BIND(2, 5) uniform sampler2D uLight;               // rebond de light.frag, à demi-taille
BIND(2, 6) uniform sampler2D uHazeTex;             // brume de haze.frag, à demi-taille
BIND(2, 7) uniform sampler2D uReflection;          // reflets de reflect.frag
BIND(2, 8) uniform sampler2D uGlowA;               // éclat de glow.frag, du plus fin au plus large
BIND(2, 9) uniform sampler2D uGlowB;
BIND(2, 10) uniform sampler2D uGlowC;

#include "atmosphere.glsl"
#include "screen.glsl"
#include "lamps.glsl"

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

// Rebond et brume, lissés sur le motif de 4 × 4 de leurs shaders, deux fois plus large pour le rebond, qui varie lentement. Seuls s'y mêlent les voisins
// situés dans le même plan : une rue vue en enfilade se lisse sur toute sa longueur, sans déborder sur les murs.
void softLight(ivec2 px, float depth, out vec3 light, out vec4 haze) {
    ivec2 size = textureSize(uDepth, 0), last = textureSize(uLight, 0) - 1, at = px / 2;
    vec3 p = placeAt((vec2(px) + 0.5) / vec2(size), depth), n = depth > 0.0 ? toCamera(unpackNormal(texelFetch(uNormal, px, 0).rg)) : vec3(0.0);
    vec4 a = vec4(0.0), b = vec4(0.0);
    float wa = 1e-5, wb = 1e-5;
    for (int y = -4; y < 4; ++y)
        for (int x = -4; x < 4; ++x) {
            ivec2 q = clamp(at + ivec2(x, y), ivec2(0), last), full = min(q * 2, size - 1);
            float d = texelFetch(uDepth, full, 0).r;
            if (depth > 0.0 && d > 0.0) {
                float gap = abs(dot(placeAt((vec2(full) + 0.5) / vec2(size), d) - p, n)) / p.z, w = max(1e-3, 1.0 - 60.0 * gap) * max(0.02, dot(toCamera(unpackNormal(texelFetch(uNormal, full, 0).rg)), n));
                a += texelFetch(uLight, q, 0) * w;
                wa += w;
            }
            if (x < -2 || x > 1 || y < -2 || y > 1) continue;
            float v = max(1e-3, 1.0 - 3.0 * abs(d - depth) / max(max(d, depth), 1e-9));
            b += texelFetch(uHazeTex, q, 0) * v;
            wb += v;
        }
    light = a.rgb / wa;
    haze = b / wb;
}

// Lecture adoucie d'un étage d'éclat : une lecture simple montrerait ses gros pixels.
vec3 smoothRead(sampler2D t, vec2 uv) {
    vec2 size = vec2(textureSize(t, 0)), p = uv * size - 0.5, f = fract(p), i = floor(p);
    vec2 w0 = (1.0 - f) * (1.0 - f) * (1.0 - f) / 6.0, w1 = (4.0 - 6.0 * f * f + 3.0 * f * f * f) / 6.0, w3 = f * f * f / 6.0, w2 = 1.0 - w0 - w1 - w3;
    vec2 s0 = w0 + w1, s1 = w2 + w3, a = (i - 0.5 + w1 / s0) / size, b = (i + 1.5 + w3 / s1) / size;
    return (textureLod(t, a, 0.0).rgb * s0.x + textureLod(t, vec2(b.x, a.y), 0.0).rgb * s1.x) * s0.y
         + (textureLod(t, vec2(a.x, b.y), 0.0).rgb * s0.x + textureLod(t, b, 0.0).rgb * s1.x) * s1.y;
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
    if (ground && uContactShadows == 1) {
        // Un creux clair se renvoie sa lumière : il s'assombrit moins qu'un creux sombre (ajustement de Jimenez et al., 2016).
        float open = contact(px, depth);
        if (uRays == 1) open = mix(1.0, open, 0.5);   // les rayons mesurent déjà le ciel caché
        vec3 root = texelFetch(uMatter, px, 0).rgb, own = root * root, a = 2.0404 * own - 0.3324, b = -4.7951 * own + 0.6417, c = 2.7552 * own + 0.6903;
        color *= uIndirect > 0.0 ? mix(vec3(open), max(vec3(open), ((open * a + b) * open + c) * open), uIndirect) : vec3(open);
    }
    vec3 bounced = vec3(0.0);
    vec4 haze = vec4(0.0, 0.0, 0.0, 1.0);
    if (uIndirect > 0.0 || uHaze > 0.0) softLight(px, depth, bounced, haze);
    if (ground) {
        vec4 matter = texelFetch(uMatter, px, 0);
        vec3 own = matter.rgb;
        if (uMirror > 0.0 && matter.a > 0.015) {   // moyenne des neuf pixels voisins du même miroir
            vec4 seen = vec4(0.0);
            float count = 0.0;
            for (int y = -1; y <= 1; ++y)
                for (int x = -1; x <= 1; ++x) {
                    ivec2 q = clamp(px + ivec2(x, y), ivec2(0), textureSize(uDepth, 0) - 1);
                    if (texelFetch(uMatter, q, 0).a <= 0.015) continue;
                    vec4 r = texelFetch(uReflection, q, 0);
                    seen += vec4(r.rgb * r.a, r.a);
                    count += 1.0;
                }
            color = mix(color, seen.rgb / max(seen.a, 1e-4), seen.a / count * matter.a * uMirror);
        }
        if (uIndirect > 0.0) color = max(color + own * own * bounced * uIndirect, color * 0.2);   // avec des rayons, le rebond peut être négatif
    }
    if (!ground) {
        float c = dot(dir, uSunDir);
        color = (uStars == 1 ? stars(dir) : vec3(0.0)) + vec3(60.0) * smoothstep(0.999986, 0.999991, c)
              + vec3(1.0, 0.9, 0.75) * 0.02 * pow(max(c, 0.0), 1500.0);
    }

    // 2 bis. Air trouble près du sol, et rayons du Soleil qui le traversent.
    if (uHaze > 0.0) color = color * haze.a + haze.rgb;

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

    // 3 ter. Phares : la nuit, leurs faisceaux balaient l'air et la côte.
    if (uLampCount > 0) {
        vec3 own = ground ? texelFetch(uMatter, px, 0).rgb : vec3(0.0);
        color += lampLight(dir, ground ? uNear / depth * length(ray) : 1e6, ground, own * own, ground ? unpackNormal(texelFetch(uNormal, px, 0).rg) : -dir, uDepth);
    }

    // 3 bis. Éclat des points trop clairs, sur trois largeurs.
    if (uGlow > 0.0) {
        vec2 uv = gl_FragCoord.xy / vec2(textureSize(uColor, 0));
        color += (smoothRead(uGlowA, uv) * 0.30 + smoothRead(uGlowB, uv) * 0.22 + smoothRead(uGlowC, uv) * 0.14) * uGlow;
    }

    // 4. Exposition, courbe de film, puis codage pour l'écran (gamma 2,2).
    color = pow(aces(color * uExposure), vec3(1.0 / 2.2));
    // Tramage : supprime les bandes dans les dégradés du ciel.
    if (uTemporal == 0) color += (hash(vec3(gl_FragCoord.xy, 1.0)) - 0.5) / 255.0;
    oColor = vec4(color, texelFetch(uDepth, ivec2(gl_FragCoord.xy), 0).r > 0.0 ? texelFetch(uColor, ivec2(gl_FragCoord.xy), 0).a : 1.0);   // alpha : voir terrain.frag
}
