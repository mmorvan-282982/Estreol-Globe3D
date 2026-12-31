#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// BÂTIMENTS, position des sommets
//
// Rôle    : pose chaque volume sur le relief et prépare sa place dans la photo aérienne.
// Entrée  : les triangles d'une tuile, construits une fois pour toutes par VectorTile.cpp.
// Sortie  : la position à l'écran, et les valeurs que building.frag reçoit pour chaque pixel.
// Sert aussi aux cartes d'ombre, où seule la position compte.
layout(location = 0) in vec3 aPos;      // à l'altitude 0, relative au centre de la tuile
layout(location = 1) in vec3 aNormal;   // est, nord, verticale
layout(location = 2) in float aHeight;  // au-dessus du sol du bâtiment
layout(location = 3) in float aIndex;   // numéro du bâtiment dans la tuile
layout(location = 4) in vec2 aPlace;    // place dans la tuile, codée de -0,5 à 1,5 car un bâtiment peut déborder
layout(location = 5) in vec3 aWall;    // photo de façade : place le long du mur, hauteur relative, numéro + 1 (0 sans photo)

#include "building_draw.glsl"

// Altitude du sol sous chaque bâtiment. Elle change quand un relief plus fin arrive, sans refaire les triangles.
BLOCK(2, 0, std430) readonly buffer Bases { float base[]; };


layout(location = 0) out vec3 vRel;                          // position relative à la caméra (m)
layout(location = 1) out vec3 vNormal;                       // orientation de la face, en repère terrestre
layout(location = 2) out float vHeight;    // hauteur au-dessus du sol (m)
layout(location = 3) out float vAltitude;  // altitude (m)
layout(location = 4) out vec2 vPhoto;                        // place dans la table des photos, depuis le coin de la tuile
layout(location = 5) flat out float vIndex;                  // « flat » : même valeur sur tout le triangle
layout(location = 6) out vec2 vWall;       // place dans la photo de façade
layout(location = 7) flat out float vFacade;   // numéro de la photo de façade + 1

void main() {
    vAltitude = max(base[int(aIndex + 0.5)], 0.0) + aHeight;
    vHeight = aHeight;
    vIndex = aIndex;
    vWall = aWall.xy;
    vFacade = aWall.z;
    vPhoto = (aPlace * 2.0 - 0.5) * uPhotoScale;
    vNormal = uEast * aNormal.x + uNorth * aNormal.y + uUp * aNormal.z;
    // Tout est relatif à la caméra : les nombres restent petits, donc précis au centimètre.
    vRel = aPos + uUp * (vAltitude * uExaggeration) + uTileOffset;
    gl_Position = uViewProj * vec4(vRel, 1.0);
}
