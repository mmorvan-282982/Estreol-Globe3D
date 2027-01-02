// ARBRES, lecture du dessin des feuilles, commune à l'image et aux cartes d'ombre.
//
// De près, le bord de chaque feuille découpe le support. De loin, une feuille est plus petite qu'un pixel et le dessin réduit ne donne plus
// qu'une présence moyenne : la garder ou non en bloc ferait des plaques. Chaque grain du dessin tire alors au sort sa présence, avec un tirage
// attaché au feuillage et non à l'écran : le feuillage reste ajouré, sans scintiller quand il bouge.
float grain(vec3 at) {
    at = fract(at * vec3(0.1031, 0.1030, 0.0973));
    at += dot(at, at.yzx + 33.33);
    return fract((at.x + at.y) * at.z);
}

const float WATER = 26.0;              // couche de l'eau des rizières, comme LeafKind::Water

// Clarté, transparence, part de bois, et présence : à garder si elle est positive.
vec4 leaves(vec3 at) {
    vec2 a = dFdx(at.xy) * 256.0, b = dFdy(at.xy) * 256.0;
    float level = max(0.0, 0.5 * log2(max(max(dot(a, a), dot(b, b)), 1e-8)));
    vec4 t = texture(uLeaves, at, uMipBias);
    if (at.z < 0.5 || at.z > WATER - 0.5) return vec4(t.rgb, 1.0);
    float cell = exp2(min(floor(level + 0.5), 6.0));
    float draw = grain(vec3(floor(at.xy * 256.0 / cell), at.z * 7.0 + cell));
    float remote = smoothstep(0.6, 2.2, level);
    t.a -= mix(0.45, 0.12 + 0.80 * draw, remote);
    t.r *= 1.0 + 0.45 * remote * (draw - 0.5);
    return t;
}
