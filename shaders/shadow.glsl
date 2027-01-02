// OMBRES PORTÉES, partie commune au terrain et aux bâtiments
//
// Rôle    : dit quelle part du Soleil atteint un pixel.
// Principe : la scène a été dessinée depuis le Soleil dans trois cartes de profondeur emboîtées, appelées cascades : fine près du
//            point visé, plus large ensuite. Un pixel plus loin du Soleil que la valeur de la carte est à l'ombre.
// Utilise vRel, déclaré avant l'inclusion, et les réglages de common.glsl.
BIND(0, 2) uniform sampler2DArrayShadow uShadowTex; // les trois cartes ; la lecture rend directement 0 (ombre) à 1 (lumière)

#ifdef GF_RAYS
#include "rays.glsl"
#endif

// Lumière reçue en p selon la carte i, moyennée sur huit lectures pour adoucir le bord de l'ombre.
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

// Part de lumière directe reçue, de 0 à 1, pour une surface de normale n.
float sunVisibility(vec3 n) {
    if (uShadowCount == 0) return 1.0;
    float angle = 6.2831853 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    vec3 base = vRel + uShadowOffset;
    // De la carte la plus fine à la plus large ; « left » est la part du pixel pas encore attribuée.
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
#ifdef GF_RAYS
    if (lit > 0.02) lit = min(lit, raySun(vRel, n));   // bâtiments : ombre exacte, sans décollement au pied des murs
#endif
    return mix(1.0, lit, uShadowStrength);
}
