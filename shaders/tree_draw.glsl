// ARBRES, données d'une forme, communes à tree.vert et tree.frag. Même ordre que TreeDraw dans GlobeRenderer.h.
BLOCK(1, 0, std430) readonly buffer Draw {
    vec3 uShift;                        // caméra - origine du dessin : nul dans la vue, non nul dans une carte d'ombre
    float uClock;                       // temps (s)
    vec3 uUp;                           // repère local : verticale, est, nord
    float uWind;                        // force du vent, de 0 à 1
    vec3 uEast;
    float uGust0;                       // avancée des deux trains de rafales sous la caméra, en longueurs d'onde
    vec3 uNorth;
    float uGust1;
    vec3 uWindDir;                      // direction vers laquelle souffle le vent
    float uUnused;
    vec4 uBark;                         // couleur de l'écorce
};
