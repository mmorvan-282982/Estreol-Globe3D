#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// ARBRES, position des sommets
//
// Rôle    : place un arbre au sol, à sa taille, puis le fait bouger au vent.
// Entrée  : une forme haute de 1 et large de 1, partagée par tous les arbres de l'essence, et la place de chacun.
// Sortie  : la position à l'écran, et les valeurs que tree.frag reçoit pour chaque pixel.
// Principe : trois mouvements s'ajoutent, comme dans un vrai arbre. Le tronc plie sous les rafales, chaque branche se balance à son
//            rythme, et les feuilles frémissent vite et peu. Tout s'annule au ras du sol.
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec4 aNormal;   // orientation ; w = souplesse de la feuille
layout(location = 2) in vec2 aUv;
layout(location = 3) in vec4 aPart;     // couche du dessin / 255, souplesse et rythme de la branche, lumière reçue
layout(location = 4) in vec3 aBase;     // pied de l'arbre - caméra (m)
layout(location = 5) in vec3 aSize;     // hauteur (m), largeur (m), orientation (rad)
layout(location = 6) in vec4 aTint;     // racine carrée de la couleur du feuillage sur 0,6 ; a = tirage propre à l'arbre

layout(location = 7) in vec2 aSlope;    // pente du sol vers l'est et vers le nord, pour un carré de culture

#include "tree_draw.glsl"

layout(location = 0) out vec3 vUv;      // place dans le dessin, puis couche
layout(location = 1) out vec3 vRel;     // position relative à la caméra (m)
layout(location = 2) out vec3 vNormal;
layout(location = 3) out vec3 vTint;
layout(location = 4) out vec2 vLight;   // lumière reçue au sein du feuillage, altitude relative dans l'arbre

const float TAU = 6.2831853;

void main() {
    float height = aSize.x, width = aSize.y, c = cos(aSize.z), s = sin(aSize.z);
    vec2 flat_ = vec2(c * aPos.x - s * aPos.y, s * aPos.x + c * aPos.y) * width;
    vec3 p = uEast * flat_.x + uNorth * flat_.y + uUp * (aPos.z * height + dot(flat_, aSlope));

    // 1. Rafales : deux ondes attachées au sol, qui traversent la forêt dans le sens du vent.
    float along = dot(aBase, uWindDir);
    float gust = 0.55 + 0.30 * sin(TAU * (uGust0 + along / 131.0)) + 0.20 * sin(TAU * (uGust1 + along / 43.0));
    float force = uWind * max(gust, 0.0);

    // 2. Tronc : plie dans le sens du vent et oscille ; un grand arbre oscille plus lentement.
    float own = aTint.a * TAU, slow = TAU * 0.32 * sqrt(12.0 / max(height, 1.0)), z = max(aPos.z, 0.0);
    vec3 across = cross(uUp, uWindDir);
    float lean = height * z * z * force * mix(4.5, 1.0, smoothstep(1.0, 3.5, height));   // une herbe plie bien plus qu'un tronc
    p += uWindDir * lean * (0.050 + 0.022 * sin(uClock * slow + own)) + across * lean * 0.014 * sin(uClock * slow * 1.31 + own * 1.7);

    // 3. Branches : chacune a son rythme et son décalage.
    float branch = aPart.y * width * force, beat = aPart.z * TAU;
    p += uUp * branch * 0.050 * sin(uClock * (2.1 + aPart.z) + beat + own) + uWindDir * branch * 0.040 * (0.6 + sin(uClock * (1.6 + 0.8 * aPart.z) + beat * 1.9 + own));

    // 4. Feuilles : frémissement rapide de quelques centimètres.
    float leaf = max(aNormal.w, 0.0) * min(force * 1.6, 1.0) * min(width, 8.0) * 0.011;
    p += leaf * (uUp * sin(uClock * 9.7 + beat * 5.0 + aPos.x * 31.0) + across * sin(uClock * 7.9 + beat * 7.0 + aPos.y * 37.0));

    vNormal = normalize(uEast * (c * aNormal.x - s * aNormal.y) + uNorth * (s * aNormal.x + c * aNormal.y) + uUp * aNormal.z);
    float layer = floor(aPart.x * 255.0 + 0.5);
    // L'écorce se répète tous les 3 m ; un rameau occupe tout son dessin.
    vUv = vec3(aUv * (layer < 0.5 ? vec2(1.0, max(1.0, floor(height / 3.0))) : vec2(1.0)), layer);
    vTint = aTint.rgb * aTint.rgb * 0.6;
    vLight = vec2(aPart.w, z);
    vRel = aBase + p;
    if (layer > 25.5 && (dot(aSlope, aSlope) > 0.0012 || uShift != vec3(0.0))) vRel -= uUp * 2.0;   // l'eau d'une rizière est horizontale : rien sur une pente, et pas d'ombre
    // Une herbe rase est plus basse que l'erreur du relief affiché : son point est avancé vers l'œil, ce qui ne le déplace pas à l'écran.
    float ahead = (1.0 - smoothstep(0.5, 1.6, height)) * min(1.6, 0.14 + 0.08 * length(vRel)) * (dot(uShift, uShift) > 0.0 ? 0.0 : 1.0);
    gl_Position = uViewProj * vec4(vRel * (1.0 - ahead / max(length(vRel), 1.0)) + uShift, 1.0);
}
