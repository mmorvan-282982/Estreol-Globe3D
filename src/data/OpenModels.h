/**
 * @file
 * @brief Monuments et ponts ajourés : tours en treillis, arcs que l'on traverse, ponts suspendus, à haubans, en arc ou à arcades.
 *
 * Une carte de bâtiments décrit un volume plein : un contour et une hauteur. Ces ouvrages sont faits de vide. Leur géométrie est donc construite ici, en mètres, d'après leurs cotes, puis
 * posée à leur place à la suite des bâtiments. Les gros éléments sont de vrais volumes ; les barres fines d'un treillis sont découpées dans le shader (lattice.glsl), à l'image comme dans les ombres.
 */
#pragma once
#include "core/Facades.h"
#include <QByteArray>
#include <QList>

namespace gf {

/** @brief Dessins de lattice.glsl, rangés dans BuildingVertex::look[1]. */
enum class Lattice : quint8 { Cross = 1, Diamond, Hangers, Truss, Railing };

/** @brief Sommet d'un modèle, dans son repère : x à droite, y dans l'axe, h au-dessus du sol (m). */
struct ModelVertex {
    double x, y, h;
    double nx, ny, nh;   ///< Orientation, dans le même repère
    float cell[2];   ///< Place dans la texture ou dans le treillis
    quint8 look[4], tint[3];   ///< Comme BuildingVertex
    int post = -1;   ///< Point d'appui dont il suit l'altitude, pour un ouvrage qui épouse le relief
};

/** @brief Ouvrage de la liste intégrée. */
struct ModelSite {
    const char* name;
    double lat, lon;   ///< Centre (degrés)
    double bearing;   ///< Direction de l'axe y (degrés, depuis le nord vers l'est) : celle du pont, ou du passage sous un arc
    double width, length;   ///< Emprise, en travers puis dans l'axe (m)
    double top;   ///< Hauteur totale (m)
    double deck;   ///< Hauteur du tablier d'un pont (m), 0 pour un monument
    double feet[4][2];   ///< Points au sol dont le plus bas donne l'altitude de la base
    void (*build)(QList<ModelVertex>&);   ///< Triangles, trois sommets par trois
    const QList<QList<double>>& (*posts)() = nullptr;   ///< Ouvrage qui épouse le relief : ses points d'appui {x, y} (m) ; chaque sommet suit le sol du point ModelVertex::post. Nul si tout l'ouvrage est posé d'un bloc
};
/** @brief Ouvrages connus. */
const QList<ModelSite>& modelSites();
/**
 * @brief Corrige la place des ouvrages d'après un fichier JSON : {"Golden Gate": {"lat": 37.8197, "lon": -122.4786, "cap": -6.5}}.
 *
 * À appeler avant de charger la première tuile. Un nom inconnu ou une valeur hors bornes est ignoré.
 * @return nombre d'ouvrages corrigés
 */
int placeModels(const QByteArray& json);
/** @brief Distance à laquelle un ouvrage reste dessiné même si sa cellule est trop loin pour ses voisins (m). */
double modelReach(const ModelSite& site);

/** @brief Cotes d'un arc à un passage. */
struct ArchPlan {
    double width, depth, height;   ///< Hors tout (m)
    double opening, crown;   ///< Largeur et hauteur du passage principal (m)
    double sideOpening = 0, sideCrown = 0;   ///< Passage en travers, 0 s'il n'y en a pas (m)
    double flank = 0, flankCrown = 0;   ///< Deux petits passages parallèles au grand, 0 s'il n'y en a pas (m)
    bool reliefs = false;   ///< Groupes sculptés, boucliers et panneaux de l'arc de l'Étoile
    quint8 tint[3] = {214, 202, 178};
};
/** @brief Construit un arc de triomphe : passages voûtés, corniches, attique. */
void buildArch(QList<ModelVertex>& out, const ArchPlan& plan);

} // namespace gf
