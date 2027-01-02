// PARTIE COMMUNE À TOUS LES SHADERS
//
// Rôle    : déclare une seule fois les données que le moteur envoie à la carte graphique. L'ordre des champs doit rester
//           identique à celui de la structure FrameData dans src/render/GlobeRenderer.h.
//
// Trois groupes de ressources (« set ») :
//   0 = commun à toute l'image, 1 = propre à un objet dessiné, 2 = textures propres à un objet ou à une passe.
#ifdef VULKAN
#define BIND(s, b) layout(set = s, binding = b)
#define BLOCK(s, b, kind) layout(kind, set = s, binding = b)
#define STORE(s, b, format) layout(format, set = s, binding = b)
#define VERTEX gl_VertexIndex
#endif

BLOCK(0, 0, std140) uniform Frame {
    mat4 uViewProj;                     // rotation + projection, sans translation ; décalée d'une fraction de pixel si besoin
    mat4 uPrevViewProj;                 // la même à l'image précédente, sans ce décalage
    mat4 uShadowMat[3];                 // passage du monde à chaque carte d'ombre
    vec3 uSunDir;                       // direction du Soleil
    float uExaggeration;                // exagération du relief, appliquée aussi aux bâtiments
    vec3 uShadowOffset;                 // caméra - centre des cascades
    float uShadowStrength;              // intensité des ombres, de 0 à 1
    vec4 uShadowBias;                   // écart (m) qui empêche une surface de se faire de l'ombre à elle-même, par carte
    vec3 uCamKm;                        // position de la caméra (km)
    float uNearKm;                      // plan proche (km)
    vec3 uRight;                        // axes de la caméra
    float uExposure;                    // exposition
    vec3 uCamUp;
    float uNear;                        // plan proche (m)
    vec3 uForward;
    float uAmount;                      // force de la netteté
    vec3 uCamDelta;                     // position actuelle - position à l'image précédente (m)
    float uMipBias;                     // finesse supplémentaire des textures quand l'image est agrandie ensuite
    vec2 uTan;                          // tangente du demi-angle de vue, horizontale puis verticale
    vec2 uJitter;                       // décalage de l'image, en pixels de rendu
    // Analyses, de 0 à 1 : teintes d'altitude, carte des pentes, courbes de niveau ; puis écart entre deux courbes (m).
    float uReliefShading, uSkyOcclusion, uHypsometry, uSlopeOverlay;
    float uContours, uContourInterval;
    float uElevationMin, uElevationMax;
    int uElevationPalette;
    float uWaterOpacity, uWaveHeight;   // opacité de la mer, hauteur des vagues (m)
    float uFoam, uClarity;              // quantité d'écume, limpidité (m)
    float uWaveBlend;                   // part de la seconde taille de houle
    float uShadowSoftness;              // rayon du flou des ombres, en pixels de la carte
    float uPadding;                     // un vec2 commence à un multiple de 8 octets ; même champ dans FrameData
    vec2 uWaveScale;                    // deux tailles de houle, l'une double de l'autre
    float uTime, uWindAngle;            // houle : s, puis rad (sens de propagation, depuis l'est vers le nord)
    float uFoamThreshold, uFoamKeep;    // resserrement où l'écume naît ; part qui reste d'une image à l'autre
    int uColumns;                       // transformée de Fourier : 0 = lignes, 1 = colonnes
    int uShadowCount;                   // nombre de cartes d'ombre valides, 0 sans ombres
    int uAtmosphere, uStars, uContactShadows, uRoofPhoto;   // cases à cocher, 0 ou 1
    int uFacades, uTemporal, uHistory, uWallTextures;                // photos sur les murs ; image cumulée ; image précédente valable
    // Lumière avancée, de 0 (sans) à 1 : rebond, brume, reflets, éclat, sol mouillé, grain du sol, fenêtres la nuit.
    float uIndirect, uHaze, uMirror, uGlow;
    float uWetness, uGround, uNightLights, uSpare;
    // Phares : place par rapport à la caméra (m) et force du faisceau ; couleur ; éclats par groupe, écart entre eux (rad), groupes, orientation (rad).
    vec4 uLampPlace[8], uLampLight[8], uLampBeams[8];
    int uLampCount;
    int uRays;                          // 1 si cette image se sert du lancer de rayons
    int uFineTexture;                   // 1 pour affiner les photos par réseau de neurones
    int uRayFrame;                      // numéro d'image pour les tirages, 0 sans cumul
};
