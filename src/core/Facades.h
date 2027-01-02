/**
 * @file
 * @brief Aspect des façades : matériau, étages et teinte d'un bâtiment d'après ses attributs et le lieu.
 *
 * Les attributs de la carte l'emportent (usage, matériau, date). Le reste vient de règles régionales simplifiées, tirées de connaissances générales : le
 * résultat ressemble au bâti du lieu, ce n'est pas un relevé.
 */
#pragma once
#include <QByteArray>
#include <QtGlobal>

namespace gf {

/** @brief Usage d'un bâtiment. */
enum class BuildingUse : quint8 { Unknown, Home, Office, Industry, Farm, Religious, Monument, Sport, Annex, Greenhouse };
/** @brief Matériau principal des murs. */
enum class WallMaterial : quint8 { Unknown, Stone, Concrete, Brick, Block, Wood, Other };
/** @brief Matériau de la toiture. */
enum class RoofMaterial : quint8 { Unknown, Tile, Slate, Zinc, Concrete, Other };
/** @brief Architecture d'un monument ; elle l'emporte sur l'usage et la région. Même ordre que les dernières familles de FacadeStyle. */
enum class Landmark : quint8 { None, Gothic, Arena, Pagoda, Temple, Islamic, Fortress, Iron, Imperial, Palace, Ruin, Pyramid, Khmer, Basilica, Duomo };
/** @brief Forme d'un toit ; Auto laisse l'architecture décider. */
enum class RoofForm : quint8 { Auto, Flat, Hip, Gable, Mansard, Spire, Dome, Onion, Cupola };
/** @brief Ce que la carte dit d'un bâtiment, en plus de sa forme. */
struct BuildingTraits {
    BuildingUse use = BuildingUse::Unknown;
    WallMaterial wall = WallMaterial::Unknown;
    RoofMaterial roof = RoofMaterial::Unknown;
    qint16 year = 0;   ///< Année de construction, 0 si elle est inconnue
    qint16 floors = 0;   ///< Étages, rez-de-chaussée compris, 0 si leur nombre est inconnu
    quint8 color[3] = {0, 0, 0};   ///< Couleur relevée des murs, noire si elle est inconnue
    Landmark landmark = Landmark::None;   ///< Architecture reconnue d'un monument
    RoofForm form = RoofForm::Auto;   ///< Forme du toit, si la carte la donne
    float rise = 0;   ///< Hauteur du toit seul (m), 0 si elle est inconnue
    quint8 roofColor[3] = {0, 0, 0};   ///< Couleur relevée du toit, noire si elle est inconnue
    bool glass = false;   ///< Volume entièrement vitré, comme la pyramide du Louvre
    bool added = false;   ///< Coupole ajoutée par le programme : une vraie, venue de la carte, la remplace
    bool arch = false;   ///< Arc de triomphe : le volume est percé d'un passage
    qint8 model = 0;   ///< Ouvrage ajouré de modelSites(), rang + 1 ; 0 pour un bâtiment ordinaire
    quint8 quay = 0;   ///< Quai ou appontement, une valeur de Quay ; 0 pour un bâtiment
    bool lighthouse = false;   ///< Phare signalé par la carte : tour générique et feu tournant
    bool part = false;   ///< Partie d'un monument : elle ne reçoit que la forme de toit écrite dans la carte
};

/** @brief Familles de façades ; chacune a ses propres textures. */
enum class FacadeStyle : quint8 {
    Render, Shutters, Stone, Brick, HalfTimber, Haussmann, Concrete, Modern, Glass, Metal, Barn, Church, Classical, Clapboard, Brownstone, JapanHouse, JapanFlats, Shop,
    Gothic, Arena, Pagoda, Temple, Islamic, Fortress, Iron, Imperial, Palace, Ruin, Pyramid, Khmer, Basilica, Duomo,   // monuments, à garder en dernier : building.frag les reconnaît à leur rang
    Count
};
constexpr int kFirstLandmark = int(FacadeStyle::Gothic);   ///< Première famille de monument ; comme FIRST_LANDMARK dans building.frag
/** @brief Vrai pour une famille de monument : travées réparties sur tout un pan courbe, couronnement au dernier étage. */
constexpr bool isLandmark(FacadeStyle style) { return int(style) >= kFirstLandmark && style != FacadeStyle::Count; }
/** @brief Dimensions courantes d'une famille. */
struct FacadeModel {
    const char* name;
    float bay, storey;   ///< Largeur d'une travée et hauteur d'un étage (m)
    float depth = 0.45f;   ///< Écart entre le point le plus en retrait et le plus saillant du relief (m) ; comme dans building.frag
};
/** @brief Dimensions d'une famille de façades. */
const FacadeModel& facadeModel(FacadeStyle style);

/** @brief Aspect retenu pour un bâtiment. */
struct FacadeLook {
    FacadeStyle style = FacadeStyle::Render;
    int storeys = 1;   ///< Étages dessinés
    bool shops = false;   ///< Vitrines au rez-de-chaussée
    quint8 wall[3] = {200, 190, 170};   ///< Teinte de l'enduit ou de la pierre, sRGB
    quint8 roof[3] = {120, 100, 90};   ///< Teinte du toit, si aucune photo aérienne ne le montre
};
/**
 * @brief Choisit l'aspect d'un bâtiment.
 *
 * @param traits attributs de la carte
 * @param lat latitude (rad)
 * @param lon longitude (rad)
 * @param area emprise au sol (m²)
 * @param height hauteur des murs (m)
 * @param seed graine propre au bâtiment ; la même graine donne toujours le même aspect
 */
FacadeLook chooseFacade(const BuildingTraits& traits, double lat, double lon, double area, double height, quint32 seed);

/** @brief Architecture habituelle des palais, des châteaux et des temples d'un lieu, quand la carte ne la précise pas. */
enum class Heritage : quint8 { Europe, Japan, China, SouthAsia, MiddleEast, Andes, MesoAmerica, Other };
/** @brief Aire culturelle d'un lieu (rad), par grands rectangles. */
Heritage heritageOf(double lat, double lon);

/** @brief Monument de la liste intégrée ; les couleurs valent 0xRRVVBB, 0 si la famille décide. */
struct LandmarkSite {
    double lat, lon, radius;   ///< Position (degrés) et rayon (m)
    Landmark kind;   ///< Architecture
    double area = 0;   ///< Emprise minimale d'un bâtiment (m²) : écarte les immeubles voisins
    quint32 wall = 0, roof = 0;   ///< Teintes
    bool glass = false;   ///< Volume vitré
};
/**
 * @brief Reconnaît un monument célèbre à sa position, sans réseau ni attribut.
 *
 * @param lat latitude du centre du bâtiment (rad)
 * @param lon longitude du centre du bâtiment (rad)
 * @param height hauteur du bâtiment (m) ; les constructions basses alentour sont ignorées, sauf pour des ruines
 * @param area emprise au sol (m²)
 * @return le monument, ou nullptr
 */
const LandmarkSite* knownLandmark(double lat, double lon, double height, double area);

/** @brief Grande coupole d'église, que les cartes de bâtiments aplatissent ou oublient. */
struct DomeSite {
    double lat, lon, radius;   ///< Centre (degrés) et rayon extérieur (m)
    double nave, top;   ///< Hauteur de la nef et de la croix (m)
    Landmark kind;
    quint32 wall, roof;   ///< Teintes 0xRRVVBB, 0 si la famille décide
};
/** @brief Coupoles connues ; @p count reçoit leur nombre. */
const DomeSite* domeSites(int& count);

/** @brief Usage d'après les attributs « usage » et « nature » de la BD TOPO. */
BuildingUse buildingUse(const QByteArray& usage, const QByteArray& nature);
/** @brief Matériau des murs d'après le code des fichiers fonciers : deux chiffres, le principal d'abord. */
WallMaterial wallMaterial(const QByteArray& code);
/** @brief Matériau du toit d'après le code des fichiers fonciers. */
RoofMaterial roofMaterial(const QByteArray& code);

} // namespace gf
