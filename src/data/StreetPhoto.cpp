/**
 * @file
 * @brief Implémentation de l'estimation des bâtiments d'après des photos de rue.
 *
 * Une photo ordinaire (StreetPhoto::rough) suit un autre chemin : placePhoto() retrouve son orientation, puis seules ses façades servent.
 *
 * Étapes, pour chaque photo de rue : 1. contour du ciel  2. correction de l'orientation et de la position, en faisant coïncider les coins des
 * bâtiments de la carte avec les marches de ce contour  3. pour chaque mur vu, hauteur du toit en 64 points. Les mesures de toutes les photos sont ensuite
 * fusionnées avec la hauteur de la carte, puis la meilleure photo de chaque mur est redressée.
 */
#include "StreetPhoto.h"
#include <QHash>
#include <algorithm>
#include <cstring>
#include <utility>

namespace gf {
namespace {

constexpr double kFarReach = 250.0;   ///< Distance maximale d'un mur pour une photo ordinaire (m) : un monument se photographie de loin
constexpr double kPeople = 2.4;   ///< Hauteur du bas de mur ôté d'une photo ordinaire (m) : passants et voitures n'y sont pas floutés
constexpr double kReach = 45.0;   ///< Distance maximale d'un mur utile (m) : au-delà, l'erreur d'angle domine
constexpr double kNearest = 3.0;   ///< Distance minimale (m) : plus près, l'erreur de position domine
constexpr double kHide = 70.0;   ///< Distance des bâtiments pris en compte pour les masquages (m)
constexpr int kSamples = 64;   ///< Points mesurés le long d'un mur
constexpr double kAngleError = 0.7 * kDeg;   ///< Erreur d'angle d'un bord de toit, orientation comprise

/** @brief Mur extérieur, en mètres dans le repère local. */
struct Wall {
    int building, index;   ///< Bâtiment et numéro du mur
    double ax, ay, bx, by;   ///< Extrémités, dans l'ordre du contour
    double nx, ny;   ///< Normale sortante
    double top;   ///< Hauteur selon la carte (m)
    /** @brief Longueur (m). */
    double length() const { return qHypot(bx - ax, by - ay); }
};

/** @brief Mesure d'un mur par une photo. */
struct Measure { int wall; int photo; double height, sigma, ridge; double seen; };

/** @brief Ramène un angle entre -π et π. */
double wrap(double a) { return std::remainder(a, 2 * kPi); }

/** @brief Valeur médiane ; la liste est réordonnée. */
double median(QList<double>& v) {
    if (v.isEmpty()) return 0;
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    return v[v.size() / 2];
}

/**
 * @brief Murs extérieurs de la tuile.
 *
 * @details Les contours sont en unités de la tuile, l'axe y vers le sud. La matière est à droite du sens de parcours, donc la normale
 * sortante d'un côté (dx, dy) est (dy, dx) une fois l'axe vertical retourné.
 */
QList<Wall> outerWalls(const BuildingMesh& mesh) {
    QList<Wall> out;
    for (int b = 0; b < int(mesh.outlines.size()); ++b) {
        const BuildingOutline& o = mesh.outlines[b];
        if (o.rings.isEmpty() || o.bottom > 0 || o.traits.model) continue;   // un étage en surplomb n'a pas de pied visible
        const QList<RingPoint>& r = o.rings.first();
        double px = 0, py = 0;
        const auto place = [&](const RingPoint& p, double& e, double& n) {
            localPosition(mesh, tileLat(mesh.id.y + p.y / mesh.extent, mesh.id.z), tileLon(mesh.id.x + p.x / mesh.extent, mesh.id.z), e, n);
        };
        place(r.last(), px, py);
        for (int i = 0; i < int(r.size()); ++i) {
            Wall w = {b, i, px, py, 0, 0, 0, 0, o.top};
            place(r[i], w.bx, w.by);
            px = w.bx;
            py = w.by;
            const double l = w.length();
            if (l < 0.5) continue;
            w.nx = -(w.by - w.ay) / l;
            w.ny = (w.bx - w.ax) / l;
            out.append(w);
        }
    }
    return out;
}

/** @brief Distance, le long d'un rayon, du point où il traverse un mur ; -1 s'il passe à côté. */
double crossing(double e, double n, double dx, double dy, const Wall& w) {
    const double wx = w.bx - w.ax, wy = w.by - w.ay, det = wx * dy - wy * dx;
    if (qFabs(det) < 1e-9) return -1;
    const double rx = w.ax - e, ry = w.ay - n;
    const double t = (wx * ry - wy * rx) / det, s = (dx * ry - dy * rx) / det;
    return t > 0 && s >= 0 && s <= 1 ? t : -1;
}

/** @brief Couleur d'une photo en un point, par interpolation entre quatre pixels. */
void sample(const StreetPhoto& p, double x, double y, double out[3]) {
    x -= 0.5;
    y -= 0.5;
    const int x0 = int(std::floor(x)), y0 = qBound(0, int(std::floor(y)), p.height - 1), y1 = qMin(y0 + 1, p.height - 1);
    const double u = x - x0, v = qBound(0.0, y - y0, 1.0);
    const auto column = [&](int c) { return p.panorama ? ((c % p.width) + p.width) % p.width : qBound(0, c, p.width - 1); };
    const int a = column(x0), b = column(x0 + 1);
    const uchar* d = reinterpret_cast<const uchar*>(p.rgb.constData());
    const auto at = [&](int c, int r, int k) { return double(d[(qsizetype(r) * p.width + c) * 3 + k]); };
    for (int k = 0; k < 3; ++k) out[k] = (at(a, y0, k) * (1 - u) + at(b, y0, k) * u) * (1 - v) + (at(a, y1, k) * (1 - u) + at(b, y1, k) * u) * v;
}

/**
 * @brief Coins de bâtiments prévus par la carte, pour des azimuts régulièrement espacés.
 *
 * @details Un coin est une direction où le bâtiment le plus proche change. Les hauteurs n'interviennent pas : ce sont elles qu'on cherche.
 *
 * @param e position essayée vers l'est (m)
 * @param n position essayée vers le nord (m)
 * @param walls murs proches
 * @param steps nombre d'azimuts sur le tour complet
 * @return 1 près d'un coin, 0 ailleurs, avec un étalement de part et d'autre
 */
QList<double> expectedCorners(double e, double n, const QList<Wall>& walls, int steps) {
    QList<int> front(steps, -1);
    for (int i = 0; i < steps; ++i) {
        const double a = 2 * kPi * (i + 0.5) / steps, dx = qSin(a), dy = qCos(a);
        double nearest = 1e9;
        for (const Wall& w : walls) {
            const double t = crossing(e, n, dx, dy, w);
            if (t > 0 && t < nearest) { nearest = t; front[i] = w.building; }
        }
    }
    QList<double> out(steps, 0.0);
    for (int i = 0; i < steps; ++i)
        if (front[i] != front[(i + 1) % steps])
            for (int k = -1; k <= 2; ++k) out[(i + k + steps) % steps] += k == 0 || k == 1 ? 1.0 : 0.5;
    return out;
}

/**
 * @brief Corrige l'azimut et la position d'une photo.
 *
 * @details Les boussoles des téléphones se trompent souvent de plusieurs degrés, et les GPS de quelques mètres ; de près, les deux erreurs se
 * ressemblent. Les marches du contour du ciel, là où un toit s'arrête, sont donc comparées aux coins que la carte prévoit, pour des positions
 * tout autour de celle annoncée et pour des décalages de -12 à +12°. Le meilleur accord n'est retenu que s'il se détache d'un autre
 * décalage : une rue régulière pourrait sinon tromper le calcul.
 *
 * @return rapport entre le meilleur accord et le suivant, supérieur à 1 ; 0 si l'orientation reste douteuse
 */
double alignPhoto(StreetPhoto& photo, const QList<int>& sky, const QList<Wall>& walls) {
    constexpr int kSteps = 720;   // demi-degré
    constexpr int kSearch = 24, kGrid = 3;
    QList<double> seen(kSteps, -1.0), real(kSteps, 0.0);
    int visible = 0;
    for (int i = 0; i < kSteps; ++i) {
        const double a = 2 * kPi * (i + 0.5) / kSteps;
        double x = 0, y = 0, heading = 0;
        if (!photo.project(photo.east + 100 * qSin(a), photo.north + 100 * qCos(a), photo.cameraHeight + 20, x, y) || x < 0 || x >= photo.width) continue;
        const int c = int(x);
        if (sky[c] < 0) continue;
        photo.look(c + 0.5, sky[c], heading, seen[i]);
        ++visible;
    }
    if (visible < 40) return 0;
    double power = 0;
    for (int i = 0; i < kSteps; ++i) {   // une marche de 6° vaut autant qu'une plus haute
        const double a = seen[(i + kSteps - 1) % kSteps], b = seen[(i + 1) % kSteps];
        if (a >= 0 && b >= 0) real[i] = qMin(qFabs(b - a) / (6 * kDeg), 1.0);
        if (real[i] < 0.12) real[i] = 0;   // bruit et pente régulière des toits
        power += real[i] * real[i];
    }
    if (power <= 0) return 0;
    const double reach = qBound(1.0, photo.accuracy, 6.0);
    double best = 0, bestE = 0, bestN = 0;
    int shift = 0;
    QList<double> byShift(2 * kSearch + 1, 0.0);
    for (int gy = -kGrid; gy <= kGrid; ++gy)
        for (int gx = -kGrid; gx <= kGrid; ++gx) {
            const double e = gx * reach / 2, n = gy * reach / 2, away = (e * e + n * n) / (reach * reach);
            if (away > 2.6) continue;
            const QList<double> model = expectedCorners(photo.east + e, photo.north + n, walls, kSteps);
            for (int s = -kSearch; s <= kSearch; ++s) {
                double score = 0, size = 0;
                for (int i = 0; i < kSteps; ++i) {
                    const int k = (i + s + kSteps) % kSteps;
                    if (model[i] <= 0 || seen[k] < 0) continue;
                    score += model[i] * real[k];
                    size += model[i] * model[i];
                }
                if (size < 7) continue;   // moins de trois coins visibles : trop d'accords possibles
                score *= (1 - 0.05 * away - 0.0001 * s * s) / qSqrt(size * power);
                byShift[s + kSearch] = qMax(byShift[s + kSearch], score);
                if (score > best) { best = score; shift = s; bestE = e; bestN = n; }
            }
        }
    double rival = 0;
    for (int s = -kSearch; s <= kSearch; ++s)
        if (qAbs(s - shift) > 6) rival = qMax(rival, byShift[s + kSearch]);
    if (best < 0.45 || best < (photo.panorama ? 1.12 : 1.3) * rival || qAbs(shift) == kSearch) return 0;
    photo.azimuth -= shift * 2 * kPi / kSteps;
    photo.east += bestE;
    photo.north += bestN;
    photo.accuracy = 0.3 + 0.35 * reach;
    return best / qMax(rival, 0.2);
}

/**
 * @brief Retrouve l'azimut et l'inclinaison d'une photo ordinaire.
 *
 * @details La ligne des toits prévue par la carte, avec ses hauteurs, est comparée à celle de la photo pour chaque inclinaison et chaque azimut possibles, autour
 * de quelques positions. L'écart moyen est borné par colonne : un arbre ou une grue n'écarte pas une bonne solution. Elle n'est retenue que si elle est précise,
 * et nettement meilleure que toute solution d'un autre azimut.
 *
 * @return vrai si l'orientation est sûre
 */
bool placePhoto(StreetPhoto& photo, const QList<int>& sky, const QList<Wall>& walls) {
    constexpr int kSteps = 1440, kColumns = 120;   // quart de degré
    constexpr double kStep = 2 * kPi / kSteps, kWorst = 4 * kDeg;
    QList<int> columns;
    for (int i = 0; i < kColumns; ++i) { const int c = int((i + 0.5) / kColumns * photo.width); if (sky[c] > 0) columns.append(c); }
    if (columns.size() < kColumns * 2 / 5) return false;
    const double azimuth = photo.azimuth, e0 = photo.east, n0 = photo.north, reach = qBound(2.0, photo.accuracy, 12.0);
    const int turn = qMax(8, int(photo.headingError / kStep));
    double best = 1e9, bestE = 0, bestN = 0, bestPitch = 0, spread = 0;
    int bestTurn = 0;
    QList<double> byTurn(2 * turn + 1, 1e9);
    QList<double> roof(kSteps);
    for (int k = 0; k < 9; ++k) {
        const double e = e0 + (k % 3 - 1) * reach * 0.6, n = n0 + (k / 3 - 1) * reach * 0.6;
        double low = 1e9, high = 0;
        for (int i = 0; i < kSteps; ++i) {
            const double a = (i + 0.5) * kStep, dx = qSin(a), dy = qCos(a);
            double top = 0;
            for (const Wall& w : walls) {
                const double t = crossing(e, n, dx, dy, w);
                if (t > 1) top = qMax(top, qAtan2(w.top - photo.cameraHeight, t));
            }
            roof[i] = top;
        }
        for (double pitch = -12 * kDeg; pitch <= 40 * kDeg; pitch += 1 * kDeg) {
            QList<double> heading, elevation;
            photo.pitch = pitch;
            photo.azimuth = azimuth;
            for (int c : std::as_const(columns)) {
                double h = 0, v = 0;
                photo.look(c + 0.5, sky[c], h, v);
                heading.append(h);
                elevation.append(v);
            }
            for (int s = -turn; s <= turn; ++s) {
                double sum = 0.0004 * qAbs(s) * kDeg;
                low = 1e9; high = -1e9;
                for (qsizetype i = 0; i < heading.size(); ++i) {
                    const int at = ((int(std::floor((heading[i] + s * kStep) / kStep)) % kSteps) + kSteps) % kSteps;
                    low = qMin(low, roof[at]);
                    high = qMax(high, roof[at]);
                    sum += qMin(qFabs(roof[at] - elevation[i]), kWorst);
                }
                const double score = sum / double(heading.size());
                byTurn[s + turn] = qMin(byTurn[s + turn], score);
                if (score < best) { best = score; bestTurn = s; bestE = e; bestN = n; bestPitch = pitch; spread = high - low; }
            }
        }
    }
    double rival = 1e9;
    for (int s = -turn; s <= turn; ++s)
        if (qAbs(s - bestTurn) > 5 * kDeg / kStep) rival = qMin(rival, byTurn[s + turn]);
    photo.azimuth = azimuth + bestTurn * kStep;
    photo.pitch = bestPitch;
    photo.east = bestE;
    photo.north = bestN;
    return best < 1.0 * kDeg && spread > 4 * kDeg && best * 1.35 < rival && qAbs(bestTurn) < turn;
}

/**
 * @brief Lisse une façade sans effacer ses arêtes.
 *
 * @details Chaque pixel devient la moyenne de ses voisins qui lui ressemblent : le bruit et les carrés du JPEG disparaissent, le bord des fenêtres reste net.
 */
void smoothFacade(QList<double>& light, const QByteArray& seen) {
    constexpr int n = kFacadeSide;
    const QList<double> in = light;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const qsizetype i = qsizetype(y) * n + x;
            if (!seen[i * 4 + 3]) continue;
            double sum[3] = {}, total = 0;
            const double key = in[i * 3] + in[i * 3 + 1] + in[i * 3 + 2], range = 0.05 + 0.10 * key;
            for (int v = qMax(0, y - 2); v <= qMin(n - 1, y + 2); ++v)
                for (int u = qMax(0, x - 2); u <= qMin(n - 1, x + 2); ++u) {
                    const qsizetype j = qsizetype(v) * n + u;
                    if (!seen[j * 4 + 3]) continue;
                    double away = 0;
                    for (int k = 0; k < 3; ++k) away += qFabs(in[j * 3 + k] - in[i * 3 + k]);
                    const double w = qExp(-((u - x) * (u - x) + (v - y) * (v - y)) / 4.0 - away * away / (range * range));
                    for (int k = 0; k < 3; ++k) sum[k] += in[j * 3 + k] * w;
                    total += w;
                }
            for (int k = 0; k < 3; ++k) light[i * 3 + k] = sum[k] / total;
        }
}

} // namespace

/**
 * @details Pour une image à 360°, la colonne donne l'azimut et la ligne l'élévation. Sinon, c'est la projection d'un objectif ordinaire, sans
 * distorsion.
 */
bool StreetPhoto::project(double e, double n, double up, double& x, double& y) const {
    const Vec3d d{e - east, n - north, up - cameraHeight};
    if (panorama) {
        x = width * (0.5 + wrap(qAtan2(d.x, d.y) - azimuth) / (2 * kPi));
        y = height * (0.5 - qAtan2(d.z, qHypot(d.x, d.y)) / kPi);
        return true;
    }
    const Vec3d f{qSin(azimuth) * qCos(pitch), qCos(azimuth) * qCos(pitch), qSin(pitch)}, side{qCos(azimuth), -qSin(azimuth), 0}, top = cross(side, f);
    const Vec3d r = side * qCos(roll) - top * qSin(roll), u = top * qCos(roll) + side * qSin(roll);
    const double z = dot(d, f), focal = width * 0.5 / qTan(fieldOfView * 0.5);
    if (z <= 0.1) return false;
    x = width * 0.5 + focal * dot(d, r) / z;
    y = height * 0.5 - focal * dot(d, u) / z;
    return true;
}

void StreetPhoto::look(double x, double y, double& heading, double& elevation) const {
    if (panorama) {
        heading = azimuth + (x / width - 0.5) * 2 * kPi;
        elevation = (0.5 - y / height) * kPi;
        return;
    }
    const Vec3d f{qSin(azimuth) * qCos(pitch), qCos(azimuth) * qCos(pitch), qSin(pitch)}, side{qCos(azimuth), -qSin(azimuth), 0}, top = cross(side, f);
    const Vec3d r = side * qCos(roll) - top * qSin(roll), u = top * qCos(roll) + side * qSin(roll);
    const double focal = width * 0.5 / qTan(fieldOfView * 0.5);
    const Vec3d d = f * focal + r * (x - width * 0.5) + u * (height * 0.5 - y);
    heading = qAtan2(d.x, d.y);
    elevation = qAtan2(d.z, qHypot(d.x, d.y));
}

void localPosition(const BuildingMesh& mesh, double lat, double lon, double& east, double& north) {
    const Vec3d d = toEcef({lat, lon, 0}) - mesh.center, e = normalize(Vec3d{-mesh.up.y, mesh.up.x, 0});
    east = dot(d, e);
    north = dot(d, cross(mesh.up, e));
}

/**
 * @brief Limite entre le ciel et le reste, colonne par colonne.
 *
 * @details Descend depuis le haut tant que la couleur reste celle d'un ciel, bleu ou gris clair, et change doucement. Un câble ou un oiseau,
 * plus fins que quelques pixels, ne l'arrêtent pas.
 */
QList<int> skyline(const StreetPhoto& photo) {
    QList<int> out(photo.width, -1);
    const uchar* d = reinterpret_cast<const uchar*>(photo.rgb.constData());
    const int need = qMax(4, photo.height / 100);   // épaisseur minimale d'un obstacle (pixels)
    const auto isSky = [&](const uchar* c, const double mean[3], bool known) {
        const int r = c[0], g = c[1], b = c[2], light = (r + g + b) / 3;
        if (light < 85 || b + 14 < r || b + 14 < g) return false;
        return !known || qFabs(r - mean[0]) + qFabs(g - mean[1]) + qFabs(b - mean[2]) < 66;
    };
    for (int x = 0; x < photo.width; ++x) {
        double mean[3] = {0, 0, 0};
        bool known = false;
        int solid = 0;
        for (int y = 0; y < photo.height; ++y) {
            const uchar* c = d + (qsizetype(y) * photo.width + x) * 3;
            if (isSky(c, mean, known)) {
                for (int k = 0; k < 3; ++k) mean[k] = known ? mean[k] * 0.9 + c[k] * 0.1 : double(c[k]);
                known = true;
                solid = 0;
                continue;
            }
            if (!known) break;   // pas de ciel en haut : mur, arbre ou tunnel
            if (++solid == need) { out[x] = y - need + 1; break; }
        }
    }
    return out;
}

/**
 * @brief Analyse les photos d'une tuile.
 *
 * @details
 * - Hauteur en un point du mur : h = appareil + distance × tan(élévation du bord du toit). Le point est ignoré si un autre bâtiment s'interpose,
 *   ou si la carte prévoit derrière lui un bâtiment plus haut : le bord vu serait alors le sien.
 * - Incertitude d'une photo : erreur de position × tan(élévation), erreur d'angle × distance, dispersion le long du mur, et 0,5 m pour la hauteur
 *   de l'appareil.
 * - Fusion : moyenne pondérée par l'inverse des variances, hauteur de la carte comprise. Une mesure trop éloignée de la carte ou des autres
 *   photos, à plus de trois écarts types, est écartée.
 * - Toit : à deux pans si, sur un mur étroit d'un bâtiment à quatre coins, le profil est mieux décrit par un triangle que par une ligne.
 */
StreetResult analyseStreet(const BuildingMesh& mesh, QList<StreetPhoto> photos, int maxFacades) {
    StreetResult result;
    const QList<Wall> walls = outerWalls(mesh);
    QList<Measure> measures, views;   // murs mesurés ; murs seulement vus par une photo ordinaire
    QList<QList<int>> skies;
    QList<double> trusted;   // netteté de l'accord avec la carte, 0 si l'orientation est douteuse

    for (int k = 0; k < int(photos.size()); ++k) {
        StreetPhoto& photo = photos[k];
        skies.append(QList<int>());
        trusted.append(0);
        if (photo.width < 64 || photo.height < 64 || photo.rgb.size() < qsizetype(photo.width) * photo.height * 3) continue;
        QList<Wall> close;
        QList<int> number;
        for (int i = 0; i < int(walls.size()); ++i) {
            const Wall& w = walls[i];
            const double reach = (photo.rough ? kFarReach + 60 : kHide) + w.length();
            if (qAbs(w.ax - photo.east) < reach && qAbs(w.ay - photo.north) < reach) { close.append(w); number.append(i); }
        }
        if (close.isEmpty()) continue;
        const QList<int> sky = skyline(photo);
        skies[k] = sky;
        if (photo.rough) {
            if (!placePhoto(photo, sky, close)) continue;
            trusted[k] = 1.6;
            for (int i = 0; i < int(close.size()); ++i) {
                const Wall& w = close[i];
                const double toE = photo.east - (w.ax + w.bx) / 2, toN = photo.north - (w.ay + w.by) / 2, d = qHypot(toE, toN);
                if (d > kFarReach || d < kNearest || (toE * w.nx + toN * w.ny) / d < 0.3 || w.length() < 2.5) continue;
                int clear = 0;
                for (int s = 0; s < kSamples; ++s) {
                    const double u = (s + 0.5) / kSamples, de = w.ax + (w.bx - w.ax) * u - photo.east, dn = w.ay + (w.by - w.ay) * u - photo.north, far_ = qHypot(de, dn);
                    bool blocked = false;
                    for (int j = 0; j < int(close.size()) && !blocked; ++j) {
                        const double t = j == i ? -1 : crossing(photo.east, photo.north, de / far_, dn / far_, close[j]);
                        blocked = t > 0 && t < far_ - 0.3;
                    }
                    clear += !blocked;
                }
                if (clear > kSamples * 0.85) views.append({number[i], k, w.top, 9, 0, double(clear) / kSamples});
            }
            continue;
        }
        trusted[k] = alignPhoto(photo, sky, close);

        for (int i = 0; i < int(close.size()); ++i) {
            const Wall& w = close[i];
            const double toE = photo.east - (w.ax + w.bx) / 2, toN = photo.north - (w.ay + w.by) / 2, d = qHypot(toE, toN);
            const double facing = (toE * w.nx + toN * w.ny) / qMax(d, 0.1);
            if (d > kReach || d < kNearest || facing < 0.25 || w.length() < 2.5) continue;
            QList<double> at, heights;
            double slope = 0;
            int clear = 0;
            for (int s = 0; s < kSamples; ++s) {
                const double u = 0.03 + 0.94 * (s + 0.5) / kSamples, e = w.ax + (w.bx - w.ax) * u, n = w.ay + (w.by - w.ay) * u;
                const double de = e - photo.east, dn = n - photo.north, far_ = qHypot(de, dn), roof = qAtan2(w.top - photo.cameraHeight, far_);
                bool blocked = false;
                for (int j = 0; j < int(close.size()) && !blocked; ++j) {
                    if (j == i) continue;
                    const double t = crossing(photo.east, photo.north, de / far_, dn / far_, close[j]);
                    if (t < 0) continue;
                    if (t < far_ - 0.3) blocked = true;
                    else if (close[j].building != w.building && qAtan2(close[j].top - photo.cameraHeight, t) > roof - 1.5 * kDeg) blocked = true;
                }
                if (blocked) continue;
                double x = 0, y = 0;
                if (!photo.project(e, n, w.top, x, y) || x < 0 || x >= photo.width) continue;
                ++clear;
                const int column = int(x);
                if (sky[column] <= 0) continue;
                double heading = 0, elevation = 0;
                photo.look(x, sky[column], heading, elevation);
                const double h = photo.cameraHeight + far_ * qTan(elevation);
                if (elevation < 1 * kDeg || elevation > 80 * kDeg || h < 2 || h > 200) continue;
                at.append(u);
                heights.append(h);
                slope += qTan(elevation);
            }
            if (clear < kSamples / 3 || heights.size() < clear / 2) continue;
            Measure m = {number[i], k, 0, 0, 0, double(clear) / kSamples};
            QList<double> sorted = heights;
            m.height = median(sorted);
            QList<double> away;
            for (double h : std::as_const(heights)) away.append(qFabs(h - m.height));
            double scatter = 1.4826 * median(away);
            slope /= double(heights.size());

            // Toit à deux pans : h = bas + faîte × (1 - |2u - 1|) + pente × (u - ½). La pente absorbe un reste d'erreur d'orientation.
            const QList<int> corners = ringCorners(mesh.outlines[w.building].rings.first());
            const double length = w.length();
            if (corners.size() == 4 && mesh.outlines[w.building].rings.size() == 1 && length > 4 && length < 20 && heights.size() > kSamples * 0.6) {
                const double c = double(heights.size());
                double mf = 0, mt = 0, mh = 0;
                for (qsizetype j = 0; j < heights.size(); ++j) { mf += (1 - qFabs(2 * at[j] - 1)) / c; mt += (at[j] - 0.5) / c; mh += heights[j] / c; }
                double ff = 0, ft = 0, tt = 0, fh = 0, th = 0, hh = 0;
                for (qsizetype j = 0; j < heights.size(); ++j) {
                    const double x = 1 - qFabs(2 * at[j] - 1) - mf, t = at[j] - 0.5 - mt, h = heights[j] - mh;
                    ff += x * x; ft += x * t; tt += t * t; fh += x * h; th += t * h; hh += h * h;
                }
                const double det = ff * tt - ft * ft;
                const double ridge = det > 1e-9 ? (fh * tt - th * ft) / det : 0, tilt = det > 1e-9 ? (th * ff - fh * ft) / det : 0;
                const double line = qMax(1e-9, hh - th * th / qMax(tt, 1e-9)), left = qMax(0.0, hh - ridge * fh - tilt * th);   // restes sans puis avec le pignon
                if (ridge > 0.8 && ridge < 0.9 * length && qFabs(tilt) < 0.35 * m.height && 1 - left / line > 0.75) {
                    m.ridge = ridge;
                    m.height = mh - ridge * mf - tilt * mt;
                    scatter = qSqrt(left / c);
                }
            }
            const double position = qBound(0.5, photo.accuracy, 15.0) * slope, angle = d * kAngleError * (1 + slope * slope);
            m.sigma = qSqrt(position * position + angle * angle + scatter * scatter / 4 + 0.25);
            if (trusted[k] <= 0) m.sigma *= 1.6;
            if (scatter < 0.25 * m.height + 1) measures.append(m);
        }
    }

    // Fusion par bâtiment.
    QHash<int, int> fixOf;
    const auto fixFor = [&](int building) -> BuildingFix& {
        if (!fixOf.contains(building)) {
            fixOf.insert(building, int(result.fixes.size()));
            BuildingFix f;
            f.building = building;
            f.top = mesh.outlines[building].top;
            result.fixes.append(f);
        }
        return result.fixes[fixOf.value(building)];
    };
    QHash<int, QList<int>> byBuilding;
    for (int i = 0; i < int(measures.size()); ++i) byBuilding[walls[measures[i].wall].building].append(i);
    for (int b = 0; b < int(mesh.outlines.size()); ++b) {
        if (!byBuilding.contains(b)) continue;
        const BuildingOutline& o = mesh.outlines[b];
        const double prior = o.uncertainty;
        double weight = 1 / (prior * prior), sum = o.top * weight;
        QHash<int, bool> seen;   // plusieurs murs vus par une même photo partagent la même erreur de position
        QList<int> kept;
        QList<int> order = byBuilding.value(b);
        std::sort(order.begin(), order.end(), [&](int x, int y) { return measures[x].sigma < measures[y].sigma; });
        // Pignon : celui que voient le plus de photos sûres. Une photo du même mur qui ne l'a pas reconnu a mesuré le milieu de sa pente.
        QHash<int, QList<double>> ridges;
        int gable = -1;
        for (int i : std::as_const(order)) {
            const Measure& m = measures[i];
            if (m.ridge <= 0 || trusted[m.photo] <= 0) continue;
            ridges[m.wall].append(m.ridge);
            if (gable < 0 || ridges.value(m.wall).size() > ridges.value(gable).size()) gable = m.wall;
        }
        const double ridge = gable >= 0 ? median(ridges[gable]) : 0;
        QList<double> heights;
        for (int i : std::as_const(order)) {
            Measure& m = measures[i];
            if (m.wall == gable && m.ridge <= 0) { m.height -= ridge / 2; m.sigma += ridge / 4; }
            heights.append(m.height);
        }
        const double middle = median(heights);
        for (int i : std::as_const(order)) {
            const Measure& m = measures[i];
            if (qFabs(m.height - o.top) > 3 * qSqrt(prior * prior + m.sigma * m.sigma)) continue;
            if (heights.size() >= 3 && qFabs(m.height - middle) > 3 * m.sigma) continue;
            kept.append(i);
            if (seen.contains(m.photo)) continue;
            seen.insert(m.photo, true);
            weight += 1 / (m.sigma * m.sigma);
            sum += m.height / (m.sigma * m.sigma);
        }
        if (kept.isEmpty()) continue;
        BuildingFix& f = fixFor(b);
        f.top = qMax(sum / weight, 2.0);
        if (gable >= 0) {
            f.gable = walls[gable].index;
            f.ridge = ridge;
        }
        result.estimates.append({b, o.top, f.top, 1 / qSqrt(weight), int(seen.size())});
    }

    // Photo de chaque mur : de face, proche, sans masquage, et bien orientée.
    struct Choice { int wall, photo; double score; };
    QList<Choice> choices;
    QHash<int, int> bestOf;
    measures.append(views);   // la fusion des hauteurs est terminée : ces murs ne comptent plus que pour leur photo
    for (const Measure& m : std::as_const(measures)) {
        const Wall& w = walls[m.wall];
        const StreetPhoto& p = photos[m.photo];
        if (trusted[m.photo] < 1.3 || m.seen < 0.85) continue;
        const double toE = p.east - (w.ax + w.bx) / 2, toN = p.north - (w.ay + w.by) / 2, d = qHypot(toE, toN), facing = (toE * w.nx + toN * w.ny) / d;
        double x0 = 0, x1 = 0, y = 0;
        if (facing < 0.4 || !p.project(w.ax, w.ay, 2, x0, y) || !p.project(w.bx, w.by, 2, x1, y)) continue;
        const double detail = qFabs(x1 - x0) / w.length();   // pixels par mètre
        const double score = facing * qMin(1.0, detail / 20) * m.seen / (1 + d / 25) * qMin(1.0, trusted[m.photo] - 1);
        if (bestOf.contains(m.wall)) { Choice& c = choices[bestOf.value(m.wall)]; if (score > c.score) c = {m.wall, m.photo, score}; }
        else { bestOf.insert(m.wall, int(choices.size())); choices.append({m.wall, m.photo, score}); }
    }
    std::sort(choices.begin(), choices.end(), [&](const Choice& a, const Choice& b) { return a.score * walls[a.wall].length() > b.score * walls[b.wall].length(); });
    for (const Choice& c : std::as_const(choices)) {
        if (result.facades.size() >= maxFacades) break;
        const Wall& w = walls[c.wall];
        const StreetPhoto& p = photos[c.photo];
        BuildingFix& f = fixFor(w.building);
        const double full = f.top + (f.gable == w.index ? f.ridge : 0);
        QByteArray out(qsizetype(kFacadeSide) * kFacadeSide * 4, '\0');
        QList<double> light(qsizetype(kFacadeSide) * kFacadeSide * 3, 0.0);
        double sum = 0;
        int filled = 0;
        double left = 0, right = 0, high = 0, base = 0, unused = 0;
        p.project(w.ax, w.ay, full / 2, left, unused);
        p.project(w.bx, w.by, full / 2, right, unused);
        p.project((w.ax + w.bx) / 2, (w.ay + w.by) / 2, full, unused, high);
        p.project((w.ax + w.bx) / 2, (w.ay + w.by) / 2, 0, unused, base);
        const int over = qBound(2, int(std::ceil(qMax(qFabs(right - left), qFabs(base - high)) / kFacadeSide)), 4);
        for (int row = 0; row < kFacadeSide; ++row)
            for (int col = 0; col < kFacadeSide; ++col) {
                const double u = (col + 0.5) / kFacadeSide, h = full * (1 - (row + 0.5) / kFacadeSide);
                if (p.rough && h < kPeople) continue;
                double x = 0, y = 0, rgb[3];
                if (!p.project(w.ax + (w.bx - w.ax) * u, w.ay + (w.by - w.ay) * u, h, x, y) || x < 0 || x >= p.width || y < 0 || y >= p.height) continue;
                const int edge = skies[c.photo][int(x)];
                if (edge > 0 && y < edge) continue;   // ciel : le mur est plus bas que prévu ici
                const qsizetype at = qsizetype(row) * kFacadeSide + col;
                // Suréchantillonnage : assez de points pour lire tous les pixels de la photo que couvre celui-ci, en moyenne de lumière et non de codes.
                for (int b = 0; b < over; ++b)
                    for (int a = 0; a < over; ++a) {
                        const double su = (col + (a + 0.5) / over) / kFacadeSide, sh = full * (1 - (row + (b + 0.5) / over) / kFacadeSide);
                        double px = x, py = y;
                        p.project(w.ax + (w.bx - w.ax) * su, w.ay + (w.by - w.ay) * su, sh, px, py);
                        sample(p, qBound(0.0, px, p.width - 1.0), qBound(0.0, py, p.height - 1.0), rgb);
                        for (int k = 0; k < 3; ++k) light[at * 3 + k] += qPow(rgb[k] / 255, 2.2) / (over * over);
                    }
                for (int k = 0; k < 3; ++k) sum += light[at * 3 + k];
                out[at * 4 + 3] = char(-1);
                ++filled;
            }
        if (filled < kFacadeSide * kFacadeSide * (p.rough ? 5 : 6) / 10) continue;
        smoothFacade(light, out);
        // Clarté ramenée à celle d'un mur courant : la photo contient déjà la lumière du jour où elle a été prise.
        const double gain = 0.36 / qMax(0.02, sum / filled / 3);
        for (qsizetype i = 0; i < light.size() / 3; ++i)
            for (int k = 0; k < 3; ++k) out[i * 4 + k] = char(qRound(qPow(qMin(0.9, light[i * 3 + k] * gain), 1 / 2.2) * 255));
        f.photos.append({w.index, int(result.facades.size())});
        result.facades.append(out);
        if (!result.used.contains(c.photo)) result.used.append(c.photo);
    }
    return result;
}

} // namespace gf
