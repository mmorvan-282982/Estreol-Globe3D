/**
 * @file
 * @brief Moteur de rendu du globe.
 *
 * Le moteur reçoit des tuiles décodées et publie la liste de celles qui lui manquent : il ne connaît ni le réseau
 * ni l'interface.
 */
#pragma once
#include "../compute/ReliefProcessor.h"
#include "../core/Quadtree.h"
#include "Upscaler.h"
#include "../data/Rivers.h"
#include "FacadeModels.h"
#include "TreeModels.h"
#include "VegetationLod.h"
#include "Vk.h"
#include <QThreadPool>
#include <QHash>
#include <QMutex>
#include <QSet>
#include <cstddef>
#include <functional>

namespace gf {

/** @brief Nature d'une couche. */
enum class LayerType {
    Imagery,     ///< Images drapées sur le terrain
    Elevation,   ///< Relief
    Water,       ///< Mer calculée par les shaders, à l'altitude 0
    Detail,      ///< Relief fin et régional, fondu dans le relief mondial par le chargeur
    Buildings,   ///< Bâtiments en volume
    Vegetation,  ///< Arbres et arbustes en volume
    Rivers,      ///< Fleuves, rivières et lacs, drapés à l'altitude du sol
    Roads        ///< Routes et chemins, drapés de même
};
/**
 * @brief Indique une couche drapée sur le terrain, donc rangée dans l'ordre de dessin.
 *
 * @details Les images et l'eau sont drapées ; les reliefs, les bâtiments et les arbres ont une géométrie propre.
 *
 * @param type nature de la couche
 * @return vrai pour une image ou l'eau
 */
inline bool isDrape(LayerType type) { return type == LayerType::Imagery || type == LayerType::Water; }
/**
 * @brief Distance de vue à partir de laquelle un niveau de zoom s'affiche.
 *
 * @details Ordre de grandeur pour une vue de 900 pixels de haut, à 46° de latitude, avec la finesse par défaut : une tuile est
 * remplacée par ses filles dès que ses pixels dépassent 1,4 pixel à l'écran.
 *
 * @param level niveau de zoom
 * @return la distance (m)
 */
inline double activationRange(int level) { return metersPerPixel(qMax(0, level - 1), 46 * kDeg, 256) * 776.0; }
/** @brief Mode de fusion d'une couche d'imagerie ; les valeurs sont reprises dans terrain.frag. */
enum class BlendMode { Normal = 0, Multiply = 1, Screen = 2, Night = 3 };

/** @brief Description d'une couche. */
struct LayerDesc {
    /** @brief Nom affiché. */
    QString name;
    LayerType type = LayerType::Imagery;   ///< Imagerie, relief ou eau
    BlendMode blend = BlendMode::Normal;   ///< Mode de fusion
    int minLevel = 0, maxLevel = 8;       ///< MinLevel : la couche n'apparaît qu'à partir de ce niveau
    int tileLevel = kBuildingCell;        ///< Bâtiments et végétation : niveau unique des tuiles du serveur
    bool visible = true;   ///< Affichée ou non ; une couche masquée ne télécharge rien
    /** @brief Opacité, de 0 à 1. */
    float opacity = 1.f;
    bool world = true;                    ///< Source mondiale, aux niveaux minLevel..maxLevel
    Coverage area = {};   ///< Zone couverte par la source mondiale
    bool photo = false;   ///< Photo du sol, donc candidate au choix automatique de la meilleure résolution
    float resolution = 0;   ///< Taille réelle d'un pixel (m) ; 0 pour la déduire du niveau le plus fin
    QList<Coverage> local = {};     ///< Fichiers locaux : emprises et niveaux
    float heightMin = -20000.f, heightMax = 20000.f;   ///< Masque par altitude

    /**
     * @brief Indique si la couche doit être dessinée.
     *
     * @details Une couche totalement transparente est traitée comme une couche masquée.
     *
     * @return vrai si la couche est visible et pas entièrement transparente
     */
    bool active() const { return visible && opacity > 0; }
    /**
     * @brief Niveau le plus fin à charger pour une tuile.
     *
     * @param id tuile
     * @return le niveau, ou -1 si la couche ne couvre pas la tuile
     */
    int servedLevel(const TileId& id) const;
    /**
     * @brief Finesse maximale disponible dans la zone d'une tuile.
     *
     * @param id tuile
     * @return le niveau le plus fin
     */
    int finestLevel(const TileId& id) const;
    /**
     * @brief Finesse de l'image dans la zone d'une tuile.
     *
     * @param id tuile
     * @return la taille d'un pixel au sol (m)
     */
    double groundResolution(const TileId& id) const;
};

/** @brief Réglages du rendu, lus à chaque image. */
struct RenderSettings {
    /** @brief Facteur appliqué aux altitudes. */
    float exaggeration = 1.0f;
    float reliefShading = 1.0f;      ///< Accentuation des pentes dans l'éclairage
    float skyOcclusion = 1.0f;       ///< Poids du facteur de vue du ciel
    float hypsometry = 0.0f;         ///< Teinte par altitude
    float elevationMin = -6000.f, elevationMax = 5200.f; ///< Bornes de contraste de la carte d'altitude (m)
    int elevationPalette = 0;        ///< 0 = relief, 1 = viridis, 2 = niveaux de gris, 3 = inferno
    float slopeOverlay = 0.0f;       ///< Carte des pentes
    float contours = 0.0f;           ///< Courbes de niveau
    float contourInterval = 100.0f;  ///< M
    /** @brief Exposition appliquée avant la correction des tons. */
    float exposure = 4.5f;
    bool shadows = true;             ///< Ombres portées du relief
    float shadowStrength = 1.0f;     ///< 0 = sans effet, 1 = la lumière directe disparaît
    float shadowSoftness = 1.5f;     ///< Rayon du flou, en texels
    bool stars = true;   ///< Étoiles, hors de l'atmosphère
    /** @brief Diffusion atmosphérique et ciel. */
    bool atmosphere = true;
    float waveHeight = 1.5f;     ///< Hauteur significative des vagues (m) ; 0 = mer d'huile
    float windDirection = 300.f; ///< Direction d'où viennent le vent et les vagues (degrés depuis le nord)
    bool wavesAtAnyZoom = true;  ///< Vagues de même taille à l'écran à tout zoom ; sinon, taille réelle
    float foam = 1.f;            ///< Quantité d'écume, 0 = aucune
    float waterClarity = 30.f;   ///< Limpidité de l'eau : plus grand = fond visible plus profond (m)
    /** @brief Affiche le maillage. */
    bool wireframe = false;
    bool smoothEdges = true;     ///< Lissage des contours
    bool contactShadows = true;  ///< Ombres de contact, au pied des murs et dans les creux
    float indirectLight = 1.f;   ///< Lumière renvoyée par les surfaces voisines, de 0 à 1
    float haze = 0.35f;          ///< Air trouble près du sol, avec les rayons du Soleil, de 0 à 1
    float reflections = 1.f;     ///< Reflets de la scène dans l'eau, les vitres et les flaques, de 0 à 1
    float glow = 0.6f;           ///< Éclat autour des points très clairs, de 0 à 1
    float wetness = 0.f;         ///< Sol mouillé et flaques, de 0 (sec) à 1
    float groundDetail = 1.f;    ///< Grain du sol ajouté à la photo en vue proche, de 0 à 1
    float nightLights = 1.f;     ///< Fenêtres éclairées la nuit, de 0 à 1
    bool roofPhotos = true;      ///< Photo aérienne sur les toits
    bool bestLayer = true;       ///< À chaque endroit, la photo du sol la plus fine passe devant les autres
    bool facadePhotos = true;    ///< Photos de rue sur les murs
    bool farMonuments = true;    ///< Tour Eiffel, grands ponts, patrimoine mondial... dessinés de loin
    bool wallTextures = true;    ///< Façades en relief selon le type de bâtiment et le lieu
    float windStrength = 0.35f;  ///< Force du vent dans les arbres, de 0 (immobiles) à 1 (tempête)
    float treeDensity = 1.f;     ///< Part des arbres dessinés, de 0 à 1
    float fieldRange = 320.f;    ///< Distance jusqu'à laquelle herbe et cultures sont dessinées (m), 0 pour aucune
    bool clusteredVegetation = false;   ///< Regroupement spatial des arbres et cultures au loin
    Upscale upscale = Upscale::Auto;   ///< Taille de rendu et cumul des images
    bool neural = false;         ///< Rendu neuronal de DLSS 5, s'il est disponible
    bool rayTracing = true;      ///< Ombres, rebonds et reflets par lancer de rayons, si la carte sait le faire
    bool fineTextures = true;    ///< Photos du sol affinées par un petit réseau de neurones, de près
    bool lighthouses = true;     ///< Feux tournants des phares, la nuit
    bool sharpen = true;         ///< Accentuation de l'image
    float sharpness = 0.4f;      ///< Force de l'accentuation, de 0 à 1
    /** @brief Taille maximale d'un texel à l'écran (pixels) ; plus grand = moins de tuiles. */
    float texelError = 1.4f;
    int imageCache = 2048;       ///< Mémoire graphique accordée aux images (Mo) ; la changer recharge les images
};

/**
 * @brief Partage de la mémoire des images en réserves de même poids.
 *
 * @details Le nombre de réserves est limité par les shaders : au-delà, ce sont les réserves elles-mêmes qui grandissent.
 */
struct ImageBudget {
    static constexpr int kPools = 32;   ///< Nombre maximal de réserves, repris dans les shaders
    static constexpr qint64 kUnit = qint64(128) * 65536 * 4 * 4 / 3;   ///< Plus petite réserve : 128 photos de 256 points et leurs niveaux réduits (octets)
    int pools = kPools;   ///< Réserves permises
    int scale = 1;   ///< Taille d'une réserve, en nombre de kUnit : 1, 2 ou 4
    int photos = 14;   ///< Réserves que les grandes cartes (eau, routes, sous-bois) doivent laisser aux photos
    int textures = 1400;   ///< Tuiles gardées au plus, toutes sources confondues
    /**
     * @brief Calcule le partage.
     * @param bytes mémoire accordée (octets)
     * @return le partage
     */
    static ImageBudget of(qint64 bytes) {
        ImageBudget b;
        while (b.scale < 4 && kPools * kUnit * b.scale < bytes) b.scale *= 2;
        b.pools = int(qBound(qint64(8), bytes / (kUnit * b.scale), qint64(kPools)));
        b.photos = b.pools * 14 / kPools;
        b.textures = int(qBound(qint64(1400), 1400 * bytes / (kPools * kUnit), qint64(6000)));
        return b;
    }
};
/** @brief Occupation du cache des images. */
struct ImageCacheUse {
    qint64 used = 0;   ///< Places occupées (octets)
    qint64 limit = 0;   ///< Limite appliquée (octets), parfois plus basse que le réglage
    qint64 card = 0;   ///< Mémoire de la carte graphique (octets), 0 si elle est inconnue
};

/** @brief Compteurs de la dernière image. */
struct RenderStats {
    int buildings = 0, shadowTiles = 0, tiles = 0, wanted = 0, textures = 0, deepestLevel = 0;
    int facades = 0;   ///< Photos de façades en mémoire
    int trees = 0;   ///< Arbres dessinés
    int nearestSpecies = -1;   ///< Essence de l'arbre le plus proche du point visé, -1 si aucun
    bool roads = false;   ///< Vrai si une route est affichée
    bool rivers = false;   ///< Vrai si un fleuve ou un lac est affiché
    int tufts = 0;   ///< Carrés d'herbe et de culture dessinés
    Crop crop = Crop::None;   ///< Culture du point visé
    bool cropDeclared = false;   ///< Vrai si cette culture vient d'un registre, faux si elle est estimée
    int baseLayer = -1;   ///< Photo du sol montrée au point visé, -1 si aucune
    double baseResolution = 0;   ///< Finesse de ce qui est montré au point visé (m par pixel)
    int renderWidth = 0, renderHeight = 0;   ///< Taille de calcul de la scène
    int raySolids = 0;   ///< Objets donnés aux rayons, 0 sans lancer de rayons
};

/**
 * @brief Moteur Vulkan du globe.
 *
 * Sauf submit(), toutes les méthodes s'appellent depuis un même thread, celui du rendu.
 */
class GlobeRenderer {
public:
    /**
     * @brief Crée un moteur inactif ; appeler init() ensuite.
     *
     * @details Ne crée aucune ressource, car la carte graphique peut ne pas être ouverte encore.
     */
    GlobeRenderer() = default;
    Q_DISABLE_COPY(GlobeRenderer)

    /** @brief Nombre maximal de couches d'imagerie. */
    static constexpr int kMaxImagery = 100;

    /**
     * @brief Prépare les shaders et les ressources communes.
     *
     * @param context carte graphique ouverte ; elle doit survivre au moteur
     * @param shaderDir dossier des shaders compilés
     * @param upscaler accès à DLSS, ou nullptr
     * @param[out] error raison de l'échec
     * @return faux si un shader manque ou si la carte ne convient pas
     */
    bool init(vk::Context& context, const QString& shaderDir, Upscaler* upscaler, QString& error);
    /** @brief Libère les ressources de la carte graphique. */
    void shutdown();
    /**
     * @brief Recompile et relit les shaders ; garde les anciens en cas d'erreur.
     *
     * @param[out] error message du compilateur
     * @return faux si un shader est invalide
     */
    bool reloadShaders(QString& error);             ///< Garde les anciens en cas d'erreur
    /**
     * @brief Remplace les couches et vide le cache.
     *
     * @param layers couches, de la plus basse à la plus haute
     */
    void setLayers(QList<LayerDesc> layers);      ///< Vide le cache
    /**
     * @brief Occupation du cache des images.
     * @return les tailles à afficher
     */
    ImageCacheUse imageCache() const;
    /**
     * @brief Change l'ordre de dessin des couches d'imagerie, sans vider le cache.
     *
     * @param order indices des couches, de la première dessinée (dessous) à la dernière (dessus)
     */
    void setOrder(const QList<int>& order);
    /**
     * @brief Couches actives, par exemple pour changer une opacité.
     *
     * @details Donne un accès direct à la liste lue par render() : une opacité modifiée est prise en compte à
     * l'image suivante, sans vider le cache.
     *
     * @return une référence modifiable ; ne pas y ajouter de couche, utiliser setLayers()
     */
    QList<LayerDesc>& layers() { return m_layers; }
    /**
     * @brief Recharge le relief sans toucher aux images.
     *
     * @param layers mêmes couches, dont les emprises du relief fin ont changé
     */
    void resetRelief(const QList<LayerDesc>& layers);

    /**
     * @brief Dessine une image et met à jour wanted().
     *
     * @param width largeur (pixels)
     * @param height hauteur (pixels)
     * @param cam caméra
     * @param sunDir direction unitaire vers la lumière, en repère terrestre
     * @param timeSec temps courant (s), pour les vagues et les nouveaux essais
     * @param screen chaîne d'images de la fenêtre, ou nullptr pour un rendu sans fenêtre
     */
    void render(int width, int height, const Camera& cam, const Vec3d& sunDir, double timeSec, vk::Swapchain* screen = nullptr);

    /**
     * @brief Demande une copie asynchrone de la dernière image.
     *
     * La copie part vers le processeur sans bloquer le rendu et ressort un peu plus tard par pollCaptures().
     *
     * @param tag valeur libre, rendue avec l'image
     * @return faux si trop de copies sont déjà en cours
     */
    bool capture(int tag);
    /**
     * @brief Remet les copies prêtes, dans l'ordre des demandes.
     *
     * @param sink fonction appelée avec les pixels RGBA (première ligne en bas), la largeur, la hauteur et le @c
     *        tag ; les pixels ne sont valables que pendant l'appel
     * @param wait vrai pour attendre toutes les copies en cours
     */
    void pollCaptures(const std::function<void(const quint8* rgba, int width, int height, int tag)>& sink, bool wait);
    /**
     * @brief Dit si la carte graphique ne répond plus, par exemple après une mise à jour du pilote.
     * @return vrai s'il faut relancer le programme
     */
    bool lost() const { return m_lost; }
    /**
     * @brief Dit si une nouvelle image améliorerait la précédente, même sans mouvement.
     * @return vrai tant que le cumul temporel n'est pas complet
     */
    bool converging() const { return m_temporal && m_accumulated < 48; }

    /**
     * @brief Dit si l'image bouge d'elle-même, parce que le vent agite des arbres assez proches pour que cela se voie.
     * @return vrai s'il faut dessiner en continu
     */
    bool animated() const { return m_animated; }
    /** @brief Dit si la carte graphique sait lancer des rayons. */
    bool canTraceRays() const { return m_vk && m_vk->rays && m_rayPipelines; }

    /**
     * @brief Remet une tuile au moteur ; peut être appelé depuis tout thread.
     *
     * @param p tuile décodée ou en échec
     */
    void submit(TilePayload&& p);                       ///< Appelable depuis tout thread
    /**
     * @brief Tuiles manquantes après la dernière image.
     *
     * @details Rend la liste remplie par request() pendant render(). Les niveaux grossiers viennent en premier
     * pour un affichage progressif.
     *
     * @return les clés, par ordre de priorité
     */
    const QList<TileKey>& wanted() const { return m_wanted; }   // par ordre de priorité
    /**
     * @brief Indique si des tuiles reçues attendent leur transfert vers le GPU.
     *
     * @return vrai s'il en reste
     */
    bool uploadsPending();

    /**
     * @brief Altitude du terrain, selon la meilleure tuile en cache.
     *
     * @param lat latitude (rad)
     * @param lon longitude (rad)
     * @return l'altitude (m), sans exagération ; 0 si elle est inconnue
     */
    double groundHeight(double lat, double lon) const;
    /**
     * @brief Cherche les altitudes disponibles sous la vue courante.
     *
     * @param camera caméra affichée
     * @param aspect largeur divisée par la hauteur de la vue
     * @param[out] minimum altitude minimale trouvée (m)
     * @param[out] maximum altitude maximale trouvée (m)
     * @return vrai si des altitudes sont disponibles dans la vue
     */
    bool elevationRangeInView(const Camera& camera, double aspect, double& minimum, double& maximum) const;

    /** @brief Réglages, modifiables à tout moment. */
    RenderSettings settings;
    /** @brief Compteurs de la dernière image. */
    RenderStats stats;

private:
    /** @brief Jeu de liaisons, avec sa réserve pour pouvoir le rendre. */
    struct DescriptorSet { VkDescriptorSet handle = VK_NULL_HANDLE; VkDescriptorPool pool = VK_NULL_HANDLE; };
    /** @brief Sommet de bâtiment gardé pour le lancer de rayons. */
    struct RayCorner { float pos[3], height, index; };
    /** @brief Carré d'herbe ou de culture posé sur le relief. */
    struct SownTuft { Tuft tuft; float pos[3]; float ground; float slope[2]; };   ///< Position à l'altitude 0, relative au centre de la tuile ; altitude ; pente vers l'est et le nord
    /** @brief Semis d'un carré de végétation. */
    struct SownSquare { QList<SownTuft> tufts; quint64 epoch = 0; float ground = 0; };
    /** @brief Tuile en cache GPU, ou souvenir d'un échec. */
    struct Texture {
        bool ready = false, failed = false, permanent = false;   ///< Chargée ; en échec ; échec définitif
        int pool = -1, slice = 0;   ///< Image : réserve et place, -1 si absente
        QList<int> facades;   ///< Bâtiments : places occupées par les photos de murs
        bool opaque = false;   ///< Image sans aucun pixel transparent
        vk::Image height, derived;   ///< Textures : altitudes, grandeurs dérivées
        DescriptorSet set;   ///< Liaison des textures du relief, ou du tampon des bases
        int width = 0, heightPx = 0;   ///< Dimensions (pixels)
        QList<float> heights;   ///< Altitudes gardées côté CPU, pour groundHeight()
        float lo = 0, hi = 0;   ///< Altitudes extrêmes (m)
        quint64 lastUse = 0;   ///< Dernière image où la tuile a servi
        double retryAt = 0;   ///< Date du prochain essai après un échec (s)
        int baked = 0;   ///< Relief : arbres et bâtiments qu'il contient déjà, selon VegetationMesh::Baked
        QSharedPointer<BuildingMesh> mesh;   ///< Bâtiments, sans leurs sommets une fois transférés
        QList<RayCorner> corners;   ///< Sommets gardés pour le lancer de rayons, sans les treillis
        QList<quint32> cornerFaces;   ///< Orientation et teinte de chaque triangle
        QList<int> cornerFirst;   ///< Premier de ces sommets dans chaque cellule, puis la fin
        QList<bool> open;   ///< Cellules qui contiennent un treillis
        QList<float> ground;   ///< Altitude sous chaque bâtiment (m)
        vk::Buffer vertices, bases;   ///< Tampons : sommets, altitude du sol de chaque bâtiment
        qsizetype bytes = 0;   ///< Mémoire graphique des bâtiments (octets)
        quint64 epoch = 0;   ///< Version du relief sur laquelle les bâtiments sont posés, 0 si aucune
        QSharedPointer<VegetationMesh> plants;   ///< Végétation : emplacements des arbres
        QList<GrownTree> grown;   ///< Arbres, dans le même ordre
        QList<quint64> grownEpoch;   ///< Pour chaque carré, version du relief sur laquelle il est posé, 0 si aucune
        QList<float> grownGround;   ///< Altitude moyenne de chaque carré (m)
        QList<SownSquare> sown;   ///< Herbe et cultures de chaque carré, semées seulement quand on s'en approche
    };
    /** @brief Maillage d'une tuile, relatif à son centre. */
    struct Mesh { vk::Buffer vbo; Vec3d center; quint64 lastUse = 0; };
    /** @brief Chaînes de traitement, dans l'ordre de buildPipelines(). */
    enum Pipeline {
        Terrain, TerrainWire, TerrainShadow, Building, BuildingWire, BuildingShadow, Tree, TreeWire, TreeShadow, Contact, Indirect, Haze, Mirror, Glow, Composite, Smooth, Sharpen, Temporal,
        TerrainRays, BuildingRays, TreeRays, IndirectRays, MirrorRays,   ///< Variantes compilées avec GF_RAYS, absentes si la carte ne lance pas de rayons
        Transmittance, OceanSpectrum, OceanFft, OceanMaps, kPipelines
    };
    /**
     * @brief Lit un shader compilé.
     *
     * @param file nom du source, sans l'extension .spv
     * @param[out] error raison de l'échec
     * @return le module, ou VK_NULL_HANDLE
     */
    VkShaderModule readModule(const QString& file, QString& error);
    /**
     * @brief Construit toutes les chaînes de traitement.
     *
     * @param[out] out tableau de @c kPipelines chaînes
     * @param[out] error message d'erreur
     * @return faux si un shader est invalide ; rien n'est alors conservé
     */
    bool buildPipelines(VkPipeline* out, QString& error);
    /**
     * @brief Couche de relief à utiliser.
     *
     * @details Prend la première couche de relief visible ; si toutes sont masquées, le globe est lisse.
     *
     * @return l'indice de la couche, ou -1 s'il n'y a pas de relief visible
     */
    int reliefLayer() const {
        for (int i : m_reliefs)
            if (m_layers[i].active()) return i;
        return -1;
    }
    /**
     * @brief Calcule la houle de l'image en cours.
     */
    void simulateOcean();
    /** @brief Décide si la houle doit être recalculée et prépare ses réglages. */
    void prepareOcean();
    /**
     * @brief Couche d'eau à dessiner.
     *
     * @return son indice, ou -1 si elle est absente ou masquée
     */
    int waterLayer() const;
    /**
     * @brief Dessine les cascades d'ombre.
     *
     * @param sp paramètres de sélection de l'image en cours
     */
    void renderShadows(const SelectParams& sp);
    /**
     * @brief Place les cascades d'ombre autour du point visé.
     *
     * @param cam caméra
     * @param sun direction vers la lumière
     */
    void placeShadows(const Camera& cam, const Vec3d& sun);
    /** @brief Précalcule la transmittance de l'atmosphère dans une texture. */
    void computeTransmittance();
    /**
     * @brief Recrée les tampons intermédiaires si la taille change.
     *
     * @param w largeur (pixels)
     * @param h hauteur (pixels)
     */
    void resizeTargets(int w, int h);
    /**
     * @brief Recrée les images à la taille de la fenêtre si elle change.
     *
     * @param w largeur (pixels)
     * @param h hauteur (pixels)
     */
    void resizeOutput(int w, int h);
    /**
     * @brief Libère les textures d'une tuile.
     *
     * @param t tuile en cache
     */
    void freeTexture(Texture& t);
    /**
     * @brief Transfère une tuile vers le GPU, ou note son échec.
     *
     * @param p tuile reçue
     */
    void upload(TilePayload& p);
    /**
     * @brief Transfère les tuiles en attente.
     *
     * @param budget nombre maximal de tuiles par image
     */
    void processUploads(int budget);
    /**
     * @brief Maillage d'une tuile, créé au besoin.
     *
     * @param id tuile
     * @return le maillage ; la référence est valable jusqu'à l'appel suivant
     */
    const Mesh& meshFor(const TileId& id);
    /**
     * @brief Meilleure texture disponible pour une tuile, en remontant vers ses ancêtres.
     *
     * @param source indice de la couche
     * @param id tuile
     * @param level niveau de départ
     * @param[out] found tuile trouvée
     * @return la texture, ou nullptr si rien n'est chargé
     */
    Texture* best(int source, const TileId& id, int level, TileId& found);
    /**
     * @brief Meilleur relief disponible pour une tuile, sans marquer son usage.
     *
     * @param id tuile
     * @param[out] found tuile trouvée
     * @return la texture, ou nullptr si rien n'est chargé
     */
    const Texture* bestHeights(const TileId& id, TileId& found) const;
    bool sampleGroundHeight(double lat, double lon, double& height) const;
    /**
     * @brief Ajoute une tuile à la liste des manquantes, sauf si elle est présente ou en échec récent.
     *
     * @param source indice de la couche
     * @param id tuile
     */
    void request(int source, const TileId& id);
    /** @brief Libère les tuiles et maillages les moins récemment utilisés. */
    void evict();

    // --- Données lues par les shaders : même ordre que dans shaders/ -----------------------
    /** @brief Réglages communs à toute l'image, ceux de common.glsl. */
    struct FrameData {
        float viewProj[16], previousViewProj[16], shadowMat[3][16];
        float sunDir[3], exaggeration, shadowOffset[3], shadowStrength, shadowBias[4];
        float camKm[3], nearKm, right[3], exposure, up[3], nearPlane, forward[3], sharpness, camDelta[3], mipBias;
        float tan[2], jitter[2];
        float reliefShading, skyOcclusion, hypsometry, slopeOverlay, contours, contourInterval, elevationMin, elevationMax;
        qint32 elevationPalette;
        float waterOpacity, waveHeight;
        float foam, clarity, waveBlend, shadowSoftness, padding, waveScale[2], time, windAngle, foamThreshold, foamKeep;
        qint32 columns, shadowCount, atmosphere, stars, contactShadows, roofPhoto, facades, temporal, history, wallTextures;
        float indirect, haze, mirror, glow, wetness, ground, nightLights, spare;
        float lampPlace[8][4], lampLight[8][4], lampBeams[8][4];
        qint32 lampCount, rays, fineTexture, rayFrame;
    };
    // Règle std140 : un vec2 commence à un multiple de 8 octets, un vec3 ou un vec4 à un multiple de 16. Un champ ajouté sans en tenir compte décale tous
    // les suivants : le shader lirait alors le vent à la place de l'heure, et l'eau serait figée, sans aucun message.
    static_assert(offsetof(FrameData, sunDir) % 16 == 0 && offsetof(FrameData, camKm) % 16 == 0 && offsetof(FrameData, tan) % 8 == 0, "FrameData : voir common.glsl");
    static_assert(offsetof(FrameData, waveScale) == 528 && offsetof(FrameData, time) == 536 && offsetof(FrameData, spare) == 620 && offsetof(FrameData, lampPlace) == 624 && sizeof(FrameData) == 1024, "FrameData : voir common.glsl");
    /** @brief Données d'une tuile de terrain, celles de terrain_draw.glsl ; les images suivent. */
    struct TerrainDraw {
        float offset[3], skirt, heightUv[4];
        qint32 hasElevation, layerCount, waterSlot, inlandSlot;
        float waveOrigin[8][4];
    };
    /** @brief Image drapée sur une tuile. */
    struct LayerDraw { float tile[4], uv[4], info[4]; };
    /** @brief Données d'un groupe de bâtiments, celles de building_draw.glsl. */
    struct BuildingDraw { float offset[3], photoScale, up[4], east[4], north[4], photoBase[4]; };
    /** @brief Données d'une forme d'arbre, celles de tree_draw.glsl. */
    struct TreeDraw { float shift[3], time, up[3], wind, east[3], gust0, north[3], gust1, windDir[3], unused, bark[4]; };
    /** @brief Instance végétale à dessiner, relative à la caméra, 36 octets. */
    using TreeInstance = VegetationInstance;

    // --- Commandes et transferts ----------------------------------------------------------
    static constexpr int kInFlight = 2;   ///< Images préparées d'avance par le processeur
    /** @brief Morceau de mémoire rempli par le processeur pour une image. */
    struct Chunk { vk::Buffer buffer; VkDeviceSize used = 0; VkDescriptorSet set = VK_NULL_HANDLE; };
    /** @brief Ressources propres à une image en préparation. */
    struct Flight {
        VkCommandPool commands = VK_NULL_HANDLE;
        VkCommandBuffer upload = VK_NULL_HANDLE, draw = VK_NULL_HANDLE;   ///< Transferts, puis dessin
        VkFence done = VK_NULL_HANDLE;   ///< Signalée quand la carte a fini
        VkSemaphore acquired = VK_NULL_HANDLE;   ///< Image de la fenêtre disponible
        VkDescriptorPool pool = VK_NULL_HANDLE;   ///< Liaisons valables le temps d'une image
        VkDescriptorSet common = VK_NULL_HANDLE;   ///< Groupe 0
        vk::Buffer frameData;   ///< FrameData : image, cascades, colonnes de la houle
        vk::Buffer trees;   ///< Arbres de l'image
        QList<Chunk> staging, draws;   ///< Données à transférer ; données des objets dessinés
        quint64 number = 0;   ///< Numéro de l'image, 0 si aucune
    };
    /** @brief Attend la fin de la plus ancienne image et ouvre les commandes de la suivante. */
    void beginFlight();
    /**
     * @brief Envoie les commandes à la carte.
     * @param screen chaîne d'images de la fenêtre, ou nullptr
     */
    void endFlight(vk::Swapchain* screen);
    /**
     * @brief Copie des données vers une zone que la carte peut lire.
     *
     * @param data données
     * @param size taille (octets)
     * @param[out] offset place dans le tampon rendu
     * @return le tampon
     */
    VkBuffer stage(const void* data, VkDeviceSize size, VkDeviceSize& offset);
    /**
     * @brief Crée un tampon de la carte et y prévoit la copie des données.
     *
     * @param data données, ou nullptr
     * @param size taille (octets)
     * @param usage usages Vulkan
     * @return le tampon
     */
    vk::Buffer makeBuffer(const void* data, VkDeviceSize size, VkBufferUsageFlags usage);
    /**
     * @brief Prévoit la copie de données dans un tampon existant.
     *
     * @param b tampon
     * @param data données
     * @param size taille (octets)
     */
    void fillBuffer(const vk::Buffer& b, const void* data, VkDeviceSize size);
    /**
     * @brief Prévoit la copie d'une image, puis le calcul de ses niveaux réduits.
     *
     * @param image image dont toutes les couches sont lisibles, ou neuve
     * @param layer couche à remplir
     * @param data pixels
     * @param size taille des pixels (octets)
     */
    void fillImage(vk::Image& image, int layer, const void* data, VkDeviceSize size);
    /**
     * @brief Calcule les niveaux réduits d'une image.
     *
     * @param cmd commandes
     * @param image image
     * @param layer première couche
     * @param count nombre de couches
     * @param from disposition du niveau 0, déjà écrit
     * @param to disposition finale de tous les niveaux
     */
    void reduce(VkCommandBuffer cmd, const vk::Image& image, int layer, int count, VkImageLayout from, VkImageLayout to);
    /**
     * @brief Change la disposition d'une image entière, après la fin de tout ce qui précède.
     *
     * @param cmd commandes
     * @param image image
     * @param layout disposition voulue
     * @param discard vrai si l'ancien contenu est inutile
     */
    void turn(VkCommandBuffer cmd, vk::Image& image, VkImageLayout layout, bool discard = false);
    /**
     * @brief Fait attendre à ce qui suit la fin de tout ce qui précède.
     * @param cmd commandes
     */
    void barrier(VkCommandBuffer cmd);
    /**
     * @brief Réserve la place des données d'un objet et les attache au groupe 1.
     *
     * @param data données
     * @param size taille (octets)
     * @param layout organisation des ressources de la chaîne active
     */
    void bindDraw(const void* data, VkDeviceSize size, VkPipelineLayout layout);
    /**
     * @brief Attache le groupe 0.
     *
     * @param cmd commandes
     * @param point dessin ou calcul
     * @param layout organisation des ressources
     * @param which variante de FrameData : 0 = image, 1 à 3 = cascades, 4 = colonnes de la houle
     */
    void bindFrame(VkCommandBuffer cmd, VkPipelineBindPoint point, VkPipelineLayout layout, int which);
    /**
     * @brief Crée un jeu de liaisons durable.
     * @param layout organisation
     * @return le jeu
     */
    DescriptorSet takeSet(VkDescriptorSetLayout layout);
    /**
     * @brief Rend un jeu de liaisons quand la carte ne s'en sert plus.
     * @param s jeu, remis à zéro
     */
    void dropSet(DescriptorSet& s);
    /** @brief Liaisons d'une tuile de relief : altitudes et grandeurs dérivées. */
    DescriptorSet heightSet(const vk::Image& height, const vk::Image& derived);
    /** @brief Remplit le groupe 0 de l'image en cours. */
    void writeCommonSet();
    /**
     * @brief Liaisons d'images de calcul, valables le temps d'une image.
     * @param views trois vues au plus, en disposition GENERAL
     * @return le jeu
     */
    VkDescriptorSet storageSet(const QList<VkImageView>& views);
    /**
     * @brief Dessine un triangle plein écran.
     *
     * @param pipeline chaîne à utiliser
     * @param targets images à remplir
     * @param inputs images lues, trois au plus
     */
    void fullscreen(Pipeline pipeline, const QList<vk::Image*>& targets, const QList<vk::Image*>& inputs);
    /**
     * @brief Ouvre le dessin dans des images.
     *
     * @param cmd commandes
     * @param colors vues de couleur
     * @param depth vue de profondeur, ou VK_NULL_HANDLE
     * @param width largeur (pixels)
     * @param height hauteur (pixels)
     * @param clear vrai pour effacer au lieu de laisser le contenu indéfini
     * @param background profondeur du fond
     * @param flip vrai pour placer la première ligne en haut de l'image
     */
    void beginPass(VkCommandBuffer cmd, const QList<VkImageView>& colors, VkImageView depth, int width, int height, bool clear, float background, bool flip);
    /**
     * @brief Dessine une tuile de terrain, dans une carte d'ombre ou dans l'image.
     *
     * @param id tuile
     * @param origin origine des coordonnées de rendu (m, ECEF)
     * @param water couche d'eau, -1 si absente
     * @param waveScale taille des vagues
     * @param shadow vrai pour une carte d'ombre
     */
    void drawTile(const TileId& id, const Vec3d& origin, int water, double waveScale, bool shadow);

    vk::Context* m_vk = nullptr;   ///< Carte graphique
    Upscaler* m_upscaler = nullptr;   ///< Accès à DLSS, facultatif
    Flight m_flights[kInFlight];
    Flight* m_flight = nullptr;   ///< Image en préparation
    /** @brief Dossier des shaders. */
    QString m_shaderDir;
    static constexpr int kCascades = 3, kShadowSize = 2048;   ///< Nombre de cascades, taille d'une carte d'ombre (texels)
    VkPipeline m_pipelines[kPipelines] = {};
    VkDescriptorSetLayout m_commonLayout = VK_NULL_HANDLE, m_drawLayout = VK_NULL_HANDLE;   ///< Groupes 0 et 1
    enum Kind { TileKind, BaseKind, PostKind, ComputeKind, kKinds };   ///< Variantes du groupe 2
    VkDescriptorSetLayout m_setLayouts[kKinds] = {};
    VkPipelineLayout m_layouts[kKinds] = {};
    QList<VkDescriptorPool> m_setPools;   ///< Réserves des jeux durables
    VkSampler m_tileSampler = VK_NULL_HANDLE, m_linear = VK_NULL_HANDLE, m_nearest = VK_NULL_HANDLE, m_compare = VK_NULL_HANDLE, m_repeat = VK_NULL_HANDLE;   ///< Filtres
    VkDeviceSize m_frameStride = 0;   ///< Écart entre deux FrameData
    FrameData m_frameData = {};   ///< Réglages de l'image en cours
    /** @brief Projection et décalage anti-acné (m) d'une cascade d'ombre. */
    struct Cascade { float matrix[16]; float bias; ShadowBox box; };
    Cascade m_cascades[kCascades];   ///< Cascades de l'image en cours
    int m_cascadeCount = 0;   ///< Nombre de cascades valides, 0 sans ombres
    vk::Image m_shadow;   ///< Cartes d'ombre
    VkImageView m_shadowViews[kCascades] = {};   ///< Une vue par carte
    /** @brief Copie d'image en cours. */
    struct Copy { vk::Buffer buffer; VkCommandPool commands = VK_NULL_HANDLE; VkCommandBuffer cmd = VK_NULL_HANDLE; VkFence done = VK_NULL_HANDLE; int w = 0, h = 0, tag = 0; };
    static constexpr int kCopies = 4;   ///< Nombre maximal de copies simultanées
    Copy m_copies[kCopies];   ///< Copies en cours
    int m_copyHead = 0, m_copyCount = 0;   ///< File circulaire
    vk::Buffer m_indices;   ///< Topologie commune à toutes les tuiles
    vk::Image m_color, m_depth, m_motion, m_contact, m_screen;   ///< À la taille de rendu : luminance, profondeur, trajets, ombres de contact, image finie
    vk::Image m_matter, m_normal, m_mirror;   ///< À la même taille : couleur propre des surfaces, orientation, reflets
    vk::Image m_light, m_haze, m_glow[3];   ///< Rebond et brume à demi-taille ; éclat, quatre fois plus petit à chaque étage
    bool m_crowded = false;   ///< Vrai si une image n'a pas trouvé de place
    vk::Image m_history[2], m_final[2], m_neuralOutput;   ///< À la taille de la fenêtre : cumul, étapes intermédiaires et sortie DLSS-NR
    int m_historyIndex = 0;   ///< Cumul le plus récent
    bool m_temporal = false;   ///< Cumul temporel actif
    bool m_lost = false;   ///< Vrai si la carte a refusé des commandes
    int m_accumulated = 0;   ///< Images cumulées depuis le dernier changement
    bool m_historyValid = false, m_neuralHistoryValid = false;   ///< Historiques du cumul temporel et de DLSS-NR
    ViewState m_view, m_previousView;   ///< Points de vue de l'image en cours et de la précédente
    vk::Image m_lut;   ///< Table de transmittance
    static constexpr int kOceanSize = 256, kOceanLevels = 9;   ///< Côté des textures de houle et leurs niveaux
    vk::Image m_oceanField, m_oceanWaves, m_oceanMoments;   ///< Spectre, vagues, rugosité et écume
    VkImageView m_oceanTops[2] = {};   ///< Premier niveau des vagues et de la rugosité, écrit par le calcul
    double m_oceanTime = -1;   ///< Instant de la dernière houle calculée (s)
    bool m_oceanDue = false;   ///< Vrai si la houle est à calculer pour cette image
    bool m_lutReady = false;   ///< Vrai si la table de l'atmosphère est à jour
    Upscale m_lastMode = Upscale::Off;   ///< Mode de l'image précédente
    float m_oceanKey[2] = {-1, 0};   ///< Hauteur et direction de la dernière houle calculée
    /** @brief Réserve de tuiles d'images de même taille, rangées dans une texture en tableau. */
    struct Pool {
        vk::Image tex;   ///< Texture en tableau, vide si la réserve n'existe pas
        int width = 0, height = 0, levels = 0;   ///< Dimensions et niveaux réduits de chaque tuile
        int capacity = 0;   ///< Nombre de places
        QList<int> free;   ///< Places libres
    };
    /** @brief Applique la taille du cache des images ; les images sont rechargées si elle a changé. */
    void applyImageCache();
    /** @brief Mémoire à accorder aux images (octets) : le réglage, sans dépasser 60 % de la carte. */
    qint64 imageCacheLimit() const;
    static constexpr int kPools = ImageBudget::kPools;
    ImageBudget m_budget;   ///< Partage en vigueur
    qint64 m_budgetBytes = 0;   ///< Limite dont vient ce partage, 0 avant la première image
    Pool m_pools[kPools];   ///< Tuiles d'images en cache
    /**
     * @brief Réserve une place pour une image.
     *
     * @param w largeur (pixels)
     * @param h hauteur (pixels)
     * @param[out] slice place obtenue
     * @return l'indice de la réserve, ou -1 si tout est plein
     */
    int takeSlice(int w, int h, int& slice);
    static constexpr int kFacades = 160;   ///< Photos de murs en mémoire, 1,3 Mo chacune
    vk::Image m_facades;   ///< Photos de murs ; créée à la première
    QList<int> m_freeFacades;   ///< Places libres
    QList<FacadeCell> m_wallCells;   ///< Travées peintes ; vides une fois transférées
    QThreadPool m_painters;   ///< Peinture des textures de façades, commencée au démarrage
    vk::Image m_wallColor, m_wallShape;   ///< Textures de façades ; créées avec les premiers bâtiments
    /** @brief Transfère les textures de façades, après avoir attendu la fin de leur peinture. */
    void loadWalls();
    /**
     * @brief Ordre de dessin des couches drapées à un endroit.
     *
     * @param id tuile
     * @return les couches, du dessous au dessus
     */
    QList<int> orderAt(const TileId& id);
    /**
     * @brief Demande les photos du sol utiles à un endroit, de la plus fine à la plus grossière.
     *
     * @param id tuile
     * @param ask fonction de demande
     */
    void requestBest(const TileId& id, const std::function<void(int layer)>& ask);
    /** @brief Image à dessiner sur une tuile. */
    struct Drape { int layer; const Texture* texture; TileId source; };
    /**
     * @brief Images utiles pour une tuile, sans celles qui sont entièrement cachées.
     *
     * @param id tuile
     * @param water indice de la couche d'eau, ou -1
     * @param[out] slot nombre d'images situées sous l'eau, -1 si l'eau est absente ou cachée
     * @param[out] missing couches utiles, chargées ou non
     * @return les images, de la première dessinée à la dernière
     */
    QList<Drape> drapes(const TileId& id, int water, int& slot, QList<int>* missing = nullptr);
    /** @brief Bâtiments à dessiner : une cellule d'une tuile chargée. */
    struct Block {
        TileKey key;   ///< Tuile de bâtiments
        int first = 0, count = 0;   ///< Sommets de la cellule
        TileId cell;   ///< Cellule
        int place = 0;   ///< Son rang dans la tuile
        bool visible = true;   ///< Faux pour une cellule hors champ, dessinée seulement dans les ombres
    };
    /**
     * @brief Choisit la source de bâtiments d'une cellule.
     *
     * @param cell cellule, au niveau kBuildingCell
     * @param ask vrai pour demander les tuiles manquantes
     * @param[out] block bâtiments trouvés
     * @return faux s'il n'y a rien à dessiner
     */
    bool pickBlock(const TileId& cell, bool ask, Block& block);
    /**
     * @brief Dresse la liste des bâtiments de l'image et demande ceux qui manquent.
     *
     * @param tiles tuiles de terrain visibles
     * @param eye position de la caméra (m, ECEF)
     */
    void collectBlocks(const QList<VisibleTile>& tiles, const Vec3d& eye);
    /** @brief Pose les bâtiments sur le relief chargé, quelques-uns par image. */
    void settleBlocks();
    /**
     * @brief Dessine les bâtiments.
     *
     * @param origin origine des coordonnées de rendu (m, ECEF)
     * @param box volume d'ombre, ou nullptr pour la vue
     */
    void drawBlocks(const Vec3d& origin, const ShadowBox* box, bool openOnly = false);
    // --- Lancer de rayons, dans GlobeRays.cpp -----------------------------------------
    /** @brief Objet touché par les rayons, tel que rays.glsl le lit. */
    struct RaySolid { quint32 faces[2]; quint32 kind, unused; float tint[4]; };
    /** @brief Structure d'une cellule de bâtiments ou d'une tuile de relief. */
    struct RaySolidMesh {
        vk::Buffer shape, store;   ///< Triangles et leurs attributs ; structure
        VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
        VkDeviceAddress address = 0, faces = 0;   ///< Adresses de la structure et des attributs
        quint64 epoch = 0, lastUse = 0;   ///< Version du relief ; dernière image où elle a servi
        float exaggeration = 1;
        const void* mesh = nullptr;   ///< Données d'origine, seulement comparées
        TileId source{-1, 0, 0};   ///< Tuile d'altitudes, pour le relief
    };
    /** @brief Structure haute d'une image. */
    struct RayTop { vk::Buffer instances, solids, store; VkAccelerationStructureKHR handle = VK_NULL_HANDLE; };
    /**
     * @brief Prépare la géométrie proche de la caméra pour les rayons.
     * @param tiles tuiles de terrain visibles
     */
    void buildRays(const QList<VisibleTile>& tiles);
    bool buildSolid(RaySolidMesh& s, const QList<float>& corners, const QList<quint32>& faces);
    bool raise(const VkAccelerationStructureGeometryKHR& g, quint32 count, VkAccelerationStructureTypeKHR type, VkBuildAccelerationStructureFlagsKHR flags, vk::Buffer& store, VkAccelerationStructureKHR& handle, VkDeviceAddress& address);
    void dropSolid(RaySolidMesh& s);
    void freeRays();
    void keepCorners(Texture& t, const BuildingMesh& m);
    /**
     * @brief Choisit les phares allumés et oriente leur optique.
     * @param sun direction vers le Soleil
     */
    void placeLamps(const Vec3d& sun);
    QHash<TileKey, RaySolidMesh> m_solids;   ///< Structures gardées ; source -1 pour le relief
    RayTop m_rayTops[kInFlight];
    bool m_rayPipelines = false;   ///< Vrai si les variantes GF_RAYS sont prêtes
    bool m_raysOn = false, m_raysComplete = false;   ///< Rayons utilisables dans cette image ; tous les bâtiments proches y sont
    QList<Beacon> m_beacons;   ///< Feux des phares connus
    /** @brief Case de la table des photos, lue par building.frag. */
    struct Photo {
        quint32 tile = 0;   ///< Réserve + 1, puis place à partir du bit 8 ; 0 si la case est vide
        quint32 key = 0;   ///< Niveaux d'écart, opacité, puis marque de la zone
        float offset[2] = {0, 0};   ///< Coin de la case dans l'image
    };
    static constexpr int kPhotoLevel = 19, kPhotoSide = 256;   ///< Niveau et côté de la table, repris dans building.frag
    /**
     * @brief Remplit la table qui associe à chaque endroit sa photo aérienne, puis l'envoie si elle a changé.
     *
     * @param tiles tuiles de terrain visibles
     */
    void updatePhotos(const QList<VisibleTile>& tiles);
    QList<Photo> m_photos, m_sentPhotos;   ///< Table de l'image en cours, et dernière table envoyée
    vk::Buffer m_photoBuffer;   ///< Table sur la carte graphique
    QList<Block> m_blocks;   ///< Bâtiments de l'image en cours
    /**
     * @brief Dresse la liste des zones de végétation proches et demande celles qui manquent.
     *
     * @param tiles tuiles de terrain visibles
     */
    void collectPlants(const QList<VisibleTile>& tiles);
    /**
     * @brief Prépare les arbres de l'image et les envoie à la carte.
     *
     * @param viewportH hauteur de rendu (pixels)
     */
    void gatherTrees(int viewportH);
    /**
     * @brief Pose les arbres sur le relief, puis choisit ceux à dessiner et leur niveau de détail.
     *
     * @param viewportH hauteur de rendu (pixels)
     */
    void chooseTrees(int viewportH);
    /**
     * @brief Sème l'herbe et les cultures proches, puis choisit les carrés à dessiner. Appelée par chooseTrees().
     *
     * @param viewportH hauteur de rendu (pixels)
     */
    void chooseTufts(int viewportH);
    /**
     * @brief Dessine les arbres choisis.
     *
     * @param origin origine des coordonnées de rendu (m, ECEF)
     * @param pass 0 pour la vue, 1 et 2 pour les deux premières cartes d'ombre
     */
    void drawTrees(const Vec3d& origin, int pass);
    /** @brief Zone de végétation : une cellule d'une tuile chargée. */
    struct Plot { TileKey key; int x = 0, y = 0; };   ///< Tuile, puis premier carré de la cellule
    static constexpr int kTreePasses = 3, kTreeShapes = kSpecies * TreeModels::kVariants * TreeModels::kDetails;   ///< Vue et deux ombres ; formes possibles
    QHash<TileId, TileKey> m_covers;   ///< Végétation affichée dans chaque cellule, pour en peindre le sous-bois
    QList<Plot> m_plots;   ///< Végétation de l'image en cours
    QList<QList<TreeInstance>> m_forest;   ///< Arbres à dessiner, par passe puis par forme
    struct Batch { quint32 first, count; };   ///< Arbres d'une forme dans le tampon de l'image
    QList<Batch> m_batches;   ///< Même ordre que m_forest
    TreeModels m_trees;   ///< Formes ; seules les plages d'indices restent en mémoire
    vk::Buffer m_treeVertices, m_treeIndices;   ///< Formes sur la carte graphique
    vk::Image m_leaves;   ///< Dessins des feuillages
    DescriptorSet m_treeSet;   ///< Liaison des feuillages
    double m_treeFull = 0;   ///< Distance jusqu'à laquelle tous les arbres sont dessinés (m)
    double m_treeLoad = 1;   ///< Part des arbres gardée pour tenir la limite, de 0 à 1
    QList<double> m_forestKey;   ///< Vue et réglages pour lesquels les arbres ont été choisis
    int m_shownTrees = 0, m_shownTufts = 0, m_nearestSpecies = -1;   ///< Arbres choisis dans la vue ; essence la plus proche du point visé
    double m_tallestTree = 0;   ///< Taille à l'écran du plus grand arbre (pixels)
    bool m_animated = false;   ///< Vrai si le vent agite des arbres visibles
    quint64 m_reliefEpoch = 1;   ///< Augmente à chaque changement du relief chargé
    int m_lastRelief = -1;   ///< Relief de l'image précédente
    bool m_unsettled = false;   ///< Vrai s'il reste des bâtiments à poser
    vk::Image m_flatHeight, m_flatDerived, m_blank;   ///< Relief plat et image vide, utilisés faute de données
    DescriptorSet m_flatSet;   ///< Liaison du relief plat
    int m_indexCount = 0, m_w = 0, m_h = 0;   ///< Nombre d'indices du maillage, puis taille de rendu
    quint64 m_frame = 0;   ///< Numéro de l'image
    double m_time = 0;   ///< Temps de l'image (s)

    QList<LayerDesc> m_layers;   ///< Couches actives
    QList<int> m_reliefs;   ///< Indices des couches de relief
    QList<int> m_order;   ///< Ordre de dessin des couches d'imagerie
    QHash<TileKey, Texture> m_textures;   ///< Tuiles en cache GPU
    QHash<TileId, Mesh> m_meshes;   ///< Maillages en cache GPU
    QList<TileKey> m_wanted;   ///< Tuiles manquantes, par priorité
    QSet<TileKey> m_wantedSet;   ///< Mêmes tuiles, pour éviter les doublons

    /** @brief Protège @ref m_inbox. */
    QMutex m_inboxLock;
    /** @brief Tuiles reçues, en attente de transfert. */
    QList<TilePayload> m_inbox;
};

} // namespace gf
