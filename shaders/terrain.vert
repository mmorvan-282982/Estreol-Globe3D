#version 460 core
// TERRAIN, position des sommets
//
// Rôle    : soulève une grille plate de 65 × 65 points selon le relief.
// Entrée  : la grille d'une tuile, posée sur l'ellipsoïde terrestre, et la texture des altitudes.
// Sortie  : la position à l'écran, et les valeurs que terrain.frag reçoit pour chaque pixel.
// Sert aussi aux cartes d'ombre.
layout(location = 0) in vec3 aPos;      // relative au centre de la tuile
layout(location = 1) in vec3 aUp;       // normale à l'ellipsoïde
layout(location = 2) in vec2 aUv;
layout(location = 3) in float aSkirt;   // 1 pour les sommets de la jupe qui borde la tuile, 0 ailleurs

uniform mat4 uViewProj;                 // rotation + projection, sans translation
uniform vec3 uTileOffset;               // centre de la tuile - caméra, calculé en double
uniform sampler2D uHeightTex;           // altitudes (m)
uniform vec4 uHeightUv;                 // part utile de la texture : échelle (xy) et décalage (zw), si elle vient d'un ancêtre
uniform float uExaggeration;            // exagération du relief
uniform float uSkirt;                   // profondeur des jupes (m)

out vec3 vRel;                          // position relative à la caméra (m)
out vec3 vUp;                           // verticale du lieu
out vec2 vUv;                           // place dans la tuile, de 0 à 1

void main() {
    float h = textureLod(uHeightTex, aUv * uHeightUv.xy + uHeightUv.zw, 0.0).r;
    // La mer est dessinée à l'altitude 0, donc le sol ne descend pas plus bas. La jupe, elle, descend sous la tuile et cache
    // les fentes entre deux niveaux de détail.
    vec3 p = aPos + aUp * (max(h, 0.0) * uExaggeration - aSkirt * uSkirt);
    vRel = p + uTileOffset;
    vUp = aUp;
    vUv = aUv;
    gl_Position = uViewProj * vec4(vRel, 1.0);
}
