#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// OMBRE DES ARBRES, pixels
//
// Rôle    : découpe les feuilles pour que la lumière passe entre elles ; la carte graphique garde ensuite seule la profondeur.
layout(location = 0) in vec3 vUv;
BIND(2, 0) uniform sampler2DArray uLeaves;
#include "tree_cut.glsl"

void main() {
    if (leaves(vUv).a <= 0.0) discard;
}
