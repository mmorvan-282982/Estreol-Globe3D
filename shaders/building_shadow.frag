#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// OMBRE DES BÂTIMENTS, pixels
//
// Rôle    : découpe les treillis pour que la lumière passe entre les barres ; la carte graphique garde ensuite seule la profondeur.
layout(location = 8) in vec2 vCell;
layout(location = 9) flat in uvec4 vLook;

#include "lattice.glsl"

void main() {
    // Tirage fixe : une ombre qui changerait à chaque image scintillerait.
    if (latticeGap(vCell, vLook, screenGrain(gl_FragCoord.xy, 0.0))) discard;
}
