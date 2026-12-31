/**
 * @file
 * @brief Quartier inventé, avec ses hauteurs LiDAR et ses photos aériennes, dont la vérité est connue.
 */
#pragma once
#include "data/Vegetation.h"
#include "data/VectorTile.h"
#include <cmath>
#include <random>

namespace gf {

/** @brief Quartier : ce qui existe vraiment, et ce que les capteurs en montrent. */
struct AerialScene {
    static constexpr int n = 1024;   ///< Côté des grilles et des photos
    struct Tree { double x, y, height, radius; bool needles, mapped, trimmed = false; int kind = 0; };   // kind : 1 contre une maison, 2 au bord de la tuile, 3 sans LiDAR, 4 houppiers mêlés, 5 feuillage gris
    static constexpr double kVoid[4] = {0.52, 0.42, 0.98, 0.64};   ///< Zone que le LiDAR ne couvre pas, en fraction de la tuile   ///< Position et rayon en mètres
    enum Roof { Flat, Gable, Hip, Shed, Dome };
    /** @brief Bâtiment rectangulaire tourné. */
    struct House {
        double x, y, length, width, angle, wall, rise;   ///< Centre, dimensions, orientation, hauteur des murs et du faîte au-dessus (m)
        Roof roof;
        bool mapped;
        /** @brief Hauteur du toit en un point, ou -1 en dehors. */
        double at(double px, double py) const {
            const double c = std::cos(angle), s = std::sin(angle), u = (px - x) * c + (py - y) * s, v = (py - y) * c - (px - x) * s;
            if (std::fabs(u) > length / 2 || std::fabs(v) > width / 2) return -1;
            const double across = 1 - std::fabs(v) / (width / 2), along = (length / 2 - std::fabs(u)) / (width / 2);
            switch (roof) {
                case Gable: return wall + rise * across;
                case Hip: return wall + rise * std::min(1.0, std::min(across, along));
                case Shed: return wall + rise * (v / width + 0.5);
                case Dome: return wall + rise * std::sqrt(std::max(0.0, 1 - (u * u + v * v) / (length * length / 4 + width * width / 4)));
                default: return wall;
            }
        }
        /** @brief Coins, horaires à l'écran, en unités d'une tuile de 4096. */
        QList<RingPoint> ring(double meters) const {
            QList<RingPoint> r;
            const double c = std::cos(angle), s = std::sin(angle);
            for (int k = 0; k < 4; ++k) {
                const double u = (k == 0 || k == 3 ? -1 : 1) * length / 2, v = (k < 2 ? -1 : 1) * width / 2;
                r.append(RingPoint{std::round((x + u * c - v * s) / meters * 4096), std::round((y + u * s + v * c) / meters * 4096)});
            }
            return r;
        }
    };
    double meters;
    /** @brief Vrai si le LiDAR manque en ce point. */
    bool covered(double x, double y) const { return x > m0 * kVoid[0] && x < m0 * kVoid[2] && y > m0 * kVoid[1] && y < m0 * kVoid[3]; }
    double m0 = 0;   ///< Côté, si une partie n'est pas couverte
    QList<Tree> trees;
    QList<House> houses;
    CanopyGrid canopy;
    AerialView view;

    /**
     * @brief Invente le quartier.
     *
     * @param meters_ côté de la tuile (m)
     * @param seed graine
     * @param shift décalage des photos (points)
     * @param hard vrai pour ajouter les cas difficiles : voir Tree::kind
     */
    AerialScene(double meters_, unsigned seed, int shift, bool hard = false) : meters(meters_), m0(hard ? meters_ : 0) {
        std::mt19937 random(seed);
        const auto any = [&](double a, double b) { return a + (b - a) * double(random() >> 8) / 16777216.0; };
        const double m = meters;
        const auto tree = [&](double x, double y, double h, bool needles, bool mapped, double apart) {
            const double r = needles ? 0.10 * h + 1.0 : 0.20 * h + 1.0;
            if (x < 8 || y < 8 || x > m - 8 || y > m - 8) return;
            for (const Tree& t : trees) if (std::hypot(t.x - x, t.y - y) < apart * (t.radius + r)) return;
            for (const House& o : houses) if (std::hypot(o.x - x, o.y - y) < o.length / 2 + 1.5) return;
            trees.append(Tree{x, y, h, r, needles, mapped});
        };
        // Lotissement à l'est, un entrepôt, une rotonde, deux hangars absents de la carte.
        for (int j = 0; j < 9; ++j)
            for (int i = 0; i < 8; ++i) {
                static const Roof kinds[] = {Gable, Hip, Gable, Flat, Shed, Gable, Hip};
                const double w = any(7, 10);
                houses.append(House{m * 0.52 + i * 45 + any(-5, 5), 50 + j * 48 + any(-5, 5), w * any(1.2, 1.8), w, any(-0.6, 0.6), any(3.5, 7), 0, kinds[random() % 7], true});
                House& h = houses.last();
                h.rise = h.roof == Flat ? 0 : h.roof == Shed ? any(1.2, 2.5) : any(2, 4);
            }
        houses.append(House{m * 0.70, m * 0.72, 70, 40, 0.2, 9, 0, Flat, true});
        houses.append(House{m * 0.88, m * 0.72, 30, 30, 0, 8, 7, Dome, true});
        houses.append(House{m * 0.60, m * 0.90, 30, 14, 0.3, 6, 3, Gable, false});
        houses.append(House{m * 0.75, m * 0.90, 24, 12, -0.2, 5, 0, Flat, false});
        // Bois de la carte au nord-ouest, avec une coupe à blanc ; bosquet et arbres de jardin absents de la carte.
        for (int k = 0; k < 6000; ++k) {
            const double x = any(0, m * 0.45), y = any(0, m * 0.45);
            if (std::hypot(x - m * 0.2, y - m * 0.2) > 45) tree(x, y, any(12, 26), any(0, 1) < 0.4, true, 0.72);
        }
        for (int k = 0; k < 600; ++k) tree(m * 0.15 + any(-50, 50), m * 0.62 + any(-35, 35), any(8, 18), false, false, 0.75);
        for (int k = 0; k < 330; ++k) tree(any(m * 0.5, m - 10), any(20, m * 0.62), any(4, 14), any(0, 1) < 0.2, false, 1.1);
        for (int k = 0; k < 40; ++k) tree(m * 0.5 - 14 + (k % 2) * 9, 15 + k * 11, any(9, 13), false, false, 0.9);

        // Arbres taillés à plat, que leur forme seule ferait prendre pour un toit.
        for (int k = 0; k < 24; ++k) {
            tree(m * 0.10 + (k % 8) * 11, m * 0.52 + (k / 8) * 11, 6, false, false, 0.9);
            if (std::fabs(trees.last().x - m * 0.10 - (k % 8) * 11) < 0.01) { trees.last().trimmed = true; trees.last().radius = 4; }
        }

        if (hard) {
            const auto put = [&](double x, double y, double h, int why, double apart) {
                const double r = 0.20 * h + 1.0;
                for (const Tree& t : trees) if (std::hypot(t.x - x, t.y - y) < apart * (t.radius + r)) return;
                for (const House& o : houses) if (o.at(x, y) > 0) return;
                trees.append(Tree{x, y, h, r, false, false, false, why});
            };
            for (int k = 0; k < 72; ++k) {   // tronc à 60 cm du mur : le houppier couvre une partie du toit
                const House& o = houses[k];
                const double v = o.width / 2 + 0.6, u = any(-0.3, 0.3) * o.length;
                put(o.x + u * std::cos(o.angle) - v * std::sin(o.angle), o.y + u * std::sin(o.angle) + v * std::cos(o.angle), o.wall + o.rise + any(2, 6), 1, 0.9);
            }
            for (int k = 0; k < 60; ++k) {
                const double along = m * 0.02 + k / 60.0 * m * 0.96, edge = any(0.3, 3.0);
                if (k % 2) put(m - edge, along, any(7, 14), 2, 1);
                else if (along > m * 0.47) put(along, edge, any(7, 14), 2, 1);
            }
            for (int k = 0; k < 900; ++k) put(m * 0.36 + any(-45, 45), m * 0.62 + any(-28, 28), any(9, 14), 4, 0.55);
            for (int k = 0; k < 30; ++k) put(m * 0.03 + k * 12, m * 0.98 - 4, any(8, 13), 5, 1);
            for (Tree& t : trees) if (covered(t.x, t.y)) t.kind = 3;
        }

        // Capteurs.
        canopy.size = n;
        canopy.heights.resize(qsizetype(n) * n);
        canopy.known = QList<float>(qsizetype(n) * n, 1.f);
        view.infrared = view.color = AerialImage{n, n, QByteArray(qsizetype(n) * n * 4, char(255))};
        QList<quint8> kind(qsizetype(n) * n, 0);   // 0 pré, 1 route, 2 toit, 3 feuillu, 4 conifère, 5 maïs, 6 voiture, 7 sol nu, 8 toit végétalisé
        const double step = m / n;
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const double px = (x + 0.5) * step, py = (y + 0.5) * step;
                const qsizetype i = qsizetype(y) * n + x;
                float& h = canopy.heights[i];
                h = float(std::fabs(any(-0.08, 0.08)));
                if (px > m * 0.5 && (std::fmod(py + 26, 48) < 7 || px < m * 0.5 + 8)) kind[i] = 1;
                if (std::hypot(px - m * 0.2, py - m * 0.2) < 45) kind[i] = 7;
                if (px > m * 0.05 && px < m * 0.45 && py > m * 0.75 && py < m * 0.95) { kind[i] = 5; h = float(2.4 + any(-0.12, 0.12)); }
                if (kind[i] == 1 && std::fmod(px, 17) < 4.5 && std::fmod(py + 26, 48) < 2) { kind[i] = 6; h = float(1.55 + any(-0.05, 0.05)); }
            }
        const auto paint = [&](double cx, double cy, double r, const auto& height, quint8 k) {
            for (int y = std::max(0, int((cy - r) / step)); y <= std::min(n - 1, int((cy + r) / step)); ++y)
                for (int x = std::max(0, int((cx - r) / step)); x <= std::min(n - 1, int((cx + r) / step)); ++x) {
                    const double h = height((x + 0.5) * step, (y + 0.5) * step);
                    float& at = canopy.heights[qsizetype(y) * n + x];
                    if (h > double(at)) { at = float(h); kind[qsizetype(y) * n + x] = k; }
                }
        };
        for (const House& o : houses) paint(o.x, o.y, o.length, [&](double x, double y) { const double h = o.at(x, y); return h < 0 ? h : h + any(-0.06, 0.06); }, o.length > 60 ? 8 : 2);
        for (const Tree& t : trees)
            paint(t.x, t.y, t.radius, [&](double x, double y) {
                const double d = std::hypot(x - t.x, y - t.y) / t.radius;
                if (d > 1) return -1.0;
                if (t.trimmed) return t.height + (d < 0.3 ? 0.25 : 0.0) + any(-0.08, 0.08);
                return (t.needles ? t.height * (1 - 0.65 * d) : t.height * (0.45 + 0.55 * std::sqrt(1 - d * d))) + any(-0.7, 0.35) * (0.3 + d);
            }, t.needles ? 4 : 3);
        // Tas de ferraille et rochers : hauts et irréguliers, mais gris. Rien dans la carte ne les annonce.
        for (int k = 0; k < 24; ++k) {
            const double cx = m * 0.30 + (k % 6) * 17, cy = m * 0.52 + (k / 6) * 15, top = any(3, 7);
            paint(cx, cy, 5, [&](double x, double y) { const double d = std::hypot(x - cx, y - cy) / 5; return d > 1 ? -1.0 : top * (1 - 0.6 * d * d) + any(-0.8, 0.4); }, 1);
        }
        for (const Tree& t : trees)
            if (t.kind == 5)
                for (int y = std::max(0, int((t.y - t.radius) / step)); y <= std::min(n - 1, int((t.y + t.radius) / step)); ++y)
                    for (int x = std::max(0, int((t.x - t.radius) / step)); x <= std::min(n - 1, int((t.x + t.radius) / step)); ++x)
                        if (kind[qsizetype(y) * n + x] == 3) kind[qsizetype(y) * n + x] = 9;
        // Mâts d'éclairage : hauts, sans feuille.
        for (int k = 0; k < 20; ++k) { const qsizetype i = qsizetype((30 + k * 48) / step) % n * n + qsizetype((m * 0.5 + 4) / step); canopy.heights[i] = 9; kind[i] = 1; }
        static const float kInfrared[10][3] = {{150, 95, 90}, {95, 100, 100}, {110, 118, 105}, {165, 70, 72}, {92, 50, 55}, {170, 80, 85}, {120, 125, 130}, {135, 130, 115}, {145, 100, 92}, {118, 94, 88}};
        static const float kColor[10][3] = {{105, 118, 72}, {110, 110, 112}, {150, 96, 78}, {62, 82, 48}, {42, 56, 40}, {88, 116, 58}, {135, 130, 130}, {150, 128, 98}, {112, 120, 84}, {96, 98, 78}};
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const int sx = std::min(n - 1, std::max(0, x - shift)), sy = std::min(n - 1, std::max(0, y - shift / 2));
                const quint8 k = kind[qsizetype(sy) * n + sx];
                // Ombre portée par ce qui est plus haut, vers le nord-ouest.
                double light = 1;
                for (int s = 1; s < 14 && light > 0.9; ++s)
                    if (sx + s < n && sy + s < n && double(canopy.heights[qsizetype(sy + s) * n + sx + s]) > double(canopy.heights[qsizetype(sy) * n + sx]) + s * step * 1.6) light = 0.38;
                light *= any(0.86, 1.14);
                for (int c = 0; c < 3; ++c) {
                    view.infrared.rgba[(qsizetype(y) * n + x) * 4 + c] = char(int(std::min(255.0, double(kInfrared[k][c]) * light + any(-5, 5) + 5)));
                    view.color.rgba[(qsizetype(y) * n + x) * 4 + c] = char(int(std::min(255.0, double(kColor[k][c]) * light + any(-5, 5) + 5)));
                }
            }
        for (int y = 0; y < n && hard; ++y)
            for (int x = 0; x < n; ++x)
                if (covered((x + 0.5) * step, (y + 0.5) * step)) { canopy.heights[qsizetype(y) * n + x] = 0; canopy.known[qsizetype(y) * n + x] = 0; }
    }
};

/** @brief Qualité d'une plantation : part des vrais arbres retrouvés, part des arbres plantés qui sont vrais, erreur moyenne de position (m). */
struct Score { double found = 0, right = 0, off = 0; int planted = 0; };
/**
 * @brief Compare une plantation à la vérité.
 *
 * @param s quartier
 * @param m plantation
 * @param wood vrai pour le bois de la carte, faux pour le reste
 * @param[out] byKind part des arbres retrouvés, pour chaque cas de Tree::kind
 * @return la qualité ; un arbre compte s'il est planté à moins de 2,5 m d'un vrai, chacun ne servant qu'une fois
 */
inline Score rate(const AerialScene& s, const VegetationMesh& m, bool wood, QList<double>* byKind = nullptr) {
    Score out;
    QList<quint8> used(s.trees.size(), 0);
    int real = 0, good = 0, hits[6] = {}, all[6] = {};
    for (const AerialScene::Tree& t : s.trees) { real += t.mapped == wood; all[t.kind] += t.mapped == wood; }
    for (const TreeSpot& p : m.spots) {
        const double x = p.place[0] / 65535.0 * s.meters, y = p.place[1] / 65535.0 * s.meters;
        if ((x < s.meters * 0.455 && y < s.meters * 0.455) != wood) continue;
        ++out.planted;
        int best = -1;
        double nearest = 2.5;
        for (int k = 0; k < int(s.trees.size()); ++k) {
            const double d = std::hypot(s.trees[k].x - x, s.trees[k].y - y);
            if (!used[k] && d < nearest) { nearest = d; best = k; }
        }
        if (best < 0) continue;
        used[best] = 1;
        ++hits[s.trees[best].kind];
        ++good;
        out.off += nearest;
    }
    out.found = double(good) / std::max(1, real);
    out.right = double(good) / std::max(1, out.planted);
    out.off /= std::max(1, good);
    if (byKind) for (int k = 0; k < 6; ++k) byKind->append(double(hits[k]) / std::max(1, all[k]));
    return out;
}

} // namespace gf
