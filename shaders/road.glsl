// ROUTES ET CHEMINS, partie de terrain.frag
//
// Rôle    : pose sur la photo une chaussée nette : bitume, marquage et fissures, ou terre, ornières et cailloux.
// Entrée  : la carte de Rivers.cpp : distance au bord, matière, distance à l'axe, distance parcourue.
// Limite  : le tracé et la matière viennent de la carte ; la largeur, le marquage et l'usure sont supposés d'après la classe de la voie.
const float ROAD_REACH = 8.0, ROAD_PERIOD = 26.0;     // comme RoadImage
float gRut = 0.0;                                     // creux où l'eau s'arrête

// Trait de demi-largeur w, adouci sur un pixel, et estompé quand il devient plus fin que lui.
float stroke(float d, float w, float pixel) { return clamp((w - abs(d)) / pixel + 0.5, 0.0, 1.0) * min(1.0, 2.0 * w / pixel); }

// Couleur de la chaussée et part qu'elle couvre. « under » est la photo, « pixel » la taille du pixel (m).
vec4 roadSurface(int pool, vec3 uv, vec3 under, float texel, vec2 q, float pixel) {
    float edge = (textureLod(uPool[pool], uv, 0.0).a * 2.0 - 1.0) * ROAD_REACH;
    if (edge < -1.0) return vec4(0.0);
    ivec2 size = textureSize(uPool[pool], 0).xy;
    vec2 at = uv.xy * vec2(size) - 0.5, f = fract(at);
    ivec2 base = ivec2(floor(at)), last = size - 1;
    vec4 own = texelFetch(uPool[pool], ivec3(clamp(base + ivec2(step(0.5, f)), ivec2(0), last), int(uv.z)), 0);
    int kind = int(own.r * 8.0 + 0.5);
    if (kind == 0 || own.a < 0.01) return vec4(0.0);
    // Distances à l'axe et le long de la voie, entre les quatre points voisins. Un voisin qui suit une autre voie est ignoré.
    float side = 0.0, ahead = 0.0, sum = 1e-5;
    for (int i = 0; i < 4; ++i) {
        ivec2 o = ivec2(i & 1, i >> 1);
        vec4 c = texelFetch(uPool[pool], ivec3(clamp(base + o, ivec2(0), last), int(uv.z)), 0);
        float w = (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y), da = fract(c.g - own.g + 0.5) - 0.5;
        if (c.a < 0.01 || abs(c.b - own.b) * 2.0 * ROAD_REACH > 2.2 * texel || abs(da) * ROAD_PERIOD > 2.5 * texel) continue;
        side += w * c.b;
        ahead += w * da;
        sum += w;
    }
    side = (side / sum * 2.0 - 1.0) * ROAD_REACH;
    ahead = (own.g + ahead / sum) * ROAD_PERIOD;

    float wide = rippleNoise(q * 12.0, 12.0).x, patchy = rippleNoise(q * 40.0 + 0.7, 40.0).x, fine = rippleNoise(q * 160.0 + 0.2, 160.0).x;
    float light = dot(under, vec3(0.30, 0.55, 0.15)), half_ = max(edge + abs(side), 0.5);
    vec3 colour;
    float cover;
    if (kind <= 3) {                    // bitume
        float shade = mix(0.095, clamp(light, 0.045, 0.22), 0.45) * (0.86 + 0.18 * wide + 0.14 * patchy);
        // Bandes de roulement polies, à 0,85 m du milieu de chaque voie.
        float lane = kind == 1 && half_ < 2.2 ? 0.0 : half_ * 0.5, track = abs(abs(abs(side) - lane) - 0.85);
        shade *= 1.0 - 0.13 * (1.0 - smoothstep(0.10, 0.45, track));
        colour = shade * vec3(1.0, 0.99, 0.97);
        // Fissures et rustines, visibles de près.
        float close = 1.0 - smoothstep(0.03, 0.10, pixel);
        if (close > 0.0) {
            vec2 bend = vec2(rippleNoise(q * 90.0, 90.0).x, rippleNoise(q * 90.0 + 0.5, 90.0).x) * 0.012;
            float crack = abs(rippleNoise(q * 22.0 + bend, 22.0).x - 0.5), rare = smoothstep(0.55, 0.75, rippleNoise(q * 7.0 + 0.3, 7.0).x);
            colour *= 1.0 - 0.45 * close * rare * (1.0 - smoothstep(0.004, 0.012, crack));
        }
        // Le bord se salit de terre et d'herbe.
        colour = mix(colour, under * 0.8, 0.35 * (1.0 - smoothstep(0.0, 0.5, edge - 0.25 * patchy)));
        float line = 0.0;
        if (kind >= 2) {
            float dash = stroke(fract(ahead / 13.0) * 13.0 - 1.5, 1.5, max(pixel, 0.02));
            line = stroke(side, 0.07, pixel) * dash;                                   // axe : 3 m de trait, 10 m de vide
            if (half_ > 3.1) line = max(line, stroke(edge - 0.35, 0.08, pixel));       // rives des routes larges
        }
        colour = mix(colour, vec3(0.62, 0.62, 0.59), line * (0.62 + 0.35 * fine));
        cover = clamp(edge / max(pixel, 0.05) + 0.5, 0.0, 1.0);
    } else {                            // terre
        float ragged = (patchy - 0.5) * 0.9 + (fine - 0.5) * 0.35;
        cover = smoothstep(-0.15, 0.35 + pixel, edge + ragged * 0.6);
        vec3 earth = mix(vec3(0.235, 0.175, 0.115), vec3(0.30, 0.26, 0.20), wide);
        colour = mix(earth, under, 0.35) * (0.80 + 0.40 * patchy);
        if (kind == 4) {
            float rut = 1.0 - smoothstep(0.12, 0.38, abs(abs(side) - 0.75 - 0.10 * (wide - 0.5)));   // deux ornières, écartées comme des roues
            float middle = (1.0 - smoothstep(0.18, 0.42, abs(side) + 0.25 * (patchy - 0.5))) * smoothstep(0.35, 0.60, patchy * 0.6 + wide * 0.5);
            colour *= 1.0 - 0.22 * rut;
            colour = mix(colour, mix(vec3(0.085, 0.125, 0.035), under, 0.4), 0.8 * middle);
            gRut = rut * cover;
        }
        // Cailloux clairs.
        float stones = rippleNoise(mat2(3.0, 4.0, -4.0, 3.0) * q * 170.0 + 0.6, 170.0).x;
        colour = mix(colour, vec3(0.36, 0.33, 0.28), 0.55 * smoothstep(0.74, 0.86, stones) * (1.0 - smoothstep(0.03, 0.09, pixel)));
    }
    // De loin, la photo montre déjà la route : la matière s'efface.
    return vec4(colour, cover * (1.0 - smoothstep(0.7, 2.2, pixel)) * (kind <= 3 ? 0.92 : 0.85));
}
