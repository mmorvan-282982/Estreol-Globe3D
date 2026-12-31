#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// PLEIN ÉCRAN, position des sommets
//
// Rôle    : couvre l'écran d'un seul grand triangle, pour les shaders qui traitent l'image entière : composite.frag,
//           contact.frag, light.frag, haze.frag, reflect.frag, glow.frag, smooth.frag et sharpen.frag.
// Un triangle plutôt que deux évite une diagonale où des pixels seraient calculés deux fois.
layout(location = 0) out vec2 vNdc;                          // position à l'écran, de -1 à 1
void main() {
    // Sommets (-1,-1), (3,-1) et (-1,3), calculés d'après leur numéro : aucun tampon de sommets n'est nécessaire.
    vNdc = vec2(VERTEX == 1 ? 3.0 : -1.0, VERTEX == 2 ? 3.0 : -1.0);
    gl_Position = vec4(vNdc, 0.0, 1.0);
}
