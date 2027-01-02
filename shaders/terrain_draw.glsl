// TERRAIN, données d'une tuile, communes à terrain.vert et terrain.frag
// Données propres à la tuile dessinée. Même ordre que TerrainDraw et LayerDraw dans GlobeRenderer.h.
struct Layer {
    vec4 tile;                          // réserve, place, 1 pour une photo du sol
    vec4 uv;                            // part utile de l'image : échelle, décalage
    vec4 info;                          // opacité, mode, altitude min, altitude max
};
BLOCK(1, 0, std430) readonly buffer Draw {
    vec3 uTileOffset;                   // centre de la tuile - caméra, calculé en double
    float uSkirt;                       // profondeur des jupes (m)
    vec4 uHeightUv;                     // part utile du relief : échelle (xy) et décalage (zw), s'il vient d'un ancêtre
    int uHasElevation;                  // 0 tant que le relief n'est pas chargé
    int uLayerCount;                    // nombre d'images
    int uWaterSlot;                     // nombre d'images dessinées sous l'eau, -1 sans eau
    int uInlandSlot;                    // nombre d'images dessinées sous les fleuves et les lacs, -1 sans eux
    vec4 uWaveOrigin[8];                // coin de la tuile (x, y) et côté, en tours de motif ; 3 par taille, puis rafales et rides d'eau douce
    Layer uLayers[];
};
BIND(2, 0) uniform sampler2D uHeightTex;    // altitudes (m)
BIND(2, 1) uniform sampler2D uDerivedTex;   // pente est, pente nord, part de ciel visible, courbure
