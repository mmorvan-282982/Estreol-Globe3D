/**
 * @file
 * @brief Bruit procédural et fabrication des tuiles hors ligne.
 */
#include "Synthetic.h"

namespace gf {
namespace {

/**
 * @brief Valeur pseudo-aléatoire d'un nœud de grille.
 *
 * @details Mélange les coordonnées par des multiplications et des décalages de bits, puis garde 24 bits ramenés à
 * l'intervalle voulu. Le résultat ne dépend que des coordonnées : la planète est identique à chaque lancement.
 *
 * @param x abscisse
 * @param y ordonnée
 * @param z cote
 * @return une valeur de -1 à 1
 */
float hash3(int x, int y, int z) {
    quint32 h = quint32(x) * 374761393u + quint32(y) * 668265263u + quint32(z) * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 0xffffff) / 16777215.0f * 2.f - 1.f;
}
/**
 * @brief Bruit de valeur interpolé.
 *
 * @details Prend la valeur pseudo-aléatoire des huit coins du cube qui contient le point et les interpole sur les
 * trois axes. Les poids suivent un polynôme de degré 5, dont les dérivées s'annulent aux nœuds, ce qui évite les
 * cassures visibles.
 *
 * @param p position
 * @return une valeur de -1 à 1
 */
float noise(const Vec3d& p) {
    const double fx = std::floor(p.x), fy = std::floor(p.y), fz = std::floor(p.z);
    const int ix = int(fx), iy = int(fy), iz = int(fz);
    auto s = [](double t) { return float(t * t * t * (t * (t * 6 - 15) + 10)); };
    const float u = s(p.x - fx), v = s(p.y - fy), w = s(p.z - fz);
    auto L = [](float a, float b, float t) { return a + (b - a) * t; };
    auto X = [&](int j, int k) { return L(hash3(ix, iy + j, iz + k), hash3(ix + 1, iy + j, iz + k), u); };
    return L(L(X(0, 0), X(1, 0), v), L(X(0, 1), X(1, 1), v), w);
}
/**
 * @brief Somme d'octaves de bruit.
 *
 * @details Additionne des bruits de fréquence doublée et d'amplitude divisée par deux à chaque octave. Un décalage
 * entre octaves évite que leurs grilles se superposent.
 *
 * @param p position
 * @param octaves nombre d'octaves
 * @return une valeur de l'ordre de -1 à 1
 */
float fbm(Vec3d p, int octaves) {
    float a = 0.5f, r = 0;
    for (int i = 0; i < octaves; ++i) { r += a * noise(p); p = p * 2.03 + Vec3d{17.1, 3.7, 9.2}; a *= 0.5f; }
    return r;
}
/**
 * @brief Bruit à crêtes, pour les montagnes.
 *
 * @details Renverse la valeur absolue du bruit pour obtenir des arêtes aiguës, puis l'élève au carré. Chaque
 * octave est multipliée par la précédente : les détails se concentrent sur les crêtes et laissent les vallées
 * lisses.
 *
 * @param p position
 * @param octaves nombre d'octaves
 * @return une valeur positive, maximale sur les crêtes
 */
float ridged(Vec3d p, int octaves) {
    float a = 0.5f, r = 0, prev = 1;
    for (int i = 0; i < octaves; ++i) {
        float n = 1.f - qFabs(noise(p)); n *= n;
        r += a * n * prev; prev = n; p = p * 2.07 + Vec3d{5.3, 11.9, 2.4}; a *= 0.5f;
    }
    return r;
}
/**
 * @brief Altitude de la planète procédurale.
 *
 * @details Un bruit de basse fréquence sépare continents et océans. En mer, il donne directement la profondeur. À
 * terre, un second bruit délimite les chaînes de montagnes, où s'ajoute le bruit à crêtes.
 *
 * @param u direction unitaire depuis le centre
 * @param octaves finesse du détail
 * @return l'altitude (m)
 */
float heightAt(const Vec3d& u, int octaves) {
    const float continent = fbm(u * 2.1 + Vec3d{4.2, 1.3, 7.7}, qMin(octaves, 9)) + 0.03f;
    const float land = qBound(0.f, continent * 6.f, 1.f);
    const float belt = qBound(0.f, fbm(u * 3.3 + Vec3d{9, 2, 5}, 4) * 3.f + 0.35f, 1.f);
    const float mountains = ridged(u * 60.0, octaves);
    if (continent < 0) return qMax(-6000.f, continent * 26000.f);
    return continent * 1400.f + land * belt * mountains * mountains * 9500.f + 3.f;
}
/**
 * @brief Convertit une composante en octet.
 *
 * @details Borne la valeur, la multiplie par 255 et arrondit au plus proche.
 *
 * @param v valeur de 0 à 1
 * @return un entier de 0 à 255
 */
quint8 u8(float v) { return quint8(qBound(0.f, v, 1.f) * 255.f + 0.5f); }

} // namespace

/**
 * @brief Fabrique une tuile procédurale de 256 × 256 pixels.
 *
 * @details Pour chaque pixel, calcule la direction depuis le centre de la Terre, puis l'altitude, avec d'autant
 * plus d'octaves que le niveau est fin. Selon le contenu demandé, encode l'altitude, déduit une couleur de
 * l'altitude, de la latitude et d'un bruit d'humidité, ou place des lumières sur les terres basses. Travailler en
 * 3D évite toute couture entre tuiles.
 *
 * @param kind contenu voulu
 * @param id tuile
 * @return les pixels RGBA ; le relief est encodé au format Terrarium
 */
QByteArray syntheticTile(SyntheticKind kind, const TileId& id) {
    constexpr int N = 256;
    QByteArray px(N * N * 4, char(-1));
    uchar* pixels = reinterpret_cast<uchar*>(px.data());
    const int octaves = qMin(16, 5 + id.z);
    for (int y = 0; y < N; ++y) {
        const double lat = tileLat(id.y + (y + 0.5) / N, id.z);
        for (int x = 0; x < N; ++x) {
            const Vec3d u = geodeticUp(lat, tileLon(id.x + (x + 0.5) / N, id.z));
            uchar* o = pixels + (y * N + x) * 4;
            const float h = heightAt(u, octaves);
            if (kind == SyntheticKind::Elevation) {
                const int v = int(std::lround((h + 32768.f) * 256.f));
                o[0] = quint8(v >> 16); o[1] = quint8(v >> 8); o[2] = quint8(v);
                continue;
            }
            if (kind == SyntheticKind::Night) {
                const float c = h > 0 && h < 900 ? qMax(0.f, fbm(u * 60.0, 6) * 3.f - 0.75f) : 0.f;
                o[0] = u8(c); o[1] = u8(c * 0.8f); o[2] = u8(c * 0.5f);
                continue;
            }
            float r, g, b;
            if (h <= 0) { const float d = qBound(0.f, 1.f + h / 5000.f, 1.f);
                r = 0.02f + 0.06f * d; g = 0.07f + 0.22f * d * d; b = 0.20f + 0.26f * d; }
            else {
                const float al = float(qFabs(lat) / (kPi / 2)), wet = fbm(u * 5.0, 6) + 0.5f;
                const float dry = qBound(0.f, 1.4f - wet * 1.6f - qFabs(al - 0.28f) * 2.2f, 1.f);
                r = 0.20f + 0.55f * dry; g = 0.31f + 0.30f * dry; b = 0.13f + 0.28f * dry;
                const float rock = qBound(0.f, (h - 1400.f) / 1600.f, 1.f);
                r += (0.44f - r) * rock; g += (0.39f - g) * rock; b += (0.35f - b) * rock;
                const float snow = qBound(0.f, (h + al * al * 5200.f - 3500.f) / 700.f, 1.f);
                r += (0.93f - r) * snow; g += (0.95f - g) * snow; b += (0.98f - b) * snow;
            }
            o[0] = u8(r); o[1] = u8(g); o[2] = u8(b);
        }
    }
    return px;
}

} // namespace gf
