// OUVRAGES AJOURÉS, découpe commune à building.frag et building_shadow.frag
//
// Rôle    : décide si un pixel tombe sur une barre du treillis ou dans le vide.
// Principe : un panneau est un simple rectangle ; ses barres sont calculées ici, sans texture, donc nettes de tout près. De loin, une barre
//            est plus fine qu'un pixel : sa part exacte dans le pixel est calculée, puis tirée au sort. La moyenne reste juste : un treillis
//            lointain devient translucide au lieu de devenir plein ou de disparaître. L'ombre suit la même règle, donc elle est claire elle aussi.
// look    : 2 = dessin (Lattice dans OpenModels.h), 3 = épaisseur des barres, en 510es de motif, 4 = 32.

const uint OPEN_FACADE = 32u, PLAIN_FACADE = 64u;   // comme LatticeFacade et PlainFacade

// Part d'un pixel large de px couverte par une barre d'épaisseur w dont l'axe est à la distance d.
float strip(float d, float w, float px) { return max(0.0, min(d + 0.5 * px, 0.5 * w) - max(d - 0.5 * px, -0.5 * w)) / px; }
float both(float a, float b) { return 1.0 - (1.0 - a) * (1.0 - b); }
// Barres parallèles, une par unité.
float bars(float x, float w, float px) { return mix(strip(abs(fract(x + 0.5) - 0.5), w, px), min(w, 1.0), smoothstep(0.5, 1.0, px)); }
// Une grande barre est elle-même une petite poutre : deux cornières et un zigzag.
float laced(float d, float along, float w, float px) {
    float solid = strip(abs(d), w, px), r = d / (0.5 * w), wave = abs(fract(along / (1.6 * w)) * 4.0 - 2.0) - 1.0;
    float hole = step(abs(r), 0.62) * step(0.24, abs(r - 0.62 * wave));
    return solid * (1.0 - hole * (1.0 - smoothstep(0.05, 0.16, px / w)));
}

// Part du pixel couverte par le treillis ; cell : place, en motifs ; step2 : taille du pixel, en motifs.
float latticeCover(vec2 cell, uvec4 look, vec2 step2) {
    float w = float(look.z) / 510.0, px = max(max(step2.x, step2.y), 1e-5);
    vec2 f = fract(cell);
    float far = smoothstep(0.5, 1.0, px);
    float edgeX = bars(cell.x, w * 0.8, max(step2.x, 1e-5)), edgeY = bars(cell.y, w * 0.8, max(step2.y, 1e-5));
    if (look.y == 1u) {          // croix dans un cadre
        float a = laced((f.x - f.y) * 0.7071, (f.x + f.y) * 0.7071, w, px), b = laced((f.x + f.y - 1.0) * 0.7071, (f.x - f.y) * 0.7071, w, px);
        return both(mix(both(a, b), min(2.83 * w, 1.0), far), edgeY);
    }
    if (look.y == 2u) {          // losanges serrés
        float a = bars((cell.x - cell.y) * 1.0, w * 1.4142, px * 1.4142), b = bars((cell.x + cell.y) * 1.0, w * 1.4142, px * 1.4142);
        float c = bars(cell.x - cell.y + 0.5, w * 0.9, px * 1.4142), d = bars(cell.x + cell.y + 0.5, w * 0.9, px * 1.4142);
        return both(both(both(a, b), both(c, d)), edgeX);
    }
    if (look.y == 3u) return edgeX;   // suspentes
    if (look.y == 4u) {          // poteaux et diagonales, qui changent de sens d'un motif à l'autre
        float s = mod(floor(cell.x), 2.0) < 1.0 ? f.x - f.y : f.x + f.y - 1.0;
        return both(mix(strip(abs(s) * 0.7071, w, px), min(1.41 * w, 1.0), far), edgeX);
    }
    // Garde-corps : barreaux, lisse et main courante.
    return both(bars(cell.x * 6.0, w * 6.0 * 0.45, max(step2.x * 6.0, 1e-5)), both(edgeX, both(strip(f.y - 0.94, 0.12, max(step2.y, 1e-5)), strip(f.y - 0.12, 0.07, max(step2.y, 1e-5)))));
}

// Vrai si le pixel est dans le vide. « grain » : tirage de 0 à 1 ; il ne sert que si les barres sont plus fines qu'un pixel ou presque.
bool latticeGap(vec2 cell, uvec4 look, float grain) {
    if ((look.w & OPEN_FACADE) == 0u) return false;
    vec2 step2 = fwidth(cell);
    float w = float(look.z) / 510.0;
    return latticeCover(cell, look, step2) <= mix(0.5, clamp(grain, 0.02, 0.98), smoothstep(0.35, 0.9, max(step2.x, step2.y) / w));
}
// Tirage régulier d'un pixel à l'autre ; « turn » le décale d'une image à l'autre pour que le cumul temporel en fasse la moyenne.
float screenGrain(vec2 pixel, float turn) { return fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))) + turn); }
