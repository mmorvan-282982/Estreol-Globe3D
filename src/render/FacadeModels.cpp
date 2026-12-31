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
        case S::Shop: default:
            cover(m, Ground::Ribs);
            if (ground && !blank) { window(m, c, 0.15, m.w - 0.3, 2.6, 0.10, kDarkFrame, entry ? 4 : 3, 1, 0, 0.05, false); m.rect(0, 2.95, m.w, 3.7, {0.24, 0.32, 0.42}, 0.10, 0.2); m.rect(0, 2.80, m.w, 2.95, {0.3, 0.3, 0.3}, 0.16); }
            break;
    }
}

// ---- Monuments ----

/** @brief Distance (m) d'un point au bord d'une baie en arc, positive à l'intérieur. @p x et @p y partent du centre de la naissance de l'arc ; @p r = @p half donne un plein cintre, plus grand un arc brisé. */
double archway(double x, double y, double half, double r) { return y <= 0 ? half - qAbs(x) : r - qHypot(qAbs(x) + r - half, y); }
/** @brief Applique f(x, y, indice, distance au bord) dans une baie en arc élargie de @p border. */
template <class F>
void arch(Wall& m, double x, double y0, double spring, double half, double r, double border, const F& f) {
    const double rise = qSqrt(qMax(0.0, r * r - (r - half) * (r - half)));
    m.each(x - half - border, y0, x + half + border, spring + rise + border * 2, [&](double px, double py, qsizetype i) {
        const double d = archway(px - x, py - spring, half, r);
        if (d > -border) f(px, py, i, d);
    });
}
/** @brief Pierre : grain et légère variation d'un bloc à l'autre, à la teinte du bâtiment. */
Color stone(double x, double y, double light) {
    const double k = light * (0.93 + 0.10 * noise(x * 9, y * 9, 4096, 4096, 61) + 0.05 * noise(x * 40, y * 40, 4096, 4096, 62));
    return {k, k * 0.992, k * 0.975};
}
/** @brief Moulure filante à profil : bandeau, gorge, larmier. */
void cornice(Wall& m, double y, double h, double out, double light = 1) {
    m.each(0, y, m.w, y + h, [&](double x, double py, qsizetype i) {
        const double t = (py - y) / h, step = t < 0.22 ? 0.35 : t < 0.34 ? 0.25 : t < 0.70 ? 0.45 + 0.35 * (t - 0.34) / 0.36 : 1.0;
        m.put(i, stone(x, py, light * (t > 0.92 ? 0.86 : 1)), out * step, 1);
    });
}
/** @brief Colonne ou demi-colonne ronde, cannelée si @p flutes n'est pas nul. */
void column(Wall& m, double x, double y0, double y1, double radius, double base, double out, int flutes, double light = 1) {
    m.each(x - radius, y0, x + radius, y1, [&](double px, double py, qsizetype i) {
        const double t = (py - y0) / (y1 - y0), r = radius * (1 - 0.14 * t * t), u = (px - x) / r;
        if (qAbs(u) >= 1) return;
        const double groove = flutes ? 0.5 + 0.5 * qCos(qAsin(u) * 2 * flutes) : 0;
        m.put(i, stone(px, py, light * (1.02 - 0.16 * groove)), base + (out - base) * qSqrt(1 - u * u) - 0.035 * groove, 1);
    });
}
/** @brief Vitrail : verres de couleur sertis de plomb. */
void stained(Wall& m, qsizetype i, double x, double y, double depth) {
    const double u = x / 0.17 + 0.5 * qSin(y * 4.1), v = y / 0.23, fu = u - std::floor(u), fv = v - std::floor(v), t = hash(int(std::floor(u)), int(std::floor(v)), 71), k = 0.75 + 0.5 * hash(int(std::floor(u)), int(std::floor(v)), 72);
    if (qMin(qMin(fu, 1 - fu) * 0.17, qMin(fv, 1 - fv) * 0.23) < 0.012) { m.put(i, {0.02, 0.02, 0.022}, depth + 0.015, 0); return; }
    const Color c = t < 0.42 ? Color{0.035, 0.065, 0.24} : t < 0.64 ? Color{0.22, 0.025, 0.03} : t < 0.76 ? Color{0.24, 0.15, 0.03} : t < 0.88 ? Color{0.03, 0.13, 0.07} : Color{0.12, 0.13, 0.15};
    m.put(i, c * k, depth, 0, 0.55);
}
/** @brief Rose ou oculus polylobé : anneau de pierre, lobes de vitrail. */
void oculus(Wall& m, double x, double y, double radius, int lobes, double front, double back) {
    m.each(x - radius, y - radius, x + radius, y + radius, [&](double px, double py, qsizetype i) {
        const double dx = px - x, dy = py - y, r = qHypot(dx, dy);
        if (r > radius) return;
        const double sector = 2 * kPi / lobes, a = std::atan2(dy, dx) - kPi / 2, turned = a - sector * std::round(a / sector), ring = radius * 0.50;
        const bool open = r < radius * 0.22 || qHypot(r * qCos(turned) - ring, r * qSin(turned)) < qMin(radius * 0.36, ring * qSin(sector / 2) * 0.90);
        if (open) stained(m, i, px, py, back); else m.put(i, stone(px, py, 0.98), front - 0.05 * qBound(0.0, (radius - r) / 0.08, 1.0), 1);
    });
}

/** @brief Gothique : contreforts à pinacle, grandes verrières à remplage, portail à voussures, galerie haute. */
void gothic(Wall& m, FacadePart part) {
    const double c = m.w / 2;
    cover(m, Ground::Ashlar);
    if (part == BlankWall) { cornice(m, 0, 0.35, 0.16); cornice(m, 6.2, 0.22, 0.09); return; }
    const auto buttress = [&](double top) {
        for (double x : {0.0, m.w})
            m.each(x - 0.56, 0, x + 0.56, top, [&](double px, double py, qsizetype i) {
                const double d = qAbs(px - x), slim = py > 5.6 ? 0.44 : 0.56, bevel = py > 5.2 && py < 5.6 ? (5.6 - py) / 0.4 : py <= 5.2 ? 1.0 : 0.0;
                if (d > slim) return;
                const double course = py / 0.42 - std::floor(py / 0.42);
                m.put(i, stone(px, py, course < 0.03 ? 0.75 : 1.0), 0.32 + 0.14 * bevel - (course < 0.03 ? 0.012 : 0), 1);
            });
        // Pinacle : flèche mince à crochets.
        for (double x : {0.0, m.w})
            m.each(x - 0.60, top - 0.1, x + 0.60, m.h, [&](double px, double py, qsizetype i) {
                const double t = (py - top) / (m.h - top), d = qAbs(px - x), hook = std::fmod(py, 0.34) < 0.15 ? 0.09 : 0.0;
                if (d < 0.46 * (1 - t) + hook * (1 - t * 0.6)) m.put(i, stone(px, py, 1.03), 0.30 + 0.14 * qMax(0.0, 1 - d / 0.46), 1);
            });
    };
    // Verrière : ébrasement mouluré, deux lancettes, oculus, meneaux.
    const auto stainedWindow = [&](double y0, double spring, double half) {
        const double r = half * 2, back = -0.62, stoneAt = -0.40;
        arch(m, c, y0 - 0.2, spring, half, r, 0.40, [&](double x, double y, qsizetype i, double d) {
            if (y < y0 && d > 0) { m.put(i, stone(x, y, 1.0), 0.10 - 0.5 * qMax(0.0, y - y0 + 0.2), 1); return; }
            if (d <= 0) { const double t = -d / 0.40; m.put(i, stone(x, y, 1.03), t > 0.72 ? 0.18 : t > 0.45 ? 0.06 : t > 0.22 ? 0.12 : 0.02, 1); return; }   // archivolte
            if (d < 0.30) { const int s = int(d / 0.10); m.put(i, stone(x, y, 1.0 - 0.05 * s), -0.06 - 0.13 * s + 0.05 * qSin(d / 0.10 * 2 * kPi), 1); return; }   // colonnettes de l'ébrasement
            const double sub = (half - 0.30) / 2, mid = qAbs(qAbs(x - c) - sub), low = spring - 0.55, inner = archway(mid, y - low, sub, sub * 2);
            const double bar = qMin(d - 0.30, qAbs(x - c));   // cadre et meneau central
            if (bar < 0.065 && (d < 0.365 || y < low + sub)) { m.put(i, stone(x, y, 1.0), stoneAt + 0.05, 1); return; }
            if (inner > 0.075) { if (mid < 0.03 || std::fmod(y, 1.15) < 0.035) m.put(i, stone(x, y, 0.92), stoneAt - 0.07, 1); else stained(m, i, x, y, back); return; }
            m.put(i, stone(x, y, 0.98), stoneAt, 1);
        });
        oculus(m, c, spring + half * 0.72, half * 0.42, 6, stoneAt + 0.04, back);
    };
    if (part == GroundDoor) {
        const double spring = 4.3, half = 2.0;
        arch(m, c, 0, spring, half, half * 1.75, 0.12, [&](double x, double y, qsizetype i, double d) {
            if (d < 0) { m.put(i, stone(x, y, 1.04), 0.22, 1); return; }
            if (d < 0.90) {   // cinq voussures peuplées de statuettes ; statues-colonnes dans les ébrasements
                const int s = int(d / 0.18);
                const double f = d / 0.18 - s, along = y <= spring ? y : spring + std::atan2(y - spring, qAbs(x - c) + 1e-6) * half, bead = std::fmod(along + s * 0.21, 0.46) / 0.46;
                double k = 1.0 - 0.05 * s, z = 0.10 - 0.13 * s + 0.07 * qSin(f * kPi);
                if (s & 1 && y > spring) { z += 0.07 * qSqrt(qMax(0.0, 1 - qPow((bead - 0.5) / 0.40, 2))); if (bead < 0.08) k *= 0.6; }
                if (y > 1.3 && y < spring - 0.35 && !(s & 1)) { const double t = (y - 1.3) / (spring - 1.65), head = t > 0.86 ? 0.55 : 1; z += 0.09 * head * qSin(f * kPi); k *= 0.92 + 0.14 * noise(f * 5, y * 7, 64, 64, 77); }
                m.put(i, stone(x, y, k), z, 1);
                return;
            }
            const double z = -0.58;
            if (y > 3.75) {   // tympan : registres de figures
                const double row = std::fmod(y - 3.75, 0.62) / 0.62, cell = x / 0.24, f = cell - std::floor(cell), figure = qMax(0.0, 1 - qPow((f - 0.5) / 0.42, 2)) * (row > 0.12 && row < 0.90 ? 1 : 0);
                m.put(i, stone(x, y, row < 0.10 ? 1.05 : 0.82 + 0.20 * figure), z + (row < 0.10 ? 0.12 : 0.11 * figure * (0.7 + 0.3 * hash(int(std::floor(cell)), int(y / 0.62), 78))), 1);
                return;
            }
            if (qAbs(x - c) < 0.14) { m.put(i, stone(x, y, 1.0), z + 0.16, 1); return; }   // trumeau
            const double p = x / 0.19, f = p - std::floor(p), scroll = qAbs(std::fmod(y, 1.2) - 0.6);
            if (scroll < 0.05 + 0.03 * qSin(x * 22)) m.put(i, {0.035, 0.034, 0.036}, z + 0.04, 0); else m.put(i, Color{0.17, 0.055, 0.035} * (f < 0.07 ? 0.45 : 0.85 + 0.25 * hash(int(std::floor(p)), 3, 79)), z, 0);
        });
        for (double s : {-1.0, 1.0})   // gâble au-dessus du portail
            m.each(0.2, 7.0, m.w - 0.2, m.h - 0.35, [&](double x, double y, qsizetype i) { const double line = (m.h - 0.5 - y) * 0.86, d = s * (x - c) - line; if (qAbs(d) < 0.10 || (d > 0 && d < 0.22 && std::fmod(y, 0.36) < 0.16)) m.put(i, stone(x, y, 1.04), 0.26, 1); });
        buttress(8.2);
        cornice(m, 0, 0.45, 0.20);
        return;
    }
    if (part == CrownBay) {
        // Galerie ajourée d'arcs trilobés, corniche feuillagée, balustrade.
        cornice(m, 0, 0.35, 0.22);
        constexpr int kBays = 4;
        for (int k = 0; k < kBays; ++k) {
            const double x = (k + 0.5) * m.w / kBays, half = 0.46;
            arch(m, x, 0.75, 4.6, half, half * 2, 0.15, [&](double px, double py, qsizetype i, double d) {
                if (d < 0) { m.put(i, stone(px, py, 1.03), 0.14, 1); return; }
                const double lobe = qMin(qHypot(px - x, py - 4.95), qHypot(qAbs(px - x) - 0.20, py - 4.60));
                if (py > 4.45 && lobe > 0.24) { m.put(i, stone(px, py, 0.96), -0.10, 1); return; }
                const double slat = std::fmod(py, 0.42) / 0.42;   // abat-son
                m.put(i, Color{0.075, 0.070, 0.065} * (0.5 + slat), -0.62 + 0.22 * (1 - slat), 0);
            });
        }
        for (int k = 0; k <= kBays; ++k) column(m, k * m.w / kBays, 0.6, 4.5, 0.11, 0.0, 0.26, 0, 1.04);
        m.each(0, 6.35, m.w, 6.80, [&](double x, double y, qsizetype i) { const double f = std::fmod(x, 0.52) / 0.52 - 0.5, leaf = qMax(0.0, 1 - 5 * f * f) * (0.6 + 0.4 * qSin(y * 14)); m.put(i, stone(x, y, 0.86 + 0.18 * leaf), 0.10 + 0.14 * leaf, 1); });
        cornice(m, 6.80, 0.45, 0.42);
        m.each(0, 7.25, m.w, 9.15, [&](double x, double y, qsizetype i) {
            const double pitch = m.w / 6, dx = std::fmod(x, pitch) - pitch / 2, dy = y - 8.18, r = qHypot(dx, dy), four = qMin(qHypot(qAbs(dx) - 0.15, dy), qHypot(dx, qAbs(dy) - 0.15));
            if (y < 7.45 || y > 8.88) { m.put(i, stone(x, y, 1.03), 0.36, 1); return; }
            if (r < 0.40 ? four < 0.16 : qAbs(dx) < 0.30 && qAbs(dy) > 0.46) { m.put(i, {0.10, 0.105, 0.11}, -0.45, 0.15); return; }
            m.put(i, stone(x, y, 1.0), 0.28, 1);
        });
        m.each(0, 9.15, m.w, m.h, [&](double x, double y, qsizetype i) { const double f = std::fmod(x, m.w / 6) / (m.w / 6) - 0.5; m.put(i, qAbs(f) < 0.5 * (m.h - y) / (m.h - 9.15) ? stone(x, y, 1.02) : Color{0.12, 0.125, 0.13}, qAbs(f) < 0.5 * (m.h - y) / (m.h - 9.15) ? 0.28 : -0.35, qAbs(f) < 0.5 * (m.h - y) / (m.h - 9.15) ? 1 : 0.15); });
        for (double x : {0.0, m.w})   // gargouilles
            m.each(x - 0.24, 6.55, x + 0.24, 7.15, [&](double px, double py, qsizetype i) { const double d = qHypot((px - x) / 0.22, (py - 6.85) / 0.28); if (d < 1) m.put(i, stone(px, py, 0.80), 0.47 * qSqrt(1 - d * d * 0.5), 1); });
        return;
    }
    const bool ground = part == GroundBay;
    stainedWindow(ground ? 3.1 : 1.5, ground ? 6.3 : 6.0, ground ? 1.35 : 1.45);
    if (ground) {
        for (int k = 0; k < 4; ++k) {   // arcature aveugle du soubassement
            const double x = 0.62 + (k + 0.5) * (m.w - 1.24) / 4;
            arch(m, x, 0.7, 1.75, 0.36, 0.60, 0.09, [&](double px, double py, qsizetype i, double d) { m.put(i, stone(px, py, d < 0 ? 1.04 : 0.90), d < 0 ? 0.10 : -0.16, 1); });
        }
        cornice(m, 2.55, 0.25, 0.16);
    } else
        for (double s : {-1.0, 1.0})   // gâble à crochets
            m.each(0.5, 6.9, m.w - 0.5, m.h - 0.1, [&](double x, double y, qsizetype i) { const double line = (m.h - 0.25 - y) * 0.80, d = s * (x - c) - line; if (qAbs(d) < 0.08 || (d > 0 && d < 0.20 && std::fmod(y, 0.36) < 0.15)) m.put(i, stone(x, y, 1.04), 0.24, 1); });
    buttress(7.6);
    cornice(m, 0, ground ? 0.55 : 0.32, 0.24);
}

/** @brief Amphithéâtre romain : arcades entre demi-colonnes, entablement ; attique plein au dernier étage. */
void arena(Wall& m, FacadePart part) {
    const double c = m.w / 2;
    // Travertin : grands blocs, veines couchées, piqûres et trous de scellement.
    m.each(0, 0, m.w, m.h, [&](double x, double y, qsizetype i) {
        const double high = m.h / 16, wide = m.w / 5;
        const int row = int(y / high);
        const double u = x / wide + (row & 1 ? 0.5 : 0), fx = (u - std::floor(u)) * wide, fy = y - row * high, joint = qMin(qMin(fx, wide - fx), qMin(fy, high - fy));
        const int col = (int(std::floor(u)) % 5 + 5) % 5;
        const double vein = noise(x / m.w * 12, y * 7, 12, 4096, 81), pit = noise(x / m.w * 90, y * 22, 90, 4096, 82), chip = 0.03 * noise(x / m.w * 30, y * 5, 30, 4096, 83);
        const double hx = fx - wide * (0.25 + 0.5 * hash(col, row, 85)), hy = fy - high * 0.5, worn = hash(col, row, 86) < 0.30 && qHypot(hx, hy) < 0.075 ? 1 : 0;
        const double k = (0.80 + 0.20 * hash(col, row, 84)) * (0.86 + 0.22 * vein) * (pit > 0.80 ? 0.72 : 1) * (joint < 0.012 + chip ? 0.62 : 1) * (worn > 0 ? 0.35 : 1);
        m.put(i, {k, k * 0.985, k * 0.95}, 0.012 * vein - (pit > 0.80 ? 0.02 : 0) - (joint < 0.012 + chip ? 0.03 : 0) - 0.12 * worn, 1);
    });
    if (part == BlankWall) { cornice(m, 9.7, 0.75, 0.30, 0.95); return; }
    if (part == CrownBay) {
        for (double x : {0.0, m.w}) { m.rect(x - 0.42, 0.9, x + 0.42, 8.6, {0.98, 0.96, 0.92}, 0.14, 1); m.rect(x - 0.54, 8.2, x + 0.54, 8.75, {1.02, 1.0, 0.96}, 0.24, 1); m.rect(x - 0.52, 0.55, x + 0.52, 0.95, {1.0, 0.98, 0.94}, 0.22, 1); }
        m.rect(c - 0.75, 3.1, c + 0.75, 5.0, {0.99, 0.97, 0.93}, 0.05, 1);
        m.each(c - 0.55, 3.3, c + 0.55, 4.8, [&](double, double y, qsizetype i) { const double k = 0.10 + 0.10 * (y - 3.3); m.put(i, {k, k * 0.94, k * 0.85}, -0.70, 0.5); });
        for (int k = 0; k < 3; ++k) { const double x = c + (k - 1) * 1.75; m.each(x - 0.24, 6.6, x + 0.24, 7.3, [&](double px, double py, qsizetype i) { m.put(i, stone(px, py, 0.97), 0.16 + 0.26 * (py - 6.6) / 0.7, 1); }); }   // consoles du vélum
        cornice(m, 0, 0.5, 0.30, 0.96);
        cornice(m, 9.1, 1.25, 0.47, 0.97);
        m.each(0, 10.35, m.w, m.h, [&](double x, double y, qsizetype i) { m.put(i, stone(x, y, 0.90), 0.02 + 0.05 * noise(x / m.w * 7, y * 4, 7, 4096, 87), 1); });
        return;
    }
    const bool ground = part != UpperBay;
    const double y0 = ground ? 0 : 1.25, spring = ground ? 4.55 : 4.75, half = 2.08;
    arch(m, c, y0, spring, half, half, 0.50, [&](double x, double y, qsizetype i, double d) {
        if (d < 0) {   // archivolte à deux fasces ; piédroit nu sous l'imposte
            if (y > spring) { const double t = -d / 0.5, a = std::atan2(y - spring, x - c) / kPi * 15; m.put(i, stone(x, y, (a - std::floor(a) < 0.03 ? 0.72 : 0.97)), t > 0.82 ? 0.15 : t > 0.42 ? 0.09 : 0.05, 1); }
            return;
        }
        // Galerie voûtée : la lumière baisse vers le fond, une seconde arcade s'y devine.
        const double deep = qBound(0.0, d / 0.62, 1.0), back = archway(x - c, y - spring + 0.35, half * 0.52, half * 0.52);
        const double k = d < 0.62 ? 0.62 - 0.30 * deep : back > 0 ? (y > spring - 0.8 ? 0.10 : 0.035) : 0.17 * (0.8 + 0.4 * noise(x * 3, y * 3, 4096, 4096, 88));
        m.put(i, {k, k * 0.93, k * 0.82}, d < 0.62 ? -0.12 - 0.58 * deep : -0.71, 0.75);
    });
    for (double s : {-1.0, 1.0}) { const double x = c + s * (half + 0.22); m.rect(x - 0.36, spring - 0.32, x + 0.36, spring + 0.04, {1.02, 1.0, 0.95}, 0.17, 1); }   // impostes
    m.each(c - 0.26, spring + half - 0.12, c + 0.26, spring + half + 0.72, [&](double x, double y, qsizetype i) { if (qAbs(x - c) < 0.17 + 0.09 * (y - spring - half + 0.12) / 0.84) m.put(i, stone(x, y, 1.0), 0.20, 1); });   // clef
    if (!ground) { m.rect(c - half, 0.55, c + half, y0, {0.93, 0.91, 0.87}, 0.02, 1); m.rect(c - half, y0 - 0.16, c + half, y0, {1.02, 1.0, 0.96}, 0.10, 1); }   // parapet
    for (double x : {0.0, m.w}) {
        m.rect(x - 0.66, 0, x + 0.66, 0.95, {0.96, 0.94, 0.90}, 0.30, 1);   // dé
        m.rect(x - 0.58, 0.95, x + 0.58, 1.22, {1.0, 0.98, 0.94}, 0.40, 1);
        column(m, x, 1.22, 7.75, 0.47, 0.04, 0.45, 0, 0.99);
        m.rect(x - 0.52, 7.62, x + 0.52, 7.78, {1.0, 0.98, 0.94}, 0.42, 1);
        m.each(x - 0.62, 7.78, x + 0.62, 8.30, [&](double px, double py, qsizetype i) {   // chapiteau : volutes à l'étage, tore au sol
            const double v = qHypot(qAbs(px - x) - 0.44, py - 8.0);
            m.put(i, stone(px, py, !ground && v < 0.17 && std::fmod(v, 0.08) < 0.03 ? 0.7 : 1.02), py > 8.18 ? 0.47 : !ground && v < 0.17 ? 0.46 : 0.36, 1);
        });
    }
    cornice(m, 8.30, 0.80, 0.24, 0.98);
    m.each(0, 9.10, m.w, 9.85, [&](double x, double y, qsizetype i) { m.put(i, stone(x, y, 0.93 - 0.10 * noise(x / m.w * 9, y, 9, 4096, 89)), 0.12, 1); });
    m.each(0, 9.85, m.w, 10.10, [&](double x, double y, qsizetype i) { const bool tooth = std::fmod(x, 0.30) < 0.18; m.put(i, stone(x, y, tooth ? 1 : 0.6), tooth ? 0.30 : 0.14, 1); });   // denticules
    cornice(m, 10.10, 0.80, 0.48, 1.0);
    if (ground) m.rect(0, 0, c - half, 0.45, {0.86, 0.84, 0.80}, 0.33, 1), m.rect(c + half, 0, m.w, 0.45, {0.86, 0.84, 0.80}, 0.33, 1);
}

/** @brief Pagode ou temple d'Extrême-Orient : poteaux laqués, claustras, consoles emboîtées, auvent de tuiles à chaque étage. */
void pagoda(Wall& m, FacadePart part) {
    const double c = m.w / 2;
    const bool ground = part == GroundBay || part == GroundDoor, crown = part == CrownBay, blank = part == BlankWall;
    constexpr Color kPlaster{0.66, 0.62, 0.52}, kDark{0.045, 0.028, 0.02}, kGilt{0.62, 0.40, 0.09}, kTile{0.115, 0.125, 0.125}, kPaint{0.04, 0.20, 0.17};
    const auto lacquer = [](double x, double y, double k) { k *= 0.90 + 0.16 * noise(x * 26, y * 3, 4096, 4096, 91); return Color{k, k, k}; };
    m.each(0, 0, m.w, m.h, [&](double x, double y, qsizetype i) { m.put(i, kPlaster * (0.92 + 0.12 * noise(x / m.w * 6, y * 2, 6, 4096, 92)), 0, 0.12); });
    const double floor = ground ? 0.55 : 0.80, head = 2.62, eave = 3.50, ridge = crown ? 4.72 : 4.90;
    const auto beam = [&](double x0, double y0, double x1, double y1, double z) { m.each(x0, y0, x1, y1, [&](double x, double y, qsizetype i) { m.put(i, lacquer(y, x, 1.0), z, 1); }); };
    if (!blank) {
        if (part == GroundDoor) {
            m.each(c - 1.15, floor, c + 1.15, head - 0.1, [&](double x, double y, qsizetype i) {
                const double f = std::fmod(x - c + 4.6, 1.15), gx = std::fmod(x, 0.23) - 0.115, gy = std::fmod(y, 0.29) - 0.145;
                if (f < 0.035 || f > 1.115) m.put(i, kDark, -0.26, 0);
                else if (qHypot(gx, gy) < 0.045) m.put(i, kGilt, -0.12, 0);   // clous dorés
                else m.put(i, lacquer(x, y, 0.80), -0.20, 1);
            });
        } else
            m.each(0.30, floor + (ground ? 0.65 : 0.05), m.w - 0.30, head - 0.12, [&](double x, double y, qsizetype i) {   // claustras devant le papier
                const double pane = (m.w - 0.60) / 3, u = std::fmod(x - 0.30, pane), side = qMin(u, pane - u), gx = std::fmod(x - 0.30, pane / 6), gy = std::fmod(y, 0.155);
                if (side < 0.055) m.put(i, lacquer(x, y, 0.95), -0.10, 1);
                else if (gx < 0.024 || gy < 0.024) m.put(i, lacquer(x, y, 0.55), -0.17, 0.8);
                else m.put(i, {0.30, 0.25, 0.16}, -0.24, 0, 0.35);
            });
        if (ground && part != GroundDoor) beam(0.2, floor, m.w - 0.2, floor + 0.62, -0.04);
    }
    beam(0, head - 0.14, m.w, head + 0.10, 0.10);
    beam(0, floor - 0.06, m.w, floor + 0.12, 0.08);
    for (double x : {0.0, m.w})
        m.each(x - 0.21, 0, x + 0.21, head + 0.28, [&](double px, double py, qsizetype i) { const double u = (px - x) / 0.21; m.put(i, lacquer(px, py, 1.0), 0.02 + 0.22 * qSqrt(qMax(0.0, 1 - u * u)), 1); });
    // Frise peinte, puis consoles emboîtées, de plus en plus saillantes.
    m.each(0, head + 0.10, m.w, head + 0.28, [&](double x, double y, qsizetype i) { const double f = std::fmod(x, m.w / 4) / (m.w / 4) - 0.5, v = (y - head - 0.19) / 0.09, d = qAbs(f) * 2.2 + qAbs(v) * 0.5; m.put(i, d < 0.35 ? kGilt : d < 0.72 ? kPaint : Color{0.05, 0.09, 0.25}, 0.06, 0); });
    for (int k = 0; k < 2; ++k)
        for (double x : {k * m.w / 2, k ? -m.w : m.w})
            for (int s = 0; s < 3; ++s) {
                const double y = head + 0.30 + s * 0.19, reach = 0.16 + 0.17 * s, z = 0.12 + 0.10 * s;
                beam(x - reach - 0.08, y, x + reach + 0.08, y + 0.10, z);
                for (double p : {-reach, 0.0, reach}) m.rect(x + p - 0.075, y + 0.10, x + p + 0.075, y + 0.19, kPaint, z + 0.05);
            }
    // Chevrons aux abouts dorés, dans l'ombre de l'auvent.
    m.each(0, eave - 0.20, m.w, eave, [&](double x, double y, qsizetype i) { const double f = std::fmod(x, m.w / 14) / (m.w / 14); if (f < 0.52) m.put(i, y < eave - 0.05 && f > 0.07 && f < 0.45 ? kGilt * 0.8 : lacquer(x, y, 0.8), 0.40, y < eave - 0.05 && f > 0.07 && f < 0.45 ? 0 : 1); else m.put(i, kDark, 0.14, 0); });
    // Tuiles : canaux et couvre-joints ronds, bord orné de disques, pente ramenée en relief.
    m.each(0, eave, m.w, ridge, [&](double x, double y, qsizetype i) {
        const double pitch = m.w / 14, f = std::fmod(x, pitch) / pitch - 0.5, t = (y - eave) / (ridge - eave), bow = t * (1.35 - 0.35 * t), roll = qSqrt(qMax(0.0, 1 - qPow(f / 0.27, 2))), lap = std::fmod(y - eave, 0.155) / 0.155;
        const double z = 0.46 - 0.44 * bow;
        if (y < eave + 0.16) {   // disques du bord
            const double r = qHypot(f * pitch, y - eave - 0.085);
            if (r < 0.078) { m.put(i, r > 0.055 || r < 0.022 ? kTile * 1.7 : kTile * 1.1, 0.475, 0.1); return; }
        }
        const double k = (0.78 + 0.34 * hash(int(x / pitch), int((y - eave) / 0.155), 93)) * (lap < 0.10 ? 0.55 : 1) * (0.62 + 0.55 * roll);
        m.put(i, kTile * (k * 1.25), z + 0.055 * roll - 0.05 + (1 - lap) * 0.018, 0.12);
    });
    m.each(0, ridge, m.w, m.h, [&](double x, double y, qsizetype i) {   // faîtage
        const double f = std::fmod(x, 0.34) / 0.34 - 0.5, r = qHypot(f * 0.34, y - (ridge + m.h) / 2);
        if (crown) m.put(i, r < 0.085 ? kGilt : kTile * 1.35, r < 0.085 ? 0.14 : 0.10, 0); else m.put(i, kTile * 1.2, 0.07, 0.1);
    });
    if (ground) {   // soubassement de pierre
        cover(m, Ground::Ashlar, 0, floor - 0.12);
        m.each(0, 0, m.w, floor - 0.06, [&](double x, double y, qsizetype i) { const double k = 0.40 * (0.9 + 0.2 * noise(x * 5, y * 5, 4096, 4096, 94)) * (std::fmod(x, m.w / 4) < 0.015 ? 0.6 : 1); m.put(i, {k, k, k * 0.96}, y > floor - 0.17 ? 0.34 : 0.28, 0); });
    } else if (!blank) {   // balustrade
        for (double y : {0.10, 0.40, 0.70}) beam(0, y, m.w, y + 0.075, 0.38);
        for (int k = 0; k <= 4; ++k) beam(k * m.w / 4 - 0.045, 0.02, k * m.w / 4 + 0.045, 0.86, 0.42);
    }
}

/** @brief Temple antique : colonnade cannelée devant la cella, architrave, triglyphes et métopes, corniche. */
void temple(Wall& m, FacadePart part) {
    const double c = m.w / 2;
    cover(m, Ground::Ashlar);
    if (part == CrownBay) {   // attique au-dessus d'un ordre
        cornice(m, 0, 0.6, 0.20);
        m.rect(0.7, 2.0, m.w - 0.7, 8.2, {0.90, 0.89, 0.86}, -0.07, 1);
        m.rect(0.95, 2.25, m.w - 0.95, 7.95, {0.97, 0.96, 0.93}, -0.02, 1);
        cornice(m, 9.6, 1.4, 0.46);
        m.each(0, 11.0, m.w, m.h, [&](double x, double y, qsizetype i) { const double f = std::fmod(x, m.w / 3) / (m.w / 3) - 0.5, r = qHypot(f * m.w / 3, (y - 11.0) * 0.75); m.put(i, stone(x, y, r < 0.5 ? 1.0 - 0.15 * (0.5 + 0.5 * qCos(std::atan2(y - 11.0, f) * 9)) : 0.85), r < 0.5 ? 0.40 : 0.05, 1); });   // antéfixes
        return;
    }
    const bool ground = part != UpperBay;
    const double foot = ground ? 0.95 : 0.25, neck = 8.55;
    if (part != BlankWall) {
        m.each(0, foot, m.w, 9.2, [&](double x, double y, qsizetype i) {   // mur de la cella, dans l'ombre du portique
            const double row = std::fmod(y, 0.62), p = x / 1.05 + (int(y / 0.62) & 1) * 0.5, k = 0.44 * (row < 0.025 || (p - std::floor(p)) < 0.02 ? 0.65 : 0.92 + 0.12 * hash(int(p), int(y / 0.62), 95)) * (1.05 - 0.45 * (y - foot) / 8);
            m.put(i, {k, k * 0.96, k * 0.90}, -0.70, 0.95);
        });
        if (part == GroundDoor) {
            m.rect(c - 1.25, foot, c + 1.25, 6.4, {0.60, 0.58, 0.54}, -0.60, 1);
            m.each(c - 0.98, foot, c + 0.98, 6.1, [&](double x, double y, qsizetype i) {   // vantaux de bronze
                const double u = qAbs(x - c), pu = std::fmod(u, 0.98) / 0.98, pv = std::fmod(y - foot, 1.03) / 1.03, edge = qMin(qMin(pu, 1 - pu), qMin(pv, 1 - pv)), boss = qHypot(pu - 0.5, pv - 0.5);
                m.put(i, u < 0.02 ? Color{0.01, 0.01, 0.01} : boss < 0.13 ? Color{0.22, 0.17, 0.08} : Color{0.085, 0.105, 0.075} * (edge > 0.13 ? 0.8 : 1.1), edge > 0.13 && edge < 0.17 ? -0.66 : -0.69, 0);
            });
        }
        for (double x : {0.0, m.w}) {
            column(m, x, foot, neck, 0.92, -0.45, 0.36, 10, 1.03);
            m.each(x - 1.02, neck - 0.28, x + 1.02, neck + 0.65, [&](double px, double py, qsizetype i) {   // chapiteau dorique
                const double t = (py - neck) / 0.32, d = qAbs(px - x);
                if (py > neck + 0.32) { m.put(i, stone(px, py, 1.05), 0.42, 1); return; }
                const double r = t < 0 ? 0.80 : 0.80 + 0.20 * qSqrt(qMin(1.0, t));
                if (d < r) m.put(i, stone(px, py, t < 0 && std::fmod(-t, 0.3) < 0.09 ? 0.7 : 1.03), -0.40 + 0.80 * qSqrt(1 - d * d / (r * r)), 1);
            });
        }
    }
    m.each(0, 9.2, m.w, 10.05, [&](double x, double y, qsizetype i) { m.put(i, stone(x, y, qAbs(x - c) < 0.012 ? 0.7 : 1.0), y > 9.93 ? 0.38 : 0.28, 1); });   // architrave
    m.each(0, 10.05, m.w, 10.95, [&](double x, double y, qsizetype i) {   // un triglyphe par colonne, un entre deux
        const double unit = m.w / 2, u = std::fmod(x + unit / 2, unit) - unit / 2, half = 0.40;
        if (qAbs(u) < half) { const double g = std::fmod(u + half, half * 2 / 3) / (half * 2 / 3), cut = qMin(g, 1 - g); m.put(i, stone(x, y, cut < 0.16 && y < 10.82 ? 0.72 : 1.02), cut < 0.16 && y < 10.82 ? 0.20 : 0.32, 1); return; }
        const double px = (x - unit / 2 - unit * std::floor(x / unit)) / 0.62, py = (y - 10.48) / 0.42, body = noise(x / m.w * 14, y * 4.5, 14, 4096, 96) * qMax(0.0, 1 - px * px * 0.9) * qMax(0.0, 1 - py * py * 0.8);   // métope sculptée
        m.put(i, stone(x, y, 0.80 + 0.28 * body), 0.05 + 0.24 * qBound(0.0, (body - 0.22) * 2.5, 1.0), 1);
    });
    cornice(m, 10.95, 0.62, 0.48, 1.03);
    m.each(0, 11.57, m.w, m.h, [&](double x, double y, qsizetype i) { const double f = std::fmod(x, m.w / 6) / (m.w / 6) - 0.5; m.put(i, stone(x, y, 0.98 - 0.12 * qMax(0.0, 1 - 12 * f * f)), 0.40 + 0.05 * qMax(0.0, 1 - 12 * f * f), 1); });
    if (ground) for (int s = 0; s < 3; ++s) m.each(0, s * 0.32, m.w, foot - (2 - s) * 0.32 + 0.0, [&](double x, double y, qsizetype i) { if (y >= s * 0.32) m.put(i, stone(x, y, std::fmod(y, 0.32) > 0.29 ? 1.08 : 0.94), 0.47 - 0.10 * s, 1); });   // degrés
}

/** @brief Art islamique : arc persan dans un cadre de faïence, moucharabieh étoilé, stalactites et merlons. */
void islamic(Wall& m, FacadePart part) {
    const double c = m.w / 2;
    cover(m, Ground::Ashlar);
    constexpr Color kBlue{0.025, 0.09, 0.30}, kTurquoise{0.05, 0.34, 0.36}, kWhite{0.72, 0.71, 0.66}, kGilt{0.55, 0.38, 0.10};
    // Étoiles à huit branches : deux carrés superposés, sur une trame régulière.
    const auto star = [](double x, double y, double pitch) {
        const double u = (x / pitch - std::floor(x / pitch) - 0.5), v = (y / pitch - std::floor(y / pitch) - 0.5);
        return qMin(qMax(qAbs(u), qAbs(v)), (qAbs(u) + qAbs(v)) * 0.7071);   // 0 au centre ; environ 0,35 à la pointe
    };
    const auto mosaic = [&](double x, double y, qsizetype i, double z, double pitch) {
        const double s = star(x, y, pitch);
        const Color t = s < 0.09 ? kGilt : s < 0.20 ? kTurquoise : s < 0.235 ? kWhite : s < 0.33 ? kBlue : s < 0.365 ? kWhite : kTurquoise * 0.8;
        m.put(i, t * (0.90 + 0.18 * noise(x * 30, y * 30, 4096, 4096, 101)), z, 0.25);
    };
    if (part == BlankWall) { cornice(m, 0, 0.4, 0.10); m.each(0, 7.6, m.w, 8.2, [&](double x, double y, qsizetype i) { mosaic(x, y, i, 0.02, m.w / 8); }); return; }
    if (part == CrownBay) {
        cornice(m, 0, 0.3, 0.12);
        m.each(0, 0.9, m.w, 3.6, [&](double x, double y, qsizetype i) { if (y < 1.05 || y > 3.45) m.put(i, stone(x, y, 1.03), 0.08, 1); else mosaic(x, y - 1.05, i, 0.0, m.w / 4); });
        for (int row = 0; row < 3; ++row) {   // stalactites : niches en encorbellement
            const int count = 8;
            const double y0 = 4.1 + row * 0.72, pitch = m.w / count, out = 0.12 + 0.13 * row;
            m.each(0, y0, m.w, y0 + 0.72, [&](double x, double y, qsizetype i) {
                const double p = x / pitch + (row & 1 ? 0.5 : 0), u = (p - std::floor(p) - 0.5) * pitch, d = archway(u, y - y0 - 0.25, pitch * 0.42, pitch * 0.62);
                m.put(i, stone(x, y, d > 0 ? 0.86 + 0.14 * qAbs(u) / pitch : 1.04), d > 0 ? out - 0.32 * qSqrt(qMin(1.0, d / (pitch * 0.42))) : out, 1);
            });
        }
        cornice(m, 6.26, 0.6, 0.48, 1.03);
        m.each(0, 6.86, m.w, m.h, [&](double x, double y, qsizetype i) {   // merlons à redents
            const double pitch = m.w / 5, u = qAbs(std::fmod(x, pitch) - pitch / 2), step = std::floor((y - 6.86) / 0.43) * 0.10;
            if (y < 7.05 || u < pitch * 0.46 - step) m.put(i, stone(x, y, 1.02), 0.30, 1); else m.put(i, {0.17, 0.19, 0.22}, -0.40, 0.1);
        });
        return;
    }
    const bool ground = part != UpperBay, entry = part == GroundDoor;
    const double half = 1.62, r = half * 1.45, spring = 4.7, y0 = ground ? 0.0 : 0.7;
    // Cadre : filet, bande d'inscription, filet.
    m.each(0.20, y0, m.w - 0.20, 8.35, [&](double x, double y, qsizetype i) {
        const double d = qMin(qMin(x - 0.20, m.w - 0.20 - x), 8.35 - y);
        if (d < 0.07 || (d > 0.44 && d < 0.52)) { m.put(i, stone(x, y, 1.05), 0.12, 1); return; }
        if (d < 0.44) {   // écriture évoquée par des hampes et des boucles, sans texte réel
            const bool top = 8.35 - y < qMin(x - 0.20, m.w - 0.20 - x);
            const double s = top ? x : y, w = (d - 0.07) / 0.37, stem = qAbs(std::fmod(s, 0.21) - 0.105), wave = qAbs(w - 0.35 - 0.16 * qSin(s * 17) - 0.08 * qSin(s * 41));
            m.put(i, (stem < 0.017 && w > 0.3 && w < 0.88) || wave < 0.07 ? kWhite : kBlue, (stem < 0.017 && w > 0.3 && w < 0.88) || wave < 0.07 ? 0.05 : 0.035, 0.2);
            return;
        }
        mosaic(x - c + m.w, y - spring, i, 0.03, 0.62);   // écoinçons
    });
    arch(m, c, y0, spring, half, r, 0.15, [&](double x, double y, qsizetype i, double d) {
        if (d < 0) { const double rope = std::fmod((y > spring ? std::atan2(y - spring, qAbs(x - c)) * half : y) + d * 1.2 + 9, 0.16) / 0.16; m.put(i, stone(x, y, rope < 0.25 ? 0.78 : 1.06), 0.13, 1); return; }   // torsade
        if (d < 0.32) { const double t = d / 0.32; m.put(i, stone(x, y, 0.98 - 0.22 * t), -0.05 - 0.60 * t, 1); return; }
        if (y > spring + 0.1) {   // demi-coupole à alvéoles
            const double row = (y - spring) / 0.36, u = x / 0.40 + (int(row) & 1) * 0.5, fu = u - std::floor(u) - 0.5, fv = row - std::floor(row), dent = qSqrt(qMax(0.0, 1 - 4 * fu * fu)) * (0.35 + 0.65 * fv);
            m.put(i, stone(x, y, 0.62 + 0.34 * dent), -0.70 + 0.22 * dent, 1);
            return;
        }
        if (y > spring - 0.12) { m.put(i, stone(x, y, 1.0), -0.50, 1); return; }
        if (entry && qAbs(x - c) < 0.95 && y < 3.5) { const double s = star(x - c + 5, y, 0.475); m.put(i, qAbs(x - c) < 0.02 ? Color{0.01, 0.01, 0.01} : s > 0.31 && s < 0.36 ? kGilt * 0.7 : Color{0.13, 0.065, 0.03}, s > 0.31 && s < 0.36 ? -0.62 : -0.66, 0); return; }
        const double s = star(x - c + 5, y, 0.40);   // moucharabieh
        if (y < y0 + 0.9) { m.put(i, stone(x, y, 0.90), -0.56, 1); return; }
        if (s < 0.045 || (s > 0.18 && s < 0.245) || s > 0.40) m.put(i, stone(x, y, 0.86), -0.58, 1); else m.put(i, {0.035, 0.040, 0.045}, -0.71, 0, 0.5);
    });
    for (double x : {0.0, m.w}) column(m, x, 0.3, 8.35, 0.15, 0.0, 0.26, 0, 1.03);
    cornice(m, 8.35, 0.65, 0.26, 1.02);
    if (ground) for (double x : {0.0, m.w}) m.rect(x - 0.62, 0, x + 0.62, 0.55, {0.86, 0.85, 0.82}, 0.20, 1);
}

/** @brief Forteresse : moellons, base en talus, archères, mâchicoulis et créneaux. */
void fortress(Wall& m, FacadePart part) {
    const double c = m.w / 2;
    cover(m, Ground::Rubble);
    m.each(0, 0, m.w, m.h, [&](double x, double y, qsizetype i) {   // assises réglées et trous de boulin
        const double k = 0.86 + 0.20 * noise(x / m.w * 4, y * 0.9, 4, 4096, 111);
        for (int q = 0; q < 3; ++q) m.rgb[i * 3 + q] *= float(k);
        const double hx = std::fmod(x, m.w / 2) - m.w / 4, hy = y - 5.2;
        if (part != CrownBay && qMax(qAbs(hx), qAbs(hy)) < 0.09) m.put(i, {0.05, 0.045, 0.04}, -0.30, 0.3);
    });
    if (part == BlankWall) return;
    if (part == CrownBay) {
        constexpr int kCorbels = 6;
        const double pitch = m.w / kCorbels;
        m.each(0, 1.5, m.w, 3.0, [&](double x, double y, qsizetype i) {   // consoles à ressauts, arceaux entre elles
            const double u = std::fmod(x + pitch / 2, pitch) - pitch / 2, step = std::floor((y - 1.5) / 0.32) * 0.115;
            if (qAbs(u) < 0.17 && y < 2.75) { m.put(i, stone(x, y, std::fmod(y - 1.5, 0.32) < 0.03 ? 0.7 : 1.02), 0.08 + step, 1); return; }
            const double gap = std::fmod(x, pitch) - pitch / 2;
            if (y > 2.35) { const double d = archway(gap, y - 2.45, pitch / 2 - 0.17, pitch / 2 - 0.17); if (d < 0) m.put(i, stone(x, y, 1.0), 0.42, 1); else m.put(i, {0.06, 0.055, 0.05}, 0.02, 0.5); }
        });
        m.each(0, 3.0, m.w, m.h, [&](double x, double y, qsizetype i) {
            const double unit = m.w / 2, u = qAbs(std::fmod(x, unit) - unit / 2), row = std::fmod(y - 3.0, 0.36), joint = std::fmod(x + (int((y - 3.0) / 0.36) & 1) * 0.31, 0.625);
            if (y > 4.25 && u > 0.78) { m.put(i, {0.16, 0.18, 0.21}, -0.55, 0.1); return; }   // créneau : le jour derrière
            if (u < 0.045 && y > 4.4 && y < 5.4) { m.put(i, {0.03, 0.03, 0.03}, -0.20, 0.2); return; }
            const bool cap = y > m.h - 0.22 || (y > 4.03 && y < 4.25 && u > 0.78) || y < 3.16;
            m.put(i, stone(x, y, (row < 0.02 || joint < 0.02) && !cap ? 0.72 : 0.99), cap ? 0.47 : 0.40, 1);
        });
        return;
    }
    if (part == GroundDoor) {
        arch(m, c, 0, 2.6, 1.45, 1.75, 0.50, [&](double x, double y, qsizetype i, double d) {
            if (d < 0) { const double a = y > 2.6 ? std::atan2(y - 2.6, x - c) / kPi * 13 : y / 0.45, f = a - std::floor(a); m.put(i, stone(x, y, f < 0.05 ? 0.65 : 1.03), 0.12, 1); return; }
            if (d < 0.25) { m.put(i, stone(x, y, 0.85), -0.10 - 1.4 * d, 1); return; }
            const double gx = std::fmod(x - c + 5, 0.32), gy = std::fmod(y, 0.36);   // herse
            if (gx < 0.075 || gy < 0.065) m.put(i, Color{0.055, 0.042, 0.032} * (gx < 0.075 && gy < 0.065 ? 1.8 : 1), -0.48, 0); else m.put(i, {0.02, 0.018, 0.016}, -0.71, 0);
        });
    } else {
        const double y0 = part == GroundBay ? 2.4 : 1.7;
        m.each(c - 0.46, y0 - 0.2, c + 0.46, y0 + 2.5, [&](double x, double y, qsizetype i) { const double row = y / 0.38, f = row - std::floor(row); if (qAbs(x - c) < (int(row) & 1 ? 0.46 : 0.32)) m.put(i, stone(x, y, f < 0.05 ? 0.72 : 1.04), 0.03, 1); });
        m.each(c - 0.36, y0, c + 0.36, y0 + 2.2, [&](double x, double y, qsizetype i) {   // archère en croix
            const double d = qMin(qAbs(x - c), qMax(qAbs(y - y0 - 1.35) - 0.01, qAbs(x - c) - 0.30));
            if (d < 0.055 || qHypot(x - c, y - y0 - 0.14) < 0.12) m.put(i, {0.02, 0.018, 0.016}, -0.70, 0); else if (d < 0.11) m.put(i, stone(x, y, 0.85), -0.06, 1);
        });
    }
    if (part == GroundBay) m.each(0, 0, m.w, 1.7, [&](double, double y, qsizetype i) { m.z[i] += float(0.40 * (1.7 - y) / 1.7); });
}

/** @brief Tour de fer : membrures, croisillons en treillis, rivets ; un second plan plus sombre se devine derrière. */
void iron(Wall& m, FacadePart part) {
    const bool blank = part == BlankWall;
    m.each(0, 0, m.w, m.h, [&](double, double y, qsizetype i) { const double k = 0.9 + 0.2 * y / m.h; m.put(i, {0.115 * k, 0.115 * k, 0.12 * k}, -0.72, 0); });   // le jour à travers le treillis
    const auto lattice = [&](double x0, double y0, double x1, double y1, double wide, double z, double light) {
        const double dx = x1 - x0, dy = y1 - y0, l = qHypot(dx, dy);
        m.each(0, 0, m.w, m.h, [&](double x, double y, qsizetype i) {
            const double along = ((x - x0) * dx + (y - y0) * dy) / l, across = ((y - y0) * dx - (x - x0) * dy) / l, a = qAbs(across);
            if (a > wide / 2 || along < -0.1 || along > l + 0.1) return;
            const double rim = wide / 2 - a, zig = std::fmod(along + 60, wide) / wide, lace = qAbs(across / wide - (zig < 0.5 ? 2 * zig - 0.5 : 1.5 - 2 * zig)) * wide;
            if (rim < wide * 0.18) { const double rivet = qHypot(std::fmod(along + 60, 0.16) - 0.08, rim - wide * 0.09); const double k = light * (rivet < 0.022 ? 1.25 : 1.0); m.put(i, {k, k, k}, z + (rivet < 0.022 ? 0.02 : 0), 1); }
            else if (lace < wide * 0.09) { const double k = light * 0.88; m.put(i, {k, k, k}, z - 0.05, 1); }
        });
    };
    const double w = m.w, h = m.h;
    lattice(0, h / 2, w / 2, h, 0.24, -0.62, 0.42); lattice(w, h / 2, w / 2, h, 0.24, -0.62, 0.42); lattice(0, h / 2, w / 2, 0, 0.24, -0.62, 0.42); lattice(w, h / 2, w / 2, 0, 0.24, -0.62, 0.42);
    if (!blank) { lattice(0, 0, w, h, 0.46, -0.05, 0.95); lattice(w, 0, 0, h, 0.46, 0.0, 1.0); }
    else for (int k = 0; k < 2; ++k) { lattice(k * w / 2, 0, (k + 1) * w / 2, h, 0.34, -0.05, 0.95); lattice((k + 1) * w / 2, 0, k * w / 2, h, 0.34, 0.0, 1.0); }
    if (part == GroundBay || part == GroundDoor) m.each(0, 0, w, 1.2, [&](double x, double y, qsizetype i) { const double k = 0.42 * (0.9 + 0.2 * noise(x * 4, y * 4, 4096, 4096, 122)) * (std::fmod(y, 0.4) < 0.02 ? 0.65 : 1); m.put(i, {k, k * 0.96, k * 0.88}, 0.30, 0); });   // massif de maçonnerie
    const auto girder = [&](double y, double tall) {
        m.each(0, y, w, y + tall, [&](double x, double py, qsizetype i) {
            const double rim = qMin(py - y, y + tall - py), rivet = qHypot(std::fmod(x, 0.20) - 0.10, rim - 0.06), f = std::fmod(x, tall) / tall, v = (py - y) / tall, d = qMin(qAbs(f - v), qAbs(1 - f - v)) * tall * 0.7;
            if (rim < 0.12) { const double k = rivet < 0.026 ? 1.25 : 1.02; m.put(i, {k, k, k}, 0.18 + (rivet < 0.026 ? 0.02 : 0), 1); } else if (d < 0.05) m.put(i, {0.9, 0.9, 0.9}, 0.12, 1);
        });
    };
    if (part == CrownBay) {   // galerie : arceaux et garde-corps
        girder(1.2, 1.0);
        m.each(0, 2.2, w, h, [&](double x, double y, qsizetype i) {
            const double pitch = w / 4, u = std::fmod(x, pitch) - pitch / 2, d = archway(u, y - 3.6, pitch / 2 - 0.09, pitch / 2 - 0.09);
            if (y < 4.5) { if (d < 0) m.put(i, {1, 1, 1}, 0.32, 1); else m.put(i, {0.07, 0.075, 0.085}, -0.60, 0); return; }
            const bool bar = y < 4.72 || y > h - 0.12 || std::fmod(x, 0.19) < 0.045 || qAbs(y - 5.4) < 0.03;
            if (bar) m.put(i, {1.02, 1.02, 1.02}, 0.45, 1); else m.put(i, {0.19, 0.22, 0.26}, -0.40, 0);
        });
    } else girder(h - 0.62, 0.62);
    for (double x : {0.0, w}) {   // montants
        m.each(x - 0.36, part == GroundBay || part == GroundDoor ? 1.2 : 0, x + 0.36, h, [&](double px, double y, qsizetype i) {
            const double d = 0.36 - qAbs(px - x), rivet = qHypot(std::fmod(y, 0.17) - 0.085, d - 0.06);
            const double k = (d < 0.12 ? 1.03 : 0.88) * (rivet < 0.026 ? 1.2 : 1) * (0.94 + 0.10 * noise(px * 3 + 9, y * 1.5, 4096, 4096, 121));
            m.put(i, {k, k, k}, d < 0.12 ? 0.34 : 0.26, 1);
        });
    }
}

/** @brief Palais impérial de Chine ou de Corée : colonnes rouges, portes à claustras, poutres peintes, consoles ; le toit est un vrai volume. */
void imperial(Wall& m, FacadePart part) {
    const double c = m.w / 2;
    constexpr Color kGilt{0.62, 0.40, 0.09}, kGreen{0.03, 0.20, 0.15}, kBlue{0.03, 0.08, 0.27}, kDark{0.05, 0.028, 0.02};
    const auto lacquer = [](double x, double y, double k) { k *= 0.92 + 0.14 * noise(x * 26, y * 3, 4096, 4096, 131); return Color{k, k, k}; };
    m.each(0, 0, m.w, m.h, [&](double x, double y, qsizetype i) { m.put(i, lacquer(x, y * 0.4, 0.92), 0, 1); });
    const bool ground = part == GroundBay || part == GroundDoor;
    const double head = 3.75, eave = 4.9;
    if (part != BlankWall) {
        const int leaves = 4;
        const double pane = (m.w - 0.7) / leaves;
        m.each(0.35, 0.18, m.w - 0.35, head - 0.75, [&](double x, double y, qsizetype i) {
            const double u = std::fmod(x - 0.35, pane), side = qMin(u, pane - u);
            if (part == GroundDoor) {   // vantaux cloutés
                const double gx = std::fmod(x - 0.35, 0.24) - 0.12, gy = std::fmod(y, 0.28) - 0.14, r = qHypot(gx, gy);
                if (qAbs(x - c) < 0.03) m.put(i, kDark, -0.35, 0); else if (r < 0.065) m.put(i, kGilt, -0.12 - r, 0); else m.put(i, lacquer(x, y, 0.85), -0.24, 1);
                return;
            }
            if (side < 0.06) { m.put(i, lacquer(x, y, 1.0), -0.08, 1); return; }
            if (y < 1.15) { const double d = qMax(qAbs(u - pane / 2) / (pane / 2 - 0.15), qAbs(y - 0.62) / 0.36); m.put(i, d < 1 && d > 0.86 ? kGilt : lacquer(x, y, d < 0.86 ? 0.85 : 1), d < 0.86 ? -0.16 : -0.11, d < 1 && d > 0.86 ? 0 : 1); return; }   // panneau plein à filet doré
            const double p = std::fmod(x + y, 0.17), q = std::fmod(x - y + 20, 0.17);   // claustra en losanges
            if (p < 0.032 || q < 0.032) m.put(i, lacquer(x, y, 0.85), -0.15, 1); else m.put(i, {0.20, 0.15, 0.09}, -0.26, 0, 0.35);
        });
        m.each(0.35, head - 0.65, m.w - 0.35, head - 0.12, [&](double x, double y, qsizetype i) { const double p = std::fmod(x + y, 0.17), q = std::fmod(x - y + 20, 0.17); if (p < 0.032 || q < 0.032) m.put(i, lacquer(x, y, 0.85), -0.12, 1); else m.put(i, {0.17, 0.12, 0.07}, -0.24, 0, 0.35); });
    }
    if (ground) m.rect(0, 0, m.w, 0.18, {0.55, 0.54, 0.50}, 0.18);
    for (double x : {0.0, m.w}) {
        m.each(x - 0.27, 0, x + 0.27, head, [&](double px, double y, qsizetype i) { const double u = (px - x) / 0.27; m.put(i, lacquer(px, y, 1.02), 0.02 + 0.27 * qSqrt(qMax(0.0, 1 - u * u)), 1); });
        if (ground) m.rect(x - 0.36, 0, x + 0.36, 0.25, {0.62, 0.61, 0.57}, 0.36);
    }
    // Poutre peinte : cartouches bleus et verts cernés d'or.
    m.each(0, head, m.w, head + 0.62, [&](double x, double y, qsizetype i) {
        const double u = qAbs(x - c) / c, v = (y - head) / 0.62, edge = qMin(v, 1 - v), point = u + 0.16 * qAbs(v - 0.5) * 2;
        const double scroll = qSin(x * 21) * qSin(y * 24 + 2 * qSin(x * 9));
        const bool gold = edge < 0.07 || qAbs(point - 0.42) < 0.022 || qAbs(point - 0.72) < 0.018 || (point < 0.42 && scroll > 0.62) || u > 0.97;
        m.put(i, gold ? kGilt : point < 0.42 ? kBlue : point < 0.72 ? (scroll > 0.3 ? kBlue * 2.2 : kGreen) : (scroll > 0.3 ? kGreen * 2.0 : kBlue), gold ? 0.17 : 0.14, 0);
    });
    // Consoles : grappes serrées, vertes et bleues, à chants dorés.
    m.each(0, head + 0.62, m.w, eave, [&](double, double, qsizetype i) { m.put(i, kDark * 0.8, 0.02, 0); });
    const int sets = 6;
    for (int k = 0; k <= sets; ++k)
        for (int s = 0; s < 3; ++s) {
            const double x = k * m.w / sets, y = head + 0.66 + s * 0.16, half = 0.10 + 0.085 * s;
            m.rect(x - half, y, x + half, y + 0.085, (k + s) & 1 ? kGreen * 1.3 : kBlue * 1.5, 0.14 + 0.10 * s);
            m.rect(x - half, y + 0.085, x + half, y + 0.105, kGilt, 0.15 + 0.10 * s);
            for (double q : {-half + 0.04, half - 0.04}) m.rect(x + q - 0.04, y + 0.105, x + q + 0.04, y + 0.16, (k + s) & 1 ? kBlue * 1.5 : kGreen * 1.3, 0.17 + 0.10 * s);
        }
    m.each(0, eave - 0.18, m.w, eave, [&](double x, double y, qsizetype i) { const double f = std::fmod(x, m.w / 18) / (m.w / 18); if (f < 0.55) m.put(i, y < eave - 0.05 ? kGreen * 1.4 : kGilt, 0.44, 0); });
    m.each(0, eave, m.w, m.h, [&](double x, double y, qsizetype i) { m.put(i, lacquer(x, y, 0.8), 0, 1); });
}

/** @brief Palais classique : arcades à refends, colonnes jumelées, fenêtres à fronton, attique et balustrade. */
void palace(Wall& m, FacadePart part) {
    const double c = m.w / 2;
    cover(m, Ground::Ashlar);
    const auto refends = [&](double top) { m.each(0, 0, m.w, top, [&](double x, double y, qsizetype i) { if (std::fmod(y, 0.52) < 0.05) m.put(i, stone(x, y, 0.70), -0.06, 1); }); };
    const auto balusters = [&](double y0, double y1, double z) {
        m.each(0, y0, m.w, y1, [&](double x, double y, qsizetype i) {
            const double t = (y - y0) / (y1 - y0), pitch = m.w / 18, u = qAbs(std::fmod(x, pitch) - pitch / 2), r = 0.055 + 0.045 * qSin(qMin(1.0, t * 1.25) * kPi);
            if (t < 0.13 || t > 0.86 || qMin(x, m.w - x) < 0.36) m.put(i, stone(x, y, 1.04), z + 0.05, 1);
            else if (u < r) m.put(i, stone(x, y, 1.0), z - 0.03 + 0.06 * qSqrt(1 - u * u / (r * r)), 1);
            else m.put(i, stone(x, y, 0.32), z - 0.40, 1);
        });
    };
    const auto capital = [&](double x, double y, double r) {   // corinthien : deux rangs de feuilles sous l'abaque
        m.each(x - r - 0.10, y, x + r + 0.10, y + 0.62, [&](double px, double py, qsizetype i) {
            const double t = (py - y) / 0.62, d = qAbs(px - x), wide = r * (0.86 + 0.34 * t * t), leaf = std::fmod(px - x + 9 + (t > 0.42 ? 0.07 : 0), 0.14) / 0.14 - 0.5;
            if (t > 0.86 ? d < r + 0.10 : d < wide) m.put(i, stone(px, py, t > 0.86 ? 1.05 : 0.86 + 0.22 * (1 - 4 * leaf * leaf)), 0.20 + 0.10 * t + (t > 0.86 ? 0.06 : 0.06 * (1 - 4 * leaf * leaf)), 1);
        });
    };
    if (part == BlankWall) { refends(m.h); cornice(m, m.h - 0.9, 0.9, 0.36); return; }
    if (part == CrownBay) {   // attique sculpté sous une balustrade
        cornice(m, 0, 0.35, 0.16);
        for (double x : {0.42, m.w - 0.42}) m.rect(x - 0.30, 0.35, x + 0.30, 5.0, {1.02, 1.01, 0.98}, 0.16, 1);
        window(m, c, 0.95, 1.35, 2.75, 0.45, kWhiteFrame, 2, 4, 0.35);
        surround(m, c, 0.95, 1.35, 2.75, 0.22, {1.05, 1.03, 1.0}, 0.12, 1);
        m.each(c - 1.35, 3.75, c + 1.35, 4.85, [&](double x, double y, qsizetype i) {   // guirlande et mascaron
            const double dx = (x - c) / 1.2, hang = 4.62 - 0.52 * (1 - 4 * (qAbs(dx) - 0.5) * (qAbs(dx) - 0.5)), d = qAbs(y - hang), head = qHypot((x - c) / 0.24, (y - 4.38) / 0.32);
            if (head < 1) m.put(i, stone(x, y, 1.03), 0.10 + 0.20 * qSqrt(1 - head * head), 1); else if (qAbs(dx) < 1 && d < 0.13) m.put(i, stone(x, y, 0.92 + 0.12 * noise(x * 14, y * 14, 4096, 4096, 141)), 0.05 + 0.16 * (1 - d / 0.13), 1);
        });
        cornice(m, 5.0, 1.0, 0.47, 1.02);
        balusters(6.0, 7.35, 0.24);
        m.each(0, 7.35, m.w, m.h, [&](double x, double y, qsizetype i) {   // pots à feu devant le jour
            const double d = qMin(x, m.w - x), t = (y - 7.35) / 0.65, r = t < 0.2 ? 0.16 : t < 0.7 ? 0.27 * qSin(kPi * (0.2 + 0.6 * (t - 0.2) / 0.5)) : 0.20 * (1 - t) / 0.3;
            if (d < r) m.put(i, stone(x, y, 1.02), 0.30, 1); else m.put(i, {0.17, 0.19, 0.22}, -0.40, 0.1);
        });
        return;
    }
    if (part != UpperBay) {   // rez-de-chaussée : arcade à clef sculptée
        refends(6.6);
        const double half = 1.15, spring = 3.75;
        arch(m, c, 0, spring, half, half, 0.34, [&](double x, double y, qsizetype i, double d) {
            if (d < 0) { m.put(i, stone(x, y, 1.04), y > spring ? 0.10 : 0.04, 1); return; }
            if (d < 0.20) { m.put(i, stone(x, y, 0.92), -0.12 - 1.4 * d, 1); return; }
            if (part == GroundDoor && y < 3.4) {
                const double u = qAbs(x - c), pv = std::fmod(y, 1.12) / 1.12, pu = u / 0.95, in = qMin(qMin(pu, 1 - pu), qMin(pv, 1 - pv));
                m.put(i, u < 0.02 ? Color{0.01, 0.01, 0.01} : in > 0.12 && in < 0.17 ? Color{0.50, 0.33, 0.08} : Color{0.035, 0.075, 0.055}, in > 0.17 ? -0.52 : -0.48, 0);
                return;
            }
            const double u = std::fmod(qAbs(x - c), 0.475), v = std::fmod(y, 0.62);
            if (qMin(u, 0.475 - u) < 0.026 || v < 0.045 || d < 0.27) m.put(i, kWhiteFrame, -0.46, 0); else m.put(i, kPaleGlass, -0.52, 0, 1);
        });
        m.each(c - 0.24, spring + half - 0.10, c + 0.24, spring + half + 0.75, [&](double x, double y, qsizetype i) { const double d = qHypot((x - c) / 0.24, (y - spring - half - 0.32) / 0.42); if (d < 1) m.put(i, stone(x, y, 0.98), 0.12 + 0.24 * qSqrt(1 - d * d), 1); });
        for (double x : {0.42, m.w - 0.42}) { m.rect(x - 0.30, 0.8, x + 0.30, 6.0, {1.0, 0.99, 0.96}, 0.13, 1); m.rect(x - 0.36, 5.75, x + 0.36, 6.05, {1.04, 1.02, 0.99}, 0.20, 1); }
        m.rect(0, 0, m.w, 0.75, {0.90, 0.89, 0.86}, 0.20, 1);
        cornice(m, 6.25, 0.65, 0.30, 1.02);
        balusters(6.9, m.h, 0.18);
        return;
    }
    // Étage noble : colonnes cannelées jumelées, haute croisée, fronton.
    window(m, c, 0.75, 1.55, 3.75, 0.50, kWhiteFrame, 2, 6);
    surround(m, c, 0.75, 1.55, 3.75, 0.24, {1.05, 1.03, 1.0}, 0.12, 1);
    m.each(c - 1.42, 4.80, c + 1.42, 5.75, [&](double x, double y, qsizetype i) {
        const double edge = 0.82 * (1 - qAbs(x - c) / 1.42), t = y - 4.95;
        if (t < 0) { m.put(i, stone(x, y, 1.05), 0.30, 1); return; }
        if (t > edge + 0.10) return;
        const double relief = noise(x * 5, y * 6, 4096, 4096, 142);
        m.put(i, stone(x, y, t > edge - 0.05 ? 1.05 : 0.82 + 0.25 * relief), t > edge - 0.05 ? 0.32 : 0.06 + 0.14 * relief, 1);
    });
    for (double x : {0.30, 0.98, m.w - 0.98, m.w - 0.30}) {
        if (qAbs(x - c) < 1.3) continue;
        m.rect(x - 0.32, 0.12, x + 0.32, 0.50, {1.0, 0.99, 0.96}, 0.32, 1);
        column(m, x, 0.50, 5.85, 0.25, 0.02, 0.34, 7, 1.03);
        capital(x, 5.75, 0.25);
    }
    cornice(m, 0, 0.16, 0.20);
    m.each(0, 6.35, m.w, 6.62, [&](double x, double y, qsizetype i) { m.put(i, stone(x, y, 1.0), 0.24, 1); });
    m.each(0, 6.62, m.w, 7.15, [&](double x, double y, qsizetype i) { const double f = std::fmod(x, m.w / 4) / (m.w / 4) - 0.5, v = (y - 6.88) / 0.22, leaf = qMax(0.0, 1 - 9 * f * f) * qMax(0.0, 1 - v * v) + 0.35 * qMax(0.0, qSin(x * 26) * qCos(v * 3)); m.put(i, stone(x, y, 0.84 + 0.20 * leaf), 0.12 + 0.12 * leaf, 1); });   // frise de rinceaux
    cornice(m, 7.15, 0.85, 0.47, 1.02);
}

/** @brief Maçonnerie sèche : blocs polygonaux ajustés, bombés, joints fins ; @p moss ajoute lichens et mousse. */
void fitted(Wall& m, double size, double moss) {
    const int nx = qMax(2, qRound(m.w / size)), ny = qMax(2, qRound(m.h / size * 1.35));
    m.each(0, 0, m.w, m.h, [&](double x, double y, qsizetype i) {
        const double px = x / m.w * nx + 0.18 * (noise(x / m.w * 9, y * 3, 9, 4096, 151) - 0.5), py = y / m.h * ny + 0.18 * (noise(x / m.w * 9, y * 3 + 7, 9, 4096, 152) - 0.5);
        double first = 9, second = 9;
        int ci = 0, cj = 0;
        for (int b = -1; b <= 1; ++b)
            for (int a = -1; a <= 1; ++a) {
                const int gx = int(std::floor(px)) + a, gy = int(std::floor(py)) + b, wx = (gx % nx + nx) % nx, wy = (gy % ny + ny) % ny;
                const double qx = gx + 0.18 + 0.64 * hash(wx, wy, 153), qy = gy + 0.22 + 0.56 * hash(wx, wy, 154), d = 0.55 * qMax(qAbs(px - qx), qAbs(py - qy)) + 0.45 * qHypot(px - qx, py - qy);
                if (d < first) { second = first; first = d; ci = wx; cj = wy; } else if (d < second) second = d;
            }
        const double gap = second - first, pillow = qBound(0.0, gap / 0.34, 1.0), k = (0.74 + 0.40 * hash(ci, cj, 155)) * (0.90 + 0.18 * noise(x / m.w * 60, y * 17, 60, 4096, 156)) * (gap < 0.035 ? 0.42 : 1);
        const double green = moss * qBound(0.0, noise(x / m.w * 7, y * 1.9, 7, 4096, 157) * 1.9 - 0.95, 1.0), pale = noise(x / m.w * 24, y * 7, 24, 4096, 158) > 0.80 ? 1.16 : 1;
        m.put(i, {k * pale * (1 - 0.45 * green), k * pale * (1 - 0.18 * green), k * pale * (0.96 - 0.62 * green)}, 0.09 * qSqrt(pillow) - (gap < 0.035 ? 0.05 : 0), 1);
    });
}
/** @brief Ruine : pierre sèche, niches et portes trapézoïdales ; le chaume sert aux quelques toits restitués. */
void ruin(Wall& m, FacadePart part) {
    const double c = m.w / 2;
    fitted(m, 0.52, 0.8);
    const auto trapezoid = [&](double y0, double y1, double low, double high, double deep, const Color& back, double tinted) {
        m.each(c - low - 0.18, y0, c + low + 0.18, y1 + 0.34, [&](double x, double y, qsizetype i) {
            const double half = low + (high - low) * (y - y0) / (y1 - y0), d = half - qAbs(x - c);
            if (y > y1) { m.put(i, stone(x, y, 1.0), 0.10, 1); return; }   // linteau d'un seul bloc
            if (d > 0) m.put(i, back * (0.85 + 0.3 * noise(x * 5, y * 5, 4096, 4096, 161)), -deep, tinted); else if (d > -0.18) m.put(i, stone(x, y, std::fmod(y, 0.55) < 0.03 ? 0.6 : 0.98), 0.07, 1);
        });
    };
    if (part == GroundDoor) trapezoid(0, 2.15, 0.62, 0.46, 0.70, {0.05, 0.05, 0.045}, 0.3);
    else if (part == GroundBay || part == UpperBay || part == CrownBay) trapezoid(1.15, 2.05, 0.31, 0.24, 0.38, {0.42, 0.41, 0.38}, 1);
}

/** @brief Pyramide : assises de gros blocs usés. */
void pyramid(Wall& m) {
    m.each(0, 0, m.w, m.h, [&](double x, double y, qsizetype i) {
        const double high = m.h / 6;
        const int row = int(y / high), count = 4;
        const double u = x / m.w * count + 0.37 * row, f = u - std::floor(u), fy = (y - row * high) / high;
        const int col = (int(std::floor(u)) % count + count) % count;
        const double joint = qMin(qMin(f, 1 - f) * m.w / count, qMin(fy, 1 - fy) * high), worn = noise(x / m.w * 20, y * 4, 20, 4096, 171), k = (0.78 + 0.28 * hash(col, row, 172)) * (0.82 + 0.28 * worn) * (joint < 0.03 + 0.04 * worn ? 0.55 : 1);
        m.put(i, {k, k * 0.985, k * 0.95}, 0.22 - 0.30 * fy + 0.10 * worn + 0.10 * hash(col, row, 173) - (joint < 0.03 ? 0.12 : 0), 1);   // chaque assise est en retrait de celle du dessous
    });
}

/** @brief Temple khmer ou indien : grès sculpté, fenêtres à balustres, bandeaux, niches à figures. */
void khmer(Wall& m, FacadePart part) {
    const double c = m.w / 2;
    fitted(m, 0.75, 0.55);
    const auto carved = [&](double y0, double y1, double z) {
        m.each(0, y0, m.w, y1, [&](double x, double y, qsizetype i) { const double t = (y - y0) / (y1 - y0), f = std::fmod(x, 0.25) / 0.25 - 0.5, petal = qMax(0.0, 1 - qHypot(f * 2, (t - 0.5) * 1.8)); m.put(i, stone(x, y, 0.70 + 0.36 * petal), z + 0.10 * petal, 1); });
    };
    carved(0, 0.35, 0.22); carved(0.35, 0.62, 0.14);
    carved(4.55, 4.90, 0.16); carved(4.90, 5.30, 0.28); carved(5.30, 5.62, 0.40);
    m.each(0, 5.62, m.w, m.h, [&](double x, double y, qsizetype i) { const double f = qAbs(std::fmod(x, 0.40) / 0.40 - 0.5) * 2; m.put(i, stone(x, y, (y - 5.62) / 0.38 < 1 - f * f ? 1.0 : 0.45), (y - 5.62) / 0.38 < 1 - f * f ? 0.30 : -0.10, 1); });   // acrotères
    if (part == BlankWall) return;
    for (double x : {0.0, m.w}) m.each(x - 0.34, 0.62, x + 0.34, 4.55, [&](double px, double y, qsizetype i) { const double d = qAbs(px - x), scroll = 0.5 + 0.5 * qSin(y * 15 + 3 * qSin(d * 16)); m.put(i, stone(px, y, d > 0.27 ? 1.02 : 0.76 + 0.24 * scroll), d > 0.27 ? 0.22 : 0.13 + 0.07 * scroll, 1); });   // pilastre à rinceaux
    if (part == GroundDoor || part == CrownBay) {   // porte (fausse porte à l'étage) sous un fronton flamboyant
        m.rect(c - 0.95, 0.62, c + 0.95, 3.3, {0.95, 0.94, 0.92}, 0.16, 1);
        m.each(c - 0.62, 0.62, c + 0.62, 2.95, [&](double x, double y, qsizetype i) { if (part == GroundDoor) m.put(i, {0.04, 0.036, 0.03}, -0.70, 0.3); else m.put(i, stone(x, y, qAbs(x - c) < 0.07 ? 1.0 : 0.72 + 0.1 * qSin(y * 20)), qAbs(x - c) < 0.07 ? 0.05 : -0.10, 1); });
        m.each(c - 1.35, 3.1, c + 1.35, 4.65, [&](double x, double y, qsizetype i) { const double u = (x - c) / 1.35, line = 1.5 * (1 - qPow(qAbs(u), 1.4)) + 0.06 * qSin(x * 24), t = y - 3.1; if (t < line) m.put(i, stone(x, y, t > line - 0.16 ? 1.03 : 0.72 + 0.34 * noise(x * 8, y * 8, 4096, 4096, 181)), t > line - 0.16 ? 0.32 : 0.16 + 0.12 * noise(x * 8, y * 8, 4096, 4096, 181), 1); });
        return;
    }
    if (part == UpperBay) {   // niche à figure
        arch(m, c, 0.9, 3.0, 0.62, 0.95, 0.22, [&](double x, double y, qsizetype i, double d) {
            if (d < 0) { m.put(i, stone(x, y, 1.0), 0.20, 1); return; }
            const double head = qHypot((x - c) / 0.17, (y - 2.95) / 0.21), body = qAbs(x - c) / (0.16 + 0.10 * qSin((y - 1.0) * 1.9)), level = y < 2.72 ? 1 - body * body : 1 - head * head;
            m.put(i, stone(x, y, level > 0 ? 1.0 : 0.55), level > 0 ? -0.12 + 0.24 * qSqrt(level) : -0.18, 1);
        });
        return;
    }
    m.rect(c - 1.18, 1.25, c + 1.18, 3.75, {0.98, 0.97, 0.95}, 0.15, 1);
    m.each(c - 0.95, 1.48, c + 0.95, 3.52, [&](double x, double y, qsizetype i) {   // balustres tournés
        const double pitch = 1.9 / 7, u = qAbs(std::fmod(x - c + 0.95, pitch) - pitch / 2), r = 0.085 + 0.022 * qSin(y * 26);
        if (u < r) m.put(i, stone(x, y, 0.96), -0.18 + 0.12 * qSqrt(1 - u * u / (r * r)), 1); else m.put(i, {0.035, 0.032, 0.028}, -0.70, 0.3);
    });
}

/** @brief Basilique Renaissance ou baroque : ordre colossal sur deux niveaux, portails, balcons à fronton, attique, balustrade à statues. */
void basilica(Wall& m, FacadePart part) {
    const double c = m.w / 2;
    // Travertin en grandes assises.
    m.each(0, 0, m.w, m.h, [&](double x, double y, qsizetype i) {
        const double high = m.h / 20, u = x / m.w * 5 + (int(y / high) & 1) * 0.5, f = u - std::floor(u), fy = std::fmod(y, high);
        const int col = (int(std::floor(u)) % 5 + 5) % 5, row = int(y / high);
        const double joint = qMin(qMin(f, 1 - f) * m.w / 5, fy), vein = noise(x / m.w * 12, y * 6, 12, 4096, 201), k = (0.92 + 0.10 * hash(col, row, 202)) * (0.92 + 0.12 * vein) * (joint < 0.03 ? 0.78 : 1);
        m.put(i, {k, k * 0.985, k * 0.955}, joint < 0.03 ? -0.03 : 0.01 * vein, 1);
    });
    const auto pediment = [&](double x0, double y, double half, bool curved) {   // fronton triangulaire ou cintré
        m.each(x0 - half - 0.15, y, x0 + half + 0.15, y + half * 0.62 + 0.35, [&](double x, double py, qsizetype i) {
            const double u = (x - x0) / (half + 0.15), line = 0.28 + half * 0.58 * (curved ? qSqrt(qMax(0.0, 1 - u * u)) : 1 - qAbs(u)), t = py - y;
            if (t < line) m.put(i, stone(x, py, t < 0.24 || t > line - 0.20 ? 1.05 : 0.84), t < 0.24 || t > line - 0.20 ? 0.40 : 0.16, 1);
        });
    };
    const auto pilasters = [&](double y0, double y1) {   // demi-colonne colossale entre deux retours de pilastre
        for (double x : {0.0, m.w}) { m.rect(x - 1.25, y0, x + 1.25, y1, {0.99, 0.975, 0.945}, 0.10, 1); column(m, x, y0, y1 + (y1 - y0) * 0.0, 0.86, 0.06, 0.46, 0, 1.03); }
    };
    if (part == BlankWall) { cornice(m, m.h - 1.6, 1.6, 0.40); cornice(m, 0, 0.6, 0.18); return; }
    if (part == CrownBay) {
        for (double x : {0.0, m.w}) m.rect(x - 0.95, 0.6, x + 0.95, 11.4, {1.0, 0.985, 0.955}, 0.18, 1);
        cornice(m, 0, 0.7, 0.24);
        window(m, c, 2.2, 2.0, 3.6, 0.50, kDarkFrame, 2, 3, 0, 0.08, false);
        surround(m, c, 2.2, 2.0, 3.6, 0.38, {1.05, 1.03, 1.0}, 0.18, 1);
        m.each(c - 1.6, 6.3, c + 1.6, 7.7, [&](double x, double y, qsizetype i) { const double r = qHypot((x - c) / 1.3, (y - 6.3) / 1.2), rib = 0.5 + 0.5 * qCos(std::atan2(y - 6.3, x - c) * 14); if (r < 1) m.put(i, stone(x, y, 0.86 + 0.16 * rib), 0.10 + 0.14 * rib * r, 1); });   // coquille
        m.each(0, 8.6, m.w, 11.4, [&](double x, double y, qsizetype i) { const double f = qAbs(std::fmod(x + m.w / 6, m.w / 3) - m.w / 6), v = qAbs(y - 10.0); if (f > 0.35 && f < 0.95 && v < 0.85) m.put(i, stone(x, y, 0.86), -0.08, 1); });   // tables en creux
        cornice(m, 11.4, 1.5, 0.48, 1.02);
        m.each(0, 12.9, m.w, m.h, [&](double x, double y, qsizetype i) {
            const double pitch = m.w / 14, u = qAbs(std::fmod(x, pitch) - pitch / 2), t = (y - 12.9) / 2.1, r = 0.09 + 0.07 * qSin(qMin(1.0, t * 1.2) * kPi);
            if (t < 0.14 || t > 0.85 || qMin(x, m.w - x) < 0.75) m.put(i, stone(x, y, 1.03), 0.34, 1); else if (u < r) m.put(i, stone(x, y, 1.0), 0.30, 1); else m.put(i, stone(x, y, 0.36), -0.25, 1);
        });
        return;
    }
    if (part == UpperBay) {   // haut de l'ordre : chapiteau corinthien, entablement ; loge à balcon
        pilasters(0, 9.4);
        for (double x : {0.0, m.w})
            m.each(x - 1.35, 9.2, x + 1.35, 11.3, [&](double px, double y, qsizetype i) {
                const double t = (y - 9.2) / 2.1, d = qAbs(px - x), wide = 0.82 + 0.45 * t * t, leaf = std::fmod(px - x + 9 + (t > 0.40 ? 0.17 : 0), 0.34) / 0.34 - 0.5;
                if (t > 0.88 ? d < 1.30 : d < wide) m.put(i, stone(px, y, t > 0.88 ? 1.05 : 0.80 + 0.26 * (1 - 4 * leaf * leaf)), 0.30 + 0.12 * t + (t > 0.88 ? 0.05 : 0.06 * (1 - 4 * leaf * leaf)), 1);
            });
        window(m, c, 1.5, 2.2, 4.8, 0.62, kDarkFrame, 2, 4, 0, 0.09, false);
        surround(m, c, 1.5, 2.2, 4.8, 0.45, {1.05, 1.03, 1.0}, 0.20, 1);
        pediment(c, 6.8, 1.75, true);
        m.rect(c - 1.9, 0.2, c + 1.9, 0.5, {1.03, 1.01, 0.98}, 0.44, 1);
        m.each(c - 1.8, 0.5, c + 1.8, 1.6, [&](double x, double y, qsizetype i) { const double u = qAbs(std::fmod(x - c + 9, 0.36) - 0.18); if (y > 1.42 || u < 0.10) m.put(i, stone(x, y, 1.0), 0.42, 1); });
        m.each(0, 11.3, m.w, 12.3, [&](double x, double y, qsizetype i) { m.put(i, stone(x, y, 1.0), y > 12.1 ? 0.34 : y > 11.75 ? 0.28 : 0.24, 1); });
        m.each(0, 12.3, m.w, 13.5, [&](double x, double y, qsizetype i) { m.put(i, stone(x, y, 0.93), 0.22, 1); });
        m.each(0, 13.5, m.w, 13.8, [&](double x, double y, qsizetype i) { const bool tooth = std::fmod(x, 0.50) < 0.30; m.put(i, stone(x, y, tooth ? 1 : 0.6), tooth ? 0.36 : 0.20, 1); });
        cornice(m, 13.8, 1.2, 0.48, 1.03);
        return;
    }
    // Rez-de-chaussée : bas de l'ordre, sur de hautes bases.
    pilasters(2.6, m.h);
    for (double x : {0.0, m.w}) { m.rect(x - 1.40, 0, x + 1.40, 1.7, {0.95, 0.94, 0.91}, 0.40, 1); m.rect(x - 1.22, 1.7, x + 1.22, 2.1, {1.02, 1.0, 0.97}, 0.47, 1); m.rect(x - 1.08, 2.1, x + 1.08, 2.6, {1.0, 0.98, 0.95}, 0.44, 1); }
    const bool portal = part == GroundDoor;
    if (portal) {
        m.each(c - 1.5, 0, c + 1.5, 7.6, [&](double x, double y, qsizetype i) {
            const double u = qAbs(x - c), pu = std::fmod(u, 1.35) / 1.35, pv = std::fmod(y, 1.27) / 1.27, in = qMin(qMin(pu, 1 - pu), qMin(pv, 1 - pv)), boss = qHypot(pu - 0.5, pv - 0.5);
            if (u > 1.35) m.put(i, stone(x, y, 0.8), -0.40, 1); else m.put(i, u < 0.03 ? Color{0.01, 0.01, 0.01} : boss < 0.16 || (in > 0.10 && in < 0.15) ? Color{0.24, 0.16, 0.07} : Color{0.09, 0.075, 0.05}, in > 0.15 ? -0.66 : -0.60, 0);
        });
        for (double s : {-1.0, 1.0}) column(m, c + s * 1.85, 0.4, 7.7, 0.30, 0.02, 0.38, 0, 0.92);
        pediment(c, 7.8, 2.1, false);
    } else {   // niche à statue sous un oculus
        arch(m, c, 2.6, 6.4, 1.05, 1.05, 0.30, [&](double x, double y, qsizetype i, double d) {
            if (d < 0) { m.put(i, stone(x, y, 1.05), 0.20, 1); return; }
            const double t = (y - 2.7) / 3.6, u = (x - c) / (t < 0.76 ? 0.52 - 0.12 * t + 0.05 * qSin(y * 8) : t < 0.82 ? 0.15 : 0.24);
            if (t > 0 && t < 1.0 && qAbs(u) < 1) m.put(i, stone(x, y, 1.0), -0.40 + 0.40 * qSqrt(1 - u * u), 1); else m.put(i, stone(x, y, 0.62 + 0.10 * qAbs(x - c)), -0.20 - 0.40 * qSqrt(qBound(0.0, d / 1.05, 1.0)), 1);
        });
        pediment(c, 7.9, 1.6, false);
    }
    m.rect(c - 1.6, 11.1, c + 1.6, 13.6, {1.03, 1.01, 0.98}, 0.12, 1);
    m.each(c - 1.35, 11.35, c + 1.35, 13.35, [&](double x, double y, qsizetype i) { const double k = noise(x * 2.6, y * 2.6, 4096, 4096, 205); m.put(i, stone(x, y, 0.76 + 0.34 * k), -0.05 + 0.20 * k, 1); });   // bas-relief
}

constexpr Color kSerpentine{0.050, 0.105, 0.080}, kRose{0.50, 0.23, 0.18};   ///< Marbres de Prato et de Maremme
/** @brief Marbre blanc de Toscane, incrusté de cadres verts et roses. */
void marble(Wall& m, double y0, double y1, int across, double tall) {
    const int rows = qMax(1, qRound((y1 - y0) / tall));
    const double wide = m.w / across, high = (y1 - y0) / rows;
    m.each(0, y0, m.w, y1, [&](double x, double y, qsizetype i) {
        const double u = std::fmod(x, wide), v = std::fmod(y - y0, high), d = qMin(qMin(u, wide - u), qMin(v, high - v));
        const Color white = stone(x, y, 0.98);
        if (d < 0.10) m.put(i, white, 0.03, 1); else if (d < 0.30) m.put(i, kSerpentine * (0.85 + 0.35 * noise(x * 4, y * 4, 4096, 4096, 211)), 0.0, 0); else if (d < 0.42) m.put(i, white, 0.02, 1); else if (d < 0.50) m.put(i, kRose, 0.0, 0); else m.put(i, white, -0.02, 1);
    });
}
/** @brief Cathédrale toscane : marbres polychromes, baies géminées sous gâble, portail à lunette de mosaïque, galerie sur consoles. */
void duomo(Wall& m, FacadePart part) {
    const double c = m.w / 2;
    const auto stripes = [&](double y0, double y1) { m.each(0, y0, m.w, y1, [&](double x, double y, qsizetype i) { const double t = std::fmod(y - y0, 0.62); if (t < 0.17) m.put(i, kSerpentine, 0.05, 0); else if (t > 0.34 && t < 0.42) m.put(i, kRose, 0.05, 0); else m.put(i, stone(x, y, 1.0), 0.06, 1); }); };
    const auto gable = [&](double y0, double half, double tall) {   // gâble incrusté, à crochets
        m.each(c - half - 0.2, y0, c + half + 0.2, y0 + tall + 0.3, [&](double x, double y, qsizetype i) {
            const double line = tall * (1 - qAbs(x - c) / half), t = y - y0, hook = std::fmod(y, 0.5) < 0.22 ? 0.20 : 0;
            if (t > line + hook) return;
            const double r = qHypot(x - c, t - tall * 0.34);
            if (t > line - 0.22) m.put(i, stone(x, y, 1.04), 0.30, 1); else if (t > line - 0.40) m.put(i, kSerpentine, 0.14, 0); else if (r < tall * 0.16) m.put(i, r > tall * 0.12 ? stone(x, y, 1.0) : kRose, 0.16, r > tall * 0.12 ? 1 : 0); else m.put(i, stone(x, y, 0.98), 0.12, 1);
        });
    };
    if (part == BlankWall) { marble(m, 0.8, m.h - 0.8, 2, 4.1); stripes(0, 0.8); cornice(m, m.h - 0.8, 0.8, 0.30); return; }
    if (part == CrownBay) {
        marble(m, 0.8, 6.4, 3, 2.8);
        stripes(0, 0.8);
        cornice(m, 6.4, 0.5, 0.18);
        const double pitch = m.w / 6;
        m.each(0, 6.9, m.w, 9.6, [&](double x, double y, qsizetype i) {   // arcature sur consoles
            const double u = std::fmod(x, pitch) - pitch / 2, d = archway(u, y - 8.5, pitch / 2 - 0.13, pitch * 0.62);
            if (d < 0) m.put(i, stone(x, y, 1.03), 0.18 + 0.10 * (y - 6.9) / 2.7, 1); else m.put(i, y < 7.4 ? kRose : kSerpentine * 0.8, -0.12, 0);
        });
        cornice(m, 9.6, 0.9, 0.47, 1.03);
        m.each(0, 10.5, m.w, 13.0, [&](double x, double y, qsizetype i) {   // parapet à quadrilobes
            const double p = m.w / 4, dx = std::fmod(x, p) - p / 2, dy = y - 11.75, four = qMin(qHypot(qAbs(dx) - 0.24, dy), qHypot(dx, qAbs(dy) - 0.24)), edge = qMin(y - 10.5, 13.0 - y);
            if (edge < 0.32 || qAbs(qAbs(dx) - p / 2) < 0.12) m.put(i, stone(x, y, 1.04), 0.40, 1); else if (four < 0.28) m.put(i, {0.13, 0.14, 0.15}, -0.30, 0.1); else if (four < 0.38) m.put(i, stone(x, y, 1.04), 0.38, 1); else m.put(i, stone(x, y, 0.94), 0.28, 1);
        });
        m.each(0, 13.0, m.w, m.h, [&](double x, double y, qsizetype i) { const double p = m.w / 8, u = qAbs(std::fmod(x, p) - p / 2); if (u < p / 2 * (1 - (y - 13.0) / 1.0)) m.put(i, stone(x, y, 1.0), 0.30, 1); else m.put(i, {0.20, 0.24, 0.30}, -0.40, 0.05); });
        return;
    }
    const bool ground = part != UpperBay;
    marble(m, ground ? 1.9 : 0.8, 12.4, 3, ground ? 5.2 : 3.9);
    stripes(0, ground ? 1.9 : 0.8);
    for (double x : {0.0, m.w}) {   // contrefort plat, incrusté
        m.rect(x - 0.62, 0, x + 0.62, 12.4, {1.0, 0.985, 0.96}, 0.24, 1);
        m.each(x - 0.36, ground ? 2.2 : 1.1, x + 0.36, 12.0, [&](double px, double y, qsizetype i) { const double v = std::fmod(y, 2.7), d = qMin(0.36 - qAbs(px - x), qMin(v, 2.7 - v) - 0.12); if (d > 0 && d < 0.12) m.put(i, kSerpentine, 0.20, 0); else if (d > 0.22) m.put(i, kRose * 1.1, 0.21, 0); });
    }
    if (part == GroundDoor) {
        arch(m, c, 0, 5.4, 1.75, 2.2, 0.35, [&](double x, double y, qsizetype i, double d) {
            if (d < 0) { const double rope = std::fmod((y > 5.4 ? std::atan2(y - 5.4, qAbs(x - c)) * 1.9 : y) + d * 1.4 + 9, 0.34); m.put(i, rope < 0.12 ? kSerpentine : stone(x, y, 1.05), 0.26, rope < 0.12 ? 0 : 1); return; }
            if (d < 0.55) { const int s = int(d / 0.14); m.put(i, s & 1 ? kRose : stone(x, y, 1.0), 0.05 - 0.13 * s, s & 1 ? 0 : 1); return; }
            if (y > 5.2) { const double t = noise(x * 5, y * 5, 4096, 4096, 214); m.put(i, y < 5.45 ? stone(x, y, 1.0) : t > 0.60 ? Color{0.05, 0.10, 0.28} : t > 0.42 ? Color{0.42, 0.10, 0.07} : Color{0.60, 0.42, 0.10}, -0.45, y < 5.45 ? 1 : 0); return; }   // lunette à fond d'or
            const double pu = std::fmod(qAbs(x - c), 0.6) / 0.6, pv = std::fmod(y, 0.87) / 0.87, in = qMin(qMin(pu, 1 - pu), qMin(pv, 1 - pv));
            m.put(i, qAbs(x - c) < 0.025 ? Color{0.01, 0.01, 0.01} : in > 0.12 ? Color{0.16, 0.11, 0.045} : Color{0.09, 0.065, 0.035}, in > 0.12 ? -0.62 : -0.58, 0);
        });
        gable(7.7, 2.5, 3.6);
    } else {   // baie géminée à colonnettes torses
        const double y0 = ground ? 3.4 : 1.6, spring = ground ? 7.4 : 6.6, half = 1.35;
        arch(m, c, y0 - 0.25, spring, half, half * 1.8, 0.38, [&](double x, double y, qsizetype i, double d) {
            if (y < y0) { m.put(i, stone(x, y, 1.05), 0.24, 1); return; }
            if (d < 0) { const double rope = std::fmod((y > spring ? std::atan2(y - spring, qAbs(x - c)) * 1.5 : y) + d * 1.4 + 9, 0.32); m.put(i, rope < 0.10 ? kSerpentine : stone(x, y, 1.05), 0.22, rope < 0.10 ? 0 : 1); return; }
            if (d < 0.24) { m.put(i, d > 0.10 && d < 0.17 ? kRose : stone(x, y, 1.0), -0.10 - 0.9 * d, d > 0.10 && d < 0.17 ? 0 : 1); return; }
            const double sub = (half - 0.24) / 2, in = archway(qAbs(qAbs(x - c) - sub), y - spring + 0.7, sub, sub * 1.7), eye = qHypot(x - c, y - spring - 0.55);
            if (qAbs(x - c) < 0.09 && y < spring - 0.5) { m.put(i, stone(x, y, 0.85 + 0.2 * qSin(y * 22 + (x - c) * 20)), -0.28, 1); return; }
            if (in > 0.08 || eye < 0.36) stained(m, i, x, y, -0.62); else m.put(i, stone(x, y, 1.0), -0.38, 1);
        });
        gable(spring + 2.1, 1.95, 2.9);
    }
    cornice(m, 12.4, 0.7, 0.30, 1.03);
    m.each(0, 13.1, m.w, m.h, [&](double x, double y, qsizetype i) { const double u = std::fmod(x, 0.6) / 0.6 - 0.5, v = (y - 13.55) / 0.45, d = qAbs(u) * 2 + qAbs(v); if (d < 0.55) m.put(i, kRose, 0.06, 0); else if (d < 0.85) m.put(i, kSerpentine, 0.05, 0); else m.put(i, stone(x, y, 1.0), 0.08, 1); });
}

/** @brief Tambour de coupole : une baie par travée ; en Toscane, un grand oculus par pan. */
void drum(Wall& m, FacadeStyle style) {
    const double c = m.w / 2;
    if (style == FacadeStyle::Duomo) {   // un pan mesure environ deux fois sa hauteur : l'oculus est peint aplati
        marble(m, 0.9, 12.2, 5, 5.65);
        for (int k = 1; k < 5; ++k) m.each(k * m.w / 5 - 0.02, 0.9, k * m.w / 5 + 0.02, 12.2, [&](double x, double y, qsizetype i) { m.put(i, stone(x, y, 1.0), 0.03, 1); });
        m.each(0, 0.9, m.w, 12.2, [&](double x, double y, qsizetype i) {
            const double r = qHypot((x - c) / 0.98, (y - 6.5) / 4.1);
            if (r < 0.60) { const double p = std::fmod(qAbs(x - c), 0.22), q = std::fmod(qAbs(y - 6.5), 0.95); m.put(i, p < 0.02 || q < 0.08 ? kDarkFrame : kPaleGlass, -0.60, 0, p < 0.02 || q < 0.08 ? 0 : 1); }
            else if (r < 1) m.put(i, r > 0.86 && r < 0.93 ? kSerpentine : r > 0.70 && r < 0.76 ? kRose : stone(x, y, 1.03), r < 0.76 ? -0.35 + 1.6 * (r - 0.60) : 0.16, (r > 0.86 && r < 0.93) || (r > 0.70 && r < 0.76) ? 0 : 1);
        });
        for (double x : {0.0, m.w}) m.rect(x - 0.16, 0, x + 0.16, m.h, {1.03, 1.01, 0.98}, 0.26, 1);
        cornice(m, 0, 0.9, 0.24);
        cornice(m, 12.2, 1.8, 0.46, 1.03);
        return;
    }
    const double s = m.h / 12;
    m.each(0, 0, m.w, m.h, [&](double x, double y, qsizetype i) { m.put(i, stone(x, y, std::fmod(y, 0.9) < 0.05 ? 0.78 : 0.98), 0, 1); });
    const double w = m.w * 0.34, y0 = 2.2 * s, top = 6.6 * s;
    window(m, c, y0, w, top - y0, 0.55, kDarkFrame, 2, 4, style == FacadeStyle::Islamic ? w / 2 : 0, 0.08, false);
    if (style != FacadeStyle::Islamic) {
        surround(m, c, y0, w, top - y0, 0.30, {1.04, 1.02, 0.99}, 0.16, 1);
        m.each(c - w / 2 - 0.5, top + 0.30, c + w / 2 + 0.5, top + 1.7 * s, [&](double x, double y, qsizetype i) { const double u = qAbs(x - c) / (w / 2 + 0.5); if (y - top - 0.30 < 0.25 + 1.15 * s * (1 - u)) m.put(i, stone(x, y, 1.03), 0.30, 1); });
    }
    for (double q : {0.085, 0.915}) column(m, q * m.w, 1.2 * s, 9.2 * s, 0.062 * m.w, 0.05, 0.42, 0, 1.03);
    for (double q : {0.085, 0.915}) m.rect(q * m.w - 0.085 * m.w, 9.0 * s, q * m.w + 0.085 * m.w, 9.9 * s, {1.04, 1.02, 0.98}, 0.45, 1);
    cornice(m, 0, 1.2 * s, 0.36);
    cornice(m, 9.9 * s, m.h - 9.9 * s, 0.48, 1.03);
}

/** @brief Couverture d'une famille : tuiles, ardoises, plomb, chaume... La teinte vient du toit. */
void roofing(Wall& m, FacadeStyle style) {
    using S = FacadeStyle;
    // Rangs horizontaux de petites pièces : largeur, hauteur visible, épaisseur du bord.
    const auto rows = [&](double wide, double high, double lip, bool round, double spread) {
        const int nx = qMax(1, qRound(m.w / wide)), ny = qMax(1, qRound(m.h / high));
        m.each(0, 0, m.w, m.h, [&](double x, double y, qsizetype i) {
            const double v = y / m.h * ny, fv = v - std::floor(v), u = x / m.w * nx + (int(v) & 1) * 0.5, fu = u - std::floor(u);
            const int col = (int(std::floor(u)) % nx + nx) % nx;
            const double edge = round ? 0.45 * qPow(qAbs(fu * 2 - 1), 2.5) : 0, k = (1 - spread / 2 + spread * hash(col, int(v), 191)) * (fv < 0.07 + edge || qMin(fu, 1 - fu) < 0.03 ? 0.55 : 1) * (0.93 + 0.12 * noise(x / m.w * 11, y, 11, 4096, 192));
            m.put(i, {k, k, k}, lip * (1 - fv), 1);
        });
    };
    const auto rounded = [&](double pitch, double high, double relief, double gloss) {   // canaux et couvre-joints
        const int nx = qRound(m.w / pitch), ny = qRound(m.h / high);
        m.each(0, 0, m.w, m.h, [&](double x, double y, qsizetype i) {
            const double u = x / m.w * nx, f = u - std::floor(u) - 0.5, v = y / m.h * ny, fv = v - std::floor(v), roll = qSqrt(qMax(0.0, 1 - qPow(f / 0.30, 2)));
            const double k = (0.84 + 0.26 * hash(int(u) % nx, int(v), 193)) * (fv < 0.10 ? 0.58 : 1) * (0.50 + 0.62 * roll) + gloss * qPow(roll, 8);
            m.put(i, {k, k, k}, relief * roll + 0.02 * (1 - fv), 1);
        });
    };
    switch (style) {
        case S::Pagoda: rounded(0.29, 0.30, 0.10, 0); break;
        case S::Imperial: rounded(0.31, 0.36, 0.11, 0.18); break;
        case S::Temple: rounded(0.62, 0.70, 0.09, 0); break;
        case S::Islamic:   // dôme : côtes fines et pièces émaillées
            m.each(0, 0, m.w, m.h, [&](double x, double y, qsizetype i) { const double f = std::fmod(x, m.w / 5) / (m.w / 5), rib = qMax(0.0, 1 - qAbs(f - 0.5) * 9), tile = qMin(std::fmod(x, 0.25), std::fmod(y, 0.25)) < 0.014 ? 0.82 : 1, k = (0.94 + 0.10 * hash(int(x / 0.25), int(y / 0.25), 194)) * tile * (1 + 0.08 * rib); m.put(i, {k, k, k}, 0.09 * rib, 1); });
            break;
        case S::Gothic:   // plomb : grandes feuilles à joints debout
            m.each(0, 0, m.w, m.h, [&](double x, double y, qsizetype i) { const double f = std::fmod(x, m.w / 8) / (m.w / 8), seam = qMin(f, 1 - f), lap = std::fmod(y + 0.9 * (int(x / (m.w / 8)) % 3), 2.5), k = (0.88 + 0.20 * noise(x / m.w * 8, y * 0.5, 8, 4096, 195)) * (lap < 0.05 ? 0.7 : 1) * (seam < 0.06 ? 1.12 : 1); m.put(i, {k, k, k * 1.01}, seam < 0.06 ? 0.07 : 0, 1); });
            break;
        case S::Palace: {   // ardoise, puis un œil-de-bœuf de plomb
            rows(0.26, 0.17, 0.016, true, 0.30);
            const double c = m.w / 2;
            m.each(c - 0.98, 0.7, c + 0.98, 3.1, [&](double x, double y, qsizetype i) {
                const double r = qHypot(x - c, (y - 1.95) * 0.92), foot = y < 1.3 && qAbs(x - c) < 0.92;
                if (r < 0.50) { const bool bar = qAbs(x - c) < 0.03 || qAbs(y - 1.95) < 0.03; m.put(i, bar ? kWhiteFrame : kPaleGlass, bar ? 0.10 : 0.04, 0, bar ? 0 : 1); }
                else if (r < 0.80 || foot) m.put(i, stone(x, y, 1.0) * 0.62, 0.40 - 0.10 * qAbs(r - 0.65) / 0.15, 0);
            });
            break;
        }
        case S::Ruin:   // chaume
            m.each(0, 0, m.w, m.h, [&](double x, double y, qsizetype i) { const double layer = std::fmod(y + 0.10 * noise(x / m.w * 15, 1, 15, 4096, 197), 0.55) / 0.55, straw = noise(x / m.w * 190, y * 2.2, 190, 4096, 196), k = (0.60 + 0.55 * straw) * (0.72 + 0.34 * layer); m.put(i, {k, k * 0.98, k * 0.92}, 0.10 * (1 - layer) + 0.03 * straw, 1); });
            break;
        case S::Pyramid:   // verrière : losanges tenus par un fin treillis d'acier
            m.each(0, 0, m.w, m.h, [&](double x, double y, qsizetype i) {
                const double a = (x / m.w + y / m.h) * 2, b = (x / m.w - y / m.h) * 2 + 8, fa = a - std::floor(a), fb = b - std::floor(b), edge = qMin(qMin(fa, 1 - fa), qMin(fb, 1 - fb));
                if (edge < 0.022) m.put(i, {0.40, 0.42, 0.44}, 0.05, 0); else m.put(i, Color{0.13, 0.17, 0.19} * (0.9 + 0.2 * hash(int(a) & 1, int(b) & 1, 198)), 0, 0, 1);
            });
            break;
        case S::Khmer: khmer(m, UpperBay); break;
        case S::Duomo: rounded(0.40, 0.46, 0.07, 0); break;   // tuiles de terre cuite
        case S::Basilica: {   // plomb en feuilles, lucarnes ovales entre les nervures
            m.each(0, 0, m.w, m.h, [&](double x, double y, qsizetype i) { const double f = std::fmod(x, m.w / 6) / (m.w / 6), seam = qMin(f, 1 - f), lap = std::fmod(y + 0.6 * (int(x / (m.w / 6)) & 1), 1.5), k = (0.90 + 0.18 * noise(x / m.w * 8, y * 0.5, 8, 4096, 221)) * (lap < 0.05 ? 0.75 : 1) * (seam < 0.05 ? 1.10 : 1); m.put(i, {k, k, k * 1.01}, seam < 0.05 ? 0.07 : 0, 1); });
            const double c = m.w / 2;
            m.each(c - 1.0, 5.2, c + 1.0, 8.4, [&](double x, double y, qsizetype i) { const double q = qHypot((x - c) / 0.85, (y - 6.8) / 1.35); if (q < 0.55) m.put(i, {0.05, 0.055, 0.06}, 0.05, 0); else if (q < 1) m.put(i, stone(x, y, 0.62), 0.35, 0); });
            break;
        }
        case S::Iron: iron(m, UpperBay); break;
        case S::Arena: case S::Fortress: default: rows(0.62, 0.42, 0.02, false, 0.24); break;
    }
}

/** @brief Compose une travée de monument. */
void composeLandmark(Wall& m, FacadeStyle style, FacadePart part) {
    if (part == RoofBay) { roofing(m, style); return; }
    if (part == DrumBay) { drum(m, style); return; }
    switch (style) {
        case FacadeStyle::Gothic: gothic(m, part); break;
        case FacadeStyle::Arena: arena(m, part); break;
        case FacadeStyle::Pagoda: pagoda(m, part); break;
        case FacadeStyle::Temple: temple(m, part); break;
        case FacadeStyle::Islamic: islamic(m, part); break;
        case FacadeStyle::Fortress: fortress(m, part); break;
        case FacadeStyle::Imperial: imperial(m, part); break;
        case FacadeStyle::Palace: palace(m, part); break;
        case FacadeStyle::Ruin: ruin(m, part); break;
        case FacadeStyle::Pyramid: pyramid(m); break;
        case FacadeStyle::Khmer: khmer(m, part); break;
        case FacadeStyle::Basilica: basilica(m, part); break;
        case FacadeStyle::Duomo: duomo(m, part); break;
        default: iron(m, part); break;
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
    if (isLandmark(style)) composeLandmark(m, style, part); else compose(m, style, part);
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
            p[3] = byte(kFacadeFront + high * each / double(model.depth));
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
