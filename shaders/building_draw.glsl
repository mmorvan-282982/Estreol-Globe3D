// BÂTIMENTS, données d'un groupe, communes à building.vert et building.frag. Même ordre que BuildingDraw dans GlobeRenderer.h.
BLOCK(1, 0, std430) readonly buffer Draw {
    vec3 uTileOffset;                   // centre de la tuile - caméra, calculé en double
    float uPhotoScale;                  // cases de la table des photos par côté de tuile
    vec3 uUp;                           // repère local au centre de la tuile
    float uUnused;
    vec3 uEast;
    float uUnused2;
    vec3 uNorth;
    float uUnused3;
    vec2 uPhotoBase;                    // case de la table au coin nord-ouest de la tuile
};
