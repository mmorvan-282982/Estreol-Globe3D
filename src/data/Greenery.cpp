/**
 * @file
 * @brief Implémentation de la détection des arbres.
 */
#include "Greenery.h"
#include "core/Geo.h"
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <utility>

namespace gf {
namespace {

/** @brief Ramène une valeur entre -1 et 1. */
float unit(double v) { return float(qBound(-1.0, v, 1.0)); }

/**
 * @brief Seuil qui sépare au mieux deux familles de valeurs (méthode d'Otsu).
 *
 * @details Essaie chaque seuil et garde celui qui éloigne le plus les deux moyennes. Une tuile toute en forêt ou toute bâtie n'a qu'une
 * famille : le seuil trouvé n'y veut rien dire, d'où les bornes et la valeur habituelle.
 *
 * @param values valeurs, de -1 à 1
 * @param usual seuil habituel
 * @param low borne basse
 * @param high borne haute
 * @return le seuil
 */
double split(const QList<float>& values, double usual, double low, double high) {
    constexpr int kBins = 200;
    double count[kBins] = {}, total = 0, sum = 0, square = 0;
    for (float v : values) {
        const double d = qBound(-1.0, double(v), 0.9999);
        ++count[int((d + 1) * kBins / 2)];
        ++total;
        sum += d;
        square += d * d;
    }
    if (total < 100) return usual;
    const double variance = square / total - sum / total * sum / total;
    double best = 0, at = usual, below = 0, belowSum = 0;
    for (int k = 0; k < kBins - 1; ++k) {
        below += count[k];
        belowSum += count[k] * ((k + 0.5) * 2 / kBins - 1);
        if (below < total * 0.03 || total - below < total * 0.03) continue;
        const double gap = belowSum / below - (sum - belowSum) / (total - below), between = below / total * (1 - below / total) * gap * gap;
        if (between > best) { best = between; at = (k + 1.0) * 2 / kBins - 1; }
    }
    return best < 0.55 * variance ? usual : qBound(low, at, high);
}

/** @brief Moyenne d'une photo autour d'un point de la grille : rouge, vert, bleu de 0 à 255. */
void pick(const AerialImage& image, int n, int x, int y, float out[3]) {
    const int x0 = int(qint64(x) * image.width / n), y0 = int(qint64(y) * image.height / n);
    const int x1 = qMax(x0 + 1, int(qint64(x + 1) * image.width / n)), y1 = qMax(y0 + 1, int(qint64(y + 1) * image.height / n));
    int sum[3] = {0, 0, 0};
    for (int v = y0; v < y1; ++v)
        for (int u = x0; u < x1; ++u) {
            const uchar* p = reinterpret_cast<const uchar*>(image.rgba.constData()) + (qsizetype(v) * image.width + u) * 4;
            for (int c = 0; c < 3; ++c) sum[c] += p[c];
        }
    for (int c = 0; c < 3; ++c) out[c] = float(sum[c]) / float((x1 - x0) * (y1 - y0));
}
bool usable(const AerialImage& i) { return i.width >= 64 && i.height >= 64 && i.rgba.size() == qsizetype(i.width) * i.height * 4; }

/**
 * @brief Irrégularité d'une surface autour de chaque point (m).
 *
 * @details Ajuste un plan sur chaque carré de 5 × 5 points et mesure l'écart. Un toit, même en pente, est un assemblage de plans : chacun de ses
 * points tient dans au moins un carré presque plat. On garde donc le plus petit écart parmi les carrés qui contiennent le point. Un
 * feuillage n'a aucun carré plat. Les points sans mesure complète valent -1.
 */
QList<float> roughness(const CanopyGrid& g) {
    const int n = g.size;
    QList<float> plane(qsizetype(n) * n, -1.f), out(qsizetype(n) * n, -1.f);
    const float *h = g.heights.constData(), *known = g.known.constData();
    for (int y = 2; y < n - 2; ++y)
        for (int x = 2; x < n - 2; ++x) {
            double s = 0, su = 0, sv = 0, ss = 0;
            bool whole = true;
            for (int v = -2; v <= 2 && whole; ++v)
                for (int u = -2; u <= 2; ++u) {
                    const qsizetype i = qsizetype(y + v) * n + x + u;
                    whole &= known[i] >= 0.5f;
                    const double z = double(h[i]);
                    s += z; su += u * z; sv += v * z; ss += z * z;
                }
            // Grille symétrique : les trois coefficients du plan se calculent séparément.
            if (whole) plane[qsizetype(y) * n + x] = float(qSqrt(qMax(0.0, ss - s * s / 25 - su * su / 50 - sv * sv / 50) / 25));
        }
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            float best = 1e9f;
            for (int v = qMax(2, y - 2); v <= qMin(n - 3, y + 2); ++v)
                for (int u = qMax(2, x - 2); u <= qMin(n - 3, x + 2); ++u) {
                    const float p = plane[qsizetype(v) * n + u];
                    if (p >= 0) best = qMin(best, p);
                }
            if (best < 1e8f) out[qsizetype(y) * n + x] = best;
        }
    return out;
}

/**
 * @brief Repère sur la seule photo ce qui ressemble à des arbres, là où aucune hauteur n'est connue.
 *
 * @details Vu du ciel, un arbre est vert comme un pré, mais plus sombre, car ses feuilles se font de l'ombre, et plus granuleux. Une grande surface
 * sombre et lisse est une culture : elle est écartée. Cette méthode est moins sûre que la mesure ; elle ne sert donc qu'à défaut.
 *
 * @param green vote de la couleur, de -1 à 1
 * @param light clarté, de 0 à 255
 * @param nir proche infrarouge, éventuellement vide
 * @param allowed points où chercher
 * @param n côté
 * @param step pas (m)
 * @return pour chaque point retenu, sa distance au bord de la tache (m), 0 ailleurs
 */
QList<float> darkGreen(const QList<float>& green, const QList<float>& light, const QList<float>& nir, const QList<quint8>& allowed, int n, double step) {
    QList<float> depth(qsizetype(n) * n, 0.f);
    QList<float> sample;
    for (qsizetype i = 0; i < light.size(); i += 7) if (green[i] > 0.4f) sample.append(light[i]);
    if (sample.size() < 200) return depth;
    std::sort(sample.begin(), sample.end());
    const double meadow = double(sample[qsizetype(double(sample.size()) * 0.75)]);   // clarté d'un pré ou d'une pelouse
    double meadowNir = 0;
    if (!nir.isEmpty()) {
        QList<float> infrared;
        for (qsizetype i = 0; i < nir.size(); i += 7) if (green[i] > 0.4f) infrared.append(nir[i]);
        std::sort(infrared.begin(), infrared.end());
        meadowNir = double(infrared[infrared.size() / 2]);
    }
    // Moyenne et dispersion sur 5 × 5 points, par sommes cumulées.
    QList<double> sum(qsizetype(n + 1) * (n + 1), 0), square(qsizetype(n + 1) * (n + 1), 0);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const qsizetype o = qsizetype(y + 1) * (n + 1) + x + 1;
            const double v = double(light[qsizetype(y) * n + x]);
            sum[o] = v + sum[o - 1] + sum[o - n - 1] - sum[o - n - 2];
            square[o] = v * v + square[o - 1] + square[o - n - 1] - square[o - n - 2];
        }
    const auto window = [&](const QList<double>& t, int x, int y, int r, double& count) {
        const int x0 = qMax(0, x - r), y0 = qMax(0, y - r), x1 = qMin(n, x + r + 1), y1 = qMin(n, y + r + 1);
        count = double(x1 - x0) * (y1 - y0);
        return t[qsizetype(y1) * (n + 1) + x1] - t[qsizetype(y0) * (n + 1) + x1] - t[qsizetype(y1) * (n + 1) + x0] + t[qsizetype(y0) * (n + 1) + x0];
    };
    QList<quint8> vote(qsizetype(n) * n, 0);
    QList<float> grainy(qsizetype(n) * n, 0.f);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const qsizetype i = qsizetype(y) * n + x;
            if (!allowed[i]) continue;
            double count = 1;
            const double fine = window(sum, x, y, 1, count) / count, mean = window(sum, x, y, 2, count) / count, spread = qSqrt(qMax(0.0, window(square, x, y, 2, count) / count - mean * mean));
            grainy[i] = unit((spread / qMax(1.0, mean) - 0.17) / 0.06);
            // L'ombre d'un arbre sur l'herbe est verte et sombre, elle aussi, mais plus sombre encore ; l'infrarouge la trahit mieux.
            const double level = fine / meadow;
            if (nir.isEmpty() ? level < 0.45 : double(nir[i]) < 0.50 * meadowNir) continue;
            vote[i] = green[i] > 0.15f && double(unit((0.83 - level) / 0.08)) + 0.4 * double(grainy[i]) > 0.1;
        }
    // Fermeture puis ouverture d'un point : bouche les trous d'ombre, retire les poussières.
    const auto pass = [&](int least) {
        const QList<quint8> old = vote;
        for (int y = 1; y < n - 1; ++y)
            for (int x = 1; x < n - 1; ++x) {
                int around = 0;
                for (int k = 0; k < 9; ++k) around += old[qsizetype(y + k / 3 - 1) * n + x + k % 3 - 1];
                const qsizetype i = qsizetype(y) * n + x;
                vote[i] = allowed[i] && around >= least;
            }
    };
    pass(4);
    pass(5);
    // Taches trop grandes et lisses : cultures.
    QList<quint8> seen(qsizetype(n) * n, 0);
    QList<int> stack, patch;
    for (int i = 0; i < n * n; ++i) {
        if (!vote[i] || seen[i]) continue;
        patch.clear();
        stack.append(i);
        seen[i] = 1;
        double grain = 0;
        while (!stack.isEmpty()) {
            const int k = stack.takeLast(), x = k % n, y = k / n;
            patch.append(k);
            grain += double(grainy[k]);
            for (int q = 0; q < 4; ++q) {
                const int u = x + (q == 0) - (q == 1), v = y + (q == 2) - (q == 3);
                if (u < 0 || v < 0 || u >= n || v >= n || !vote[v * n + u] || seen[v * n + u]) continue;
                seen[v * n + u] = 1;
                stack.append(v * n + u);
            }
        }
        const double area = double(patch.size()) * step * step;
        if (area < 5 || (area > 2500 && grain < 0.15 * double(patch.size()))) for (int k : std::as_const(patch)) vote[k] = 0;
    }
    // Distance au bord, en deux balayages.
    for (qsizetype i = 0; i < depth.size(); ++i) depth[i] = vote[i] ? 1e6f : 0.f;
    const auto relax = [&](int x, int y, int dx, int dy, float d) {
        if (x + dx < 0 || y + dy < 0 || x + dx >= n || y + dy >= n) return;
        float& v = depth[qsizetype(y) * n + x];
        v = qMin(v, depth[qsizetype(y + dy) * n + x + dx] + d);
    };
    const float one = float(step), diagonal = float(step * 1.4142);
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) { relax(x, y, -1, 0, one); relax(x, y, 0, -1, one); relax(x, y, -1, -1, diagonal); relax(x, y, 1, -1, diagonal); }
    for (int y = n; y-- > 0;) for (int x = n; x-- > 0;) { relax(x, y, 1, 0, one); relax(x, y, 0, 1, one); relax(x, y, 1, 1, diagonal); relax(x, y, -1, 1, diagonal); }
    for (float& d : depth) if (d > 1e5f) d = 0;
    return depth;
}

} // namespace

/**
 * @details Quatre indices votent pour chaque point :
 * - la **couleur** : une feuille renvoie beaucoup d'infrarouge et peu de rouge ; à défaut d'infrarouge, plus de vert que de rouge et de bleu ;
 * - la **hauteur** : au moins 1,5 m au-dessus du sol ;
 * - la **forme** : un feuillage est irrégulier, un toit est plan ;
 * - la **carte** : un bois rend l'arbre probable, un bâtiment l'inverse.
 *
 * Aucun ne suffit seul : une pelouse est verte, un toit est haut, une grue est irrégulière. Un indice absent ne vote pas. Les seuils de couleur
 * s'adaptent à chaque tuile, car les photos sont retouchées avant diffusion. Chaque arbre est ensuite délimité depuis son sommet, en
 * descendant les hauteurs jusqu'au creux qui le sépare du voisin.
 *
 * Là où la hauteur manque, darkGreen() cherche les arbres sur la photo seule ; leur hauteur est alors déduite de leur largeur.
 */
Greenery findTrees(const QList<quint16>& mask, int side, const QList<MapHint>& hints, double meters, const CanopyGrid& canopy, const AerialView& view) {
    Greenery out;
    const qsizetype cells = qsizetype(canopy.size) * canopy.size;
    const bool measured = canopy.size >= 32 && canopy.heights.size() == cells && canopy.known.size() == cells;
    const bool infrared = usable(view.infrared), color = usable(view.color);
    if ((!measured && !infrared && !color) || side < 1 || mask.size() != qsizetype(side) * side) return out;
    const int n = measured ? canopy.size : qBound(256, int(meters / 0.85), infrared || color ? qMax(view.infrared.width, view.color.width) : 256);
    const double step = meters / n;
    out.size = n;
    out.verdicts = QList<quint8>(qsizetype(n) * n, Greenery::Unknown);
    out.owner = QList<int>(qsizetype(n) * n, 0);
    const auto value = [&](int x, int y) { return mask[qsizetype(qint64(y) * side / n) * side + qsizetype(qint64(x) * side / n)]; };
    const auto hint = [&](int x, int y) { const quint16 v = value(x, y); return v < hints.size() ? hints[v] : MapHint::Building; };

    // 1. Couleur : de -1, sûrement pas une plante, à 1, sûrement une plante. L'ombre n'a pas de couleur fiable et vote peu.
    QList<float> green, nir, tone, bright;
    if (infrared || color) {
        QList<float> ndvi(infrared ? qsizetype(n) * n : 0), excess(color ? qsizetype(n) * n : 0), trust(qsizetype(n) * n, 1.f), shine(qsizetype(n) * n, 0.f), sampleN, sampleC;
        if (infrared) nir = QList<float>(qsizetype(n) * n);
        if (color) tone = QList<float>(qsizetype(n) * n * 3);
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const qsizetype i = qsizetype(y) * n + x;
                float p[3], light = 0;
                if (color) {
                    pick(view.color, n, x, y, p);
                    std::copy(p, p + 3, tone.begin() + i * 3);
                    const float sum = p[0] + p[1] + p[2];
                    light = sum / 3;
                    shine[i] = light;
                    excess[i] = (2 * p[1] - p[0] - p[2]) / qMax(sum, 1.f);
                }
                if (infrared) {
                    pick(view.infrared, n, x, y, p);
                    nir[i] = p[0];
                    ndvi[i] = (p[0] - p[1]) / qMax(p[0] + p[1], 1.f);
                    light = qMax(light, (p[0] + p[1] + p[2]) / 3);
                    if (!color) shine[i] = (p[1] + p[2]) / 2;
                }
                trust[i] = float(qBound(0.0, (double(light) - 22) / 30, 1.0));
                if (trust[i] > 0.9f && (x * 7 + y * 13) % 5 == 0) {
                    if (infrared) sampleN.append(ndvi[i]);
                    if (color) sampleC.append(excess[i]);
                }
            }
        const double limitN = split(sampleN, 0.12, 0.04, 0.24), limitC = split(sampleC, 0.055, 0.025, 0.11);
        green = QList<float>(qsizetype(n) * n);
        for (qsizetype i = 0; i < green.size(); ++i) {
            const float a = infrared ? unit((double(ndvi[i]) - limitN) / 0.09) : 0.f, b = color ? unit((double(excess[i]) - limitC) / 0.045) : 0.f;
            green[i] = (infrared && color ? 0.75f * a + 0.25f * b : a + b) * trust[i];
        }
        bright = shine;
    }

    // 2. Points sans hauteur : la photo retire les sols nus des bois de la carte et, ailleurs, cherche les taches vert sombre.
    CanopyGrid blank;
    if (!measured) blank = {n, QList<float>(qsizetype(n) * n, 0.f), QList<float>(qsizetype(n) * n, 0.f)};
    const CanopyGrid& grid = measured ? canopy : blank;
    QList<quint8> search(qsizetype(n) * n, 0);
    qsizetype missing = 0;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const qsizetype i = qsizetype(y) * n + x;
            if (grid.known[i] >= 0.5f) continue;
            ++missing;
            const MapHint m = hint(x, y);
            search[i] = m == MapHint::None;
            if (!green.isEmpty() && m == MapHint::Trees && green[i] < -0.7f) out.verdicts[i] = Greenery::No;
        }
    QList<float> depth;
    if (!green.isEmpty() && missing * 200 > qsizetype(n) * n) depth = darkGreen(green, bright, nir, search, n, step);
    if (!measured && depth.isEmpty()) return out;
    const QList<float> rough = roughness(grid);
    const auto shape = [&](qsizetype i) { return rough[i] < 0 ? 0.f : unit((double(rough[i]) - 0.22) / 0.17); };

    // 3. Recalage : une photo n'est pas prise à la verticale, donc une cime y est décalée de quelques mètres. On cherche le décalage qui met le
    //    plus de vert sur les formes irrégulières et le moins sur les toits.
    if (!green.isEmpty()) {
        struct Probe { int x, y; float want; };
        QList<Probe> probes;
        const int reach = qBound(1, int(4 / step), 6);
        for (int y = reach; y < n - reach; y += 3)
            for (int x = reach; x < n - reach; x += 3) {
                const qsizetype i = qsizetype(y) * n + x;
                if (grid.known[i] < 0.5f || grid.heights[i] < 2.5f) continue;
                const float s = shape(i);
                if (qAbs(s) > 0.5f) probes.append(Probe{x, y, s > 0 ? 1.f : -1.f});
            }
        if (probes.size() > 200) {
            const auto agreement = [&](int dx, int dy) {
                double sum = 0;
                for (const Probe& p : std::as_const(probes)) sum += double(p.want * green[qsizetype(p.y + dy) * n + p.x + dx]);
                return sum / double(probes.size());
            };
            const double still = agreement(0, 0);
            double best = still + 0.02;   // un gain infime ne justifie pas de bouger
            for (int dy = -reach; dy <= reach; ++dy)
                for (int dx = -reach; dx <= reach; ++dx) {
                    const double a = agreement(dx, dy);
                    if (a > best) { best = a; out.shiftX = dx; out.shiftY = dy; }
                }
        }
    }
    const auto seen = [&](int x, int y) { return qsizetype(qBound(0, y + out.shiftY, n - 1)) * n + qBound(0, x + out.shiftX, n - 1); };

    // 4. Vote.
    QList<quint8> vote(qsizetype(n) * n, Greenery::Unknown);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const qsizetype i = qsizetype(y) * n + x;
            if (grid.known[i] < 0.5f) continue;
            const float h = grid.heights[i], leaf = green.isEmpty() ? 0.f : green[seen(x, y)], uneven = shape(i);
            const MapHint m = hint(x, y);
            const double prior = m == MapHint::Trees ? 1.0 : m == MapHint::Building ? -1.6 : -0.25;
            bool yes = h >= 1.3f && h < 75.f && 1.3 * double(leaf) + 0.9 * double(uneven) + prior > 0;
            if (h < 3.5f && uneven < 0 && m != MapHint::Trees) yes = false;   // champ de maïs, serre, bâche : bas, plan et étendu
            if (h < 2.5f && m != MapHint::Trees && !green.isEmpty() && leaf < 0.2f) yes = false;   // voiture, muret, mobilier
            vote[i] = yes ? Greenery::Yes : Greenery::No;
        }
    for (int y = 0; y < n; ++y)   // un point isolé suit ses voisins
        for (int x = 0; x < n; ++x) {
            const qsizetype i = qsizetype(y) * n + x;
            if (vote[i] == Greenery::Unknown) { if (!depth.isEmpty() && depth[i] > 0) out.verdicts[i] = Greenery::Yes; continue; }
            out.verdicts[i] = vote[i];
            if (x == 0 || y == 0 || x == n - 1 || y == n - 1) continue;
            int yes = 0;
            for (int k = 0; k < 9; ++k) yes += vote[i + (k / 3 - 1) * n + k % 3 - 1] == Greenery::Yes;
            out.verdicts[i] = yes >= 5 || (vote[i] == Greenery::Yes && yes >= 3) ? Greenery::Yes : Greenery::No;
        }

    // 5. Un arbre par sommet. Les points sont visités du plus haut au plus bas : chacun rejoint l'arbre voisin, ou en commence un. Quand deux arbres se
    //    touchent, ils ne font qu'un si le creux qui les sépare est trop faible : ce sont alors deux branches du même houppier. Ce critère du creux
    //    sépare des houppiers mêlés, qu'un simple écart minimal entre sommets confondrait.
    QList<float> soft(qsizetype(n) * n, 0.f);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            static const float kWeights[9] = {1, 2, 1, 2, 4, 2, 1, 2, 1};
            const qsizetype i = qsizetype(y) * n + x;
            const bool photo = grid.known[i] < 0.5f;
            float sum = 0;
            for (int k = 0; k < 9; ++k) {
                const qsizetype o = qsizetype(qBound(0, y + k / 3 - 1, n - 1)) * n + qBound(0, x + k % 3 - 1, n - 1);
                sum += kWeights[k] * (photo ? (depth.isEmpty() ? 0.f : depth[o]) : grid.known[o] < 0.5f ? grid.heights[i] : grid.heights[o]);
            }
            soft[i] = sum / 16;
        }
    struct Tree {
        int x, y;
        float high;
        bool photo;
        int parent = -1, area = 0, free = 0;   ///< Arbre qui l'a absorbé ; points couverts, et ceux hors d'un bâtiment
        float top = 0;
        double leaf = 0, near = 0, shade[3] = {0, 0, 0}, freeX = 0, freeY = 0;
        bool edge = false;
    };
    QList<Tree> trees;
    const auto root = [&](int k) {
        while (trees[k].parent >= 0) k = trees[k].parent;
        return k;
    };
    const auto range = [](const Tree& t) { return t.photo ? 7.0 : qBound(1.5, 1.2 + 0.30 * double(t.high), 9.0); };   // rayon maximal (m)
    QList<int> order;
    for (qsizetype i = 0; i < out.verdicts.size(); ++i)
        if (out.verdicts[i] == Greenery::Yes && soft[i] > 0) order.append(int(i));
    std::sort(order.begin(), order.end(), [&](int a, int b) { return soft[a] != soft[b] ? soft[a] > soft[b] : a < b; });
    constexpr int kBlocked = -1;   // trop loin de tout sommet : ni arbre, ni départ d'arbre
    for (int i : std::as_const(order)) {
        const int x = i % n, y = i / n;
        const bool photo = grid.known[i] < 0.5f;
        int touched[8], count = 0;
        bool blocked = false;
        for (int k = 0; k < 9; ++k) {
            const int u = x + k % 3 - 1, v = y + k / 3 - 1;
            if (u < 0 || v < 0 || u >= n || v >= n) continue;
            const int o = out.owner[v * n + u];
            if (o == kBlocked) blocked = true;
            if (o <= 0) continue;
            const int t = root(o - 1);
            if (trees[t].photo == photo && std::find(touched, touched + count, t) == touched + count) touched[count++] = t;
        }
        if (!count) {
            if (blocked) { out.owner[i] = kBlocked; continue; }
            trees.append(Tree{x, y, soft[i], photo});
            out.owner[i] = int(trees.size());
            continue;
        }
        for (int a = 0; a < count; ++a)
            for (int b = a + 1; b < count; ++b) {
                int high = root(touched[a]), low = root(touched[b]);
                if (high == low) continue;
                if (trees[high].high < trees[low].high) std::swap(high, low);
                const Tree &h = trees[high], &l = trees[low];
                const double dip = double(l.high - soft[i]), apart = qHypot(h.x - l.x, h.y - l.y) * step;
                const double near = photo ? 2.2 : 1.2 + 0.030 * double(l.high), wide = photo ? 4.0 : 1.4 + 0.090 * double(l.high);
                if (apart < near || dip < 0.06 || (apart < wide && dip < (photo ? 0.40 : qMax(0.25, 0.020 * double(l.high))))) trees[low].parent = high;
            }
        int join = -1;
        double nearest = 1;
        for (int a = 0; a < count; ++a) {
            const int t = root(touched[a]);
            const double d = qHypot(x - trees[t].x, y - trees[t].y) * step / range(trees[t]);
            if (d < nearest && (photo || soft[i] > 0.35f * trees[t].high)) { nearest = d; join = t; }
        }
        out.owner[i] = join < 0 ? kBlocked : join + 1;
    }
    for (int i : std::as_const(order)) {
        int& o = out.owner[i];
        if (o <= 0) { o = 0; continue; }
        const int k = root(o - 1), x = i % n, y = i / n;
        o = k + 1;
        Tree& t = trees[k];
        ++t.area;
        t.top = qMax(t.top, grid.heights[i]);
        t.edge |= x == 0 || y == 0 || x == n - 1 || y == n - 1;
        if (hint(x, y) != MapHint::Building) { ++t.free; t.freeX += x; t.freeY += y; }
        const qsizetype s = t.photo ? i : seen(x, y);
        if (!green.isEmpty()) t.leaf += double(green[s]);
        if (infrared) t.near += double(nir[s]);
        if (color) for (int c = 0; c < 3; ++c) t.shade[c] += double(tone[s * 3 + c]);
    }

    // 6. Tri : un poteau, un câble ou une cheminée ne couvrent presque rien. Un houppier dont la cime surplombe un toit a son tronc à côté du mur.
    QList<int> renamed(trees.size() + 1, 0), near;
    QList<int> shades[3];
    for (qsizetype k = 0; k < trees.size(); ++k) {
        const Tree& t = trees[k];
        if (t.parent >= 0 || !t.area) continue;
        if (t.x == n - 1 || t.y == n - 1) continue;   // sommet dans la tuile voisine, qui le trouvera
        const double area = t.area * step * step;
        double width = 2.2 * qSqrt(area / kPi), leaf = green.isEmpty() ? 0 : t.leaf / t.area, x = t.x, y = t.y, top = double(t.top);
        if (t.photo) {
            if (area < 6 || width < 2.6) continue;
            top = qBound(3.0, 1.0 + 1.5 * width, 24.0);   // proportion courante d'un arbre isolé
            x = qBound(0.0, x - out.shiftX, n - 1.0);   // le décalage mesuré ailleurs dans la tuile vaut aussi ici
            y = qBound(0.0, y - out.shiftY, n - 1.0);
        }
        if (area < 2.0 || top < 1.6) continue;
        if (hint(t.x, t.y) == MapHint::Building) {
            if (t.free < 0.22 * t.area || t.free * step * step < 2.5 || (!green.isEmpty() && leaf < 0.15)) continue;
            x = t.freeX / t.free;
            y = t.freeY / t.free;
            if (hint(int(x), int(y)) == MapHint::Building) continue;
        }
        if (hint(int(x), int(y)) == MapHint::Building) { x = t.x; y = t.y; }   // le recalage l'a poussé dans une maison
        // Un vrai sommet domine ce qui l'entoure. Sinon, ce n'est que le flanc d'un autre objet, verdi par le décalage de la photo.
        bool flank = false, wall = false;
        for (int v = qMax(0, t.y - 2); v <= qMin(n - 1, t.y + 2) && !t.photo; ++v)
            for (int u = qMax(0, t.x - 2); u <= qMin(n - 1, t.x + 2); ++u) {
                const qsizetype o = qsizetype(v) * n + u;
                if (grid.known[o] < 0.5f || out.verdicts[o] == Greenery::Yes || grid.heights[o] < t.top - 0.3f) continue;
                (hint(u, v) == MapHint::Building ? wall : flank) = true;
            }
        if (flank || (wall && area < 7)) continue;
        const MapHint m = hint(int(x), int(y));
        if (m != MapHint::Trees && ((!green.isEmpty() && leaf < -0.45) || (!t.edge && !t.photo && area < 0.012 * top * top))) continue;
        if (t.edge) width = qMax(width, 0.25 * top + 1);   // houppier coupé par le bord
        Crown c;
        c.x = float((x + 0.5) / n);
        c.y = float((y + 0.5) / n);
        c.height = float(top);
        c.width = float(qBound(1.2, width, 0.9 * top + 3));
        c.zone = value(int(x), int(y));
        c.photo = t.photo;
        out.crowns.append(c);
        renamed[k + 1] = int(out.crowns.size());
        if (infrared) near.append(qRound(t.near / t.area));
        if (color) for (int q = 0; q < 3; ++q) shades[q].append(qRound(t.shade[q] / t.area));
    }
    for (int& o : out.owner) o = o > 0 ? renamed[o] : 0;

    // 7. Feuillage : un conifère renvoie nettement moins d'infrarouge qu'un feuillu. La comparaison se fait dans la tuile, faute d'étalonnage.
    const auto middle = [](QList<int> v, double at) { std::sort(v.begin(), v.end()); return double(v[qsizetype(double(v.size() - 1) * at)]); };
    if (near.size() >= 20) {
        const double bright = middle(near, 0.80);
        for (qsizetype k = 0; k < near.size(); ++k) out.crowns[k].leaf = near[k] < 0.68 * bright ? qint8(-1) : near[k] > 0.84 * bright ? qint8(1) : qint8(0);
    }
    if (shades[0].size() >= 10)
        for (int q = 0; q < 3; ++q) {
            const double usual = qMax(8.0, middle(shades[q], 0.5));
            for (qsizetype k = 0; k < shades[q].size(); ++k) out.crowns[k].shade[q] = quint8(qRound(qBound(0.72, shades[q][k] / usual, 1.35) * 128));
        }

    // 8. Groupes : au moins 10 voisins à moins de 20 m environ font un bosquet, même absent de la carte.
    const int blocks = qMax(1, int(meters / 14));
    QList<int> crowd(qsizetype(blocks) * blocks, 0);
    for (const Crown& c : std::as_const(out.crowns)) ++crowd[qsizetype(c.y * blocks) * blocks + qsizetype(c.x * blocks)];
    for (Crown& c : out.crowns) {
        int around = -1;
        for (int v = int(c.y * blocks) - 1; v <= int(c.y * blocks) + 1; ++v)
            for (int u = int(c.x * blocks) - 1; u <= int(c.x * blocks) + 1; ++u)
                if (u >= 0 && v >= 0 && u < blocks && v < blocks) around += crowd[qsizetype(v) * blocks + u];
        c.grouped = around >= 10;
    }
    return out;
}

} // namespace gf
