/**
 * @file
 * @brief Peinture des façades.
 */
#include "FacadeModels.h"
#include "core/Geo.h"
#include <QList>
#include <algorithm>
#include <cmath>
#include <utility>

namespace gf {
namespace {

struct Color { double r, g, b; };
Color operator*(const Color& c, double k) { return {c.r * k, c.g * k, c.b * k}; }

/** @brief Nombre d'apparence aléatoire attaché à un point entier. */
double hash(int x, int y, int seed) {
    quint32 v = quint32(x) * 374761393u ^ quint32(y) * 668265263u ^ quint32(seed) * 2246822519u;
    v = (v ^ (v >> 13)) * 1274126177u;
    return double((v ^ (v >> 16)) & 65535u) / 65535.0;
}
/** @brief Bruit doux qui se répète tous les @p px × @p py carreaux : la travée se raccorde à sa voisine. */
double noise(double x, double y, int px, int py, int seed) {
    const auto at = [&](int i, int j) { return hash((i % px + px) % px, (j % py + py) % py, seed); };
    const double fx = std::floor(x), fy = std::floor(y), u = x - fx, v = y - fy, a = u * u * (3 - 2 * u), b = v * v * (3 - 2 * v);
    const int i = int(fx), j = int(fy);
    return (at(i, j) * (1 - a) + at(i + 1, j) * a) * (1 - b) + (at(i, j + 1) * (1 - a) + at(i + 1, j + 1) * a) * b;
}

/** @brief Toile en mètres, origine en bas à gauche, peinte plus finement que l'image rendue. */
struct Wall {
    static constexpr int n = kFacadeCell * kFacadeOver;
    const double w, h;   ///< Dimensions de la travée (m)
    QList<float> rgb = QList<float>(qsizetype(n) * n * 3, 0.f), z = QList<float>(qsizetype(n) * n, 0.f), glass = z, paint = z;   ///< Couleur linéaire ; saillie (m) ; vitrage ; part teintée

    /** @brief Applique une fonction à chaque point d'un rectangle : f(x, y, indice), x et y en mètres. */
    template <class F>
    void each(double x0, double y0, double x1, double y1, const F& f) {
        const int a = qBound(0, int(std::ceil(x0 / w * n - 0.5)), n), b = qBound(0, int(std::ceil(x1 / w * n - 0.5)), n), c = qBound(0, int(std::ceil((1 - y1 / h) * n - 0.5)), n), d = qBound(0, int(std::ceil((1 - y0 / h) * n - 0.5)), n);
        for (int j = c; j < d; ++j)
            for (int i = a; i < b; ++i) f((i + 0.5) / n * w, (1 - (j + 0.5) / n) * h, qsizetype(j) * n + i);
    }
    void put(qsizetype i, const Color& c, double depth, double tinted, double glazed = 0) {
        rgb[i * 3] = float(c.r); rgb[i * 3 + 1] = float(c.g); rgb[i * 3 + 2] = float(c.b);
        z[i] = float(depth); paint[i] = float(tinted); glass[i] = float(glazed);
    }
    void rect(double x0, double y0, double x1, double y1, const Color& c, double depth, double tinted = 0) {
        each(x0, y0, x1, y1, [&](double x, double y, qsizetype i) { put(i, c * (0.95 + 0.10 * noise(x * 20, y * 20, 1000, 1000, 5)), depth, tinted); });
    }
};

/** @brief Fonds de mur. Une teinte vaut 1 là où la couleur du bâtiment s'applique telle quelle. */
enum class Ground { Render, Rubble, Ashlar, Brick, Panels, Ribs, Planks, Siding, Tiles };
void cover(Wall& m, Ground kind, double y0 = 0, double y1 = 100, double depth = 0) {
    y1 = qMin(y1, m.h);
    const int bx = qMax(1, qRound(m.w)), by = qMax(1, qRound(m.h));
    m.each(0, y0, m.w, y1, [&](double x, double y, qsizetype i) {
        const double u = x / m.w, v = y / m.h, stain = 0.90 + 0.16 * noise(u * bx * 2, v * by, bx * 2, by, 1) - 0.05 * noise(u * bx * 9, v * by * 1.0, bx * 9, by, 2);
        const double grain = noise(u * 160, v * 160, 160, 160, 3) - 0.5;
        const auto block = [&](double wide, double high, double joint, double offset, double& edge, int& ci, int& cj) {   // appareil régulier : distance au joint et numéro du bloc
            const int nx = qMax(1, qRound(m.w / wide)), ny = qMax(1, qRound(m.h / high));
            cj = int(v * ny);
            const double p = u * nx + (cj & 1 ? offset : 0.0);
            ci = (int(std::floor(p)) % nx + nx) % nx;
            const double fx = (p - std::floor(p)) * m.w / nx, fy = (v * ny - cj) * m.h / ny;
            edge = qMin(qMin(fx, m.w / nx - fx), qMin(fy, m.h / ny - fy)) / joint;
        };
        double edge = 9;
        int ci = 0, cj = 0;
        switch (kind) {
            case Ground::Render: { const double k = stain * (1 + 0.10 * grain); m.put(i, {k, k, k}, depth + 0.004 * grain, 1); break; }
            case Ground::Ashlar: {
                block(0.85, 0.40, 0.012, 0.5, edge, ci, cj);
                const double k = stain * (0.92 + 0.14 * hash(ci, cj, 7)) * (1 + 0.07 * grain) * (edge < 1 ? 0.72 : 1);
                m.put(i, {k, k * 0.995, k * 0.985}, depth - (edge < 1 ? 0.014 : 0) + 0.003 * grain, 1);
                break;
            }
            case Ground::Rubble: {   // moellons : pierres inégales, cellules de Voronoï aplaties
                const int nx = qMax(2, qRound(m.w / 0.34)), ny = qMax(2, qRound(m.h / 0.20));
                const double px = u * nx, py = v * ny;
                double first = 9, second = 9;
                for (int b = -1; b <= 1; ++b)
                    for (int a = -1; a <= 1; ++a) {
                        const int gx = int(std::floor(px)) + a, gy = int(std::floor(py)) + b, wx = (gx % nx + nx) % nx, wy = (gy % ny + ny) % ny;
                        const double qx = gx + 0.2 + 0.6 * hash(wx, wy, 11) + (gy & 1 ? 0.5 : 0) * 0, qy = gy + 0.25 + 0.5 * hash(wx, wy, 12), d = qMax(qAbs(px - qx) * 1.05, qAbs(py - qy)) * 0.6 + 0.4 * qHypot(px - qx, py - qy);
                        if (d < first) { second = first; first = d; ci = wx; cj = wy; } else if (d < second) second = d;
                    }
                const double gap = qBound(0.0, (second - first) / 0.13, 1.0), k = stain * (0.72 + 0.46 * hash(ci, cj, 13)) * (1 + 0.16 * grain), warm = 0.06 * (hash(ci, cj, 14) - 0.5);
                m.put(i, Color{k * (1 + warm), k, k * (1 - warm)} * (0.86 + 0.14 * gap), depth - 0.022 * (1 - gap) + 0.012 * hash(ci, cj, 15) + 0.006 * grain, 1);
                break;
            }
            case Ground::Brick: {
                block(0.225, 0.075, 0.006, 0.5, edge, ci, cj);
                const double k = stain * (0.80 + 0.36 * hash(ci, cj, 17)) * (1 + 0.14 * grain);
                if (edge < 1) m.put(i, {0.50, 0.47, 0.42}, depth - 0.008, 0); else m.put(i, {k, k * (0.96 + 0.06 * hash(ci, cj, 18)), k}, depth + 0.003 * grain, 1);
                break;
            }
            case Ground::Panels: {
                block(m.w, m.h, 0.014, 0, edge, ci, cj);
                const double k = stain * (1 + 0.08 * grain) * (edge < 1 ? 0.6 : 1);
                m.put(i, {k, k, k}, depth - (edge < 1 ? 0.02 : 0), 1);
                break;
            }
            case Ground::Ribs: {
                const int ribs = qRound(m.w / 0.25);
                const double p = u * ribs - std::floor(u * ribs), up = qBound(0.0, (qMin(p, 1 - p) - 0.14) / 0.10, 1.0), k = (0.95 + 0.08 * noise(u * ribs, v * 2, ribs, 2, 21)) * (0.94 + 0.10 * noise(u * bx * 9, v * by, bx * 9, by, 22));
                m.put(i, {k, k, k}, depth + 0.035 * up, 1);
                break;
            }
            case Ground::Planks: case Ground::Siding: {
                const bool lying = kind == Ground::Siding;
                const int count = qRound((lying ? m.h / 0.135 : m.w / 0.17));
                const double t = (lying ? v : u) * count, f = t - std::floor(t), fibre = noise(lying ? u * 5 : u * count * 7, lying ? v * count * 7 : v * 5, lying ? 5 : count * 7, lying ? count * 7 : 5, 23), k = (0.90 + 0.14 * hash(int(t), 3, 24)) * ((lying ? 0.96 : 0.82) + (lying ? 0.07 : 0.32) * fibre);
                const bool gap = lying ? f > 0.93 : f < 0.06;
                m.put(i, Color{k, k, k} * (gap ? 0.55 : 1), depth + (lying ? 0.020 * (1 - f) : gap ? -0.02 : 0) + 0.002 * fibre, 1);
                break;
            }
            case Ground::Tiles: {
                block(0.227, 0.06, 0.005, 0.5, edge, ci, cj);
                const double k = 0.93 + 0.12 * hash(ci, cj, 27);
                if (edge < 1) m.put(i, {0.55, 0.54, 0.52}, depth - 0.004, 0.4); else m.put(i, {k, k, k}, depth, 1);
                break;
            }
        }
    });
}

constexpr Color kWhiteFrame{0.72, 0.71, 0.68}, kDarkFrame{0.06, 0.065, 0.07}, kOak{0.16, 0.085, 0.04}, kPale{0.62, 0.57, 0.47}, kPaleGlass{0.055, 0.07, 0.08};

/** @brief Fenêtre : retrait, dormant, petits bois, vitres et parfois un rideau. @p arch monte le haut en arc (m). */
void window(Wall& m, double x, double y, double w, double h, double deep, const Color& frame, int columns, int rows, double arch = 0, double bar = 0.05, bool curtain = true) {
    const auto roof = [&](double px) { const double t = (px - x) / (w / 2); return y + h - arch + arch * qSqrt(qMax(0.0, 1 - t * t)); };
    m.each(x - w / 2, y, x + w / 2, y + h, [&](double px, double py, qsizetype i) {
        const double top = arch > 0 ? roof(px) : y + h;
        if (py > top) return;
        const double u = (px - x + w / 2) / w, v = (py - y) / h, side = qMin(qMin(px - x + w / 2, x + w / 2 - px), qMin(py - y, top - py));
        const double cu = u * columns - std::floor(u * columns), cv = v * rows - std::floor(v * rows), across = qMin(cu, 1 - cu) * w / columns, along = qMin(cv, 1 - cv) * h / rows;
        if (side < bar || across < bar * 0.55 || along < bar * 0.35) { m.put(i, frame, -deep + (side < bar ? 0.045 : 0.025), 0); return; }
        const double fold = 0.5 + 0.5 * qSin(px * 55 + 2 * qSin(py * 2)), veil = curtain && (u < 0.24 || u > 0.76) ? 0.16 + 0.10 * fold : 0;
        m.put(i, {kPaleGlass.r + veil, kPaleGlass.g + veil, kPaleGlass.b + veil * 0.92}, -deep, 0, 1);
    });
}
/** @brief Encadrement d'une ouverture, puis appui. */
void surround(Wall& m, double x, double y, double w, double h, double border, const Color& c, double out, double tinted, bool sill = true) {
    m.rect(x - w / 2 - border, y, x - w / 2, y + h + border, c, out, tinted);
    m.rect(x + w / 2, y, x + w / 2 + border, y + h + border, c, out, tinted);
    m.rect(x - w / 2, y + h, x + w / 2, y + h + border, c, out, tinted);
    if (sill) m.rect(x - w / 2 - border - 0.05, y - 0.09, x + w / 2 + border + 0.05, y, c, out + 0.07, tinted);
}
/** @brief Volet à lames, ouvert contre le mur. */
void shutter(Wall& m, double x, double y, double w, double h, const Color& c) {
    m.each(x, y, x + w, y + h, [&](double px, double py, qsizetype i) {
        const double side = qMin(qMin(px - x, x + w - px), qMin(py - y, y + h - py)), f = (py - y) / 0.055 - std::floor((py - y) / 0.055);
        if (side < 0.05 || qAbs(py - y - h * 0.5) < 0.035) m.put(i, c, 0.05, 0); else m.put(i, c * (0.72 + 0.35 * f), 0.028 + 0.016 * f, 0);
    });
}
/** @brief Porte à panneaux. */
void door(Wall& m, double x, double w, double h, const Color& c, double deep, bool transom) {
    m.each(x - w / 2, 0, x + w / 2, h, [&](double px, double py, qsizetype i) {
        const double u = (px - x + w / 2) / w, leaf = w > 1.3 ? qAbs(u - 0.5) * 2 : u, top = transom ? h - 0.45 : h;
        if (transom && py > top + 0.05) { m.put(i, kPaleGlass, -deep, 0, 1); return; }
        const double pv = py / top * 3 - std::floor(py / top * 3), in = qMin(qMin(leaf, 1 - leaf) * 1.6, qMin(pv, 1 - pv));
        m.put(i, c * (in > 0.17 ? 0.9 : 1.0), -deep + (in > 0.13 && in < 0.17 ? 0.004 : in >= 0.17 ? 0.012 : 0.02), 0);
    });
}
/** @brief Vitrine : bandeau d'enseigne, glaces, soubassement. */
void shopfront(Wall& m, double top, const Color& frame, const Color& sign) {
    m.rect(0, 0, m.w, top, frame, -0.02);
    m.rect(0, top - 0.55, m.w, top - 0.08, sign, 0.06);
    m.rect(0, top - 0.08, m.w, top, frame, 0.12);
    window(m, m.w / 2, 0.45, m.w - 0.24, top - 1.10, 0.12, frame, 2, 1, 0, 0.05, false);
}
/** @brief Corniche ou bandeau filant. */
void band(Wall& m, double y, double h, double out, double light = 1) { m.each(0, y, m.w, y + h, [&](double, double py, qsizetype i) { const double k = light * (0.92 + 0.10 * (py - y) / h); m.put(i, {k, k, k * 0.98}, out * (0.6 + 0.4 * (py - y) / h), 1); }); }

/** @brief Compose une travée. */
void compose(Wall& m, FacadeStyle style, FacadePart part) {
    using S = FacadeStyle;
    const double c = m.w / 2;
    const bool ground = part == GroundBay || part == GroundDoor, entry = part == GroundDoor, blank = part == BlankWall;
    switch (style) {
        case S::Render:
            cover(m, Ground::Render);
            if (ground) m.rect(0, 0, m.w, 0.35, {0.42, 0.41, 0.39}, 0.02, 0.3);
            if (blank) break;
            if (entry) { surround(m, c, 0, 1.0, 2.15, 0.10, {0.8, 0.8, 0.78}, 0.02, 0.6, false); door(m, c, 1.0, 2.15, {0.10, 0.13, 0.14}, 0.14, false); break; }
            window(m, c, 0.95, 1.25, 1.35, 0.14, kWhiteFrame, 2, 1);
            surround(m, c, 0.95, 1.25, 1.35, 0.06, {0.9, 0.9, 0.88}, 0.012, 0.7);
            break;
        case S::Shutters: {
            cover(m, Ground::Render);
            const Color wood = Color{0.20, 0.27, 0.28};
            if (ground) m.rect(0, 0, m.w, 0.45, {0.50, 0.47, 0.42}, 0.018, 0.4);
            if (blank) break;
            if (entry) { surround(m, c, 0, 1.0, 2.2, 0.15, {0.95, 0.93, 0.88}, 0.025, 0.7, false); door(m, c, 1.0, 2.2, kOak, 0.20, false); break; }
            window(m, c, 0.80, 1.0, 1.50, 0.18, kWhiteFrame, 2, 3);
            surround(m, c, 0.80, 1.0, 1.50, 0.12, {0.98, 0.95, 0.90}, 0.018, 0.7);
            shutter(m, c - 1.02, 0.80, 0.50, 1.50, wood);
            shutter(m, c + 0.52, 0.80, 0.50, 1.50, wood);
            break;
        }
        case S::Stone:
            cover(m, Ground::Rubble);
            if (blank) break;
            if (entry) { surround(m, c, 0, 1.0, 2.1, 0.20, {1.05, 1.03, 0.98}, 0.02, 0.9, false); door(m, c, 1.0, 2.1, {0.09, 0.14, 0.17}, 0.26, false); break; }
            window(m, c, 0.90, 0.95, 1.30, 0.26, kWhiteFrame, 2, 3);
            surround(m, c, 0.90, 0.95, 1.30, 0.20, {1.05, 1.03, 0.98}, 0.018, 0.9);
            break;
        case S::Brick:
            cover(m, Ground::Brick);
            if (blank) break;
            if (entry) { door(m, c, 0.95, 2.35, {0.04, 0.09, 0.07}, 0.12, true); surround(m, c, 0, 0.95, 2.35, 0.13, {0.70, 0.68, 0.62}, 0.02, 0, false); break; }
            window(m, c, 0.85, 1.05, 1.50, 0.11, kWhiteFrame, 2, 2);
            m.rect(c - 0.70, 2.35, c + 0.70, 2.55, {0.62, 0.59, 0.53}, 0.015);
            m.rect(c - 0.64, 0.76, c + 0.64, 0.85, {0.60, 0.58, 0.53}, 0.06);
            break;
        case S::HalfTimber: {
            cover(m, Ground::Render);
            const Color beam{0.10, 0.055, 0.032};
            const auto oblique = [&](double x0, double y0, double x1, double y1) {
                const double l = qHypot(x1 - x0, y1 - y0);
                m.each(qMin(x0, x1) - 0.1, qMin(y0, y1), qMax(x0, x1) + 0.1, qMax(y0, y1), [&](double x, double y, qsizetype i) {
                    if (qAbs((x - x0) * (y1 - y0) - (y - y0) * (x1 - x0)) / l < 0.075) m.put(i, beam * (0.85 + 0.3 * noise(x * 30, y * 5, 1000, 1000, 31)), 0.022, 0);
                });
            };
            if (ground) { cover(m, Ground::Rubble, 0, 0.55, 0.02); }
            oblique(0.10, 0.18, 0.62, m.h - 0.2);
            oblique(m.w - 0.10, 0.18, m.w - 0.62, m.h - 0.2);
            if (blank) { oblique(0.8, 0.2, m.w - 0.8, m.h - 0.2); oblique(m.w - 0.8, 0.2, 0.8, m.h - 0.2); }
            for (double x : {0.0, c - 0.68, c + 0.52, m.w - 0.16}) m.rect(x, 0, x + 0.16, m.h, beam, 0.028);
            for (double y : {m.h - 0.20, 0.78}) m.rect(0, y, m.w, y + 0.17, beam, 0.03);
            if (!ground) m.rect(0, 0, m.w, 0.16, beam, 0.05);
            if (blank) break;
            if (entry) door(m, c, 0.95, 2.1, kOak, 0.08, false); else window(m, c, 0.95, 0.98, 1.20, 0.06, kWhiteFrame, 2, 3);
            break;
        }
        case S::Haussmann:
            cover(m, Ground::Ashlar);
            if (blank) { cover(m, Ground::Render); break; }
            if (ground) {
                if (entry) { shopfront(m, m.h - 0.25, {0.05, 0.075, 0.065}, {0.09, 0.055, 0.03}); band(m, m.h - 0.25, 0.25, 0.10); break; }
                for (int k = 0; k < 6; ++k) m.rect(0, 0.5 * k + 0.47, m.w, 0.5 * k + 0.50, {0.5, 0.48, 0.44}, -0.03, 0.8);   // refends
                window(m, c, 0.55, 1.15, 2.05, 0.28, kWhiteFrame, 2, 3);
                band(m, m.h - 0.25, 0.25, 0.12);
                break;
            }
            window(m, c, 0.10, 1.12, 2.35, 0.27, kWhiteFrame, 2, 4);
            surround(m, c, 0.10, 1.12, 2.35, 0.16, {1.02, 1.01, 0.98}, 0.05, 1, false);
            band(m, 2.70, 0.13, 0.10);
            m.rect(c - 0.10, 2.45, c + 0.10, 2.74, {1.02, 1.0, 0.97}, 0.13, 1);   // clef
            m.rect(0, 0, m.w, 0.12, kPale, 0.17, 0.8);   // dalle du balcon ; le garde-corps, ajouré, est dessiné par building.frag
            break;
        case S::Concrete:
            cover(m, Ground::Panels);
            if (blank) break;
            if (entry) { m.rect(c - 1.2, 0, c + 1.2, 2.45, {0.30, 0.30, 0.29}, -0.10); window(m, c, 0.02, 1.9, 2.30, 0.18, kDarkFrame, 2, 1, 0, 0.05, false); m.rect(c - 1.35, 2.45, c + 1.35, 2.62, {0.6, 0.6, 0.58}, 0.17, 0.4); break; }
            window(m, 0.98, 0.90, 1.45, 1.35, 0.13, kWhiteFrame, 2, 1);
            m.rect(0.25, 0.80, 1.71, 0.90, {0.8, 0.8, 0.78}, 0.05, 0.7);
            if (!ground) {   // loggia : fond sombre, garde-corps plein
                window(m, 2.42, 0.10, 1.20, 2.20, 0.27, kWhiteFrame, 2, 1);
                m.rect(1.80, 0.0, 3.05, 0.95, {0.86, 0.86, 0.84}, 0.17, 0.75);
                m.rect(1.80, 0.95, 3.05, 1.0, {0.35, 0.36, 0.37}, 0.18);
            } else window(m, 2.42, 0.90, 0.95, 1.35, 0.13, kWhiteFrame, 1, 1);
            break;
        case S::Modern:
            cover(m, Ground::Render);
            m.rect(0, m.h - 0.03, m.w, m.h, {0.45, 0.45, 0.45}, -0.015, 0.6);
            if (blank) break;
            if (entry) { window(m, c, 0.02, 2.4, 2.40, 0.20, kDarkFrame, 3, 1, 0, 0.05, false); m.rect(c - 1.3, 2.45, c + 1.3, 2.58, {0.10, 0.10, 0.11}, 0.17); break; }
            m.rect(0.20, 0, 2.55, 2.48, {0.34, 0.24, 0.16}, -0.10);   // fond bois de la loggia
            window(m, 1.38, 0.05, 2.0, 2.25, 0.24, kDarkFrame, 2, 1);
            window(m, 3.0, 0.75, 0.50, 1.60, 0.14, kDarkFrame, 1, 1);
            if (!ground) {
                m.rect(0.12, -0.02, 2.63, 0.12, {0.82, 0.82, 0.80}, 0.17, 0.8);
                m.each(0.15, 0.12, 2.60, 1.08, [&](double, double y, qsizetype i) {   // verre dépoli du garde-corps
                    if (y > 1.03) { m.put(i, kDarkFrame, 0.17, 0); return; }
                    m.rgb[i * 3] = m.rgb[i * 3] * 0.55f + 0.17f; m.rgb[i * 3 + 1] = m.rgb[i * 3 + 1] * 0.55f + 0.20f; m.rgb[i * 3 + 2] = m.rgb[i * 3 + 2] * 0.55f + 0.21f;
                    m.glass[i] = 0.55f; m.paint[i] = 0; m.z[i] = 0.15f;
                });
            }
            break;
        case S::Glass:
            m.rect(0, 0, m.w, m.h, {0.10, 0.12, 0.14}, -0.03);
            if (blank) { cover(m, Ground::Panels); break; }
            window(m, m.w * 0.25, entry ? 0.02 : 0.02, m.w / 2, m.h - 0.75, 0.05, kDarkFrame, 1, 1, 0, 0.035, false);
            window(m, m.w * 0.75, entry ? 0.02 : 0.02, m.w / 2, m.h - 0.75, 0.05, kDarkFrame, 1, 1, 0, 0.035, false);
            m.each(0, m.h - 0.72, m.w, m.h - 0.03, [&](double, double, qsizetype i) { m.put(i, {0.20, 0.23, 0.26}, -0.04, 0.35, 0.7); });   // allège opaque
            for (double x : {0.0, m.w / 2 - 0.03, m.w - 0.03}) m.rect(x, 0, x + (x > 0 && x < m.w - 0.1 ? 0.06 : 0.03), m.h, {0.45, 0.47, 0.49}, 0.05, 0.4);
            if (entry) { door(m, c, 2.0, 2.5, {0.09, 0.10, 0.11}, 0.05, false); window(m, c, 0.02, 1.9, 2.4, 0.06, {0.5, 0.52, 0.54}, 2, 1, 0, 0.05, false); }
            break;
        case S::Metal:
            cover(m, Ground::Ribs);
            if (ground) cover(m, Ground::Panels, 0, 0.7, 0.03);
            if (entry) {   // porte sectionnelle
                m.each(c - 1.75, 0, c + 1.75, 3.9, [&](double x, double y, qsizetype i) { const double f = y / 0.55 - std::floor(y / 0.55); const double k = 0.60 + 0.05 * f; m.put(i, {k, k, k}, -0.07 + (f < 0.05 ? -0.015 : 0), qAbs(x - c) > 1.68 ? 0.8 : 0); });
            } else if (part == UpperBay) m.each(0.1, 1.6, m.w - 0.1, 2.9, [&](double, double, qsizetype i) { m.put(i, {0.52, 0.56, 0.57}, 0.0, 0, 0.45); });   // éclairage filant
            break;
        case S::Barn:
            if (ground) cover(m, Ground::Rubble, 0, 1.2, 0.03);
            cover(m, Ground::Planks, ground ? 1.2 : 0);
            if (entry) {
                m.each(c - 1.6, 0, c + 1.6, 3.4, [&](double x, double, qsizetype i) { const double f = x / 0.22 - std::floor(x / 0.22), k = 0.75 + 0.25 * hash(int(std::floor(x / 0.22)), 1, 41); m.put(i, Color{0.62, 0.60, 0.58} * (f < 0.07 ? 0.4 : k), -0.05, 0.8); });
                m.rect(c - 0.03, 0, c + 0.03, 3.4, {0.05, 0.04, 0.03}, -0.09);
                for (double y : {0.5, 2.6}) m.rect(c - 1.6, y, c + 1.6, y + 0.20, {0.5, 0.48, 0.45}, -0.02, 0.8);
            } else if (part == UpperBay) window(m, c, 1.4, 1.0, 0.9, 0.08, kOak, 2, 2, 0, 0.06, false);
            break;
        case S::Church:
            cover(m, Ground::Ashlar);
            if (!blank) {
                for (double x : {0.0, m.w - 0.45}) m.rect(x, 0, x + 0.45, m.h * 0.86, {0.97, 0.96, 0.94}, 0.17, 1);   // contreforts, à cheval sur deux travées
                if (entry) {
                    m.each(c - 1.5, 0, c + 1.5, 4.9, [&](double x, double y, qsizetype i) { const double r = qHypot(x - c, qMax(0.0, y - 3.4)); if (r < 1.5) { const double s = std::floor((1.5 - r) / 0.16); m.put(i, Color{0.95, 0.94, 0.91} * (0.8 + 0.1 * (int(s) & 1)), 0.05 - 0.07 * qMin(s, 3.0), 1); } });
                    m.each(c - 1.0, 0, c + 1.0, 4.4, [&](double x, double y, qsizetype i) { if (qHypot(x - c, qMax(0.0, y - 3.4)) < 0.96) { const double f = (x - c + 5) / 0.24 - std::floor((x - c + 5) / 0.24); m.put(i, kOak * (f < 0.06 || qAbs(x - c) < 0.02 ? 0.4 : 0.9), -0.22, 0); } });
                } else {   // vitrail
                    const double y0 = ground ? 3.2 : 1.2, tall = m.h - y0 - 2.0;
                    m.each(c - 0.98, y0 - 0.15, c + 0.98, y0 + tall + 0.2, [&](double x, double y, qsizetype i) { if (qHypot(x - c, qMax(0.0, y - (y0 + tall - 0.78))) < 0.98) m.put(i, {1.0, 0.99, 0.96}, 0.03, 1); });
                    window(m, c, y0, 1.56, tall, 0.26, {0.45, 0.42, 0.37}, 2, 6, 0.78, 0.05, false);
                    m.each(c - 0.78, y0, c + 0.78, y0 + tall, [&](double x, double y, qsizetype i) {
                        if (m.glass[i] < 0.5f) return;
                        const double t = hash(int(x / 0.13), int(y / 0.17), 51);
                        const Color stained = t < 0.3 ? Color{0.05, 0.07, 0.20} : t < 0.5 ? Color{0.18, 0.03, 0.03} : t < 0.7 ? Color{0.17, 0.12, 0.03} : t < 0.85 ? Color{0.03, 0.12, 0.06} : Color{0.10, 0.11, 0.12};
                        m.put(i, stained, -0.26, 0, 0.6);
                    });
                }
            }
            if (ground) m.rect(0, 0, m.w, 0.6, {0.88, 0.87, 0.84}, 0.17, 1);
            break;
        case S::Classical:
            cover(m, Ground::Ashlar);
            if (blank) break;
            for (double x : {0.0, m.w - 0.24}) m.rect(x, ground ? 0.5 : 0.25, x + 0.24, m.h - 0.45, {1.03, 1.02, 0.99}, 0.09, 1);   // pilastres
            for (double x : {0.0, m.w - 0.32}) m.rect(x, m.h - 0.62, x + 0.32, m.h - 0.42, {1.05, 1.03, 1.0}, 0.13, 1);
            if (entry) { surround(m, c, 0, 1.7, 3.3, 0.24, {1.03, 1.02, 0.99}, 0.06, 1, false); door(m, c, 1.7, 3.3, {0.07, 0.10, 0.09}, 0.26, true); }
            else {
                window(m, c, 0.75, 1.30, 2.75, 0.26, kWhiteFrame, 2, 5);
                surround(m, c, 0.75, 1.30, 2.75, 0.18, {1.03, 1.02, 0.99}, 0.05, 1);
                m.each(c - 1.0, 3.66, c + 1.0, 4.05, [&](double x, double y, qsizetype i) { if (y - 3.66 < 0.39 * (1 - qAbs(x - c)) + 0.05) m.put(i, {1.0, 0.99, 0.96}, y - 3.66 > 0.39 * (1 - qAbs(x - c)) - 0.05 || y < 3.73 ? 0.14 : 0.05, 1); });   // fronton
            }
            band(m, m.h - 0.42, 0.42, 0.15);
            if (ground) m.rect(0, 0, m.w, 0.5, {0.90, 0.89, 0.86}, 0.10, 1);
            break;
        case S::Clapboard:
            cover(m, Ground::Siding);
            if (ground) m.rect(0, 0, m.w, 0.30, {0.40, 0.39, 0.37}, 0.0);
            if (blank) break;
            if (entry) { surround(m, c, 0, 1.0, 2.15, 0.13, kWhiteFrame, 0.045, 0, false); door(m, c, 1.0, 2.15, {0.16, 0.03, 0.03}, 0.05, false); break; }
            surround(m, c, 0.85, 1.05, 1.45, 0.12, kWhiteFrame, 0.045, 0);
            window(m, c, 0.85, 1.05, 1.45, 0.05, kWhiteFrame, 2, 2);
            break;
        case S::Brownstone:
            cover(m, Ground::Brick);
            if (blank) break;
            if (ground && entry) { shopfront(m, m.h - 0.3, {0.06, 0.06, 0.065}, {0.05, 0.08, 0.13}); band(m, m.h - 0.3, 0.3, 0.12, 0.8); break; }
            window(m, c, 0.75, 1.05, 1.85, 0.14, kDarkFrame, 1, 2);
            m.rect(c - 0.72, 2.60, c + 0.72, 2.85, {0.52, 0.47, 0.40}, 0.05);
            m.rect(c - 0.68, 0.62, c + 0.68, 0.75, {0.52, 0.47, 0.40}, 0.09);
            break;
        case S::JapanHouse:
            cover(m, Ground::Tiles);
            if (ground) m.rect(0, 0, m.w, 0.40, {0.36, 0.36, 0.35}, 0.02);
            if (blank) break;
            if (entry) { door(m, c, 1.1, 2.2, {0.12, 0.10, 0.085}, 0.12, false); m.rect(c - 1.0, 2.35, c + 1.0, 2.47, {0.30, 0.30, 0.31}, 0.17); break; }
            window(m, c, ground ? 0.45 : 0.85, 1.70, ground ? 1.95 : 1.30, 0.07, {0.42, 0.43, 0.44}, 2, 1);
            m.rect(c - 0.90, 2.40, c + 0.90, 2.55, {0.55, 0.55, 0.54}, 0.09);
            break;
        case S::JapanFlats:
            cover(m, Ground::Tiles);
            if (blank) break;
            if (ground) { if (entry) shopfront(m, m.h - 0.1, {0.35, 0.36, 0.37}, {0.62, 0.60, 0.56}); else window(m, c, 0.5, 2.2, 1.9, 0.10, {0.42, 0.43, 0.44}, 2, 1); break; }
            m.rect(0.12, 0, m.w - 0.12, 2.65, {0.50, 0.49, 0.47}, -0.24, 0.6);   // fond du balcon
            window(m, c, 0.05, 2.5, 2.05, 0.27, {0.42, 0.43, 0.44}, 3, 1);
            m.rect(0.0, 0, m.w, 1.10, {0.95, 0.95, 0.94}, 0.15, 1);
            m.each(0.0, 0.0, m.w, 1.10, [&](double x, double y, qsizetype i) { const double fx = x / 0.227 - std::floor(x / 0.227), fy = y / 0.06 - std::floor(y / 0.06); if (fx < 0.03 || fy < 0.09) { m.rgb[i * 3] *= 0.8f; m.rgb[i * 3 + 1] *= 0.8f; m.rgb[i * 3 + 2] *= 0.8f; } });
            m.rect(0, 1.10, m.w, 1.16, {0.40, 0.41, 0.42}, 0.17);
            break;
        case S::Shop: case S::Count:
            cover(m, Ground::Ribs);
            if (ground && !blank) { window(m, c, 0.15, m.w - 0.3, 2.6, 0.10, kDarkFrame, entry ? 4 : 3, 1, 0, 0.05, false); m.rect(0, 2.95, m.w, 3.7, {0.24, 0.32, 0.42}, 0.10, 0.2); m.rect(0, 2.80, m.w, 2.95, {0.3, 0.3, 0.3}, 0.16); }
            break;
    }
}

/** @brief Lissage d'une grille : moyenne glissante, trois passes, proche d'une courbe en cloche. Horizontalement, la travée boucle sur elle-même. */
void soften(QList<float>& v, int n, int radius) {
    QList<float> t(v.size());
    const float scale = 1.f / float(2 * radius + 1);
    for (int pass = 0; pass < 2; ++pass) {
        for (int y = 0; y < n; ++y) {
            const qsizetype o = qsizetype(y) * n;
            double sum = 0;
            for (int k = -radius; k <= radius; ++k) sum += double(v[o + (k + n) % n]);
            for (int x = 0; x < n; ++x) { t[o + x] = float(sum) * scale; sum += double(v[o + (x + radius + 1) % n]) - double(v[o + (x - radius + n) % n]); }
        }
        for (int x = 0; x < n; ++x) {
            double sum = 0;
            for (int k = -radius; k <= radius; ++k) sum += double(t[qsizetype(qBound(0, k, n - 1)) * n + x]);
            for (int y = 0; y < n; ++y) { v[qsizetype(y) * n + x] = float(sum) * scale; sum += double(t[qsizetype(qMin(n - 1, y + radius + 1)) * n + x]) - double(t[qsizetype(qMax(0, y - radius)) * n + x]); }
        }
    }
}

} // namespace

/**
 * @details Étapes : 1. peinture à 768 points de côté  2. relief lissé sur 1 cm environ, dont viennent les pentes : une arête devient un petit arrondi qui prend la
 * lumière  3. creux assombris, par comparaison du relief avec sa moyenne alentour  4. moyenne de 3 × 3 points, en lumière linéaire pour les couleurs.
 */
FacadeCell paintFacade(FacadeStyle style, FacadePart part) {
    const FacadeModel& model = facadeModel(style);
    Wall m{double(model.bay), double(model.storey)};
    compose(m, style, part);
    constexpr int n = Wall::n, out = kFacadeCell, over = kFacadeOver;
    QList<float> round = m.z, wide = m.z;
    soften(round, n, 1);
    soften(wide, n, 14);
    FacadeCell cell;
    cell.color.resize(qsizetype(out) * out * 4);
    cell.shape.resize(qsizetype(out) * out * 4);
    const auto byte = [](double v) { return char(qBound(0, qRound(v * 255), 255)); };
    const double du = m.w / n, dv = m.h / n;
    for (int y = 0; y < out; ++y)
        for (int x = 0; x < out; ++x) {
            double c[3] = {}, high = 0, sx = 0, sy = 0, glass = 0, paint = 0;
            for (int b = 0; b < over; ++b)
                for (int a = 0; a < over; ++a) {
                    const int px = x * over + a, py = y * over + b;
                    const qsizetype i = qsizetype(py) * n + px;
                    const double hollow = qBound(0.0, double(wide[i] - m.z[i]) / 0.22, 1.0), open = 1 - 0.45 * hollow;
                    for (int k = 0; k < 3; ++k) c[k] += double(m.rgb[i * 3 + k]) * open;
                    high += double(round[i]);
                    sx += double(round[qsizetype(py) * n + (px + 1) % n] - round[qsizetype(py) * n + (px + n - 1) % n]) / (2 * du);
                    sy += double(round[qsizetype(qMax(0, py - 1)) * n + px] - round[qsizetype(qMin(n - 1, py + 1)) * n + px]) / (2 * dv);
                    glass += double(m.glass[i]);
                    paint += double(m.paint[i]);
                }
            constexpr double each = 1.0 / (over * over);
            char* p = cell.color.data() + (qsizetype(y) * out + x) * 4;
            for (int k = 0; k < 3; ++k) {
                const double v = qBound(0.0, c[k] * each / 1.2, 1.0);   // marge : une teinte peut dépasser 1
                p[k] = byte(v <= 0.0031308 ? v * 12.92 : 1.055 * qPow(v, 1 / 2.4) - 0.055);
            }
            p[3] = byte(kFacadeFront + high * each / kFacadeDepth);
            char* q = cell.shape.data() + (qsizetype(y) * out + x) * 4;
            const auto slope = [](double s) { return s / qSqrt(1 + s * s); };
            q[0] = byte(0.5 - 0.5 * slope(sx * each));
            q[1] = byte(0.5 - 0.5 * slope(sy * each));
            q[2] = byte(glass * each);
            q[3] = byte(paint * each);
        }
    return cell;
}

} // namespace gf
