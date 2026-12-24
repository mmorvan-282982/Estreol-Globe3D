/**
 * @file
 * @brief Géométrie : vecteurs, ellipsoïde WGS84, tuiles Web Mercator et direction du Soleil.
 *
 * Repère terrestre (ECEF) en mètres, angles en radians sauf mention contraire.
 */
#pragma once
#include <QHashFunctions>
#include <QtGlobal>
#include <QtMath>
#include <cmath>   // sinh, asinh, remainder : sans équivalent dans QtMath

/** @brief Noyau, calcul, données et rendu du globe, sans l'interface. */
namespace gf {

/** @brief Constante π. */
constexpr double kPi = 3.14159265358979323846;
/** @brief Un degré en radians : multiplier pour convertir vers les radians, diviser pour l'inverse. */
constexpr double kDeg = kPi / 180.0;

/** @brief Vecteur 3D en double précision. */
struct Vec3d {
    double x = 0, y = 0, z = 0;   ///< Composantes
    /**
     * @brief Somme de deux vecteurs.
     *
     * @details Additionne les composantes deux à deux, sans modifier les opérandes.
     *
     * @param o second terme
     * @return la somme, composante par composante
     */
    Vec3d operator+(const Vec3d& o) const { return {x + o.x, y + o.y, z + o.z}; }
    /**
     * @brief Différence de deux vecteurs.
     *
     * @details Soustrait les composantes deux à deux, sans modifier les opérandes.
     *
     * @param o vecteur soustrait
     * @return la différence, composante par composante
     */
    Vec3d operator-(const Vec3d& o) const { return {x - o.x, y - o.y, z - o.z}; }
    /**
     * @brief Produit par un scalaire.
     *
     * @details Multiplie chaque composante par le même facteur.
     *
     * @param s facteur
     * @return le vecteur mis à l'échelle
     */
    Vec3d operator*(double s) const { return {x * s, y * s, z * s}; }
    /**
     * @brief Opposé du vecteur.
     *
     * @details Change le signe de chaque composante.
     *
     * @return le vecteur de sens contraire
     */
    Vec3d operator-() const { return {-x, -y, -z}; }
};
/**
 * @brief Produit scalaire.
 *
 * @details Somme des produits des composantes. Vaut le produit des longueurs par le cosinus de l'angle : nul si
 * les vecteurs sont perpendiculaires, négatif s'ils s'opposent.
 *
 * @param a premier vecteur
 * @param b second vecteur
 * @return a · b
 */
inline double dot(const Vec3d& a, const Vec3d& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
/**
 * @brief Produit vectoriel, orienté selon la règle de la main droite.
 *
 * @details Calcule les trois déterminants 2 × 2 des composantes. Le résultat est perpendiculaire aux deux vecteurs
 * et sa longueur vaut l'aire du parallélogramme qu'ils forment.
 *
 * @param a premier vecteur
 * @param b second vecteur
 * @return a × b
 */
inline Vec3d cross(const Vec3d& a, const Vec3d& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
/**
 * @brief Norme euclidienne.
 *
 * @details Racine carrée du produit scalaire du vecteur avec lui-même.
 *
 * @param a vecteur
 * @return sa longueur
 */
inline double length(const Vec3d& a) { return qSqrt(dot(a, a)); }
/**
 * @brief Vecteur unitaire de même direction.
 *
 * @details Divise le vecteur par sa longueur. Le cas du vecteur nul est traité à part pour éviter une division par
 * zéro.
 *
 * @param a vecteur
 * @return le vecteur normé, ou @p a inchangé s'il est nul
 */
inline Vec3d normalize(const Vec3d& a) { const double l = length(a); return l > 0 ? a * (1.0 / l) : a; }

// --- WGS84 ------------------------------------------------------------------
/** @brief Demi-grand axe WGS84 (m). */
constexpr double kWgsA = 6378137.0;
/** @brief Aplatissement WGS84. */
constexpr double kWgsF = 1.0 / 298.257223563;
/** @brief Demi-petit axe WGS84 (m). */
constexpr double kWgsB = kWgsA * (1.0 - kWgsF);
/** @brief Carré de la première excentricité WGS84. */
constexpr double kWgsE2 = kWgsF * (2.0 - kWgsF);

/** @brief Position géodésique : latitude et longitude en radians, hauteur ellipsoïdale en mètres. */
struct Geodetic { double lat = 0, lon = 0, h = 0; };   // radians, radians, mètres

/**
 * @brief Normale sortante à l'ellipsoïde.
 *
 * @details Convertit les deux angles en coordonnées cartésiennes sur la sphère unité. Avec une latitude
 * géodésique, ce vecteur est la perpendiculaire à l'ellipsoïde, et non la direction depuis le centre de la Terre.
 *
 * @param lat latitude géodésique (rad)
 * @param lon longitude (rad)
 * @return le vecteur unitaire vertical, en repère terrestre
 */
inline Vec3d geodeticUp(double lat, double lon) {
    return {qCos(lat) * qCos(lon), qCos(lat) * qSin(lon), qSin(lat)};
}
/**
 * @brief Convertit une position géodésique en coordonnées cartésiennes terrestres.
 *
 * @details Calcule d'abord la grande normale N, distance entre la surface et l'axe des pôles le long de la
 * verticale, puis projette N + h sur les axes. L'axe z utilise N·(1 - e²) à cause de l'aplatissement.
 *
 * @param g position géodésique
 * @return les coordonnées ECEF (m)
 */
inline Vec3d toEcef(const Geodetic& g) {
    const double s = qSin(g.lat), c = qCos(g.lat);
    const double n = kWgsA / qSqrt(1.0 - kWgsE2 * s * s);
    return {(n + g.h) * c * qCos(g.lon), (n + g.h) * c * qSin(g.lon), (n * (1.0 - kWgsE2) + g.h) * s};
}
/**
 * @brief Convertit des coordonnées cartésiennes terrestres en position géodésique.
 *
 * @details La longitude s'obtient directement par un arc tangente. La latitude n'a pas de formule simple : elle
 * part d'une estimation, puis 8 itérations corrigent l'effet de l'aplatissement. La hauteur est calculée ensuite
 * par une formule qui ne divise ni par le sinus ni par le cosinus de la latitude, donc stable partout.
 * Calcul itératif, valable aussi aux pôles.
 *
 * @param p coordonnées ECEF (m)
 * @return la position géodésique
 */
inline Geodetic toGeodetic(const Vec3d& p) {
    const double r = qHypot(p.x, p.y);
    double lat = qAtan2(p.z, r * (1.0 - kWgsE2)), n = kWgsA;
    for (int i = 0; i < 8; ++i) {
        const double s = qSin(lat);
        n = kWgsA / qSqrt(1.0 - kWgsE2 * s * s);
        lat = qAtan2(p.z + n * kWgsE2 * s, r);
    }
    const double s = qSin(lat), c = qCos(lat);
    // Formule stable aussi bien à l'équateur qu'aux pôles.
    const double h = r * c + p.z * s - kWgsA * qSqrt(1.0 - kWgsE2 * s * s);
    return {lat, qAtan2(p.y, p.x), h};
}
/**
 * @brief Première intersection d'un rayon avec l'ellipsoïde WGS84.
 *
 * @details Étire l'axe z pour transformer l'ellipsoïde en sphère, puis résout l'équation du second degré du rayon
 * contre cette sphère. Un discriminant négatif signifie que le rayon passe à côté. La plus petite racine donne le
 * premier impact ; elle est refusée si elle se trouve derrière l'origine, ou si l'origine est à l'intérieur.
 *
 * @param o origine du rayon (m, ECEF)
 * @param d direction du rayon
 * @param[out] t distance à l'impact, en multiples de @p d ; inchangée si le rayon passe à côté
 * @return vrai si le rayon touche l'ellipsoïde devant son origine
 */
inline bool intersectEllipsoid(const Vec3d& o, const Vec3d& d, double& t) {
    const double k = kWgsA / kWgsB;
    const Vec3d p{o.x, o.y, o.z * k}, v{d.x, d.y, d.z * k};
    const double a = dot(v, v), b = dot(p, v), c = dot(p, p) - kWgsA * kWgsA;
    const double q = b * b - a * c;
    if (q < 0) return false;
    t = (-b - qSqrt(q)) / a;
    return t > 0;
}

// --- Tuiles XYZ en Web Mercator (EPSG:3857) -----------------------------------
/** @brief Adresse d'une tuile XYZ en Web Mercator (EPSG:3857) ; y croît vers le sud. */
struct TileId {
    int z = 0, x = 0, y = 0;   ///< Niveau, colonne et ligne
    /**
     * @brief Égalité des adresses.
     *
     * @details Compare les trois coordonnées ; utilisé par QHash et QSet après le hachage.
     *
     * @param o tuile comparée
     * @return vrai si z, x et y sont égaux
     */
    bool operator==(const TileId& o) const { return z == o.z && x == o.x && y == o.y; }
    /**
     * @brief Tuile englobante à un niveau plus grossier.
     *
     * @details Chaque niveau de moins divise la colonne et la ligne par deux : un décalage de bits de la
     * différence de niveaux donne directement l'ancêtre.
     *
     * @param level niveau voulu
     * @return l'ancêtre, ou la tuile elle-même si @p level n'est pas plus grossier
     */
    TileId ancestor(int level) const {
        const int d = z - level;
        return d <= 0 ? *this : TileId{level, x >> d, y >> d};
    }
};
/** @brief Tuile d'une source donnée : clé des caches. */
struct TileKey {
    int source = 0;   ///< Indice de la couche d'origine
    TileId id;   ///< Adresse de la tuile
    /**
     * @brief Égalité des clés.
     *
     * @details Compare la source puis l'adresse de la tuile.
     *
     * @param o clé comparée
     * @return vrai si la source et la tuile sont égales
     */
    bool operator==(const TileKey& o) const { return source == o.source && id == o.id; }
};
/**
 * @brief Hachage d'une tuile, requis par QHash et QSet.
 *
 * @details Combine les trois coordonnées avec qHashMulti(), qui répartit bien des valeurs voisines.
 *
 * @param t tuile
 * @param seed graine fournie par Qt
 * @return la valeur de hachage
 */
inline size_t qHash(const TileId& t, size_t seed = 0) noexcept { return qHashMulti(seed, t.z, t.x, t.y); }
/**
 * @brief Hachage d'une clé de cache, requis par QHash et QSet.
 *
 * @details Combine l'indice de la source et les trois coordonnées avec qHashMulti().
 *
 * @param k clé
 * @param seed graine fournie par Qt
 * @return la valeur de hachage
 */
inline size_t qHash(const TileKey& k, size_t seed = 0) noexcept { return qHashMulti(seed, k.source, k.id.z, k.id.x, k.id.y); }

/**
 * @brief Longitude d'une abscisse de tuile.
 *
 * @details Les 2^z colonnes couvrent 360° de façon régulière à partir de -180° : une règle de trois suffit.
 *
 * @param x abscisse, éventuellement fractionnaire
 * @param z niveau
 * @return la longitude (rad)
 */
inline double tileLon(double x, int z) { return x / double(1ll << z) * 2.0 * kPi - kPi; }
/**
 * @brief Latitude d'une ordonnée de tuile.
 *
 * @details Applique la formule inverse de Mercator, arc tangente du sinus hyperbolique, car les lignes ne sont pas
 * régulièrement espacées en latitude.
 *
 * @param y ordonnée, éventuellement fractionnaire
 * @param z niveau
 * @return la latitude (rad)
 */
inline double tileLat(double y, int z) { return qAtan(std::sinh(kPi * (1.0 - 2.0 * y / double(1ll << z)))); }
/**
 * @brief Abscisse de tuile d'une longitude.
 *
 * @details Règle de trois inverse de tileLon().
 *
 * @param lon longitude (rad)
 * @param z niveau
 * @return l'abscisse fractionnaire ; au niveau 0, une coordonnée normalisée de 0 à 1
 */
inline double lonToTile(double lon, int z) { return (lon + kPi) / (2.0 * kPi) * double(1ll << z); }
/**
 * @brief Ordonnée de tuile d'une latitude.
 *
 * @details Applique la projection de Mercator sphérique, puis ramène le résultat entre 0 et 2^z. La latitude est
 * bornée avant le calcul, car la projection tend vers l'infini aux pôles.
 *
 * @param lat latitude (rad), ramenée à ±85,05°, limite de Web Mercator
 * @param z niveau
 * @return l'ordonnée fractionnaire
 */
inline double latToTile(double lat, int z) {
    const double m = 85.0511287798066 * kDeg;
    lat = qBound(-m, lat, m);
    return (1.0 - std::asinh(qTan(lat)) / kPi) * 0.5 * double(1ll << z);
}
/**
 * @brief Taille au sol d'un pixel de tuile.
 *
 * @details Divise la longueur de l'équateur par le nombre total de pixels du niveau, puis multiplie par le cosinus
 * de la latitude, car Mercator dilate les distances loin de l'équateur.
 *
 * @param z niveau
 * @param lat latitude (rad)
 * @param size nombre de pixels par côté de tuile
 * @return la taille du pixel (m)
 */
inline double metersPerPixel(int z, double lat, int size) {
    return 2.0 * kPi * kWgsA * qCos(lat) / (double(size) * double(1ll << z));
}

// --- Soleil -------------------------------------------------------------------
/**
 * @brief Direction de la Terre vers le Soleil, en repère terrestre.
 *
 * @details Formules astronomiques de faible précision : longitude moyenne et anomalie moyenne du Soleil selon le
 * nombre de jours depuis J2000, correction de l'excentricité de l'orbite, puis conversion en ascension droite et
 * déclinaison avec l'inclinaison de l'écliptique. Le temps sidéral de Greenwich est enfin soustrait pour passer du
 * repère des étoiles au repère terrestre.
 * Précision de l'ordre de 0,01° : suffisant pour l'éclairage, pas pour une éphéméride.
 *
 * @param unixSeconds date UTC, en secondes depuis le 1er janvier 1970
 * @return un vecteur unitaire
 */
inline Vec3d sunDirection(double unixSeconds) {
    const double n = unixSeconds / 86400.0 + 2440587.5 - 2451545.0;
    const double L = (280.460 + 0.9856474 * n) * kDeg;
    const double g = (357.528 + 0.9856003 * n) * kDeg;
    const double lam = L + (1.915 * qSin(g) + 0.020 * qSin(2 * g)) * kDeg;
    const double eps = (23.439 - 4e-7 * n) * kDeg;
    const double ra = qAtan2(qCos(eps) * qSin(lam), qCos(lam));
    const double dec = qAsin(qSin(eps) * qSin(lam));
    const double gmst = std::fmod(280.46061837 + 360.98564736629 * n, 360.0) * kDeg;
    return geodeticUp(dec, ra - gmst);
}

/**
 * @brief Direction d'une lumière définie dans le ciel d'un point.
 *
 * @details Construit au point donné le repère local est, nord et verticale, puis y combine les trois axes selon
 * l'azimut et la hauteur.
 *
 * @param lat latitude du point (rad)
 * @param lon longitude du point (rad)
 * @param azimuth azimut depuis le nord, sens horaire (rad)
 * @param elevation hauteur au-dessus de l'horizon (rad), négative en dessous
 * @return un vecteur unitaire vers la lumière, en repère terrestre
 */
inline Vec3d lightDirection(double lat, double lon, double azimuth, double elevation) {
    const Vec3d u = geodeticUp(lat, lon), e{-qSin(lon), qCos(lon), 0}, n = cross(u, e);
    return (n * qCos(azimuth) + e * qSin(azimuth)) * qCos(elevation) + u * qSin(elevation);
}
/**
 * @brief Réciproque de lightDirection() : position d'une lumière dans le ciel d'un point.
 *
 * @details Projette la direction sur le repère local est, nord et verticale : l'arc sinus de la composante
 * verticale donne la hauteur, l'arc tangente des deux autres donne l'azimut.
 *
 * @param dir direction unitaire vers la lumière
 * @param lat latitude du point (rad)
 * @param lon longitude du point (rad)
 * @param[out] azimuth azimut (rad), de -π à π
 * @param[out] elevation hauteur (rad)
 */
inline void lightAngles(const Vec3d& dir, double lat, double lon, double& azimuth, double& elevation) {
    const Vec3d u = geodeticUp(lat, lon), e{-qSin(lon), qCos(lon), 0}, n = cross(u, e);
    elevation = qAsin(qBound(-1.0, dot(dir, u), 1.0));
    azimuth = qAtan2(dot(dir, e), dot(dir, n));
}

} // namespace gf
