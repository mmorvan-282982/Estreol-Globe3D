// EAU, partie de terrain.frag
//
// Rôle    : donne la luminance d'un pixel de mer. Les vagues ne sont pas des triangles : elles sont calculées pixel par pixel.
// Entrée  : les textures de houle (étape 3), la profondeur, le Soleil et le ciel.
//
// Étapes  : 1. décalage dû au relief des vagues  2. pentes et rugosité  3. reflet du ciel  4. éclat du Soleil
//           5. couleur de l'eau et du fond  6. écume
#include "ocean_common.glsl"
// Deux tailles de houle, l'une double de l'autre, sont mélangées selon l'altitude de la caméra (uWaveScale, uWaveBlend) : les
// vagues gardent la même taille à l'écran à tout zoom, sans saut visible.
BIND(0, 4) uniform sampler2DArray uWaves;     // hauteur et pentes
BIND(0, 5) uniform sampler2DArray uMoments;   // carrés des pentes et écume

// Nombre pseudo-aléatoire de 0 à 1, qui se répète avec la période donnée.
float gustHash(vec2 p, float period) {
    p = mod(p, period);             // sans raccord d'un motif au suivant
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))) + p.x * 0.618034 + p.y * p.x * 0.0131);
}

// Bruit continu : mélange doux des quatre coins de la case.
float gustNoise(vec2 p, float period) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(gustHash(i, period), gustHash(i + vec2(1, 0), period), f.x), mix(gustHash(i + vec2(0, 1), period), gustHash(i + vec2(1, 1), period), f.x), f.y);
}

// Rafales : plages plus lisses ou plus agitées, de 1 à 40 km. Effacées quand elles passent sous le pixel.
float gusts(vec2 uv) {
    float g = 0.0, a = 0.5, f = 24.0;
    float w = max(length(dFdx(uv)), length(dFdy(uv)));
    for (int i = 0; i < 5; ++i) {
        g += a * (gustNoise(uv * f, f) - 0.5) * (1.0 - smoothstep(0.2, 0.7, w * f));
        a *= 0.62;
        f *= 2.0;
    }
    return g;
}

// Luminance du ciel dans la direction d : mêmes coefficients de diffusion que l'atmosphère, en une seule étape.
vec3 skyRadiance(vec3 d, vec3 up, float mu) {
    float e = max(dot(d, up), 0.0);
    float air = 1.0 / (e + 0.03 * exp(-9.0 * e));
    float c = dot(d, uSunDir);
    float phaseR = 3.0 / (16.0 * PI) * (1.0 + c * c);
    const float g = 0.76;
    float phaseM = 3.0 / (8.0 * PI) * (1.0 - g * g) * (1.0 + c * c) / ((2.0 + g * g) * pow(1.0 + g * g - 2.0 * g * c, 1.5));
    vec3 sun = sunTransmittance(uTransmittance, R_GROUND + 5.0, mu);
    float ms = 0.022 * smoothstep(-0.12, 0.3, mu);
    vec3 tr = BETA_R * 8.0;
    float tm = BETA_M_EXT * 1.2;
    vec3 ext = tr + tm;
    return (tr * (phaseR * sun + ms) + tm * 0.9 * (phaseM * sun + ms)) / ext * (1.0 - exp(-ext * air));
}

// Luminance de l'eau. bed : albédo du fond ; depth : profondeur (m) ; direct : lumière du Soleil reçue.
// Laissés pour reflect.frag par la dernière eau calculée : orientation moyenne de la surface et part réfléchie.
vec3 gFace;
float gMirror;

vec3 shadeWater(vec3 bed, float depth, vec3 up, vec3 east, vec3 north, vec3 view, float dist, vec3 direct, vec3 sky, float mu) {
    // Réglages : angle de vue, taille des motifs, poids des deux tailles de houle.
    float nv = max(dot(up, view), 0.0);
    float lat = max(length(up.xy), 0.05);
    // Taille réelle des motifs, rapportée à leur taille nominale.
    float metres[2] = float[2](uWaveScale[0] * lat, uWaveScale[1] * lat);
    float metre = metres[0] * exp2(uWaveBlend);
    // Poids dont la somme des carrés vaut 1 : le mélange garde la même agitation.
    float weight[2] = float[2](sqrt(1.0 - uWaveBlend), sqrt(uWaveBlend));
    float ndist = dist / metre;         // distance ramenée à l'échelle des vagues
    // Les vagues s'amortissent en arrivant au rivage.
    float calm = smoothstep(0.0, 1.0, depth / (uWaveHeight + 0.5));

    // 1. Le rayon s'arrête sur la vague, pas sur le plan moyen : les crêtes masquent les creux.
    vec2 shift = vec2(0.0);
    vec2 slide = vec2(dot(view, east), dot(view, north)) / max(nv, 0.12);
    if (ndist < 400.0 * (uWaveHeight + 0.2)) {
        for (int i = 0; i < 5; ++i) {
            float h = 0.0;
            for (int k = 0; k < 6; ++k) {
                int c = k % 3, z = k / 3;
                if (c == 2 || weight[z] < 0.01) continue;
                vec2 q = uWaveOrigin[k].xy + vUv * uWaveOrigin[k].z + vec2(shift.x, -shift.y) / (OCEAN_SIZE[c] * metres[z]);
                h += texture(uWaves, vec3(q, float(c))).x * weight[z] * metres[z];
            }
            shift = mix(shift, slide * h * calm, 0.6);
        }
        shift *= 1.0 - smoothstep(200.0, 400.0, ndist / (uWaveHeight + 0.2));
    }

    // 2. Somme des trois océans, à deux tailles : hauteur, pentes, rugosité et écume.
    vec4 wave = vec4(0.0);              // hauteur à l'échelle nominale, pentes
    float foam = 0.0;
    vec3 residual = vec3(0.0);          // variance des pentes perdue par le filtrage
    float gust = gusts(uWaveOrigin[6].xy + vUv * uWaveOrigin[6].z);
    float force = clamp(1.0 + 0.9 * gust, 0.35, 1.6);
    for (int z = 0; z < 2; ++z) {
        if (weight[z] < 0.01) continue;
        float crestHeight = 0.0, broken = 0.0;
        for (int c = 0; c < OCEAN_CASCADES; ++c) {
            // La ligne nord-sud de la texture va vers le sud, comme les tuiles.
            int k = z * 3 + c;
            vec2 q = uWaveOrigin[k].xy + vUv * uWaveOrigin[k].z + vec2(shift.x, -shift.y) / (OCEAN_SIZE[c] * metres[z]);
            vec4 w = texture(uWaves, vec3(q, float(c)));
            vec4 m = texture(uMoments, vec3(q, float(c)));
            float a = c == 0 ? calm : force * mix(0.45, 1.0, calm);
            crestHeight += w.x * a;
            wave += vec4(w.xyz * a * weight[z], 0.0);
            residual += max(m.xyz - vec3(w.y * w.y, w.z * w.z, w.y * w.z), vec3(0.0, 0.0, -1.0)) * a * a * weight[z] * weight[z];
            // Les petites vagues ne déferlent que portées par la crête d'une grande.
            float crest = c == 0 ? 1.0 : smoothstep(0.10, 0.40, crestHeight / (uWaveHeight + 0.01));
            broken = max(broken, m.a * calm * crest);
        }
        foam += broken * weight[z] * weight[z];
    }
    // Rides plus fines que la simulation.
    residual.xy += 0.0015 + 0.0025 * force * min(uWaveHeight, 3.0) / 3.0;
    float sigma2 = residual.x + residual.y;

    vec3 n = normalize(up - east * wave.y - north * wave.z);
    // Une facette tournée vers l'arrière n'est pas visible : la normale est ramenée face à l'oeil.
    n = normalize(n + view * max(0.0, 0.02 - dot(n, view)));
    float cosV = max(dot(n, view), 0.02);

    // 3. Reflet moyen d'une surface rugueuse (approximation de Bruneton et al., 2010).
    float sigma = sqrt(0.5 * sigma2);
    float fresnel = 0.02 + 0.98 * pow(1.0 - cosV, 5.0 * exp(-2.69 * sigma)) / (1.0 + 22.7 * pow(sigma, 1.5));
    vec3 mirror = reflect(-view, n);
    // Les facettes visibles d'une mer rugueuse renvoient vers un ciel plus haut que le miroir parfait.
    mirror = normalize(mirror + up * (max(0.0, 0.02 - dot(mirror, up)) + 1.2 * sigma * (1.0 - cosV)));
    vec3 reflected = skyRadiance(mirror, up, mu) * fresnel;

    // 4. Éclat du Soleil : part des facettes orientées juste comme il faut.
    vec3 glitter = vec3(0.0);
    vec3 hv = normalize(view + uSunDir);
    float hz = dot(hv, up);
    if (hz > 0.05 && mu > -0.02) {
        vec2 s = -vec2(dot(hv, east), dot(hv, north)) / hz - wave.yz;
        // Le Soleil n'est pas un point : son rayon apparent élargit un peu le reflet.
        vec2 v = residual.xy + 0.0004;
        float cov = clamp(residual.z, -0.95, 0.95) ;
        float det = max(v.x * v.y - cov * cov, 0.05 * v.x * v.y);
        float p = exp(-0.5 * (v.y * s.x * s.x - 2.0 * cov * s.x * s.y + v.x * s.y * s.y) / det) / (2.0 * PI * sqrt(det));
        float f = 0.02 + 0.98 * pow(1.0 - max(dot(view, hv), 0.0), 5.0);
        glitter = direct * min(p * f / (4.0 * hz * hz * hz * hz * max(cosV, 0.08 + sigma)), 6.0);
    }

    // 5. Lumière qui entre dans l'eau : le rouge disparaît en quelques mètres, le bleu va le plus loin.
    vec3 absorb = vec3(0.35, 0.062, 0.030) * (30.0 / uClarity);
    float slant = 1.0 / sqrt(1.0 - (1.0 - cosV * cosV) / 1.777);
    float slantSun = 1.0 / sqrt(1.0 - (1.0 - clamp(mu * mu, 0.0, 1.0)) / 1.777);
    vec3 through = exp(-absorb * depth * (slant + slantSun));
    vec3 light = direct * max(mu, 0.0) + sky;
    bed = mix(bed, vec3(0.42, 0.38, 0.28), 0.5);   // sable, l'image satellite étant déjà teintée par l'eau
    vec3 deep = mix(vec3(0.0010, 0.0050, 0.0120), vec3(0.0060, 0.0180, 0.0170), clamp(12.0 / uClarity - 0.2, 0.0, 1.0));
    vec3 body = deep * light * (1.0 - through) + bed * light / PI * through * 0.9;
    // Crêtes traversées par la lumière quand le Soleil est derrière elles.
    vec3 flatSun = normalize(uSunDir - up * mu + 1e-5);
    float back = pow(max(dot(-view, flatSun), 0.0), 3.0) * clamp(wave.x / (0.5 * uWaveHeight + 0.1), 0.0, 1.5);
    float side = max(dot(vec2(wave.y, wave.z), vec2(dot(flatSun, east), dot(flatSun, north))), 0.0);
    body += vec3(0.006, 0.050, 0.042) * direct * back * (0.35 + 2.0 * side) * calm;

    // Ce qui n'est pas reflété entre dans l'eau : les deux parts se complètent.
    vec3 colour = body * (1.0 - fresnel) + reflected + glitter;

    // 6. Écume : crêtes déferlantes, et liseré là où il reste moins d'eau que la hauteur des vagues.
    float near = 1.0 - smoothstep(3000.0, 15000.0, ndist);
    if (near > 0.0) {
        float lace = 0.0;
        for (int z = 0; z < 2; ++z)
            lace += weight[z] * weight[z] * texture(uWaves, vec3((uWaveOrigin[z * 3 + 1].xy + vUv * uWaveOrigin[z * 3 + 1].z) * 3.0 + 0.37, 1.0)).x;
        lace = 0.5 + 0.35 * lace / (0.02 + 0.02 * uWaveHeight);
        // Le liseré du rivage dépend de la vraie profondeur : il s'efface de loin.
        float beach = 1.0 - smoothstep(3000.0, 15000.0, dist);
        float shore = (1.0 - smoothstep(0.0, 0.35 * uWaveHeight + 0.05, depth)) * clamp(uWaveHeight, 0.0, 1.0);
        foam = max(foam * mix(1.0, clamp(0.35 + lace, 0.0, 1.0), near), shore * beach * clamp(lace, 0.0, 1.0));
    }
    foam = clamp(foam * uFoam, 0.0, 0.9);
    vec3 white = vec3(0.70) * (direct * max(dot(n, uSunDir), 0.0) + sky) / PI;
    gFace = normalize(mix(n, up, 0.6));
    gMirror = fresnel * (1.0 - foam) * (1.0 - smoothstep(0.02, 0.12, sigma));
    return mix(colour, white, foam);
}
