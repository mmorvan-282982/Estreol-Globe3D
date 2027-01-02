/**
 * @file
 * @brief Bâtiments en volume, tirés de tuiles vectorielles au format Mapbox (MVT).
 */
#pragma once
#include "core/Facades.h"
#include "core/Geo.h"
#include <QByteArray>
#include <QList>
#include <QSharedPointer>

namespace gf {

/** @brief Niveau des cellules d'affichage des bâtiments : environ 800 m de côté en France. */
constexpr int kBuildingCell = 15;

/** @brief Noms des attributs d'une source de bâtiments ; un nom vide est ignoré. */
struct BuildingSchema {
    QByteArray layer = "building";   ///< Couche de la tuile vectorielle
    QByteArray height = "render_height";   ///< Hauteur au-dessus du sol (m)
    QByteArray minHeight;   ///< Hauteur du bas du volume (m), pour les étages en surplomb
    QByteArray floors;   ///< Nombre d'étages, utilisé si la hauteur manque
    QByteArray hidden;   ///< Attribut vrai pour les emprises à ne pas dessiner en volume
    QByteArray usage, nature;   ///< Usage et nature, en toutes lettres
    QByteArray walls, roofs;   ///< Matériaux des murs et du toit, codes des fichiers fonciers
    QByteArray year;   ///< Date de construction, qui commence par l'année
    QByteArray color;   ///< Couleur des murs, « #rrvvbb »
};

/** @brief Sommet d'un bâtiment, 56 octets. */
struct BuildingVertex {
    float pos[3];   ///< Position à l'altitude 0, relative au centre de la tuile (m, ECEF)
    qint8 normal[4];   ///< Normale est, nord, verticale, sur 127
    float height;   ///< Hauteur au-dessus du sol du bâtiment (m)
    float index;   ///< Numéro du bâtiment
    quint16 place[2];   ///< Place dans la tuile, de -0,5 à 1,5 sur 65535, pour la photo aérienne
    float wall[3] = {0, 0, 0};   ///< Photo de façade : place le long du mur, hauteur relative, numéro + 1 (0 sans photo, -1 sur un toit mesuré)
    float cell[2] = {0, 0};   ///< Place dans la façade : travée le long du mur, étage depuis le sol
    quint8 look[4] = {0, 0, 0, 0};   ///< Famille de façade + 1 (0 sur un toit), étages, travées, options FacadeFlag
    quint8 tint[4] = {200, 190, 170, 0};   ///< Teinte du mur ou du toit, sRGB, puis tirage propre au bâtiment
};
/** @brief Options d'un mur. */
enum FacadeFlag : quint8 { BlankFacade = 1, ShopFacade = 2, DoorFacade = 4, RoofFacade = 8, DrumFacade = 16, LatticeFacade = 32, PlainFacade = 64 };   ///< Sans ouverture ; vitrines au rez-de-chaussée ; porte d'entrée ; couverture d'un monument, sur une pente ; tambour de coupole ; treillis découpé par lattice.glsl ; matière peinte sans texture ni photo

/** @brief Points au sol d'un bâtiment, qui donnent l'altitude de sa base. */
struct BuildingFoot {
    static constexpr int kPoints = 4;   ///< Points répartis sur le contour
    double lat[kPoints], lon[kPoints];   ///< Positions (rad)
};

/** @brief Côté d'une photo de façade redressée (pixels). */
constexpr int kFacadeSide = 512;

/** @brief Point d'un contour de bâtiment, dans une unité quelconque. */
struct RingPoint { double x = 0, y = 0; };

/** @brief Face d'un toit mesuré, polygone convexe. */
struct RoofFace {
    QList<RingPoint> points;   ///< Contour, en unités de la tuile
    QList<float> heights;   ///< Hauteur de chaque point (m)
    double normal[3] = {0, 0, 0};   ///< Orientation : est, nord, verticale
    QList<Vec3d> smooth;   ///< Orientation de chaque point, pour une surface courbe ; vide pour une face plane
    bool roof = false;   ///< Faux pour un petit mur entre deux niveaux
};
/** @brief Toit mesuré. */
struct RoofShape {
    struct Span { double t0, t1, h0, h1; int pane; };   ///< Morceau du haut d'un mur : début et fin, de 0 à 1, et leurs hauteurs (m)
    QList<RoofFace> faces;
    QList<QList<Span>> walls;   ///< Haut de chaque mur, dans l'ordre des contours
};

/** @brief Feu tournant d'un phare. */
struct Beacon {
    double lat = 0, lon = 0;   ///< Position (degrés)
    float lamp = 20;   ///< Hauteur de la lampe au-dessus du sol (m)
    float period = 10;   ///< Durée du rythme (s)
    quint8 flashes = 1, panels = 2;   ///< Éclats par groupe, et groupes autour de l'optique
    float color[3] = {1.f, 0.93f, 0.74f};   ///< Couleur du feu, en lumière linéaire
    float reach = 35;   ///< Portée (km)
};

/** @brief Bâtiment tel que le serveur le décrit, gardé pour pouvoir refaire son volume. */
struct BuildingOutline {
    QList<QList<RingPoint>> rings;   ///< Contour extérieur, puis cours intérieures, en unités de la tuile
    double top = 0, bottom = 0;   ///< Hauteurs du haut et du bas (m)
    double uncertainty = 10;   ///< Écart type de la hauteur (m) : 1 si la source la donne, 2 d'après les étages, 10 si elle est inconnue
    QSharedPointer<RoofShape> roof;   ///< Toit mesuré par LiDAR, nul s'il est inconnu
    BuildingTraits traits;   ///< Usage, matériaux et date, pour l'aspect des façades
    Beacon beacon;   ///< Rythme du feu, pour un phare
};

/** @brief Amélioration d'un bâtiment, tirée de photos de rue. */
struct BuildingFix {
    int building = 0;   ///< Numéro du bâtiment
    double top = 0;   ///< Hauteur du haut des murs (m)
    double ridge = 0;   ///< Hauteur du faîte au-dessus des murs (m) ; 0 pour un toit plat
    int gable = -1;   ///< Mur en pignon, -1 pour un toit plat
    struct Photo { int wall; int image; };   ///< Mur, et numéro de sa photo redressée
    QList<Photo> photos;
};

/** @brief Emprise d'un monument nommé dans OSM : elle donne son aspect aux volumes qu'elle contient. */
struct LandmarkZone {
    QList<RingPoint> ring;   ///< Contour, en unités de la tuile ; un seul point si le monument est un simple repère
    BuildingTraits traits;   ///< Usage, architecture, matériaux et couleur
};

/** @brief Bâtiments d'une tuile, prêts à être envoyés au GPU. */
struct BuildingMesh {
    Vec3d center;   ///< Origine des positions (m, ECEF)
    Vec3d up;   ///< Verticale au centre de la tuile
    QList<BuildingVertex> vertices;   ///< Triangles, rangés par cellule
    QList<int> first;   ///< Premier sommet de chaque cellule, plus la fin : cellules + 1 valeurs
    QList<BuildingFoot> feet;   ///< Un élément par bâtiment
    QList<BuildingFoot> anchors;   ///< Points d'appui des ouvrages qui épousent le relief ; un sommet d'indice négatif -1 - k suit le point k
    QList<Beacon> beacons;   ///< Feux des phares signalés par la carte
    TileId id;   ///< Tuile d'origine
    double extent = 4096;   ///< Côté de la tuile, dans les unités des contours
    QList<BuildingOutline> outlines;   ///< Contours et hauteurs, dans le même ordre que @ref feet
    QList<LandmarkZone> zones;   ///< Monuments nommés, remplis par decodeOsmLandmarkParts() seulement
    bool onlyModels = false;   ///< Vrai si la source n'a rien ici : la tuile ne contient que des ouvrages ajoutés par le programme
    QList<QByteArray> facades;   ///< Photos de façades redressées, RGBA, kFacadeSide × kFacadeSide pixels ; vides une fois transférées
};

/**
 * @brief Décode une tuile vectorielle et construit les volumes.
 *
 * @param bytes tuile, éventuellement compressée en gzip ; vide si la zone n'a rien
 * @param id adresse de la tuile, au niveau kBuildingCell ou plus grossier
 * @param schema noms des attributs
 * @param[out] out volumes ; sans sommet si la tuile n'a pas de bâtiment
 * @return faux si la tuile est illisible
 */
bool decodeBuildings(const QByteArray& bytes, const TileId& id, const BuildingSchema& schema, BuildingMesh& out);

/**
 * @brief Construit les volumes de parties de bâtiments OSM détaillées, uniquement si le carreau contient un repère nommé.
 *
 * Les emprises des monuments, chemins et relations, sont rendues dans BuildingMesh::zones même sans partie détaillée.
 * Les contours sans hauteur ni nombre d'étages explicites sont ignorés ; les bâtiments de base restent alors inchangés.
 */
bool decodeOsmLandmarkParts(const QByteArray& bytes, const TileId& id, BuildingMesh& out);

/** @brief Remplace les volumes de base recouverts par des parties OSM détaillées, donne aux autres l'aspect du monument qui les contient, puis reconstruit le maillage. */
void mergeLandmarkBuildings(const BuildingMesh& base, const BuildingMesh& detailed, BuildingMesh& out);

/**
 * @brief Refait les volumes d'une tuile avec des hauteurs, toits et photos améliorés.
 *
 * @param in tuile déjà décodée
 * @param fixes améliorations, une au plus par bâtiment
 * @param facades photos redressées, citées par les améliorations
 * @param[out] out nouvelle tuile, avec les mêmes numéros de bâtiments
 */
void rebuildBuildings(const BuildingMesh& in, const QList<BuildingFix>& fixes, const QList<QByteArray>& facades, BuildingMesh& out);
/**
 * @brief Coins utiles d'un contour : les points alignés sont retirés.
 *
 * @param ring contour
 * @return les indices des coins conservés
 */
QList<int> ringCorners(const QList<RingPoint>& ring);

/**
 * @brief Découpe un polygone en triangles.
 *
 * @param rings contour extérieur puis trous, sans répéter le premier point
 * @return les sommets des triangles, trois par trois
 */
QList<RingPoint> triangulate(const QList<QList<RingPoint>>& rings);

} // namespace gf
