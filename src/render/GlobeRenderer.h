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
#include "Gl.h"
#include <QHash>
#include <QMutex>
#include <QSet>
#include <functional>

namespace gf {

/** @brief Nature d'une couche. */
enum class LayerType { Imagery, Elevation };
/** @brief Mode de fusion d'une couche d'imagerie ; les valeurs sont reprises dans terrain.frag. */
enum class BlendMode { Normal = 0, Multiply = 1, Screen = 2, Night = 3 };

/** @brief Description d'une couche. */
struct LayerDesc {
    /** @brief Nom affiché. */
    QString name;
    LayerType type = LayerType::Imagery;   ///< Relief ou imagerie
    BlendMode blend = BlendMode::Normal;   ///< Mode de fusion
    int minLevel = 0, maxLevel = 8;       ///< MinLevel : la couche n'apparaît qu'à partir de ce niveau
    bool visible = true;   ///< Affichée ou non ; une couche masquée ne télécharge rien
    /** @brief Opacité, de 0 à 1. */
    float opacity = 1.f;
    bool world = true;                    ///< Source mondiale, aux niveaux minLevel..maxLevel
    Coverage area = {};   ///< Zone couverte par la source mondiale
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
};

/** @brief Réglages du rendu, lus à chaque image. */
struct RenderSettings {
    /** @brief Facteur appliqué aux altitudes. */
    float exaggeration = 1.0f;
    float reliefShading = 1.0f;      ///< Accentuation des pentes dans l'éclairage
    float skyOcclusion = 1.0f;       ///< Poids du facteur de vue du ciel
    float hypsometry = 0.0f;         ///< Teinte par altitude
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
    /** @brief Reflets et vagues de l'océan. */
    bool water = true;
    /** @brief Affiche le maillage. */
    bool wireframe = false;
    /** @brief Taille maximale d'un texel à l'écran (pixels) ; plus grand = moins de tuiles. */
    float texelError = 1.4f;
};

/** @brief Compteurs de la dernière image. */
struct RenderStats { int shadowTiles = 0, tiles = 0, wanted = 0, textures = 0, deepestLevel = 0; };

/**
 * @brief Moteur OpenGL 4.6 du globe.
 *
 * Sauf submit(), toutes les méthodes s'appellent depuis le thread du contexte OpenGL.
 */
class GlobeRenderer {
public:
    /**
     * @brief Crée un moteur inactif ; appeler init() ensuite.
     *
     * @details Ne crée aucune ressource, car le contexte OpenGL peut ne pas exister encore.
     */
    GlobeRenderer() = default;
    Q_DISABLE_COPY(GlobeRenderer)

    /** @brief Nombre maximal de couches d'imagerie. */
    static constexpr int kMaxImagery = 12;

    /**
     * @brief Charge OpenGL, les shaders et les ressources communes.
     *
     * @param loader résolution des fonctions OpenGL
     * @param shaderDir dossier des shaders
     * @param[out] error raison de l'échec
     * @return faux si OpenGL 4.6 est absent ou si un shader est invalide
     */
    bool init(GlApi::Loader loader, const QString& shaderDir, QString& error);
    /** @brief Libère les ressources GPU ; contexte OpenGL courant requis. */
    void shutdown();                                    ///< Contexte OpenGL courant requis
    /**
     * @brief Recompile les shaders ; garde les anciens en cas d'erreur.
     *
     * @param[out] error message du compilateur
     * @return faux si un shader est invalide
     */
    bool reloadShaders(QString& error);             ///< Garde les anciens en cas d'erreur
    /**
     * @brief Carte graphique et version d'OpenGL.
     *
     * @return un texte à afficher
     */
    QString deviceInfo() const;

    /**
     * @brief Remplace les couches et vide le cache ; contexte OpenGL courant requis.
     *
     * @param layers couches, de la plus basse à la plus haute
     */
    void setLayers(QList<LayerDesc> layers);      ///< Vide le cache ; contexte courant requis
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
     * @brief Dessine une image et met à jour wanted().
     *
     * @param targetFbo tampon d'image de destination
     * @param width largeur (pixels)
     * @param height hauteur (pixels)
     * @param cam caméra
     * @param sunDir direction unitaire vers la lumière, en repère terrestre
     * @param timeSec temps courant (s), pour les vagues et les nouveaux essais
     */
    void render(unsigned targetFbo, int width, int height, const Camera& cam, const Vec3d& sunDir, double timeSec);

    /**
     * @brief Demande une copie asynchrone de l'image affichée.
     *
     * La copie part vers le CPU sans bloquer le rendu et ressort un peu plus tard par pollCaptures(). Contexte
     * OpenGL courant requis.
     *
     * @param fbo tampon d'image à copier
     * @param width largeur (pixels)
     * @param height hauteur (pixels)
     * @param tag valeur libre, rendue avec l'image
     * @return faux si trop de copies sont déjà en cours
     */
    bool capture(unsigned fbo, int width, int height, int tag);
    /**
     * @brief Remet les copies prêtes, dans l'ordre des demandes.
     *
     * @param sink fonction appelée avec les pixels RGBA (première ligne en bas), la largeur, la hauteur et le @c
     *        tag ; les pixels ne sont valables que pendant l'appel
     * @param wait vrai pour attendre toutes les copies en cours
     */
    void pollCaptures(const std::function<void(const quint8* rgba, int width, int height, int tag)>& sink, bool wait);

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

    /** @brief Réglages, modifiables à tout moment. */
    RenderSettings settings;
    /** @brief Compteurs de la dernière image. */
    RenderStats stats;

private:
    /** @brief Tuile en cache GPU, ou souvenir d'un échec. */
    struct Texture {
        bool ready = false, failed = false, permanent = false;   ///< Chargée ; en échec ; échec définitif
        unsigned color = 0, height = 0, derived = 0;   ///< Textures : couleur, altitudes, grandeurs dérivées
        int width = 0, heightPx = 0;   ///< Dimensions (pixels)
        QList<float> heights;   ///< Altitudes gardées côté CPU, pour groundHeight()
        float lo = 0, hi = 0;   ///< Altitudes extrêmes (m)
        quint64 lastUse = 0;   ///< Dernière image où la tuile a servi
        double retryAt = 0;   ///< Date du prochain essai après un échec (s)
    };
    /** @brief Maillage d'une tuile, relatif à son centre. */
    struct Mesh { unsigned vbo = 0; Vec3d center; quint64 lastUse = 0; };
    /** @brief Programme GLSL et cache de ses variables uniformes. */
    struct Program { unsigned id = 0; QHash<QByteArray, int> locs; };

    /**
     * @brief Compile un shader.
     *
     * @param type étape OpenGL
     * @param file nom du fichier
     * @param[out] error message du compilateur
     * @return l'identifiant du shader, ou 0 en cas d'échec
     */
    unsigned compile(unsigned type, const QString& file, QString& error);
    /**
     * @brief Compile et lie tous les programmes.
     *
     * @param[out] out tableau de @c kPrograms programmes
     * @param[out] error message d'erreur
     * @return faux si un programme est invalide ; rien n'est alors conservé
     */
    bool buildPrograms(Program* out, QString& error);
    /**
     * @brief Couche de relief à utiliser.
     *
     * @details Tient compte de la visibilité : un relief masqué donne un globe lisse.
     *
     * @return l'indice de la couche, ou -1 s'il n'y a pas de relief visible
     */
    int reliefLayer() const { return m_elevation >= 0 && m_layers[m_elevation].active() ? m_elevation : -1; }
    /**
     * @brief Attache les textures de relief d'une tuile, ou un relief plat à défaut.
     *
     * @param p programme actif
     * @param tile tuile à dessiner
     */
    void bindHeights(Program& p, const TileId& tile);
    /**
     * @brief Dessine les cascades d'ombre.
     *
     * @param cam caméra
     * @param sun direction vers la lumière
     * @param sp paramètres de sélection de l'image en cours
     */
    void renderShadows(const Camera& cam, const Vec3d& sun, const SelectParams& sp);
    /**
     * @brief Emplacement d'une variable uniforme, mis en cache.
     *
     * @param p programme
     * @param name nom de la variable
     * @return l'emplacement, ou -1 si elle n'existe pas
     */
    int loc(Program& p, const char* name);
    /**
     * @brief Affecte une variable uniforme entière.
     *
     * @details Cherche l'emplacement avec loc(), puis écrit directement dans le programme, sans avoir à l'activer.
     *
     * @param p programme
     * @param n nom de la variable
     * @param v valeur
     */
    void set(Program& p, const char* n, int v) { gl.ProgramUniform1i(p.id, loc(p, n), v); }
    /**
     * @brief Affecte une variable uniforme flottante.
     *
     * @details Même principe que la version entière.
     *
     * @param p programme
     * @param n nom de la variable
     * @param v valeur
     */
    void set(Program& p, const char* n, float v) { gl.ProgramUniform1f(p.id, loc(p, n), v); }
    /**
     * @brief Affecte une variable uniforme vectorielle.
     *
     * @details Même principe ; la conversion en simple précision est sans danger, car les positions passées sont
     * relatives à la caméra ou aux cascades.
     *
     * @param p programme
     * @param n nom de la variable
     * @param v valeur, convertie en simple précision
     */
    void set(Program& p, const char* n, const Vec3d& v) {
        gl.ProgramUniform3f(p.id, loc(p, n), float(v.x), float(v.y), float(v.z));
    }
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
    /**
     * @brief Ajoute une tuile à la liste des manquantes, sauf si elle est présente ou en échec récent.
     *
     * @param source indice de la couche
     * @param id tuile
     */
    void request(int source, const TileId& id);
    /** @brief Libère les tuiles et maillages les moins récemment utilisés. */
    void evict();

    /** @brief Fonctions OpenGL. */
    GlApi gl;
    /** @brief Dossier des shaders. */
    QString m_shaderDir;
    /** @brief Nombre de programmes, nombre de cascades et taille d'une carte d'ombre (texels). */
    static constexpr int kPrograms = 4, kCascades = 3, kShadowSize = 2048;
    /** @brief Programmes GLSL. */
    Program m_programs[kPrograms];
    /** @brief Accès nommés aux programmes. */
    Program &m_terrain = m_programs[0], &m_composite = m_programs[1], &m_lutProg = m_programs[2], &m_shadowProg = m_programs[3];
    /** @brief Projection et décalage anti-acné (m) d'une cascade d'ombre. */
    struct Cascade { float matrix[16]; float bias; };
    Cascade m_cascades[kCascades];   ///< Cascades de l'image en cours
    int m_cascadeCount = 0;   ///< Nombre de cascades valides, 0 sans ombres
    unsigned m_shadowTex = 0, m_shadowFbo[kCascades] = {};   ///< Cartes d'ombre et leurs tampons
    /** @brief Copie d'image en cours, avec la barrière qui signale sa fin. */
    struct Copy { unsigned pbo = 0; void* fence = nullptr; int w = 0, h = 0, tag = 0; ptrdiff_t size = 0; };
    static constexpr int kCopies = 4;   ///< Nombre maximal de copies simultanées
    Copy m_copies[kCopies];   ///< Copies en cours
    int m_copyHead = 0, m_copyCount = 0;   ///< File circulaire
    /** @brief Sommets, tampons intermédiaires et table de transmittance. */
    unsigned m_vao = 0, m_emptyVao = 0, m_ibo = 0, m_fbo = 0, m_colorTex = 0, m_depthTex = 0, m_lut = 0;
    unsigned m_flatHeight = 0, m_flatDerived = 0;   ///< Relief plat, utilisé faute de données
    int m_indexCount = 0, m_w = 0, m_h = 0;   ///< Nombre d'indices du maillage, puis taille des tampons
    quint64 m_frame = 0;   ///< Numéro de l'image
    double m_time = 0;   ///< Temps de l'image (s)

    QList<LayerDesc> m_layers;   ///< Couches actives
    /** @brief Indice de la couche de relief, ou -1. */
    int m_elevation = -1;
    QList<int> m_order;   ///< Ordre de dessin des couches d'imagerie
    QList<QByteArray> m_layerNames;   ///< Noms des variables uniformes, trois par couche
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
