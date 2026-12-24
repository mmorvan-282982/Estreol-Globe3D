/**
 * @file
 * @brief Implémentation de la sélection des tuiles.
 */
#include "Quadtree.h"
#include <algorithm>

namespace gf {

/**
 * @brief Sphère englobante d'une tuile.
 *
 * @details Place le centre à mi-hauteur du relief, puis prend comme rayon la plus grande distance entre ce centre
 * et neuf points de la tuile : coins, milieux des bords et centre. La moitié de l'écart d'altitude est ajoutée
 * pour englober les sommets et les creux. Les rangées extrêmes sont prolongées jusqu'aux pôles, que Mercator
 * n'atteint pas.
 *
 * @param id tuile
 * @param h altitudes extrêmes (m)
 * @return la tuile avec son centre et son rayon ; la distance n'est pas renseignée
 */
VisibleTile tileBounds(const TileId& id, const HeightRange& h) {
    VisibleTile t;
    t.id = id;
    const double mid = 0.5 * (h.lo + h.hi);
    const int n = 1 << id.z;
    auto latAt = [&](double fy) {
        // Les rangées extrêmes sont prolongées jusqu'aux pôles.
        if (id.y == 0 && fy == 0) return kPi / 2;
        if (id.y == n - 1 && fy == 1) return -kPi / 2;
        return tileLat(id.y + fy, id.z);
    };
    t.center = toEcef({latAt(0.5), tileLon(id.x + 0.5, id.z), mid});
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i)
            t.radius = qMax(t.radius,
                length(toEcef({latAt(j * 0.5), tileLon(id.x + i * 0.5, id.z), mid}) - t.center));
    t.radius += 0.5 * (h.hi - h.lo);
    return t;
}

namespace {

/** @brief Parcours récursif du quadtree pour une image. */
struct Walker {
    const SelectParams& p;
    QList<VisibleTile> out;
    Vec3d planes[4];
    double camR, horizonAngle, pixelFactor;
    /** @brief Rayon de la sphère qui masque l'horizon (m), avec une marge sous l'ellipsoïde. */
    static constexpr double kOccluder = kWgsB - 12000.0;   ///< Marge sous l'ellipsoïde

    /**
     * @brief Prépare les plans du champ de vision et l'angle de l'horizon.
     *
     * @details Déduit des axes de la caméra les quatre plans latéraux du champ de vision, l'angle au centre de la
     * Terre jusqu'à l'horizon, et le facteur qui convertit une taille angulaire en pixels. Ces valeurs servent à
     * toutes les tuiles.
     *
     * @param sp paramètres de sélection ; doivent survivre à cet objet
     */
    explicit Walker(const SelectParams& sp) : p(sp) {
        const auto& c = p.cam;
        const double ty = c.tanHalfFov, tx = ty * c.aspect;
        planes[0] = normalize(c.forward * tx + c.right);
        planes[1] = normalize(c.forward * tx - c.right);
        planes[2] = normalize(c.forward * ty + c.up);
        planes[3] = normalize(c.forward * ty - c.up);
        camR = length(c.position);
        horizonAngle = qAcos(qMin(1.0, kOccluder / camR));
        pixelFactor = p.viewportH / (2.0 * ty);
    }
    /**
     * @brief Teste une tuile contre le champ de vision et l'horizon.
     *
     * @details Rejette la tuile si sa sphère est entièrement derrière l'un des quatre plans. Sinon, compare
     * l'angle au centre de la Terre entre la caméra et la tuile à la somme des deux distances d'horizon, celle de
     * la caméra et celle du sommet de la tuile : au-delà, la courbure du globe la cache.
     *
     * @param t tuile et sa sphère englobante
     * @return faux si elle est à coup sûr invisible
     */
    bool visible(const VisibleTile& t) const {
        const Vec3d rel = t.center - p.cam.position;
        for (const auto& pl : planes)
            if (dot(pl, rel) < -t.radius) return false;
        const double cr = length(t.center);
        const double ang = qAcos(qBound(-1.0, dot(t.center, p.cam.position) / (cr * camR), 1.0));
        const double own = qAsin(qMin(1.0, t.radius / cr));
        const double far = qAcos(qMin(1.0, kOccluder / (cr + t.radius)));
        return ang - own <= horizonAngle + far;
    }
    /**
     * @brief Garde une tuile ou descend vers ses quatre filles.
     *
     * @details Calcule la sphère de la tuile et abandonne la branche si elle est invisible. Estime ensuite la
     * taille à l'écran d'un texel : si elle dépasse le seuil, et que des données plus fines existent, visite les
     * quatre filles ; sinon retient la tuile. Les niveaux 0 et 1 sont toujours subdivisés, car leur sphère englobe
     * tout le globe.
     *
     * @param id tuile
     */
    void visit(const TileId& id) {
        VisibleTile t = tileBounds(id, p.heights ? p.heights(id) : HeightRange{});
        // Aux niveaux 0-1, la sphère englobante n'a pas de sens : on descend.
        if (id.z >= 2 && !visible(t)) return;
        t.distance = qMax(1.0, length(t.center - p.cam.position) - t.radius);
        const double lat = tileLat(id.y + 0.5, id.z);
        const double texelPx = metersPerPixel(id.z, lat, 256) / t.distance * pixelFactor;
        if (id.z < p.minLevel || (id.z < p.maxLevel && texelPx > p.texelError && (!p.maxLevelAt || id.z < p.maxLevelAt(id)))) {
            for (int k = 0; k < 4; ++k) visit({id.z + 1, id.x * 2 + (k & 1), id.y * 2 + (k >> 1)});
            return;
        }
        out.push_back(t);
    }
};

} // namespace

/**
 * @brief Choisit les tuiles à afficher.
 *
 * @details Lance un parcours récursif depuis la tuile 0/0/0, puis trie le résultat par distance. Dessiner d'abord
 * les tuiles proches évite de colorer des pixels qui seraient cachés ensuite.
 *
 * @param p vue, niveaux et altitudes disponibles
 * @return les tuiles visibles, de la plus proche à la plus lointaine
 */
QList<VisibleTile> selectTiles(const SelectParams& p) {
    Walker w(p);
    w.visit({0, 0, 0});
    std::sort(w.out.begin(), w.out.end(),
              [](const VisibleTile& a, const VisibleTile& b) { return a.distance < b.distance; });
    return std::move(w.out);
}

/**
 * @brief Tuiles pouvant projeter une ombre dans une cascade, même hors du champ de vision.
 *
 * @details Parcourt le quadtree comme selectTiles(), mais teste la sphère de chaque tuile contre la boîte orientée
 * selon la lumière. La subdivision s'arrête quand la maille du terrain atteint la finesse utile de la carte
 * d'ombre.
 *
 * @param b volume de la cascade
 * @param p niveaux et altitudes disponibles ; la caméra n'est pas utilisée
 * @return les tuiles à dessiner dans la carte d'ombre
 */
QList<TileId> selectShadowTiles(const ShadowBox& b, const SelectParams& p) {
    QList<TileId> out;
    const std::function<void(const TileId&)> visit = [&](const TileId& id) {
        const VisibleTile t = tileBounds(id, p.heights ? p.heights(id) : HeightRange{});
        const Vec3d c = t.center - b.center;
        const double d = dot(c, b.z);
        if (id.z >= 2 && (qFabs(dot(c, b.x) + b.shiftX) > b.radius + t.radius || qFabs(dot(c, b.y) + b.shiftY) > b.radius + t.radius ||
                          d + t.radius < -b.behind || d - t.radius > b.ahead)) return;
        const double cell = metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), 64);
        if (id.z < p.minLevel || (cell > b.cellSize && id.z < p.maxLevel && (!p.maxLevelAt || id.z < p.maxLevelAt(id)))) {
            for (int k = 0; k < 4; ++k) visit({id.z + 1, id.x * 2 + (k & 1), id.y * 2 + (k >> 1)});
            return;
        }
        out.push_back(id);
    };
    visit({0, 0, 0});
    return out;
}

} // namespace gf
