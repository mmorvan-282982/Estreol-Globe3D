/**
 * @file
 * @brief Géométrie des biens du patrimoine mondial.
 *
 * @details Chaque fonction donne d'abord ses cotes publiées, puis ce qui est estimé. « De mémoire » : sans source consultée, à vérifier.
 */
#include "HeritageModels.h"
#include "ModelShaper.h"
#include <iterator>
#include <numeric>
#include <tuple>
#include <vector>

namespace gf {
using namespace model;
namespace {

constexpr Paint kMarble{238, 234, 224}, kCream{226, 214, 190}, kGranite{170, 164, 154}, kVermilion{206, 66, 38}, kGold{216, 172, 74};

Paint dim(const Paint& c, double k) { return {quint8(qBound(0.0, c.r * k, 255.0)), quint8(qBound(0.0, c.g * k, 255.0)), quint8(qBound(0.0, c.b * k, 255.0))}; }
/** @brief Vitrage teinté. */
Skin glazing(const Paint& c) { return {{quint8(int(FacadeStyle::Glass) + 1), 250, 200, 0}, {c.r, c.g, c.b}, 3.0, 4.0}; }

/** @brief Pose d'un plan de façade : u le long du mur, v vers l'extérieur ; @p turn en radians, 0 quand le mur regarde vers y négatif. */
struct Front {
    double x, y, turn;
    P operator()(double u, double v, double h) const { return {x + u * qCos(turn) + v * qSin(turn), y + u * qSin(turn) - v * qCos(turn), h}; }
    P out() const { return {qSin(turn), -qCos(turn), 0}; }
};
/** @brief Mur creusé de niches : face, intrados et fond. Le mur est dans le plan v = 0, les niches ont @p deep de profondeur. */
void niches(Shaper& m, double u0, double u1, double h0, double h1, const QList<Opening>& list, double deep, const Skin& s, const Skin& back, const Front& f) {
    m.pierced(u0, u1, h0, h1, list, f.out(), s, [&](double u, double h) { return f(u, 0, h); });
    for (const Opening& o : list) {
        m.tunnel(o, -deep, 0, s, f, true, o.sill > h0 + 1e-6);
        m.pierced(o.at - o.half, o.at + o.half, o.sill, o.crown(), {}, f.out(), back, [&](double u, double h) { return f(u, -deep, h); });
    }
}
/**
 * @brief Arrondit la lumière d'une surface courbe : chaque sommet prend la normale moyenne des faces voisines.
 *
 * @param from premier sommet de la surface dans le modèle
 * @param crease cosinus de l'angle au-delà duquel une arête reste vive
 */
void soften(Shaper& m, qsizetype from, double crease = 0.55) {
    const size_t n = size_t(m.out.size() - from);
    std::vector<size_t> order(n);
    std::iota(order.begin(), order.end(), size_t(0));
    const auto key = [&](size_t i) { const ModelVertex& v = m.out[from + qsizetype(i)]; return std::make_tuple(std::llround(v.x * 500), std::llround(v.y * 500), std::llround(v.h * 500)); };
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return key(a) < key(b); });
    std::vector<P> normal(n);
    for (size_t i = 0; i < n;) {
        size_t j = i + 1;
        while (j < n && key(order[j]) == key(order[i])) ++j;
        for (size_t a = i; a < j; ++a) {
            const ModelVertex& v = m.out[from + qsizetype(order[a])];
            const P own{v.nx, v.ny, v.nh};
            P sum{0, 0, 0};
            for (size_t b = i; b < j; ++b) { const ModelVertex& w = m.out[from + qsizetype(order[b])]; const P q{w.nx, w.ny, w.nh}; if (dot(own, q) > crease) sum = sum + q; }
            normal[order[a]] = unitOf(sum);
        }
        i = j;
    }
    for (size_t i = 0; i < n; ++i) { ModelVertex& v = m.out[from + qsizetype(i)]; v.nx = normal[i].x; v.ny = normal[i].y; v.nh = normal[i].h; }
}
/** @brief Coupole : profil passant en courbe par les points donnés (rayon, hauteur). */
void dome(Shaper& m, double x, double y, const QList<RingPoint>& points, const Skin& s, int sides, int fine = 4) {
    QList<RingPoint> profile;
    const qsizetype last = points.size() - 1;
    for (qsizetype k = 0; k < last; ++k)
        for (int i = 0; i < fine; ++i) {   // Catmull-Rom
            const double t = double(i) / fine;
            const RingPoint a = points[qMax(qsizetype(0), k - 1)], b = points[k], c = points[k + 1], d = points[qMin(last, k + 2)];
            const auto at = [t](double p, double q, double r, double v) { return 0.5 * (2 * q + (r - p) * t + (2 * p - 5 * q + 4 * r - v) * t * t + (3 * q - p - 3 * r + v) * t * t * t); };
            profile.append({qMax(0.0, at(a.x, b.x, c.x, d.x)), at(a.y, b.y, c.y, d.y)});
        }
    profile.append(points.last());
    const qsizetype from = m.out.size();
    m.lathe(x, y, profile, s, sides);
    soften(m, from);
}
/** @brief Disque ou couronne horizontale. */
void disc(Shaper& m, double x, double y, double r, double hole, double h, const Skin& s, int n, double turn = 0, double up = 1) {
    for (int k = 0; k < n; ++k) {
        const double a = turn + 2 * kPi * k / n, b = turn + 2 * kPi * (k + 1) / n;
        const auto at = [&](double q, double t) { return P{x + q * qCos(t), y + q * qSin(t), h}; };
        m.quad(at(hole, a), at(hole, b), at(r, b), at(r, a), {0, 0, up}, s);
    }
}
/** @brief Surface tendue entre des rectangles emboîtés ; chaque étage donne ses bords et sa hauteur. Les angles sont coupés en onglet. */
struct Rect { double x0, x1, y0, y1; Rect grown(double d) const { return {x0 - d, x1 + d, y0 - d, y1 + d}; } };
void frame(Shaper& m, const Rect& base, const QList<RingPoint>& profile, const Skin& s, bool inward = false) {   // profil : élargissement, hauteur
    for (qsizetype k = 0; k + 1 < profile.size(); ++k) {
        const Rect a = base.grown(profile[k].x), b = base.grown(profile[k + 1].x);
        const double slope = profile[k].x - profile[k + 1].x, rise = profile[k + 1].y - profile[k].y, sign = inward ? -1 : 1;
        const P p[4] = {{a.x0, a.y0, profile[k].y}, {a.x1, a.y0, profile[k].y}, {a.x1, a.y1, profile[k].y}, {a.x0, a.y1, profile[k].y}};
        const P q[4] = {{b.x0, b.y0, profile[k + 1].y}, {b.x1, b.y0, profile[k + 1].y}, {b.x1, b.y1, profile[k + 1].y}, {b.x0, b.y1, profile[k + 1].y}};
        const P away[4] = {{0, -1, 0}, {1, 0, 0}, {0, 1, 0}, {-1, 0, 0}};
        for (int i = 0; i < 4; ++i) { const int j = (i + 1) % 4; m.quad(p[i], p[j], q[j], q[i], (away[i] * rise + P{0, 0, slope}) * sign, s); }
    }
}
/** @brief Escalier droit le long de v décroissant : il monte de @p h0 à @p h1 en rentrant de @p v0 à @p v1. */
void stairs(Shaper& m, const Front& f, double half, double v0, double v1, double h0, double h1, int steps, const Skin& s) {
    for (int k = 0; k < steps; ++k) {
        const double a = v0 + (v1 - v0) * k / steps, b = v0 + (v1 - v0) * (k + 1) / steps, low = h0 + (h1 - h0) * k / steps, high = h0 + (h1 - h0) * (k + 1) / steps;
        m.quad(f(-half, a, low), f(half, a, low), f(half, a, high), f(-half, a, high), f.out(), s);
        m.quad(f(-half, a, high), f(half, a, high), f(half, b, high), f(-half, b, high), {0, 0, 1}, s);
    }
}
/** @brief Limon plein d'un escalier : un prisme incliné de @p wide, à @p over au-dessus des marches, avec ses deux flancs jusqu'au sol. */
void ramp(Shaper& m, const Front& f, double u, double wide, double v0, double v1, double h0, double h1, double over, const Skin& s) {
    const double a = u - wide / 2, b = u + wide / 2;
    m.quad(f(a, v0, h0 + over), f(b, v0, h0 + over), f(b, v1, h1 + over), f(a, v1, h1 + over), f.out() * (h1 - h0) + P{0, 0, v0 - v1}, s);
    m.quad(f(a, v0, h0), f(b, v0, h0), f(b, v0, h0 + over), f(a, v0, h0 + over), f.out(), s);
    for (double side : {a, b}) { const P away = (f(side, 0, 0) - f(u, 0, 0)); m.quad(f(side, v0, h0), f(side, v1, h0), f(side, v1, h1 + over), f(side, v0, h0 + over), away, s); }
}

/** @brief Section d'un corps drapé : hauteur, demi-axes, centre, profondeur des plis. */
struct Slice { double h, rx, ry, x, y, fold; };
/** @brief Corps drapé : ellipses superposées, creusées de @p folds plis, lumière calculée sur la surface. */
void draped(Shaper& m, const QList<Slice>& body, int folds, const Skin& s, int sides = 64) {
    const auto at = [&](qsizetype k, int i) {
        const Slice& b = body[k];
        const double a = 2 * kPi * i / sides, r = 1 - b.fold * (0.5 + 0.5 * qCos(folds * a + 1.7 * qSin(2 * a)));
        return P{b.x + b.rx * r * qCos(a), b.y + b.ry * r * qSin(a), b.h};
    };
    const qsizetype from = m.out.size();
    for (qsizetype k = 0; k + 1 < body.size(); ++k)
        for (int i = 0; i < sides; ++i) {
            const P a = at(k, i), b = at(k, i + 1), c = at(k + 1, i + 1), d = at(k + 1, i), o{(body[k].x + body[k + 1].x) / 2, (body[k].y + body[k + 1].y) / 2, (body[k].h + body[k + 1].h) / 2};
            m.quad(a, b, c, d, (a + b + c + d) * 0.25 - o, s);
        }
    soften(m, from);
}
/** @brief Ellipsoïde, pour une tête ou une main. */
void ball(Shaper& m, const P& c, double rx, double ry, double rh, const Skin& s, int sides = 14, int rows = 8) {
    const auto at = [&](int k, int i) { const double v = -kPi / 2 + kPi * k / rows, a = 2 * kPi * i / sides; return P{c.x + rx * qCos(v) * qCos(a), c.y + ry * qCos(v) * qSin(a), c.h + rh * qSin(v)}; };
    const qsizetype from = m.out.size();
    for (int k = 0; k < rows; ++k) for (int i = 0; i < sides; ++i) { const P p = (at(k, i) + at(k + 1, i + 1)) * 0.5; m.quad(at(k, i), at(k, i + 1), at(k + 1, i + 1), at(k + 1, i), p - c, s); }
    soften(m, from);
}
/** @brief Tronc de cône entre deux points quelconques : un bras, un tube. */
void limb(Shaper& m, const P& a, const P& b, double ra, double rb, const Skin& s, int sides = 10) {
    const P axis = unitOf(b - a), u = unitOf(qAbs(axis.h) > 0.9 ? cross(axis, P{1, 0, 0}) : cross(axis, P{0, 0, 1})), v = cross(u, axis);
    const qsizetype from = m.out.size();
    for (int i = 0; i < sides; ++i) {
        const double p = 2 * kPi * i / sides, q = 2 * kPi * (i + 1) / sides;
        const P e = u * qCos(p) + v * qSin(p), f = u * qCos(q) + v * qSin(q);
        m.quad(a + e * ra, a + f * ra, b + f * rb, b + e * rb, e + f, s);
    }
    soften(m, from);
}
/** @brief Pierre levée : un bloc tourné autour de la verticale, aminci et un peu irrégulier. */
void megalith(Shaper& m, double x, double y, double turn, double wide, double thick, double h0, double h1, const Skin& s, int seed, double taper = 0.10) {
    const auto pick = [&](int k) { return double((quint32(seed * 97 + k * 31) * 2654435761u) >> 24) / 255.0 - 0.5; };
    QList<P> low, mid, high;
    constexpr double ring[8][2] = {{-1, -0.55}, {-0.72, -1}, {0.72, -1}, {1, -0.55}, {1, 0.55}, {0.72, 1}, {-0.72, 1}, {-1, 0.55}};   // angles abattus
    for (int k = 0; k < 8; ++k) {
        const auto at = [&](double scale, double h, int salt) {
            const double u = ring[k][0] * wide / 2 * scale * (1 + 0.10 * pick(k + salt)), v = ring[k][1] * thick / 2 * scale * (1 + 0.14 * pick(k + salt + 9));
            return P{x + u * qCos(turn) - v * qSin(turn), y + u * qSin(turn) + v * qCos(turn), h};
        };
        low.append(at(1, h0, 0));
        mid.append(at(1.02 - taper * 0.4, h0 + (h1 - h0) * 0.55, 20));
        high.append(at(1 - taper, h1, 40));
    }
    const P c{x, y, 0};
    for (int k = 0; k < 8; ++k) {
        const int j = (k + 1) % 8;
        const P away = (low[k] + low[j]) * 0.5 - c;
        m.quad(low[k], low[j], mid[j], mid[k], {away.x, away.y, 0}, s);
        m.quad(mid[k], mid[j], high[j], high[k], {away.x, away.y, 0}, s);
        m.quad(high[k], high[j], P{x, y, h1}, P{x, y, h1}, {0, 0, 1}, s);
    }
}

// ---- Inde ----

void tajMahal(QList<ModelVertex>& out) {
    // Socle de 95,5 m de côté et 6 m de haut ; mausolée de 57,3 m ; tambour de 12 m, dôme de 23 m, épi de 9,6 m ; 73 m en tout ; minarets de plus de 40 m. Largeur des niches et diamètre extérieur du dôme : estimés.
    Shaper m{out};
    const Skin marble = plain(kMarble), shade = plain(dim(kMarble, 0.84)), inlay = plain({176, 166, 150}), gilt = plain(kGold);
    const double base = 6, roof = 27.2, portal = 33, w = 28.65, cut = 7.6;
    for (int q = 0; q < 4; ++q) {   // socle : arcature aveugle sur les quatre côtés
        const Front f{Shaper::turned({0, -47.75, 0}, q).x, Shaper::turned({0, -47.75, 0}, q).y, q * kPi / 2};
        QList<Opening> blind;
        for (int k = 0; k < 19; ++k) blind.append({Opening::Pointed, -43.2 + 4.8 * k, 1.5, 0.8, 2.6});
        niches(m, -47.75, 47.75, -4, base, blind, 0.35, marble, shade, f);
        m.lattice(f(-47.6, -0.1, base), f(47.6, -0.1, base), f(47.6, -0.1, base + 1.1), f(-47.6, -0.1, base + 1.1), kMarble, Lattice::Railing, 70, 1, 0.10);
    }
    m.quad({-47.75, -47.75, base}, {47.75, -47.75, base}, {47.75, 47.75, base}, {-47.75, 47.75, base}, {0, 0, 1}, plain({222, 214, 202}));
    for (int q = 0; q < 4; ++q) {
        const P side = Shaper::turned({0, -w, 0}, q);
        const Front f{side.x, side.y, q * kPi / 2};
        // Grand portail en saillie et son iwan, puis deux niveaux de niches de chaque côté.
        const double p = 11.6;
        const Front g{f(0, 1.6, 0).x, f(0, 1.6, 0).y, f.turn};
        niches(m, -p, p, base, portal, {Opening{Opening::Pointed, 0, 6.9, base, base + 11.4}}, 7.2, marble, shade, g);
        m.quad(g(-6.9 * 0.45, -7.15, base), g(6.9 * 0.45, -7.15, base), g(6.9 * 0.45, -7.15, base + 9), g(-6.9 * 0.45, -7.15, base + 9), g.out(), plain({120, 108, 92}));   // porte ajourée
        for (double s : {-1.0, 1.0}) {
            m.quad(f(s * p, 0, base), f(s * p, 1.6, base), f(s * p, 1.6, portal), f(s * p, 0, portal), f(s, 0, 0) - f(0, 0, 0), marble);
            m.quad(f(s * p, 0, roof), f(s * p, -3, roof), f(s * p, -3, portal), f(s * p, 0, portal), f(s, 0, 0) - f(0, 0, 0), marble);
            niches(m, s > 0 ? p : -w + cut, s > 0 ? w - cut : -p, base, roof, {Opening{Opening::Pointed, s * (p + w - cut) / 2, 2.9, base + 0.6, base + 5.0}, Opening{Opening::Pointed, s * (p + w - cut) / 2, 2.9, base + 11.0, base + 15.0}}, 2.4, marble, shade, f);
            const P pin = g(s * (p - 0.3), 0.1, 0);   // colonnettes qui dépassent du portail
            m.lathe(pin.x, pin.y, {{0.42, base}, {0.42, portal + 1}, {0.75, portal + 1.4}, {0.30, portal + 2.2}, {0.55, portal + 3.0}, {0.05, portal + 4.6}}, marble, 8);
            // Bandeau d'écriture autour de l'iwan.
            m.quad(g(s * 8.1, 0.06, base + 0.6), g(s * 9.3, 0.06, base + 0.6), g(s * 9.3, 0.06, portal - 2.6), g(s * 8.1, 0.06, portal - 2.6), g.out(), inlay);
        }
        m.quad(g(-9.3, 0.06, portal - 2.6), g(9.3, 0.06, portal - 2.6), g(9.3, 0.06, portal - 1.5), g(-9.3, 0.06, portal - 1.5), g.out(), inlay);
        m.quad(g(-p, 0, portal), g(p, 0, portal), g(p, -4.6, portal), g(-p, -4.6, portal), {0, 0, 1}, marble);
        m.quad(g(-p, -4.6, roof), g(p, -4.6, roof), g(p, -4.6, portal), g(-p, -4.6, portal), g.out() * -1.0, marble);
        // Pan coupé.
        const P corner = Shaper::turned({w - cut / 2, -w + cut / 2, 0}, q);
        const Front c{corner.x, corner.y, q * kPi / 2 + kPi / 4};
        const double half = cut / qSqrt(2.0);
        niches(m, -half, half, base, roof, {Opening{Opening::Pointed, 0, 2.9, base + 0.6, base + 5.0}, Opening{Opening::Pointed, 0, 2.9, base + 11.0, base + 15.0}}, 2.4, marble, shade, c);
        for (double s : {-1.0, 1.0}) { const P pin = c(s * half, 0.1, 0); m.lathe(pin.x, pin.y, {{0.38, base}, {0.38, roof + 1}, {0.66, roof + 1.4}, {0.26, roof + 2.2}, {0.05, roof + 4.2}}, marble, 8); }
        // Toit : un quart de l'octogone.
        m.quad(Shaper::turned({0, 0, roof}, q), Shaper::turned({-w + cut, -w, roof}, q), Shaper::turned({w - cut, -w, roof}, q), Shaper::turned({w, -w + cut, roof}, q), {0, 0, 1}, marble);
        // Kiosque à coupole près du dôme.
        const P k = Shaper::turned({14.8, -14.8, 0}, q);
        m.lathe(k.x, k.y, {{4.3, roof}, {4.3, roof + 1.2}}, marble, 8, kPi / 8);
        disc(m, k.x, k.y, 4.3, 0, roof + 1.2, marble, 8, kPi / 8);
        for (int i = 0; i < 8; ++i) { const double a = kPi / 8 + i * kPi / 4; m.lathe(k.x + 3.5 * qCos(a), k.y + 3.5 * qSin(a), {{0.30, roof + 1.2}, {0.30, roof + 6.6}}, marble, 6); }
        m.lathe(k.x, k.y, {{3.3, roof + 6.0}, {5.0, roof + 6.5}, {5.0, roof + 6.8}, {3.6, roof + 7.4}, {3.6, roof + 8.0}, {3.95, roof + 9.2}, {3.6, roof + 10.8}, {2.4, roof + 12.4}, {0.9, roof + 13.5}, {0.25, roof + 14.1}, {0.30, roof + 14.8}, {0.04, roof + 16.4}}, marble, 16);
        // Minaret : trois balcons et un kiosque.
        const P t = Shaper::turned({44.2, -44.2, 0}, q);
        const double top = base + 41.6;
        m.lathe(t.x, t.y, {{3.4, base}, {3.4, base + 1.0}, {2.9, base + 1.2}, {2.62, base + 11.6}, {3.6, base + 12.4}, {3.6, base + 13.4}, {2.50, base + 13.5}, {2.28, base + 23.4}, {3.2, base + 24.2}, {3.2, base + 25.2}, {2.16, base + 25.3}, {1.95, base + 34.0}, {2.9, base + 34.8}, {2.9, base + 35.6}}, marble, 16);
        disc(m, t.x, t.y, 2.9, 0, base + 35.4, marble, 16);
        for (int i = 0; i < 8; ++i) { const double a = i * kPi / 4; m.lathe(t.x + 1.7 * qCos(a), t.y + 1.7 * qSin(a), {{0.18, base + 35.4}, {0.18, base + 37.8}}, marble, 5); }
        m.lathe(t.x, t.y, {{1.5, base + 37.6}, {2.4, base + 37.9}, {2.4, base + 38.1}, {1.7, base + 38.3}, {1.75, base + 39.0}, {1.2, base + 40.0}, {0.3, base + 40.7}, {0.04, top}}, marble, 14);
    }
    // Tambour, dôme en bulbe, fleur de lotus, épi.
    m.lathe(0, 0, {{12.2, roof - 1}, {12.2, roof + 1.8}, {10.9, roof + 2.1}, {10.9, 38.6}, {11.5, 39.1}, {11.5, 39.7}, {10.9, 40.2}}, marble, 40);
    m.lathe(0, 0, {{11.0, 38.0}, {11.02, 38.6}}, inlay, 40);
    dome(m, 0, 0, {{10.7, 40.2}, {11.7, 42.4}, {12.15, 45.0}, {12.1, 47.8}, {11.3, 51.0}, {9.7, 54.2}, {7.5, 57.0}, {5.1, 59.4}, {3.0, 61.3}, {1.5, 62.8}, {0.8, 63.6}}, marble, 48);   // renflé au quart, resserré en pointe
    m.lathe(0, 0, {{2.9, 61.1}, {3.3, 61.5}, {1.9, 62.6}, {0.9, 63.5}}, marble, 16);
    m.lathe(0, 0, {{0.8, 63.4}, {0.35, 64.4}, {0.95, 65.6}, {0.30, 66.8}, {0.70, 67.8}, {0.22, 68.8}, {0.45, 69.8}, {0.12, 70.8}, {0.04, 73.0}}, gilt, 12);
}

// ---- Océanie ----

/** @brief Coque de l'opéra : deux moitiés symétriques, faites d'arcs de grand cercle qui partent d'un même pied, sur une sphère de 75,2 m. */
struct Shell {
    double foot, footY, footH;   ///< Pied : écart à l'axe, place le long de l'axe, hauteur
    double heelY, heelH;   ///< Talon de l'arête
    double tipY, tipH;   ///< Pointe, à l'avant
};
/** @brief Centre de la sphère de rayon @p r qui passe par trois points, du côté de @p inside. */
P sphereCenter(const P& a, const P& b, const P& c, double r, const P& inside) {
    const P u = b - a, v = c - a, n = cross(u, v);
    const P mid = a + (cross(n, u) * dot(v, v) + cross(v, n) * dot(u, u)) * (1 / (2 * dot(n, n)));
    const double left = r * r - dot(mid - a, mid - a);
    const P up = unitOf(n) * qSqrt(qMax(0.0, left)), p = mid + up, q = mid - up;
    return norm(p - inside) < norm(q - inside) ? p : q;
}
template <class Place>
void shell(Shaper& m, const Shell& s, const Skin& tile, const Skin& inner, const Skin& glass, const Place& place) {
    constexpr double radius = 75.2;
    constexpr int ribs = 14, along = 12;
    const P heel{0, s.heelY, s.heelH}, tip{0, s.tipY, s.tipH};
    P mouth[2][along + 1];
    for (int side = 0; side < 2; ++side) {
        const double x = side ? 1 : -1;
        const P foot{x * s.foot, s.footY, s.footH};
        const P c = sphereCenter(foot, heel, tip, radius, {-x * 40, (s.footY + s.heelY) / 2, -60});
        const double a0 = std::atan2(heel.h - c.h, heel.y - c.y), a1 = a0 + std::remainder(std::atan2(tip.h - c.h, tip.y - c.y) - a0, 2 * kPi), ridge = qSqrt(radius * radius - c.x * c.x);
        const auto at = [&](int k, int i, double r) {   // côte k, point i depuis le pied
            const double a = a0 + (a1 - a0) * k / ribs, t = double(i) / along;
            const P p = unitOf(foot - c), q = unitOf(P{-c.x, ridge * qCos(a), ridge * qSin(a)});
            const double w = std::acos(qBound(-1.0, dot(p, q), 1.0));
            return c + (p * (qSin((1 - t) * w) / qSin(w)) + q * (qSin(t * w) / qSin(w))) * r;
        };
        for (int k = 0; k < ribs; ++k)
            for (int i = 0; i < along; ++i)
                for (bool in : {false, true}) {
                    const double r = in ? radius - 1.3 : radius;
                    const P p[4] = {at(k, i, r), at(k + 1, i, r), at(k + 1, i + 1, r), at(k, i + 1, r)};
                    const P away = ((p[0] + p[2]) * 0.5 - c) * (in ? -1.0 : 1.0), o = place(0, 0, 0);
                    m.quad(place(p[0].x, p[0].y, p[0].h), place(p[1].x, p[1].y, p[1].h), place(p[2].x, p[2].y, p[2].h), place(p[3].x, p[3].y, p[3].h), place(away.x, away.y, away.h) - o, in ? inner : tile);
                }
        for (int i = 0; i < along; ++i) {   // tranche de la bouche
            const P p = at(ribs, i, radius), q = at(ribs, i + 1, radius), r = at(ribs, i + 1, radius - 1.3), t = at(ribs, i, radius - 1.3), o = place(0, 0, 0);
            m.quad(place(p.x, p.y, p.h), place(q.x, q.y, q.h), place(r.x, r.y, r.h), place(t.x, t.y, t.h), place(0, s.tipY > s.heelY ? 1 : -1, 0) - o, inner);
        }
        for (int i = 0; i <= along; ++i) mouth[side][i] = at(ribs - 2, i, radius - 1.2);
    }
    const P o = place(0, 0, 0), away = place(0, s.tipY > s.heelY ? 1 : -1, 0) - o;   // verrière en retrait
    for (int i = 0; i < along; ++i) {
        const P a = mouth[0][i], b = mouth[1][i], c = mouth[1][i + 1], d = mouth[0][i + 1];
        m.quad(place(a.x, a.y, a.h), place(b.x, b.y, b.h), place(c.x, c.y, c.h), place(d.x, d.y, d.h), away, glass);
    }
}
void sydneyOpera(QList<ModelVertex>& out) {
    // 183 × 120 m ; 65 m de haut ; coques taillées dans une sphère de 75,2 m. Place et hauteur de chaque coque, écart des deux salles : estimés d'après des vues, à vérifier.
    Shaper m{out};
    const Skin tile = plain({240, 238, 230}), inner = plain({206, 196, 180}), glass = glazing({122, 110, 98}), granite = plain({186, 154, 136}), step = plain({176, 146, 128});
    // Socle à pans : large au sud, arrondi en étrave au nord.
    const QList<RingPoint> plan{{-47, -66}, {47, -66}, {56, -30}, {54, 30}, {43, 74}, {20, 90}, {-20, 90}, {-45, 74}, {-58, 30}, {-60, -30}};
    const auto podium = [&](double scale, double h0, double h1) {
        for (qsizetype i = 0; i < plan.size(); ++i) {
            const RingPoint a = plan[i], b = plan[(i + 1) % plan.size()];
            const P p{a.x * scale, a.y * scale, h0}, q{b.x * scale, b.y * scale, h0};
            m.quad(p, q, {q.x, q.y, h1}, {p.x, p.y, h1}, {(p.x + q.x) / 2, (p.y + q.y) / 2, 0}, granite);
            m.quad({p.x, p.y, h1}, {q.x, q.y, h1}, {0, 0, h1}, {0, 0, h1}, {0, 0, 1}, granite);
        }
    };
    podium(1.0, -5, 7.5);
    podium(0.86, 7.5, 13.0);
    const Front south{0, 0, 0};
    stairs(m, south, 43, 91, 56, 0, 13, 40, step);
    for (double s : {-1.0, 1.0}) ramp(m, south, s * 43.6, 1.2, 91, 56, 0, 13, 0.4, granite);
    // Grande salle à l'ouest, opéra à l'est, restaurant au sud-ouest. Chaque groupe : une coque vers le sud, trois vers le port.
    const auto hall = [&](double x, double y, double turn, double k) {
        const double c = qCos(turn), n = qSin(turn);
        const auto place = [=](double u, double v, double h) { return P{x + k * (u * c - v * n), y + k * (u * n + v * c), 13 + k * h}; };
        shell(m, {16.5, -20, 0, -6, 21, -47, 32}, tile, inner, glass, place);
        shell(m, {21.5, 9, 0, -8, 20, 34, 52}, tile, inner, glass, place);
        shell(m, {18.5, 31, 0, 17, 18, 55, 40}, tile, inner, glass, place);
        shell(m, {13.5, 51, 0, 41, 13, 69, 24.5}, tile, inner, glass, place);
        for (double s : {-1.0, 1.0}) {   // petites coques de côté entre les deux grandes
            const P a = place(s * 16.5, -20, 0), b = place(s * 21.5, 9, 0), d = place(0, -7, 20.6), o = place(0, -7, 0), e = (a + b) * 0.5;
            const P bulge = mix(e, d, 0.5) + unitOf(P{e.x - o.x, e.y - o.y, 12}) * (4.0 * k);
            for (const auto& t : {std::pair<P, P>{a, b}, {b, d}, {d, a}}) m.quad(t.first, t.second, bulge, bulge, bulge - o, tile);
        }
    };
    hall(-26, -6, 0.045, 1.0);
    hall(25, -4, -0.06, 0.83);
    const auto dining = [&](double u, double v, double h) { return P{-38 + 0.36 * u, -50 + 0.36 * v, 13 + 0.36 * h}; };
    shell(m, {17, -12, 0, 0, 20, -40, 34}, tile, inner, glass, dining);
    shell(m, {18, 12, 0, 0, 20, 34, 40}, tile, inner, glass, dining);
}

// ---- Amériques ----

void liberty(QList<ModelVertex>& out) {
    // 92,99 m du sol à la flamme ; statue de 46,05 m, 33,86 m du talon à la tête ; tête de 5,26 m, bras de 12,8 m, tablette de 7,19 × 4,14 × 0,61 m (National Park Service). Fort en étoile à onze pointes et largeurs du piédestal : estimés.
    Shaper m{out};
    constexpr Paint patina{128, 172, 152};
    const Skin copper = plain(patina), deep = plain(dim(patina, 0.82)), granite = masonry({196, 184, 164}), smooth = plain({202, 192, 174}), gilt = plain(kGold), fort = masonry({158, 146, 130});
    constexpr int points = 11;
    for (int k = 0; k < points; ++k) {
        const auto at = [&](double q, double r, double h) { const double a = 2 * kPi * q / points + 0.2; return P{r * qCos(a), r * qSin(a), h}; };
        for (double s : {-0.5, 0.5}) {
            const P a = at(k, 45, 0), b = at(k + s, 32, 0);
            m.quad({a.x, a.y, -4}, {b.x, b.y, -4}, {b.x, b.y, 7.5}, {a.x, a.y, 7.5}, a + b, fort);
            m.quad({a.x, a.y, 7.5}, {b.x, b.y, 7.5}, {0, 0, 7.5}, {0, 0, 7.5}, {0, 0, 1}, plain({128, 142, 98}));
        }
    }
    m.block(-16.5, 16.5, -16.5, 16.5, 7.5, 10.5, smooth);
    m.block(-13.9, 13.9, -13.9, 13.9, 10.5, 19.8, granite, 3.6);
    m.block(-10.9, 10.9, -10.9, 10.9, 19.8, 21.2, smooth, 0, true);
    for (int q = 0; q < 4; ++q) {   // piédestal : loge à colonnes sur chaque face
        const P side = Shaper::turned({0, -8.3, 0}, q);
        const Front f{side.x, side.y, q * kPi / 2};
        m.block(qMin(side.x * 0.97, 0.0) - (side.x ? 0 : 8.3), qMax(side.x * 0.97, 0.0) + (side.x ? 0 : 8.3), qMin(side.y * 0.97, 0.0) - (side.y ? 0 : 8.3), qMax(side.y * 0.97, 0.0) + (side.y ? 0 : 8.3), 21.2, 29, granite);
        niches(m, -8.3, 8.3, 29, 41, {Opening{Opening::Flat, 0, 4.6, 30, 39.5}}, 2.2, granite, plain({92, 86, 78}), f);
        for (double u : {-2.9, -0.97, 0.97, 2.9}) { const P c = f(u, -0.7, 0); m.lathe(c.x, c.y, {{0.55, 30}, {0.48, 30.5}, {0.42, 38.8}, {0.6, 39.5}}, smooth, 10); }
    }
    m.block(-9.3, 9.3, -9.3, 9.3, 41, 42.6, smooth, 0, true);
    m.block(-7.9, 7.9, -7.9, 7.9, 42.6, 45.6, granite);
    m.block(-8.9, 8.9, -8.9, 8.9, 45.6, 46.94, smooth, 0, true);
    // Robe et manteau. L'axe y est la direction du regard ; le bras droit, levé, est du côté x positif quand on regarde dans ce sens.
    const double b = 46.94;
    draped(m, {{b, 5.3, 4.9, 0, 0, 0.16}, {b + 4, 4.9, 4.5, 0, -0.1, 0.17}, {b + 10, 4.55, 4.0, 0.1, -0.2, 0.17}, {b + 15, 4.4, 3.75, 0.1, -0.2, 0.14}, {b + 19, 4.5, 3.6, 0, -0.1, 0.11}, {b + 23, 4.4, 3.3, 0, 0, 0.08}, {b + 25.6, 4.0, 2.7, 0, 0, 0.05}, {b + 27.2, 2.5, 2.0, 0, 0, 0.03}, {b + 28.3, 1.45, 1.5, 0, 0.1, 0}, {b + 29.4, 1.3, 1.4, 0, 0.2, 0}}, 15, copper);
    draped(m, {{b + 1, 2.4, 1.5, -2.6, 3.3, 0.2}, {b + 9, 2.3, 1.6, -2.5, 2.9, 0.2}, {b + 17, 2.2, 1.6, -2.6, 2.5, 0.16}, {b + 24, 1.7, 1.2, -2.7, 1.6, 0.1}, {b + 26, 0.5, 0.4, -2.4, 0.9, 0}}, 7, deep, 28);   // pan de la stola, à gauche
    const double chin = b + 28.6;
    ball(m, {0, 0.35, chin + 2.5}, 1.52, 1.8, 2.6, copper, 18, 10);
    ball(m, {0, 2.05, chin + 2.1}, 0.28, 0.42, 0.72, copper, 8, 6);   // nez
    ball(m, {0, -1.1, chin + 2.6}, 1.5, 1.3, 1.7, deep, 12, 6);   // chignon
    m.lathe(0, 0.3, {{1.75, chin + 3.5}, {2.05, chin + 3.7}, {2.2, chin + 4.7}, {1.9, chin + 4.8}}, copper, 20);
    for (int k = 0; k < 7; ++k) {   // sept rayons, en éventail au-dessus du front
        const double a = kPi * (k + 0.5) / 7, c = qCos(a), s = qSin(a);
        limb(m, {2.0 * c, 0.6 + 1.0 * s * 0.5, chin + 4.2 + 0.5 * s}, {4.7 * c, 1.0 + 1.3 * s, chin + 4.6 + 3.1 * s}, 0.30, 0.05, copper, 5);
    }
    const P shoulder{3.3, 0, b + 24.4}, elbow{5.0, 0.7, b + 30.6}, wrist{5.5, 1.1, b + 37.0};
    limb(m, shoulder, elbow, 2.0, 1.45, copper, 14);
    limb(m, elbow, wrist, 1.35, 0.85, copper, 14);
    draped(m, {{b + 22, 1.2, 1.4, 4.4, -0.2, 0.2}, {b + 25, 1.5, 1.6, 4.6, 0, 0.2}, {b + 29.5, 1.5, 1.5, 5.0, 0.5, 0.15}}, 6, copper, 20);   // manche retroussée
    ball(m, {5.55, 1.15, b + 37.6}, 0.95, 0.95, 1.1, copper, 10, 6);
    m.lathe(5.55, 1.15, {{0.45, b + 35.6}, {0.55, b + 38.6}, {1.0, b + 39.4}, {1.95, b + 40.0}, {1.95, b + 40.3}}, copper, 14);
    disc(m, 5.55, 1.15, 1.95, 0, b + 40.3, copper, 14);
    for (int k = 0; k < 14; ++k) {   // galerie de la torche
        const double p = 2 * kPi * k / 14, q = 2 * kPi * (k + 1) / 14;
        const auto at = [&](double a, double h) { return P{5.55 + 1.9 * qCos(a), 1.15 + 1.9 * qSin(a), h}; };
        m.lattice(at(p, b + 40.3), at(q, b + 40.3), at(q, b + 41.3), at(p, b + 41.3), patina, Lattice::Railing, 3, 1, 0.1);
    }
    m.lathe(5.55, 1.15, {{0.7, b + 40.3}, {0.9, b + 41.2}, {1.45, b + 42.2}, {1.30, b + 43.4}, {0.75, b + 44.7}, {0.04, b + 46.05}}, gilt, 12);
    // Bras gauche et tablette, contre la hanche.
    limb(m, {-3.5, 0, b + 24.2}, {-5.0, 1.0, b + 18.6}, 1.9, 1.45, copper, 14);
    limb(m, {-5.0, 1.0, b + 18.6}, {-3.9, 4.0, b + 17.4}, 1.35, 0.85, copper, 12);
    const P t{-4.3, 4.3, b + 20.4}, u = unitOf(P{0.86, 0.5, 0}), v = unitOf(P{-0.10, -0.16, 1}), n = cross(v, u);
    for (double s : {-1.0, 1.0}) {
        const P c = t + n * (0.30 * s);
        m.quad(c - u * 2.07 - v * 3.6, c + u * 2.07 - v * 3.6, c + u * 2.07 + v * 3.6, c - u * 2.07 + v * 3.6, n * s, copper);
        m.quad(t + u * (2.07 * s) - v * 3.6 - n * 0.3, t + u * (2.07 * s) - v * 3.6 + n * 0.3, t + u * (2.07 * s) + v * 3.6 + n * 0.3, t + u * (2.07 * s) + v * 3.6 - n * 0.3, u * s, copper);
        m.quad(t + v * (3.6 * s) - u * 2.07 - n * 0.3, t + v * (3.6 * s) + u * 2.07 - n * 0.3, t + v * (3.6 * s) + u * 2.07 + n * 0.3, t + v * (3.6 * s) - u * 2.07 + n * 0.3, v * s, copper);
    }
}

void corcovado(QList<ModelVertex>& out) {
    // Statue de 30 m sur un piédestal de 8 m ; 28 m d'une main à l'autre ; tête de 3,75 m, mains de 3,20 m, tunique large de 8,50 m.
    Shaper m{out};
    const Skin stone = plain({206, 204, 192}), shade = plain({184, 182, 170}), black = plain({88, 84, 80});
    m.block(-7.5, 7.5, -7.5, 7.5, -6, 0.6, plain({170, 164, 152}));
    m.block(-4.9, 4.9, -4.9, 4.9, 0.6, 7.2, black, 0.35);
    m.block(-5.0, 5.0, -5.0, 5.0, 7.2, 8.0, black, 0, true);
    draped(m, {{8, 4.25, 3.3, 0, 0, 0.13}, {13, 3.75, 2.9, 0, 0, 0.14}, {19, 3.3, 2.5, 0, 0, 0.12}, {25, 3.15, 2.25, 0, 0, 0.09}, {29.5, 3.3, 2.1, 0, 0, 0.05}, {32.0, 3.0, 1.85, 0, 0, 0.03}, {33.3, 1.5, 1.3, 0, 0.1, 0}, {34.4, 0.95, 1.0, 0, 0.25, 0}}, 13, stone);
    draped(m, {{10, 1.1, 0.7, 1.3, 3.0, 0.2}, {20, 1.2, 0.8, 1.2, 2.35, 0.18}, {29, 1.0, 0.7, 0.9, 1.8, 0.1}, {31.5, 0.3, 0.3, 0.5, 1.5, 0}}, 5, shade, 20);   // pan du manteau
    ball(m, {0, 0.35, 36.0}, 1.12, 1.35, 2.0, stone, 16, 10);
    ball(m, {0, -0.28, 36.05}, 1.38, 1.2, 1.85, shade, 16, 10);   // chevelure
    ball(m, {0, 1.1, 34.9}, 0.62, 0.62, 0.75, shade, 10, 6);   // barbe
    ball(m, {0, 1.62, 36.0}, 0.2, 0.3, 0.5, stone, 8, 6);   // nez
    for (double s : {-1.0, 1.0}) {
        // Manche : haute à l'épaule, elle pend sous le bras.
        const qsizetype sleeve = out.size();
        QList<P> ring[5];
        const double at[5] = {2.2, 4.8, 7.6, 10.0, 11.2}, up[5] = {1.75, 1.55, 1.35, 1.15, 0.95}, down[5] = {2.9, 2.5, 2.2, 1.9, 1.5}, deep[5] = {1.75, 1.5, 1.3, 1.1, 0.9};
        for (int k = 0; k < 5; ++k) for (int i = 0; i < 12; ++i) { const double a = 2 * kPi * i / 12, h = qSin(a); ring[k].append({s * at[k], deep[k] * qCos(a), 30.6 - 0.02 * at[k] + h * (h > 0 ? up[k] : down[k])}); }
        for (int k = 0; k < 4; ++k) for (int i = 0; i < 12; ++i) { const int j = (i + 1) % 12; const P c{s * (at[k] + at[k + 1]) / 2, 0, 30.3}; m.quad(ring[k][i], ring[k][j], ring[k + 1][j], ring[k + 1][i], (ring[k][i] + ring[k + 1][j]) * 0.5 - c, stone); }
        for (int i = 0; i < 12; ++i) m.quad(ring[4][i], ring[4][(i + 1) % 12], {s * 11.2, 0, 30.2}, {s * 11.2, 0, 30.2}, {s, 0, 0}, shade);
        soften(m, sleeve);
        limb(m, {s * 10.8, 0, 30.4}, {s * 12.0, 0, 30.4}, 0.72, 0.55, stone, 10);
        ball(m, {s * 12.45, 0.05, 30.4}, 1.55, 0.36, 0.66, stone, 12, 6);
    }
}

void kukulkan(QList<ModelVertex>& out) {
    // Base de 55,3 m ; neuf gradins jusqu'à 24 m, temple de 6 m ; 91 marches par côté. Largeur du sommet et des escaliers : de mémoire, à vérifier.
    Shaper m{out};
    constexpr Paint lime{196, 188, 168};
    const Skin stone = masonry(lime), smooth = plain(lime), edge = plain(dim(lime, 0.86)), dark = plain({70, 64, 56});
    constexpr double low = 27.65, high = 9.8;
    for (int k = 0; k < 9; ++k) {
        const double a = low + (high - low) * k / 9.0, h0 = k ? 24.0 * k / 9 : -3, h1 = 24.0 * (k + 1) / 9;
        m.block(-a, a, -a, a, h0, h1, stone, 0.62);
        for (int q = 0; q < 4; ++q) {   // panneaux en saillie des gradins
            const Front f{Shaper::turned({0, -a + 0.28, 0}, q).x, Shaper::turned({0, -a + 0.28, 0}, q).y, q * kPi / 2};
            const int panels = 6 - k / 2;
            for (int i = 0; i < panels; ++i) for (double s : {-1.0, 1.0}) {
                const double span = a - 5.6, u = s * (5.4 + span * (i + 0.5) / panels), w = span / panels * 0.34, z0 = qMax(0.3, h0 + 0.75), z1 = h1 - 0.45;
                m.quad(f(u - w, 0.16, z0), f(u + w, 0.16, z0), f(u + w, 0.10, z1), f(u - w, 0.10, z1), f.out(), edge);
            }
        }
    }
    for (int q = 0; q < 4; ++q) {
        const Front f{0, 0, q * kPi / 2};
        constexpr double v0 = 31.2, v1 = 9.5;
        stairs(m, f, 3.9, v0, v1, 0, 24, 91, smooth);
        for (double s : {-1.0, 1.0}) {
            ramp(m, f, s * 4.45, 1.1, v0, v1, 0, 24, 0.55, stone);
            if (q == 2) {   // têtes de serpent, au pied de l'escalier nord
                const P h = f(s * 4.45, v0 + 1.0, 0);
                m.block(h.x - 0.55, h.x + 0.55, h.y - 1.3, h.y + 1.3, -1, 1.25, smooth, 0.16);
                m.block(h.x - 0.45, h.x + 0.45, h.y + 0.7, h.y + 1.9, 0.75, 1.35, smooth, 0.1, true);
            }
        }
    }
    // Temple : porte large au nord, divisée par deux colonnes en serpent.
    const Front north{0, 6.6, kPi};
    niches(m, -7.0, 7.0, 24, 28.2, {Opening{Opening::Flat, 0, 3.2, 24, 27}}, 3.0, stone, dark, north);
    for (double s : {-1.0, 1.0}) { m.lathe(s * 1.15, 6.2, {{0.42, 24}, {0.42, 27}}, smooth, 10); const Front e{s * 7.0, 0, s * kPi / 2}; niches(m, -6.6, 6.6, 24, 28.2, {Opening{Opening::Flat, 0, 0.9, 24, 26.6}}, 1.6, stone, dark, e); }
    niches(m, -7.0, 7.0, 24, 28.2, {Opening{Opening::Flat, 0, 0.9, 24, 26.6}}, 1.6, stone, dark, {0, -6.6, 0});
    m.block(-7.3, 7.3, -6.9, 6.9, 28.2, 28.6, edge, 0, true);
    m.block(-7.0, 7.0, -6.6, 6.6, 28.6, 29.5, stone, 0.1);
    m.block(-7.2, 7.2, -6.8, 6.8, 29.5, 30.0, edge, 0, true);
}

// ---- Égypte ----

void greatPyramid(QList<ModelVertex>& out) {
    // Base de 230,3 m et hauteur actuelle de 138,8 m ; les assises sont regroupées en 96 bandes régulières.
    Shaper m{out};
    constexpr double half = 115.15, base = -2.0, top = 138.8;
    const Skin limestone = masonry({198, 180, 148}, FacadeStyle::Pyramid), course = masonry({185, 164, 131}, FacadeStyle::Pyramid);
    constexpr int bands = 96;
    for (int k = 0; k < bands; ++k) {
        const double h0 = base + (top - base) * k / bands, h1 = base + (top - base) * (k + 1) / bands;
        const double r0 = half * (1 - qMax(0.0, h0) / top), r1 = half * (1 - h1 / top);
        const P low[4] = {{-r0, -r0, h0}, {r0, -r0, h0}, {r0, r0, h0}, {-r0, r0, h0}};
        const P high[4] = {{-r1, -r1, h1}, {r1, -r1, h1}, {r1, r1, h1}, {-r1, r1, h1}};
        const Skin& stone = k % 8 == 7 ? course : limestone;
        for (int side = 0; side < 4; ++side) {
            const int next = (side + 1) % 4;
            const P face = (low[side] + low[next]) * 0.5;
            m.quad(low[side], low[next], high[next], high[side], face, stone);
        }
    }
}

void petraTreasury(QList<ModelVertex>& out) {
    // Façade d'environ 25 m sur 39,5 m ; la paroi rocheuse et les sculptures sont schématiques.
    Shaper m{out};
    const Skin rock = masonry({168, 91, 67}, FacadeStyle::Ruin), sandstone = masonry({202, 125, 92}, FacadeStyle::Classical);
    const Skin trim = plain({185, 103, 74}), shadow = plain({62, 42, 37});
    const Front front{0, -8, 0};
    m.block(-15.5, 15.5, -8.5, 8.5, -2, 28, rock);
    m.block(-14, 14, -8.9, -8.2, -1.5, 1.1, sandstone, 0.3);
    m.block(-2.2, 2.2, -9.05, -8.92, 0, 6.4, shadow);

    for (double x : {-10.8, -5.3, 5.3, 10.8}) {
        m.lathe(x, -8.8, {{0.72, 0}, {0.72, 0.7}, {0.43, 1.0}, {0.43, 9.7}, {0.72, 10.0}, {0.72, 10.8}, {0.96, 11.0}}, sandstone, 12);
        m.block(x - 1.1, x + 1.1, -9.4, -8.4, 10.8, 11.6, trim, 0.15);
    }
    m.beam(front(-13.5, 1.0, 12), front(13.5, 1.0, 12), 1.0, 1.1, trim);
    m.beam(front(-12.7, 1.0, 13.3), front(12.7, 1.0, 13.3), 0.55, 0.45, sandstone);

    for (double x : {-7.6, -2.5, 2.5, 7.6}) {
        m.lathe(x, -8.9, {{0.53, 14.0}, {0.53, 14.6}, {0.36, 14.9}, {0.36, 22.8}, {0.56, 23.1}, {0.56, 24.0}, {0.8, 24.2}}, sandstone, 12);
        m.block(x - 0.9, x + 0.9, -9.4, -8.4, 23.9, 24.7, trim, 0.12);
    }
    m.beam(front(-10.2, 1.0, 25.0), front(10.2, 1.0, 25.0), 0.9, 0.8, trim);
    const RingPoint pedimentCells[3] = {{0, 0}, {1, 0}, {0.5, 1}};
    m.triangle(front(-10.0, 1.0, 25.4), front(10.0, 1.0, 25.4), front(0, 1.0, 34.0), front(0, -1, 0), sandstone, pedimentCells);
    m.lathe(0, -8.8, {{0.9, 34.0}, {1.6, 34.4}, {1.6, 35.0}, {1.2, 35.3}, {1.2, 36.0}, {0.9, 36.4}, {0.9, 37.7}, {0.45, 38.3}, {0.02, 39.5}}, trim, 16);
}

// ---- Grande Muraille ----

/** @brief Tracé de la Muraille, puis ses points d'appui, calculés une fois. */
struct WallTrace {
    QList<RingPoint> nodes;   ///< Points donnés (m, est et nord)
    QList<RingPoint> line;   ///< Axe, un point tous les kWallStep mètres
    QList<QList<double>> posts;   ///< Appuis : un par point de l'axe, puis un par tour
    QList<int> towers;   ///< Rang de chaque tour sur l'axe
};
constexpr double kWallStep = 5.0;
constexpr int kWallTowers = 23;   ///< Vingt-trois tours sur 2 250 m
/** @brief Échantillonne la courbe qui passe par les points donnés. */
void layWall(WallTrace& w) {
    w.line.clear(); w.posts.clear(); w.towers.clear();
    QList<RingPoint> fine;
    const qsizetype last = w.nodes.size() - 1;
    for (qsizetype k = 0; k < last; ++k)
        for (int i = 0; i < 40; ++i) {
            const double t = i / 40.0;
            const RingPoint a = w.nodes[qMax(qsizetype(0), k - 1)], b = w.nodes[k], c = w.nodes[k + 1], d = w.nodes[qMin(last, k + 2)];
            const auto at = [t](double p, double q, double r, double v) { return 0.5 * (2 * q + (r - p) * t + (2 * p - 5 * q + 4 * r - v) * t * t + (3 * q - p - 3 * r + v) * t * t * t); };
            fine.append({at(a.x, b.x, c.x, d.x), at(a.y, b.y, c.y, d.y)});
        }
    fine.append(w.nodes.last());
    w.line.append(fine.first());
    double owed = kWallStep;
    for (qsizetype i = 1; i < fine.size(); ++i) {
        RingPoint a = fine[i - 1];
        const RingPoint b = fine[i];
        for (double l = qHypot(b.x - a.x, b.y - a.y); l >= owed; l = qHypot(b.x - a.x, b.y - a.y)) { a = {a.x + (b.x - a.x) * owed / l, a.y + (b.y - a.y) * owed / l}; w.line.append(a); owed = kWallStep; }
        owed -= qHypot(b.x - a.x, b.y - a.y);
    }
    const int n = int(w.line.size()), count = qBound(2, qRound(n * kWallStep / 2250 * kWallTowers), 60);
    for (int k = 0; k < count; ++k) {   // espacement un peu irrégulier, jamais deux tours au même endroit
        const double shift = k == 0 || k + 1 == count ? 0 : 0.28 * qSin(k * 2.4 + 0.7);
        w.towers.append(qBound(1, qRound((k + shift) / (count - 1) * (n - 1)), n - 2));
    }
    for (const RingPoint& p : w.line) w.posts.append({p.x, p.y});
    for (int t : w.towers) w.posts.append({w.line[t].x, w.line[t].y});
}
WallTrace& wallTrace() {
    // De la tour 1, au sud-est, à la tour 23, au nord-ouest. Les deux bouts viennent de positions publiées du site ; les détours entre eux sont une ESTIMATION, à remplacer par un relevé : clé « trace » de
    // data/monuments.json.
    static WallTrace w = [] {
        WallTrace o;
        o.nodes = {{620, -890}, {520, -800}, {455, -660}, {330, -590}, {215, -470}, {190, -320}, {70, -215}, {-60, -130}, {-85, 15}, {-205, 120}, {-250, 265}, {-380, 355}, {-420, 500}, {-510, 640}, {-500, 760}, {-620, 890}};
        layWall(o);
        return o;
    }();
    return w;
}
const QList<QList<double>>& wallPosts() { return wallTrace().posts; }

/** @brief Tour de guet : soubassement plein, étage voûté à trois fenêtres par face, terrasse crénelée, parfois un pavillon. */
void watchtower(Shaper& m, const P& c, double along, double half, bool lodge, const Skin& stone, const Skin& brick, const Skin& cap, const Skin& dark, const Skin& tile) {
    const double base = 3.4, body = 9.4, deck = 10.0;
    for (int side = 0; side < 4; ++side) {
        const double a = along + side * kPi / 2;
        const Front f{c.x + qSin(a) * half, c.y - qCos(a) * half, a};
        m.quad(f(-half - 0.5, 0.5, -7), f(half + 0.5, 0.5, -7), f(half, 0, base), f(-half, 0, base), f.out(), stone);   // granit, en fruit
        QList<Opening> windows;
        for (int k = -1; k <= 1; ++k) windows.append({Opening::Round, k * half * 0.56, k == 0 && side % 2 == 1 ? 0.75 : 0.52, k == 0 && side % 2 == 1 ? base + 0.9 : base + 2.0, base + 3.4});   // une porte vers le chemin de ronde
        niches(m, -half, half, base, body, windows, 1.0, brick, dark, f);
        for (const Opening& o : windows) m.archivolt(o, 0.28, 0, 0.07, cap, [&](double u, double v, double h) { return f(u, v, h); });
        m.quad(f(-half - 0.25, 0.25, body), f(half + 0.25, 0.25, body), f(half + 0.25, 0.25, body + 0.35), f(-half - 0.25, 0.25, body + 0.35), f.out(), cap);   // trois rangs de briques en saillie
        m.quad(f(-half - 0.25, 0.25, body + 0.35), f(half + 0.25, 0.25, body + 0.35), f(half, -0.45, body + 0.35), f(-half, -0.45, body + 0.35), {0, 0, 1}, cap);
        // Parapet et merlons, percés d'une meurtrière.
        m.quad(f(-half, 0.05, body + 0.35), f(half, 0.05, body + 0.35), f(half, 0.05, deck + 0.8), f(-half, 0.05, deck + 0.8), f.out(), brick);
        m.quad(f(-half, -0.40, deck), f(half, -0.40, deck), f(half, -0.40, deck + 0.8), f(-half, -0.40, deck + 0.8), f.out() * -1.0, brick);
        m.quad(f(-half, 0.05, deck + 0.8), f(half, 0.05, deck + 0.8), f(half, -0.40, deck + 0.8), f(-half, -0.40, deck + 0.8), {0, 0, 1}, cap);
        const int merlons = qMax(3, qRound(half * 2 / 1.9));
        for (int k = 0; k < merlons; ++k) {
            const double u = -half + (k + 0.5) * 2 * half / merlons, w = half * 0.62 / merlons;
            m.beam(f(u - w, -0.175, deck + 1.25), f(u + w, -0.175, deck + 1.25), 0.45, 0.9, brick, true);
            m.quad(f(u - 0.11, 0.07, deck + 1.0), f(u + 0.11, 0.07, deck + 1.0), f(u + 0.11, 0.07, deck + 1.35), f(u - 0.11, 0.07, deck + 1.35), f.out(), dark);
        }
    }
    const Front f{c.x, c.y, along};
    m.quad(f(-half, -half, deck), f(half, -half, deck), f(half, half, deck), f(-half, half, deck), {0, 0, 1}, cap);
    if (!lodge) return;
    // Pavillon de la sentinelle : murs de brique et toit à deux pans relevés.
    const double w = half * 0.62, d = half * 0.42, h = deck + 2.5, ridge = deck + 4.5;
    for (int side = 0; side < 4; ++side) {
        const double a = along + side * kPi / 2, hw = side % 2 ? d : w, out_ = side % 2 ? w : d;
        const Front g{c.x + qSin(a) * out_, c.y - qCos(a) * out_, a};
        m.quad(g(-hw, 0, deck), g(hw, 0, deck), g(hw, 0, h), g(-hw, 0, h), g.out(), brick);
        if (side % 2 == 0) m.quad(g(-0.5, 0.03, deck), g(0.5, 0.03, deck), g(0.5, 0.03, deck + 1.9), g(-0.5, 0.03, deck + 1.9), g.out(), dark);
        else m.quad(g(-hw, 0, h), g(hw, 0, h), g(0, 0, ridge - 0.1), g(0, 0, ridge - 0.1), g.out(), brick);
    }
    for (double s : {-1.0, 1.0})
        for (int k = 0; k < 3; ++k) {   // pente creusée
            const double t0 = k / 3.0, t1 = (k + 1) / 3.0;
            const auto slope = [&](double u, double t) { return f(u, s * (d + 0.55) * (1 - t), ridge - (ridge - h + 0.25) * (1 - t) * (0.72 + 0.28 * (1 - t))); };
            m.quad(slope(-w - 0.45, t0), slope(w + 0.45, t0), slope(w + 0.45, t1), slope(-w - 0.45, t1), f(0, s, 0) - f(0, 0, 0) + P{0, 0, 1.2}, tile);
        }
    m.beam(f(-w - 0.5, 0, ridge + 0.08), f(w + 0.5, 0, ridge + 0.08), 0.28, 0.34, tile, true);
}

void mutianyuWall(QList<ModelVertex>& out) {
    // Mutianyu : murs de granit de 7 à 8,5 m, chemin de ronde de 4 à 5 m, créneaux des deux côtés, 23 tours sur 2 250 m. Tout le reste est estimé : tracé entre les deux bouts, place des tours, leurs cotes.
    // Chaque tranche suit le sol de son propre point d'appui : la Muraille monte et descend avec la montagne.
    Shaper m{out};
    const Skin stone = masonry({176, 168, 152}, FacadeStyle::Fortress), brick = masonry({168, 156, 136}, FacadeStyle::Fortress), cap = plain({186, 176, 156}), walk = plain({180, 170, 151}), dark = plain({44, 42, 40}), tile = plain({92, 92, 90});
    const WallTrace& w = wallTrace();
    const int n = int(w.line.size());
    constexpr double top = 7.4, foot = 3.5, crown = 2.9;   // hauteur du chemin ; demi-largeurs en bas et en haut
    QList<P> side(n);
    for (int i = 0; i < n; ++i) {
        const RingPoint a = w.line[qMax(0, i - 1)], b = w.line[qMin(n - 1, i + 1)];
        side[i] = unitOf(P{b.y - a.y, a.x - b.x, 0});
    }
    for (int i = 0; i + 1 < n; ++i) {
        const qsizetype from = out.size();
        const P a{w.line[i].x, w.line[i].y, 0}, b{w.line[i + 1].x, w.line[i + 1].y, 0}, middle = (a + b) * 0.5;
        const auto at = [&](double t, double away, double h) { return mix(a, b, t) + unitOf(mix(side[i], side[i + 1], t)) * away + P{0, 0, h}; };
        for (double s : {-1.0, 1.0}) {
            const P o = side[i] * s;
            m.quad(at(0, s * (foot + 0.6), -7), at(1, s * (foot + 0.6), -7), at(1, s * crown, top - 0.5), at(0, s * crown, top - 0.5), o, stone);   // parement, en fruit
            m.quad(at(0, s * (crown + 0.16), top - 0.5), at(1, s * (crown + 0.16), top - 0.5), at(1, s * (crown + 0.16), top - 0.2), at(0, s * (crown + 0.16), top - 0.2), o, cap);   // cordon
            m.quad(at(0, s * crown, top - 0.2), at(1, s * crown, top - 0.2), at(1, s * crown, top + 0.75), at(0, s * crown, top + 0.75), o, brick);
            m.quad(at(0, s * (crown - 0.45), top), at(1, s * (crown - 0.45), top), at(1, s * (crown - 0.45), top + 0.75), at(0, s * (crown - 0.45), top + 0.75), o * -1.0, brick);
            m.quad(at(0, s * crown, top + 0.75), at(1, s * crown, top + 0.75), at(1, s * (crown - 0.45), top + 0.75), at(0, s * (crown - 0.45), top + 0.75), {0, 0, 1}, cap);
            for (int k = 0; k < 2; ++k) {   // un merlon tous les 2,5 m, percé d'une meurtrière
                const double t0 = k * 0.5 + 0.06, t1 = k * 0.5 + 0.38, c = (t0 + t1) / 2;
                m.beam(at(t0, s * (crown - 0.225), top + 1.3), at(t1, s * (crown - 0.225), top + 1.3), 0.45, 1.1, brick, true);
                m.quad(at(c - 0.025, s * (crown + 0.02), top + 1.05), at(c + 0.025, s * (crown + 0.02), top + 1.05), at(c + 0.025, s * (crown + 0.02), top + 1.4), at(c - 0.025, s * (crown + 0.02), top + 1.4), o, dark);
            }
            if (i % 4 == 2 && s > 0) m.beam(at(0.5, crown, top - 0.35), at(0.5, crown + 0.95, top - 0.45), 0.26, 0.2, cap, true);   // gargouille
        }
        for (int k = 0; k < 4; ++k) m.quad(at(k / 4.0, -crown + 0.45, top), at((k + 1) / 4.0, -crown + 0.45, top), at((k + 1) / 4.0, crown - 0.45, top), at(k / 4.0, crown - 0.45, top), {0, 0, 1}, k % 2 ? walk : cap);   // dallage
        // Chaque sommet suit le bout de tranche le plus proche.
        const P along = b - a;
        for (qsizetype v = from; v < out.size(); ++v) out[v].post = dot(P{out[v].x, out[v].y, 0} - middle, along) < 0 ? i : i + 1;
    }
    for (qsizetype k = 0; k < w.towers.size(); ++k) {
        const int t = w.towers[k];
        const P c{w.line[t].x, w.line[t].y, 0}, way{-side[t].y, side[t].x, 0};
        const double along = std::atan2(way.y, way.x);
        const qsizetype from = out.size();
        if (k == 3)   // Zhengguantai : trois tours sur un même socle
            for (int q = -1; q <= 1; ++q) watchtower(m, c + way * (q * 11.0), along, q ? 3.9 : 5.0, true, stone, brick, cap, dark, tile);
        else watchtower(m, c, along, k == 0 ? 6.4 : 4.7 + 0.5 * qSin(k * 1.9), k % 3 == 1 || k == 0, stone, brick, cap, dark, tile);
        for (qsizetype v = from; v < out.size(); ++v) out[v].post = n + int(k);
    }
}

void tongariki(QList<ModelVertex>& out) {
    // Quinze moai sur une plate-forme de 200 à 220 m avec ses ailes ; un seul porte sa coiffe, le deuxième depuis la droite vu de face. Taille de chaque statue et longueur du corps central : estimées, 5,6 à 8,7 m.
    Shaper m{out};
    constexpr Paint tuff{150, 134, 112};
    const Skin body = plain(tuff), dark = plain(dim(tuff, 0.72)), wall = masonry({112, 106, 98}, FacadeStyle::Ruin), scoria = plain({142, 76, 58});
    m.block(-49, 49, -4.2, 2.6, -4, 3.6, wall, 0.3);
    for (double s : {-1.0, 1.0}) {   // ailes en pente
        const P a{s * 48.8, -3.2, 2.2}, b{s * 48.8, 2.2, 2.2}, c{s * 100, 2.0, -0.6}, d{s * 100, -3.0, -0.6};
        m.quad(a, b, c, d, {0, 0, 1}, wall);
        m.quad({a.x, a.y, -4}, {d.x, d.y, -4}, d, a, {0, -1, 0}, wall);
        m.quad({b.x, b.y, -4}, {c.x, c.y, -4}, c, b, {0, 1, 0}, wall);
    }
    m.quad({-49, 2.5, 2.2}, {49, 2.5, 2.2}, {49, 15, 0.1}, {-49, 15, 0.1}, {0, 0.17, 1}, plain({128, 116, 98}));   // rampe de galets, côté terre
    constexpr double tall[15] = {6.3, 7.0, 6.6, 7.4, 7.0, 6.2, 7.6, 7.2, 8.1, 8.7, 7.3, 6.8, 7.9, 6.4, 5.6};
    for (int k = 0; k < 15; ++k) {
        const double x = -43.4 + 6.2 * k, t = tall[k], w = 0.20 * t, h = 3.6, y = -0.8;
        m.block(x - w * 1.1, x + w * 1.1, y - 0.16 * t, y + 0.16 * t, h - 0.2, h + 0.25, dark);
        // Torse, épaules, cou.
        draped(m, {{h, w, 0.125 * t, x, y, 0}, {h + 0.22 * t, w * 1.05, 0.135 * t, x, y, 0}, {h + 0.47 * t, w * 1.12, 0.12 * t, x, y - 0.01 * t, 0}, {h + 0.57 * t, w * 0.98, 0.10 * t, x, y - 0.02 * t, 0}, {h + 0.61 * t, w * 0.56, 0.085 * t, x, y - 0.01 * t, 0}}, 4, body, 16);
        for (double s : {-1.0, 1.0}) limb(m, {x + s * w * 0.97, y, h + 0.52 * t}, {x + s * w * 0.90, y + 0.07 * t, h + 0.08 * t}, 0.055 * t, 0.035 * t, body, 7);   // bras le long du corps
        // Tête : face longue et plate, front en visière, nez, oreilles.
        const double f = y + 0.115 * t, n = h + 0.60 * t;
        m.block(x - w * 0.60, x + w * 0.60, y - 0.085 * t, f - 0.01 * t, n, h + t, body, 0.04 * t);
        m.block(x - w * 0.64, x + w * 0.64, f - 0.06 * t, f + 0.035 * t, h + 0.865 * t, h + 0.925 * t, body, 0.012 * t, true);
        m.block(x - w * 0.50, x + w * 0.50, f - 0.06 * t, f + 0.022 * t, n, h + 0.685 * t, body, 0.012 * t, true);
        m.block(x - w * 0.15, x + w * 0.15, f - 0.05 * t, f + 0.045 * t, h + 0.735 * t, h + 0.885 * t, body, 0.010 * t, true);
        for (double s : {-1.0, 1.0}) {
            m.block(x + s * w * 0.36 - w * 0.17, x + s * w * 0.36 + w * 0.17, f - 0.05 * t, f - 0.004 * t, h + 0.82 * t, h + 0.862 * t, dark);
            m.block(x + s * w * 0.58 - w * 0.09, x + s * w * 0.58 + w * 0.09, y - 0.03 * t, y + 0.03 * t, h + 0.66 * t, h + 0.90 * t, body, 0.01 * t, true);
        }
        if (k == 1) m.lathe(x, y + 0.01 * t, {{w * 0.70, h + t}, {w * 0.86, h + t + 0.25}, {w * 0.86, h + t + 1.35}, {w * 0.48, h + t + 1.4}, {w * 0.44, h + t + 1.75}, {0.02, h + t + 1.8}}, scoria, 16);
    }
}

// ---- Îles Britanniques ----

void stonehenge(QList<ModelVertex>& out) {
    // État actuel. Cercle de sarsens de 30 m, pierres de 4 m de haut, 2,1 m de large ; dix-sept encore debout sur trente, six linteaux en place ; cinq trilithes en fer à cheval ouverts au nord-est, dont trois complets ;
    // pierre 56 : 6,58 m hors du sol. L'axe y va vers le nord-est. Place des pierres bleues et des pierres couchées : simplifiée.
    Shaper m{out};
    const Skin sarsen = plain({158, 152, 140}), pale = plain({170, 164, 150}), blue = plain({116, 120, 122});
    const auto spot = [](int stone) { return kPi / 2 - (stone - 0.5) * 2 * kPi / 30; };   // les pierres 30 et 1 encadrent l'entrée ; numéros dans le sens horaire
    constexpr double r = 15.5;
    for (int k : {1, 2, 3, 4, 5, 6, 7, 10, 11, 16, 21, 22, 23, 27, 28, 29, 30}) {
        const double a = spot(k), h = k == 11 ? 2.4 : 4.1;
        megalith(m, r * qCos(a), r * qSin(a), a - kPi / 2, k == 11 ? 1.2 : 2.1, 1.05, -1.5, h, k % 3 ? sarsen : pale, k);
    }
    const auto lintel = [&](const P& a, const P& b, double thick, double h0, double h1, int seed) {
        const P c = (a + b) * 0.5;
        megalith(m, c.x, c.y, std::atan2(b.y - a.y, b.x - a.x), norm(b - a) + 1.2, thick, h0, h1, pale, seed, 0.03);
        const P u = unitOf(b - a) * ((norm(b - a) + 1.0) / 2), v = unitOf(P{-(b.y - a.y), b.x - a.x, 0}) * (thick * 0.45);
        m.quad(P{c.x, c.y, h0} - u - v, P{c.x, c.y, h0} + u - v, P{c.x, c.y, h0} + u + v, P{c.x, c.y, h0} - u + v, {0, 0, -1}, sarsen);
    };
    for (int k : {29, 30, 1, 4, 6, 21}) { const double a = spot(k), b = spot(k % 30 + 1); lintel({r * qCos(a), r * qSin(a), 0}, {r * qCos(b), r * qSin(b), 0}, 1.05, 4.1, 4.9, 60 + k); }
    // Trilithes : milieu, direction du centre, hauteur, pierre de gauche debout, pierre de droite debout.
    struct Trilithon { double x, y, turn, h; bool a, b; } const trilithons[] = {
        {6.9, 1.6, 1.42, 5.1, true, true}, {5.4, -4.0, 0.98, 5.5, true, true}, {0, -7.0, 0, 6.6, true, false}, {-5.4, -4.0, -0.98, 5.5, true, true}, {-6.9, 1.6, -1.42, 5.1, false, true}};
    int seed = 200;
    for (const Trilithon& t : trilithons) {
        const P u{qCos(t.turn), qSin(t.turn), 0}, c{t.x, t.y, 0}, a = c - u * 1.45, b = c + u * 1.45;
        for (int s = 0; s < 2; ++s) {
            const P p = s ? b : a;
            if (s ? t.b : t.a) megalith(m, p.x, p.y, t.turn, 2.3, 1.15, -1.5, t.h, sarsen, ++seed, 0.13);
            else megalith(m, p.x * 0.55, p.y * 0.55, t.turn + 1.5, 5.6, 2.0, -0.4, 0.9, pale, ++seed, 0.1);   // pierre tombée vers le centre
        }
        if (t.a && t.b) lintel(a, b, 1.25, t.h, t.h + 1.05, ++seed);
    }
    constexpr double fallen[7][3] = {{12.5, -10.2, 0.4}, {2.5, -15.0, 0.1}, {-8.0, -12.5, 2.2}, {-14.6, -3.4, 1.4}, {-3.4, 1.2, 0.5}, {9.8, 10.6, 2.0}, {1.8, 17.5, 1.3}};
    for (const auto& f : fallen) megalith(m, f[0], f[1], f[2], 3.6, 1.7, -0.5, 0.65, pale, ++seed, 0.15);
    for (int k = 0; k < 30; ++k) if ((k * 7) % 10 < 5) { const double a = k * kPi / 15 + 0.06; megalith(m, 11.8 * qCos(a), 11.8 * qSin(a), a - kPi / 2, 0.75, 0.55, -0.6, 0.7 + 0.35 * ((k * 5) % 5), blue, ++seed, 0.2); }
    for (int k = 0; k < 9; ++k) { const double a = -kPi * 0.95 + k * kPi * 0.9 / 8; megalith(m, 5.3 * qCos(a), 5.3 * qSin(a) + 0.6, a - kPi / 2, 0.7, 0.55, -0.6, 1.1 + 0.16 * (k < 5 ? k : 8 - k), blue, ++seed, 0.2); }
    megalith(m, 1.5, 77.0, 0.3, 2.4, 2.1, -1, 4.7, sarsen, ++seed, 0.35);   // Heel Stone, sur l'avenue
}

void forthBridge(QList<ModelVertex>& out) {
    // Deux travées de 521 m : deux consoles de 207,3 m et une poutre suspendue de 106,7 m ; tours de 110 m ; 36,6 m de large au pied, 9,8 m au milieu ; rails à 46 m ; tubes de 3,7 m ; travées d'accès de 51,2 m.
    // Largeur des tours dans l'axe (44 m aux extrémités, 79 m sur Inchgarvie) et nombre de travées d'accès de chaque côté : de mémoire, à vérifier.
    Shaper m{out};
    constexpr Paint red{166, 62, 48};
    const Skin steel = plain(red), granite = masonry({178, 170, 156});
    constexpr double rail = 48, base = 6, top = 110, footHalf = 16.5, topHalf = 5.0;
    const auto tower = [&](double y, double half) {
        for (double s : {-1.0, 1.0}) for (double t : {-1.0, 1.0}) {
            m.lathe(s * footHalf, y + t * half, {{9.5, -8}, {8.0, base - 1}, {7.6, base - 0.8}}, granite, 14);
            disc(m, s * footHalf, y + t * half, 7.6, 0, base - 0.8, granite, 14);
            limb(m, {s * footHalf, y + t * half, base - 1}, {s * topHalf, y + t * half, top}, 1.85, 1.85, steel, 12);
        }
        for (double s : {-1.0, 1.0}) {   // faces latérales : croix de tubes, membrures haute et basse
            const P a{s * footHalf, y - half, base + 1}, b{s * footHalf, y + half, base + 1}, c{s * topHalf, y + half, top - 1}, d{s * topHalf, y - half, top - 1};
            limb(m, a, c, 1.2, 1.2, steel, 8);
            limb(m, b, d, 1.2, 1.2, steel, 8);
            limb(m, a, b, 1.5, 1.5, steel, 8);
            m.beam(d, c, 2.4, 3.4, steel, true);
        }
        for (double t : {-1.0, 1.0}) {   // faces dans l'axe des trains
            for (int k = 0; k < 4; ++k) {
                const double h0 = base + 2 + (top - base - 4) * k / 4, h1 = base + 2 + (top - base - 4) * (k + 1) / 4, w0 = footHalf + (topHalf - footHalf) * (h0 - base) / (top - base), w1 = footHalf + (topHalf - footHalf) * (h1 - base) / (top - base);
                if (h0 > rail - 4 && h0 < rail + 9) continue;   // gabarit des trains
                m.beam({-w0, y + t * half, h0}, {w1, y + t * half, h1}, 1.1, 1.1, steel);
                m.beam({w0, y + t * half, h0}, {-w1, y + t * half, h1}, 1.1, 1.1, steel);
                m.beam({-w1, y + t * half, h1}, {w1, y + t * half, h1}, 1.2, 1.4, steel);
            }
        }
    };
    const auto arm = [&](double from, double dir) {   // console : tube comprimé en arc dessous, poutre tendue dessus
        constexpr double reach = 207.3;
        constexpr int bays = 6;
        constexpr double stop[bays + 1] = {0, 0.23, 0.43, 0.60, 0.75, 0.88, 1};
        const auto low = [&](double t, double s) { return P{s * (footHalf + (4.9 - footHalf) * t), from + dir * reach * t, base + 1 + (rail - 5 - base - 1) * (1 - (1 - t) * (1 - t))}; };
        const auto high = [&](double t, double s) { return P{s * (topHalf + (4.0 - topHalf) * t), from + dir * reach * t, top - 1 + (rail + 11 - top + 1) * t}; };
        for (double s : {-1.0, 1.0}) {
            for (int k = 0; k < 18; ++k) { const double a = k / 18.0, b = (k + 1) / 18.0; limb(m, low(a, s), low(b, s), 1.85 - 0.8 * a, 1.85 - 0.8 * b, steel, 8); }
            m.beam(high(0, s), high(1, s), 1.6, 2.6, steel);
            for (int k = 0; k < bays; ++k) {
                const double a = stop[k], b = stop[k + 1], thin = 1.15 - 0.10 * k;
                limb(m, low(a, s), high(b, s), thin, thin * 0.9, steel, 7);   // bielle
                m.beam(high(a, s), low(b, s), thin * 1.2, thin * 1.5, steel);   // tirant
                m.beam(high(b, s), low(b, s), 0.6, 0.6, steel);
            }
        }
        for (int k = 0; k < bays; ++k) {   // contreventements
            const double a = stop[k], b = stop[k + 1];
            m.lattice(low(a, -1), low(a, 1), low(b, 1), low(b, -1), red, Lattice::Cross, 1, 1, 0.05);
            m.lattice(high(a, -1), high(a, 1), high(b, 1), high(b, -1), red, Lattice::Cross, 1, 3, 0.09);
        }
    };
    const auto span = [&](double y0, double y1) {   // poutre suspendue, semelle haute bombée
        constexpr int n = 8;
        const auto arch = [&](double t) { return rail + 9 + 7 * (1 - qPow(2 * t - 1, 2)); };
        for (double x : {-4.4, 4.4})
            for (int k = 0; k < n; ++k) {
                const double a = double(k) / n, b = double(k + 1) / n, ya = y0 + (y1 - y0) * a, yb = y0 + (y1 - y0) * b;
                m.beam({x, ya, arch(a)}, {x, yb, arch(b)}, 1.0, 1.4, steel);
                m.beam({x, ya, rail - 4}, {x, yb, rail - 4}, 1.0, 1.4, steel);
                m.beam({x, ya, rail - 4}, {x, yb, arch(b)}, 0.6, 0.7, steel);
                m.beam({x, ya, arch(a)}, {x, yb, rail - 4}, 0.6, 0.7, steel);
                m.beam({x, yb, rail - 4}, {x, yb, arch(b)}, 0.5, 0.5, steel);
            }
    };
    constexpr double mid = 39.6, tip = mid + 207.3, next = tip + 106.7, close_ = next + 207.3, away_ = close_ + 44.2, end = away_ + 207.3;
    tower(0, mid);
    for (double s : {-1.0, 1.0}) {
        tower(s * (close_ + away_) / 2, 22.1);
        arm(s * mid, s);
        arm(s * close_, -s);
        arm(s * away_, s);
        span(s > 0 ? tip : -next, s > 0 ? next : -tip);
        // Pile d'about, puis viaduc d'accès : dix travées au sud, cinq au nord.
        const int spans = s > 0 ? 5 : 10;
        for (int k = 0; k <= spans; ++k) {
            const double y = s * (end + 51.2 * k), w = k ? 2.6 : 6.5;
            for (double x : {-5.4, 5.4}) m.block(x - 2.3, x + 2.3, y - w, y + w, -8, rail - 8, granite, 1.0);
            m.block(-7.8, 7.8, y - w, y + w, rail - 8, rail - 6.4, granite, 0, true);
            if (!k) m.wall(-7.6, 7.6, -w, w, rail - 6.4, rail + 12, {Opening{Opening::Round, 0, 4.4, rail - 6.4, rail + 3.5}}, granite, granite, [y](double u, double v, double h) { return P{u, y + v, h}; });
        }
        const double a = s > 0 ? end : -end - 51.2 * spans, b = s > 0 ? end + 51.2 * spans : -end;
        for (double x : {-4.6, 4.6}) {
            const int n = qRound((b - a) / 51.2);
            for (int k = 0; k < n; ++k) { const double p = a + 51.2 * k, q = p + 51.2; m.lattice({x, p, rail - 6.4}, {x, q, rail - 6.4}, {x, q, rail}, {x, p, rail}, red, Lattice::Cross, 8, 1, 0.10); m.beam({x, p, rail - 6.2}, {x, q, rail - 6.2}, 0.9, 0.7, steel); }
        }
    }
    // Voie : de bout en bout.
    const double south = -end - 512, north = end + 256;
    const int n = 46;
    for (int k = 0; k < n; ++k) {
        const double a = south + (north - south) * k / n, b = south + (north - south) * (k + 1) / n;
        m.block(-4.4, 4.4, a, b, rail - 1.4, rail, plain({120, 64, 54}), 0, true);
        for (double x : {-4.4, 4.4}) m.lattice({x, a, rail}, {x, b, rail}, {x, b, rail + 1.4}, {x, a, rail + 1.4}, red, Lattice::Railing, 30, 1, 0.08);
        for (double x : {-2.5, -1.06, 1.06, 2.5}) m.beam({x, a, rail + 0.1}, {x, b, rail + 0.1}, 0.12, 0.2, plain({110, 106, 102}));
    }
}

// ---- Méditerranée et Balkans ----

void pisa(QList<ModelVertex>& out) {
    // 56,67 m du côté haut, 55,86 m du côté bas ; 15,48 m de diamètre au pied ; 3,97° d'inclinaison vers le sud, direction de l'axe y. Huit niveaux : arcature aveugle, six galeries de trente colonnes, clocher en retrait. Hauteur de chaque étage : estimée.
    QList<ModelVertex> straight;
    Shaper m{straight};
    constexpr Paint carrara{232, 226, 210};
    const Skin marble = plain(carrara), stone = masonry(carrara), dark = plain({96, 90, 82}), shade = plain(dim(carrara, 0.86));
    constexpr double r = 7.55, core = 5.9;
    const auto arcade = [&](double radius, double h0, double h1, int bays, double columns, bool open) {   // une arche par travée, sur un cylindre
        const double step = 2 * kPi / bays, half = radius * step / 2;
        const double spring = h1 - 0.75 - half * 0.80;
        for (int k = 0; k < bays; ++k) {
            const double a = step * (k + 0.5), l = 2 * radius * qSin(step / 2) / 2;
            const Front f{radius * qCos(step / 2) * qCos(a), radius * qCos(step / 2) * qSin(a), a + kPi / 2};
            m.pierced(-l, l, spring - 0.2, h1, {Opening{Opening::Round, 0, half * 0.80, spring - 0.2, spring}}, f.out(), marble, [&](double u, double h) { return f(u, 0, h); });
            if (open) m.pierced(-l, l, spring - 0.2, h1, {Opening{Opening::Round, 0, half * 0.80, spring - 0.2, spring}}, f.out() * -1.0, shade, [&](double u, double h) { return f(u, -0.5, h); });
            m.tunnel(Opening{Opening::Round, 0, half * 0.80, spring - 0.2, spring}, -0.5, 0, shade, f);
            const double c = step * k;
            m.lathe((radius - 0.2) * qCos(c), (radius - 0.2) * qSin(c), {{columns * 1.35, h0}, {columns, h0 + 0.3}, {columns * 0.9, spring - 0.6}, {columns * 1.6, spring - 0.15}}, marble, 7);
        }
        m.lathe(0, 0, {{radius, h1}, {radius + 0.35, h1 + 0.1}, {radius + 0.35, h1 + 0.4}, {radius - 0.1, h1 + 0.45}}, marble, 60);
    };
    m.lathe(0, 0, {{8.3, -4}, {8.3, 0.2}, {7.9, 0.25}, {7.9, 0.6}}, stone, 45);
    disc(m, 0, 0, 7.9, 0, 0.6, marble, 45);
    m.lathe(0, 0, {{7.2, 0.6}, {7.2, 11.4}}, stone, 60);
    arcade(7.74, 0.6, 11.0, 15, 0.42, false);
    disc(m, 0, 0, 7.9, 0, 11.4, marble, 60);
    constexpr double rise = 5.82;
    for (int k = 0; k < 6; ++k) {
        const double h0 = 11.4 + rise * k, h1 = h0 + rise;
        m.lathe(0, 0, {{core, h0}, {core, h1}}, stone, 45);
        arcade(r, h0, h1 - 0.45, 30, 0.19, true);
        disc(m, 0, 0, r, core, h1 - 0.05, marble, 60);
        disc(m, 0, 0, r, core, h1 - 0.5, shade, 60, 0, -1);
    }
    const double deck = 11.4 + rise * 6;
    disc(m, 0, 0, r, 0, deck, marble, 60);
    for (int k = 0; k < 40; ++k) { const double a = 2 * kPi * k / 40, b = 2 * kPi * (k + 1) / 40; m.lattice({7.4 * qCos(a), 7.4 * qSin(a), deck}, {7.4 * qCos(b), 7.4 * qSin(b), deck}, {7.4 * qCos(b), 7.4 * qSin(b), deck + 1.1}, {7.4 * qCos(a), 7.4 * qSin(a), deck + 1.1}, {150, 146, 138}, Lattice::Railing, 4, 1, 0.06); }
    for (int k = 0; k < 6; ++k) {   // clocher : six grandes baies
        const double a = kPi / 3 * (k + 0.5), l = 5.5 * qSin(kPi / 6);
        const Front f{5.5 * qCos(kPi / 6) * qCos(a), 5.5 * qCos(kPi / 6) * qSin(a), a + kPi / 2};
        niches(m, -l, l, deck, deck + 8.2, {Opening{Opening::Round, 0, 1.25, deck + 0.9, deck + 4.6}}, 1.3, stone, dark, f);
    }
    m.lathe(0, 0, {{5.5, deck + 8.2}, {5.95, deck + 8.4}, {5.95, deck + 8.8}, {5.5, deck + 8.9}}, marble, 30);
    disc(m, 0, 0, 5.7, 0, deck + 8.85, shade, 30);
    m.lathe(0, 0, {{5.3, deck + 8.85}, {5.3, 56.3}, {5.1, 56.3}, {5.1, deck + 8.85}}, marble, 30);
    // La tour entière tourne autour de son pied.
    const double lean = 3.97 * kDeg, c = qCos(lean), s = qSin(lean);
    out.reserve(out.size() + straight.size());
    for (ModelVertex v : std::as_const(straight)) {
        const double y = v.y, h = v.h, ny = v.ny, nh = v.nh;
        v.y = y * c + h * s; v.h = h * c - y * s;
        v.ny = ny * c + nh * s; v.nh = nh * c - ny * s;
        out.append(v);
    }
}

void parthenon(QList<ModelVertex>& out) {
    // Stylobate de 30,88 × 69,5 m, trois degrés d'un demi-mètre ; 8 × 17 colonnes de 10,4 m, 1,9 m à la base ; 13,72 m avec l'entablement. Axe y vers l'est. Ruine : sans toit, murs arasés, fronton entier à l'ouest et réduit à ses angles à l'est ; lacunes du côté sud simplifiées.
    Shaper m{out};
    constexpr Paint pentelic{226, 210, 178};
    const Skin marble = plain(pentelic), stone = masonry(pentelic), shade = plain(dim(pentelic, 0.86));
    for (int k = 0; k < 3; ++k) { const double d = 0.72 * (2 - k); m.block(-15.44 - d, 15.44 + d, -34.75 - d, 34.75 + d, k ? 0.1 + 0.5 * k : -4, 0.6 + 0.5 * k, stone); }
    constexpr double floor = 1.6, cap = floor + 10.43, top = floor + 13.72, px = 14.4, py = 33.7;
    const auto column = [&](double x, double y, double tall, double k = 1) {
        QList<RingPoint> shaft{{0.95 * k, floor}, {0.93 * k, floor + 0.25 * tall}, {0.86 * k, floor + 0.55 * tall}, {0.74 * k, floor + 0.915 * tall}};
        if (tall > 9) { shaft.append({1.0 * k, floor + 0.96 * tall}); shaft.append({1.03 * k, floor + 0.965 * tall}); } else shaft.append({0.02, floor + 0.93 * tall});
        m.lathe(x, y, shaft, marble, 16);
        if (tall > 9) m.block(x - 1.03 * k, x + 1.03 * k, y - 1.03 * k, y + 1.03 * k, floor + 0.965 * tall, floor + tall, marble, 0, true);
    };
    const auto standing = [](int side, int k) { return !(side > 0 && k >= 6 && k <= 9); };   // côté sud (x positif) : quatre fûts tronqués au milieu
    for (int k = 0; k < 8; ++k) for (double s : {-1.0, 1.0}) column(-px + 2 * px * k / 7, s * py, 10.43);
    for (int k = 1; k < 16; ++k) for (int s : {-1, 1}) column(s * px, -py + 2 * py * k / 16, standing(s, k) ? 10.43 : 3.2 + 1.5 * ((k * 3) % 4));
    // Entablement : architrave, frise à triglyphes, corniche.
    const auto beam = [&](double x0, double x1, double y0, double y1, bool along) {
        m.block(x0, x1, y0, y1, cap, cap + 1.35, marble, 0, true);
        m.block(x0 + 0.05, x1 - 0.05, y0 + 0.05, y1 - 0.05, cap + 1.35, cap + 2.7, shade);
        m.block(x0 - 0.3, x1 + 0.3, y0 - 0.3, y1 + 0.3, cap + 2.7, top, marble, 0, true);
        const double l = along ? y1 - y0 : x1 - x0;
        const int n = qMax(1, qRound(l / 2.1));
        for (int k = 0; k <= n; ++k) {
            const double t = (along ? y0 : x0) + 0.45 + (l - 0.9) * k / n;
            if (along) m.block(x0 - 0.06, x1 + 0.06, t - 0.42, t + 0.42, cap + 1.35, cap + 2.7, marble); else m.block(t - 0.42, t + 0.42, y0 - 0.06, y1 + 0.06, cap + 1.35, cap + 2.7, marble);
        }
    };
    for (double s : {-1.0, 1.0}) beam(-px - 0.9, px + 0.9, s * py - 0.9, s * py + 0.9, false);
    beam(-px - 0.9, -px + 0.9, -py + 0.95, py - 0.95, true);
    const double step = 2 * py / 16;
    beam(px - 0.9, px + 0.9, -py + 0.95, -py + step * 5 + 0.9, true);
    beam(px - 0.9, px + 0.9, -py + step * 10 - 0.9, py - 0.95, true);
    // Frontons : pente de 13,5° environ.
    const auto gable = [&](double y, double from, double to) {   // part du fronton conservée, le long de x
        constexpr double half = 15.6, rise = 4.0;
        const auto h = [&](double x) { return top + rise * (1 - qAbs(x) / half); };
        QList<double> stops{from};
        if (from < 0 && to > 0) stops.append(0);
        stops.append(to);
        for (qsizetype i = 0; i + 1 < stops.size(); ++i) {
            const double a = stops[i], b = stops[i + 1];
            for (double s : {-1.0, 1.0}) m.quad({a, y + s * 0.55, top}, {b, y + s * 0.55, top}, {b, y + s * 0.55, h(b)}, {a, y + s * 0.55, h(a)}, {0, s, 0}, s * y > 0 ? shade : stone);
            m.beam({a, y, h(a) + 0.1}, {b, y, h(b) + 0.1}, 2.2, 0.55, marble, true);
        }
        for (double x : {from, to}) m.quad({x, y - 0.55, top}, {x, y + 0.55, top}, {x, y + 0.55, h(x)}, {x, y - 0.55, h(x)}, {x == from ? -1.0 : 1.0, 0, 0}, stone);
    };
    gable(-py, -15.6, 15.6);
    gable(py, -15.6, -7.5);
    gable(py, 8.5, 15.6);
    // Cella : murs arasés à hauteur inégale, porches à six colonnes.
    for (double s : {-1.0, 1.0})
        for (int k = 0; k < 12; ++k) {
            const double y0 = -24 + 4 * k, high = k < 3 ? 9.5 - 0.6 * k : (s < 0 ? 5.5 : 3.0) + 0.9 * ((k * 5) % 4);
            m.block(s * 10.1 - 0.6, s * 10.1 + 0.6, y0, y0 + 4, floor, floor + high, stone);
        }
    m.block(-9.5, -2.6, -24, -22.2, floor, floor + 9.5, stone);
    m.block(2.6, 9.5, -24, -22.2, floor, floor + 9.5, stone);
    m.block(-9.5, 9.5, -11.5, -10.3, floor, floor + 2.6, stone);
    for (int k = 0; k < 6; ++k) { column(-9.4 + 3.76 * k, -28.6, 10.0, 0.86); column(-9.4 + 3.76 * k, 28.6, k == 0 || k == 5 ? 10.0 : 2.5 + 1.3 * (k % 3), 0.86); }
    m.block(-10.3, 10.3, -29.4, -27.8, floor + 10.0, floor + 12.4, marble, 0, true);
}

void mostar(QList<ModelVertex>& out) {
    // Arche de 28,7 m d'ouverture et 12,02 m de flèche, naissances à 6,53 m au-dessus de l'eau ; 4 m de large, 29 m de long ; tours Halebija (nord-est) et Tara (sud-ouest). Dos-d'âne, taille des tours et cap : estimés.
    Shaper m{out};
    constexpr Paint tenelija{222, 212, 186};
    const Skin stone = masonry(tenelija), smooth = plain(tenelija), slab = plain({186, 178, 160}), roof = plain({150, 146, 138}), dark = plain({70, 64, 56});
    constexpr double half = 14.35, spring = 6.53, rise = 12.02, radius = (half * half + rise * rise) / (2 * rise), w = 1.98;
    constexpr int n = 24;
    const double angle = std::asin(half / radius), center = spring + rise - radius;
    const auto road = [&](double y) { return 20.3 - 4.4 * qPow(qAbs(y) / 19, 1.35); };
    for (int k = 0; k < n; ++k) {
        const double a = -angle * (1 - 2.0 * k / n), b = -angle * (1 - 2.0 * (k + 1) / n);
        const P p{0, radius * qSin(a), center + radius * qCos(a)}, q{0, radius * qSin(b), center + radius * qCos(b)};
        m.quad({-w, p.y, p.h}, {w, p.y, p.h}, {w, q.y, q.h}, {-w, q.y, q.h}, P{0, 0, center} - (p + q) * 0.5, stone);
        for (double s : {-1.0, 1.0}) {
            m.quad({s * w, p.y, p.h}, {s * w, q.y, q.h}, {s * w, q.y, road(q.y)}, {s * w, p.y, road(p.y)}, {s, 0, 0}, stone);
            const P u = unitOf(P{0, p.y, p.h - center}) * 0.8, v = unitOf(P{0, q.y, q.h - center}) * 0.8, o{s * (w + 0.12), 0, 0};   // bandeau des voussoirs
            m.quad(o + p, o + q, o + q + v, o + p + u, {s, 0, 0}, smooth);
        }
    }
    for (double e : {-1.0, 1.0}) m.block(-w - 0.6, w + 0.6, e > 0 ? half : -half - 7, e > 0 ? half + 7 : -half, -6, 15.2, stone, 0.1);   // culées
    for (int k = 0; k < 20; ++k) {
        const double a = -19 + 1.9 * k, b = a + 1.9;
        m.quad({-w, a, road(a)}, {w, a, road(a)}, {w, b, road(b)}, {-w, b, road(b)}, {0, 0, 1}, slab);
        for (double s : {-1.0, 1.0}) m.beam({s * (w - 0.05), a, road(a) + 0.45}, {s * (w - 0.05), b, road(b) + 0.45}, 0.3, 1.0, smooth, k == 0 || k == 19);
    }
    for (double s : {-1.0, 1.0}) m.block(-w, w, s > 0 ? half : -19, s > 0 ? 19 : -half, 15, 15.9, stone);
    for (double e : {-1.0, 1.0}) for (double s : {-1.0, 1.0}) m.quad({s * w, e * half, 15}, {s * w, e * 19, 15}, {s * w, e * 19, road(19)}, {s * w, e * half, road(half)}, {s, 0, 0}, stone);   // murs sous la rampe
    // Tours : Halebija carrée, Tara en demi-cercle.
    m.block(2.7, 10.7, 18.5, 26.5, -4, 25, stone, 0.3);
    m.block(2.7, 10.7, 18.5, 26.5, 25, 28.5, roof, 3.9);
    for (double h : {19.0, 22.5}) for (double x : {5.0, 8.4}) m.quad({x - 0.35, 18.68, h}, {x + 0.35, 18.68, h}, {x + 0.35, 18.70, h + 1.3}, {x - 0.35, 18.70, h + 1.3}, {0, -1, 0}, dark);
    m.lathe(-6.0, -22.5, {{5.2, -4}, {5.0, 21}, {5.35, 21.3}, {5.35, 21.8}}, stone, 24);
    m.lathe(-6.0, -22.5, {{5.5, 21.8}, {2.6, 23.6}, {0.05, 24.8}}, roof, 24);
}

// ---- Extrême-Orient et Asie du Sud-Est ----

void templeOfHeaven(QList<ModelVertex>& out) {
    // Salle des Prières : 38,2 m de haut, 24,2 m de diamètre (ville de Pékin), toits de 36 m au plus large ; trois terrasses de marbre, 6 m en tout. La hauteur est comptée ici depuis le sol, les sources ne le précisent pas. Diamètre des terrasses : de mémoire, à vérifier.
    Shaper m{out};
    const Skin marble = plain({232, 230, 222}), tiles = plain({38, 62, 122}), edge = plain({54, 92, 116}), red = plain({158, 46, 34}), panel = plain({122, 52, 36}), beam = plain({44, 98, 104}), gilt = plain(kGold);
    constexpr double radius[3] = {45.4, 37.5, 30.0};
    for (int k = 0; k < 3; ++k) {
        const double r = radius[k], h0 = k ? 2.0 * k : -4, h1 = 2.0 * (k + 1);
        m.lathe(0, 0, {{r, h0}, {r, h1 - 0.35}, {r + 0.3, h1 - 0.2}, {r + 0.3, h1}}, marble, 72);
        disc(m, 0, 0, r + 0.3, k < 2 ? radius[k + 1] - 0.5 : 0, h1, plain({214, 210, 200}), 72);
        const int posts = 72;
        for (int i = 0; i < posts; ++i) {
            const double a = 2 * kPi * i / posts, b = 2 * kPi * (i + 1) / posts, mid = (a + b) / 2;
            if (qAbs(qSin(mid)) < 0.10 || qAbs(qCos(mid)) < (k == 2 ? 0.34 : 0.26)) continue;   // passages des escaliers
            const auto at = [&](double t, double h) { return P{(r - 0.1) * qCos(t), (r - 0.1) * qSin(t), h}; };
            m.lattice(at(a, h1), at(b, h1), at(b, h1 + 1.15), at(a, h1 + 1.15), {232, 230, 222}, Lattice::Railing, 5, 1, 0.16);
            m.lathe((r - 0.1) * qCos(a), (r - 0.1) * qSin(a), {{0.15, h1}, {0.15, h1 + 1.3}, {0.20, h1 + 1.4}, {0.03, h1 + 1.8}}, marble, 5);
        }
        for (int q = 0; q < 4; ++q) {   // trois volées au nord et au sud, une à l'est et à l'ouest
            const Front f{0, 0, q * kPi / 2};
            for (double u : q % 2 ? QList<double>{0} : QList<double>{-7.5, 0, 7.5}) {
                const Front g{f(u, 0, 0).x, f(u, 0, 0).y, f.turn};
                const double edgeAt = qSqrt(r * r - u * u) + 0.2;
                stairs(m, g, 1.9, edgeAt + 3.6, edgeAt - 0.4, h1 - 2, h1, 9, marble);
                for (double s : {-1.0, 1.0}) ramp(m, g, s * 2.1, 0.4, edgeAt + 3.6, edgeAt - 0.4, h1 - 2, h1, 0.7, marble);
            }
        }
    }
    // Salle : douze travées de portes entre des colonnes rouges, puis deux tambours en retrait.
    const auto storey = [&](double r, double h0, double h1, double eave, double eaveH, double inner, double innerH) {
        m.lathe(0, 0, {{r, h0}, {r, h1 - 1.5}}, panel, 36);
        m.lathe(0, 0, {{r + 0.1, h1 - 1.5}, {r + 0.1, h1 - 0.7}}, beam, 36);
        m.lathe(0, 0, {{r + 0.1, h1 - 0.7}, {r + 1.1, h1}}, gilt, 36);
        for (int k = 0; k < 12; ++k) { const double a = kPi / 6 * (k + 0.5); m.lathe((r + 0.15) * qCos(a), (r + 0.15) * qSin(a), {{0.48, h0}, {0.48, h1 - 1.5}}, red, 10); }
        for (int k = 0; k < 48; ++k) { const double a = kPi / 24 * (k + 0.5); if (k % 4 != 1 && k % 4 != 2) continue; m.lathe((r + 0.04) * qCos(a), (r + 0.04) * qSin(a), {{0.12, h0}, {0.12, h1 - 1.5}}, gilt, 5); }
        m.lathe(0, 0, {{r + 0.9, h1}, {eave, eaveH}}, plain({64, 92, 80}), 48);   // sous-face
        QList<RingPoint> slope{{eave, eaveH}, {eave + 0.05, eaveH + 0.35}};
        for (int k = 1; k <= 8; ++k) { const double t = k / 8.0; slope.append({eave + (inner - eave) * t, eaveH + 0.35 + (innerH - eaveH - 0.35) * (0.58 * t + 0.42 * t * t)}); }
        m.lathe(0, 0, slope, tiles, 60);
        for (int k = 0; k < 60; ++k) {   // files de tuiles
            const double a = kPi / 30 * k;
            for (qsizetype i = 1; i + 1 < slope.size(); i += 2) { const qsizetype j = qMin(i + 2, slope.size() - 1); m.beam({slope[i].x * qCos(a), slope[i].x * qSin(a), slope[i].y + 0.04}, {slope[j].x * qCos(a), slope[j].x * qSin(a), slope[j].y + 0.04}, 0.22, 0.16, edge); }
        }
    };
    storey(12.1, 6, 15.6, 18.0, 14.6, 11.3, 19.2);
    storey(10.2, 18.6, 22.6, 14.3, 21.8, 8.6, 25.4);
    storey(7.5, 24.8, 28.3, 11.2, 27.6, 1.0, 34.7);
    m.lathe(0, 0, {{1.3, 34.4}, {1.5, 34.9}, {0.8, 35.3}, {1.15, 36.2}, {1.15, 36.9}, {0.5, 37.6}, {0.05, 38.2}}, gilt, 16);
}

void torii(QList<ModelVertex>& out) {
    // 16,6 m au-dessus de l'eau ; piliers de 13,4 m et 9,9 m de tour ; traverse de 23,3 m, toit de 24,2 m ; quatre piliers d'appui. Écart des piliers et des appuis : de mémoire, à vérifier. On passe dessous le long de y.
    Shaper m{out};
    const Skin red = plain(kVermilion), dark = plain({92, 72, 58}), black = plain({52, 46, 44}), gilt = plain(kGold);
    constexpr double x = 5.45, r = 9.9 / (2 * kPi);
    for (double s : {-1.0, 1.0}) {
        m.lathe(s * x, 0, {{r * 1.12, -5}, {r * 1.05, 1.0}, {r * 0.94, 6}, {r * 0.86, 13.4}}, red, 20);
        m.lathe(s * x, 0, {{r * 1.18, -5}, {r * 1.12, 0.9}, {r * 1.06, 0.95}}, black, 20);
        for (double t : {-1.0, 1.0}) {
            m.lathe(s * x, t * 4.6, {{0.66, -5}, {0.58, 7.6}, {0.72, 7.7}, {0.72, 8.0}}, red, 12);
            m.lathe(s * x, t * 4.6, {{1.15, 8.0}, {0.06, 8.9}}, dark, 4, kPi / 4);
        }
        for (double h : {2.6, 6.4}) m.beam({s * x, -5.4, h}, {s * x, 5.4, h}, 0.55, 0.85, red, true);
    }
    m.block(-9.6, 9.6, -0.55, 0.55, 9.2, 10.6, red, 0, true);   // traverse basse
    for (double s : {-1.0, 1.0}) m.block(s * (x + 1.9) - 0.45, s * (x + 1.9) + 0.45, -0.75, 0.75, 9.0, 10.8, red, 0.05, true);   // clavettes
    m.block(-0.9, 0.9, -0.5, 0.5, 10.6, 13.3, red);
    for (double t : {-1.0, 1.0}) m.quad({-0.7, t * 0.56, 10.9}, {0.7, t * 0.56, 10.9}, {0.7, t * 0.56, 13.0}, {-0.7, t * 0.56, 13.0}, {0, t, 0}, gilt);   // tablettes
    // Linteau et toit d'écorce, relevés aux extrémités.
    constexpr int n = 24;
    const auto lift = [](double u) { return 1.35 * qPow(qAbs(u) / 12.1, 2.6); };
    for (int k = 0; k < n; ++k) {
        const double a = -12.1 + 24.2 * k / n, b = -12.1 + 24.2 * (k + 1) / n, ha = lift(a), hb = lift(b), p = a * 23.3 / 24.2, q = b * 23.3 / 24.2;
        m.beam({p, 0, 13.9 + ha * 0.95}, {q, 0, 13.9 + hb * 0.95}, 1.6, 1.1, red, k == 0 || k == n - 1);
        for (double s : {-1.0, 1.0}) {
            m.quad({a, s * 1.75, 14.5 + ha}, {b, s * 1.75, 14.5 + hb}, {b, 0, 15.15 + hb}, {a, 0, 15.15 + ha}, {0, s * 0.35, 1}, dark);
            m.quad({a, s * 1.75, 14.25 + ha}, {b, s * 1.75, 14.25 + hb}, {b, s * 1.75, 14.5 + hb}, {a, s * 1.75, 14.5 + ha}, {0, s, 0}, black);
            m.quad({a, s * 1.75, 14.25 + ha}, {b, s * 1.75, 14.25 + hb}, {b, 0, 14.4 + hb}, {a, 0, 14.4 + ha}, {0, 0, -1}, red);
        }
        m.beam({a, 0, 15.2 + ha}, {b, 0, 15.2 + hb}, 0.5, 0.4, black, k == 0 || k == n - 1);
    }
    for (double s : {-1.0, 1.0}) { const double h = lift(12.1); m.quad({s * 12.1, -1.75, 14.25 + h}, {s * 12.1, 1.75, 14.25 + h}, {s * 12.1, 0, 15.15 + h}, {s * 12.1, 0, 15.15 + h}, {s, 0, 0}, black); }
}

/** @brief Tour khmère : neuf étages en retrait sur un plan à redents, dessinée en bouton de lotus. */
void lotus(Shaper& m, double x, double y, double h0, double h1, double r, const Paint& color, int tiers = 9) {
    const Skin s = plain(color), lip = plain(dim(color, 0.86)), stone = masonry(color, FacadeStyle::Khmer), dark = plain({58, 52, 46});
    const double body = h0 + (h1 - h0) * 0.26;
    for (int k = 0; k < 3; ++k) {   // corps à redents, porte sur chaque face
        const double a = r * (1.0 - 0.17 * k), b = r * (0.66 + 0.17 * k);
        m.block(x - a, x + a, y - b, y + b, h0 - 0.5, body, stone);
    }
    for (int q = 0; q < 4; ++q) {
        const P d = Shaper::turned({0, -r * 1.0, 0}, q);
        const Front f{x + d.x, y + d.y, q * kPi / 2};
        const double w = r * 0.42, h = (body - h0) * 0.62;
        m.block(f(0, 0, 0).x - (q % 2 ? 0.16 * r : w), f(0, 0, 0).x + (q % 2 ? 0.16 * r : w), f(0, 0, 0).y - (q % 2 ? w : 0.16 * r), f(0, 0, 0).y + (q % 2 ? w : 0.16 * r), h0, h0 + h, s);
        m.quad(f(-w * 0.5, 0.17 * r, h0), f(w * 0.5, 0.17 * r, h0), f(w * 0.5, 0.17 * r, h0 + h * 0.8), f(-w * 0.5, 0.17 * r, h0 + h * 0.8), f.out(), dark);
        m.quad(f(-w * 1.15, 0.18 * r, h0 + h), f(w * 1.15, 0.18 * r, h0 + h), f(0, 0.14 * r, h0 + h * 1.6), f(0, 0.14 * r, h0 + h * 1.6), f.out(), s);   // fronton
        m.quad(f(-w * 1.15, -0.1 * r, h0 + h), f(w * 1.15, -0.1 * r, h0 + h), f(0, -0.1 * r, h0 + h * 1.6), f(0, -0.1 * r, h0 + h * 1.6), f.out() * -1.0, s);
    }
    double low = body;
    for (int k = 0; k < tiers; ++k) {
        const double t = double(k) / tiers, n = double(k + 1) / tiers, high = body + (h1 - body) * 0.90 * (1 - qPow(1 - n, 1.32));
        const auto wide = [&](double v) { return r * (0.98 * qPow(1 - qPow(v, 1.7), 0.78) + 0.12 * (1 - v)); };
        const double a = wide(t * 0.97), b = wide(qMin(n * 0.97, 0.985));
        m.lathe(x, y, {{a, low}, {a * 1.03, low + (high - low) * 0.55}, {a * 1.09, low + (high - low) * 0.62}, {a * 1.07, low + (high - low) * 0.80}}, s, 16, kPi / 16);
        m.lathe(x, y, {{a * 1.07, low + (high - low) * 0.80}, {b, high}}, lip, 16, kPi / 16);
        for (int q = 0; q < 12 && k < tiers - 2; ++q) { const double c = kPi / 6 * q; m.lathe(x + a * 1.02 * qCos(c), y + a * 1.02 * qSin(c), {{0.10 * r, low + (high - low) * 0.75}, {0.085 * r, high}, {0.01, high + (high - low) * 0.42}}, s, 4, c); }   // antéfixes
        low = high;
    }
    m.lathe(x, y, {{0.20 * r, low - 0.3}, {0.24 * r, low + 0.2 * (h1 - low)}, {0.12 * r, low + 0.5 * (h1 - low)}, {0.02, h1}}, s, 10);
}
void angkor(QList<ModelVertex>& out) {
    // Galeries de 187 × 215 m, 100 × 115 m et 60 × 60 m ; tour centrale de 65 m, soit 43 m au-dessus du dernier étage. Entrée à l'ouest : l'axe y va vers l'est, l'origine est la tour centrale.
    // Hauteur des terrasses et des quatre autres tours, décalage des galeries vers l'ouest : estimés, à vérifier.
    Shaper m{out};
    constexpr Paint sandstone{150, 142, 126};
    const Skin stone = masonry(sandstone, FacadeStyle::Khmer), smooth = plain(sandstone), dark = plain({62, 56, 50}), roof = plain({122, 116, 106}), ground = plain({142, 136, 120});
    const auto gallery = [&](const Rect& r, double h0, double h1, double wide, bool columns) {   // bord extérieur, sol, naissance de la voûte
        const double vault = wide * 0.55;
        if (columns) {   // mur plein au fond, piliers au bord, demi-galerie plus basse
            const Rect in = r.grown(-wide);
            frame(m, in, {{0, h0}, {0, h1 + 0.5}}, stone);
            const double lx = r.x1 - r.x0, ly = r.y1 - r.y0;
            for (double inset : {0.35, wide * 0.50})
                for (int side = 0; side < 4; ++side) {
                    const double l = (side % 2 ? ly : lx) - 2 * inset;
                    const int n = qRound(l / 3.0);
                    for (int k = 0; k < n; ++k) {
                        const double t = inset + l * k / n;
                        const P c = side == 0 ? P{r.x0 + t, r.y0 + inset, 0} : side == 1 ? P{r.x1 - inset, r.y0 + t, 0} : side == 2 ? P{r.x1 - t, r.y1 - inset, 0} : P{r.x0 + inset, r.y1 - t, 0};
                        m.beam({c.x, c.y, h0}, {c.x, c.y, inset < 1 ? h1 - 1.0 : h1}, 0.55, 0.55, smooth);
                    }
                }
            frame(m, r, {{0.3, h1 - 1.0}, {0.3, h1 - 0.5}, {-wide * 0.25, h1 + 0.5}, {-wide * 0.50, h1 + 0.8}}, roof);
            frame(m, r, {{-wide * 0.50, h1 + 0.8}, {-wide * 0.58, h1 + 0.8 + vault * 0.45}, {-wide * 0.75, h1 + 0.8 + vault * 0.9}, {-wide * 0.85, h1 + 0.8 + vault}, {-wide * 1.10, h1 + 0.8 + vault * 0.6}, {-wide * 1.20, h1 + 0.3}}, roof);
            frame(m, r, {{-wide * 1.20, h1 + 0.3}, {-wide * 1.20, h0}}, stone, true);
        } else {
            frame(m, r, {{0, h0}, {0, h1}}, stone);
            frame(m, r, {{0.3, h1}, {0.3, h1 + 0.4}, {-wide * 0.20, h1 + 0.4 + vault * 0.6}, {-wide * 0.5, h1 + 0.4 + vault}, {-wide * 0.80, h1 + 0.4 + vault * 0.6}, {-wide, h1}}, roof);
            frame(m, r, {{-wide, h1}, {-wide, h0}}, stone, true);
            const double lx = r.x1 - r.x0, ly = r.y1 - r.y0;
            for (int side = 0; side < 4; ++side) {   // fausses fenêtres
                const double l = side % 2 ? ly : lx;
                const Front f{side == 1 ? r.x1 : side == 3 ? r.x0 : (r.x0 + r.x1) / 2, side == 0 ? r.y0 : side == 2 ? r.y1 : (r.y0 + r.y1) / 2, side * kPi / 2};
                const int n = qRound(l / 5.0);
                for (int k = 0; k < n; ++k) { const double u = -l / 2 + l * (k + 0.5) / n; m.quad(f(u - 1.1, 0.04, h0 + 1.2), f(u + 1.1, 0.04, h0 + 1.2), f(u + 1.1, 0.04, h1 - 0.9), f(u - 1.1, 0.04, h1 - 0.9), f.out(), dark); }
            }
        }
    };
    const auto terrace = [&](const Rect& r, double h0, double h1) {   // soubassement mouluré
        frame(m, r, {{1.8, h0}, {1.8, h0 + 0.3 * (h1 - h0)}, {1.1, h0 + 0.38 * (h1 - h0)}, {1.1, h0 + 0.62 * (h1 - h0)}, {1.6, h0 + 0.72 * (h1 - h0)}, {1.6, h1}}, stone);
        m.quad({r.x0 - 1.6, r.y0 - 1.6, h1}, {r.x1 + 1.6, r.y0 - 1.6, h1}, {r.x1 + 1.6, r.y1 + 1.6, h1}, {r.x0 - 1.6, r.y1 + 1.6, h1}, {0, 0, 1}, ground);
    };
    const auto porch = [&](double x, double y, double half, double h0, double h1) {   // pavillon en croix, toits superposés
        for (int q = 0; q < 2; ++q) {
            const double a = q ? half * 1.7 : half * 0.62, b = q ? half * 0.62 : half * 1.7;
            m.block(x - a, x + a, y - b, y + b, h0, h1, stone);
            m.block(x - a - 0.3, x + a + 0.3, y - b - 0.3, y + b + 0.3, h1, h1 + half * 0.75, roof, qMin(a, b) * 0.96, true);
        }
        m.block(x - half * 0.72, x + half * 0.72, y - half * 0.72, y + half * 0.72, h1, h1 + half * 0.55, stone);
        m.block(x - half * 0.80, x + half * 0.80, y - half * 0.80, y + half * 0.80, h1 + half * 0.55, h1 + half * 1.35, roof, half * 0.7, true);
        for (int q = 0; q < 4; ++q) { const P d = Shaper::turned({0, -half * 1.7 - 0.04, 0}, q); const Front f{x + d.x, y + d.y, q * kPi / 2}; m.quad(f(-half * 0.25, 0.02, h0), f(half * 0.25, 0.02, h0), f(half * 0.25, 0.02, h0 + (h1 - h0) * 0.7), f(-half * 0.25, 0.02, h0 + (h1 - h0) * 0.7), f.out(), dark); }
    };
    const Rect outer{-93.5, 93.5, -127, 88}, second{-50, 50, -66, 49}, inner{-30, 30, -30, 30};
    terrace(outer, -4, 3.4);
    gallery(outer, 3.4, 8.2, 6.4, true);
    terrace(second, 3.4, 9.2);
    gallery(second, 9.2, 13.6, 4.6, false);
    // Dernier étage : une pyramide raide à trois ressauts.
    frame(m, inner, {{4.6, 9.2}, {3.9, 13.2}, {3.0, 13.4}, {2.4, 17.2}, {1.6, 17.4}, {1.0, 21.6}, {1.0, 22.0}}, stone);
    m.quad({-31, -31, 22}, {31, -31, 22}, {31, 31, 22}, {-31, 31, 22}, {0, 0, 1}, ground);
    gallery(inner, 22, 26.0, 4.2, false);
    for (int q = 0; q < 4; ++q) {
        const Front f{0, 0, q * kPi / 2};
        for (double u : {-25.0, 0.0, 25.0}) { const P c = f(u, 0, 0); const Front g{c.x, c.y, f.turn}; stairs(m, g, 1.9, 37.2, 30.9, 9.2, 22, 24, smooth); for (double s : {-1.0, 1.0}) ramp(m, g, s * 2.3, 0.8, 37.2, 30.9, 9.2, 22, 0.4, stone); }
        const P d = f(0, 28, 0);
        porch(d.x, d.y, 4.0, 22, 26.6);
        // Galeries en croix vers la tour centrale.
        const P a = f(0, 24.5, 0);
        const double x0 = qMin(a.x, 0.0), x1 = qMax(a.x, 0.0), y0 = qMin(a.y, 0.0), y1 = qMax(a.y, 0.0), t = 2.3;
        m.block(x0 - (q % 2 ? 0 : t), x1 + (q % 2 ? 0 : t), y0 - (q % 2 ? t : 0), y1 + (q % 2 ? t : 0), 22, 26.4, stone);
        m.block(x0 - (q % 2 ? 0 : t + 0.3), x1 + (q % 2 ? 0 : t + 0.3), y0 - (q % 2 ? t + 0.3 : 0), y1 + (q % 2 ? t + 0.3 : 0), 26.4, 28.6, roof, 2.1);
    }
    lotus(m, 0, 0, 22, 65, 7.6, sandstone);
    for (double sx : {-1.0, 1.0}) for (double sy : {-1.0, 1.0}) {
        lotus(m, sx * 28, sy * 28, 22, 51, 5.2, sandstone);
        lotus(m, sx * 47.5, sy > 0 ? 46.5 : -63.5, 9.2, 24, 3.9, dim(sandstone, 0.94), 5);   // tours ruinées du deuxième étage
    }
    for (double x : {-90.3, 90.3}) for (double y : {-123.8, 84.8}) porch(x, y, 4.6, 3.4, 9.2);
    for (const P& c : {P{0, -124, 0}, P{0, 85, 0}, P{-90.3, -19, 0}, P{90.3, -19, 0}}) porch(c.x, c.y, 6.0, 3.4, 10.2);
    for (double s : {-1.0, 1.0}) porch(s * 20, -124, 4.4, 3.4, 9.4);
    for (const P& c : {P{0, -64, 0}, P{0, 47, 0}, P{-48, -8, 0}, P{48, -8, 0}}) porch(c.x, c.y, 4.0, 9.2, 14.4);
    // Cloître en croix entre les deux premières galeries.
    for (double x : {-20.0, 0.0, 20.0}) { m.block(x - 2.4, x + 2.4, -120.5, -67, 3.4, 9.0, stone); m.block(x - 2.8, x + 2.8, -120.5, -67, 9.0, 11.2, roof, 2.6); }
    m.block(-22.4, 22.4, -95.9, -91.1, 3.4, 9.0, stone);
    m.block(-22.8, 22.8, -96.3, -90.7, 9.0, 11.2, roof, 2.6);
    for (double s : {-1.0, 1.0}) for (const P& c : {P{s * 66, -86, 0}, P{s * 66, 66, 0}}) { m.block(c.x - 9, c.x + 9, c.y - 4, c.y + 4, 3.4, 9.4, stone); m.block(c.x - 9.4, c.x + 9.4, c.y - 4.4, c.y + 4.4, 9.4, 12.4, roof, 4.0); }   // bibliothèques
    const Front west{0, -127, 0};
    stairs(m, west, 5.0, 9.5, 1.6, 0, 3.4, 10, smooth);
}

void borobudur(QList<ModelVertex>& out) {
    // Base de 123 m et 4 m de haut, premier étage 7 m en retrait, 2 m pour les suivants ; cinq terrasses carrées à redents, trois rondes ; 32, 24 et 16 stupas ajourés ; grand stupa de 9,9 m de diamètre à la base selon une source, 16 m selon une autre, retenue ici ; 35 m en tout.
    Shaper m{out};
    constexpr Paint andesite{118, 114, 106};
    const Skin stone = masonry(andesite, FacadeStyle::Khmer), smooth = plain(dim(andesite, 1.08)), floor = plain({134, 128, 118}), dark = plain({58, 54, 50});
    const auto level = [&](double half, double notch, double h0, double h1, double wall) {   // carré à double redent, puis parapet
        const double n = notch;
        const QList<RingPoint> q{{-half + 2 * n, -half}, {half - 2 * n, -half}, {half - 2 * n, -half + n * 0.6}, {half - n, -half + n * 0.6}, {half - n, -half + n}, {half - n * 0.6, -half + n}, {half - n * 0.6, -half + 2 * n}, {half, -half + 2 * n}};
        QList<RingPoint> ring;
        for (int k = 0; k < 4; ++k) for (qsizetype i = 0; i + 1 < q.size(); ++i) { const P p = Shaper::turned({q[i].x, q[i].y, 0}, k); ring.append({p.x, p.y}); }
        for (qsizetype i = 0; i < ring.size(); ++i) {
            const RingPoint a = ring[i], b = ring[(i + 1) % ring.size()];
            const P away = cross(P{b.x - a.x, b.y - a.y, 0}, P{0, 0, 1});
            m.quad({a.x, a.y, h0}, {b.x, b.y, h0}, {b.x, b.y, h1 + wall}, {a.x, a.y, h1 + wall}, away, stone);
            if (wall > 0) {
                const double k = 1 - 1.1 / half;
                m.quad({a.x * k, a.y * k, h1}, {b.x * k, b.y * k, h1}, {b.x * k, b.y * k, h1 + wall}, {a.x * k, a.y * k, h1 + wall}, away * -1.0, stone);
                m.quad({a.x, a.y, h1 + wall}, {b.x, b.y, h1 + wall}, {b.x * k, b.y * k, h1 + wall}, {a.x * k, a.y * k, h1 + wall}, {0, 0, 1}, smooth);
                const double l = qHypot(b.x - a.x, b.y - a.y);
                const int count = int(l / 5.0);
                for (int j = 0; j < count; ++j) {   // niches et petits stupas de crête
                    const double t = (j + 0.5) / count, x = a.x + (b.x - a.x) * t, y = a.y + (b.y - a.y) * t;
                    m.lathe(x * (k + 1) / 2, y * (k + 1) / 2, {{0.62, h1 + wall}, {0.55, h1 + wall + 0.6}, {0.02, h1 + wall + 1.7}}, smooth, 6);
                    const P d = unitOf(away) * 0.06, e = unitOf(P{b.x - a.x, b.y - a.y, 0}) * 0.55, c{x, y, 0};
                    m.quad(c + d - e + P{0, 0, h1 + 0.1}, c + d + e + P{0, 0, h1 + 0.1}, c + d + e * 0.7 + P{0, 0, h1 + wall - 0.3}, c + d - e * 0.7 + P{0, 0, h1 + wall - 0.3}, away, dark);
                }
            }
        }
        const QList<RingPoint> deck = triangulate({ring});
        const RingPoint cells[3] = {{0, 0}, {1, 0}, {0, 1}};
        for (qsizetype i = 0; i + 2 < deck.size(); i += 3) m.triangle({deck[i].x, deck[i].y, h1}, {deck[i + 1].x, deck[i + 1].y, h1}, {deck[i + 2].x, deck[i + 2].y, h1}, {0, 0, 1}, floor, cells);
    };
    level(61.5, 9, -4, 2.2, 0);
    level(58.5, 9, 2.2, 4.0, 0);
    constexpr double half[5] = {51.5, 46.4, 41.4, 36.4, 31.6}, high[6] = {4.0, 8.4, 12.4, 16.0, 19.2, 22.0};
    for (int k = 0; k < 5; ++k) level(half[k], 8.4 - 0.6 * k, high[k], high[k + 1], k < 4 ? 2.0 : 1.6);
    const auto stupa = [&](double x, double y, double h, double k, bool open) {
        m.lathe(x, y, {{1.9 * k, h}, {1.9 * k, h + 0.35 * k}, {1.65 * k, h + 0.4 * k}, {1.65 * k, h + 0.7 * k}}, smooth, 12);
        const QList<RingPoint> bell{{1.55 * k, h + 0.7 * k}, {1.50 * k, h + 1.3 * k}, {1.32 * k, h + 1.9 * k}, {0.95 * k, h + 2.35 * k}, {0.5 * k, h + 2.55 * k}};
        if (open)
            for (qsizetype i = 0; i + 2 < bell.size(); ++i)
                for (int q = 0; q < 12; ++q) {
                    const double a = kPi / 6 * q, b = kPi / 6 * (q + 1);
                    const auto at = [&](double t, const RingPoint& p) { return P{x + p.x * qCos(t), y + p.x * qSin(t), p.y}; };
                    m.lattice(at(a, bell[i]), at(b, bell[i]), at(b, bell[i + 1]), at(a, bell[i + 1]), dim(andesite, 1.08), Lattice::Diamond, 1, 1, 0.26);
                }
        else m.lathe(x, y, bell, smooth, 32);
        m.lathe(x, y, {{0.98 * k, h + 2.33 * k}, {0.55 * k, h + 2.55 * k}, {0.55 * k, h + 2.9 * k}, {0.36 * k, h + 2.95 * k}, {0.05 * k, h + 3.9 * k}}, smooth, 8);
        if (open) { m.block(x - 0.5, x + 0.5, y - 0.5, y + 0.5, h + 0.7, h + 1.0, smooth, 0.1); m.lathe(x, y, {{0.42, h + 1.0}, {0.34, h + 1.6}, {0.18, h + 1.7}, {0.2, h + 1.9}, {0.02, h + 2.1}}, smooth, 6); }   // bouddha assis
    };
    constexpr double round[3] = {26.0, 19.6, 13.4};
    constexpr int count[3] = {32, 24, 16};
    double h = 22.0;
    for (int k = 0; k < 3; ++k) {
        m.lathe(0, 0, {{round[k], h - 0.5}, {round[k], h + 1.3}}, stone, 60);
        h += 1.3;
        disc(m, 0, 0, round[k], 0, h, floor, 60);
        for (int i = 0; i < count[k]; ++i) { const double a = 2 * kPi * (i + 0.5) / count[k]; stupa((round[k] - 2.7) * qCos(a), (round[k] - 2.7) * qSin(a), h, 1.0, true); }
    }
    m.lathe(0, 0, {{8.0, h}, {8.0, h + 0.7}, {7.4, h + 0.8}, {7.4, h + 1.2}, {6.9, h + 1.3}}, smooth, 36);
    dome(m, 0, 0, {{6.7, h + 1.2}, {6.6, h + 2.6}, {6.1, h + 4.2}, {4.9, h + 5.6}, {2.4, h + 6.5}}, smooth, 36);
    m.lathe(0, 0, {{2.5, h + 6.4}, {1.7, h + 6.5}, {1.7, h + 7.4}, {1.1, h + 7.5}, {0.75, 35.0}, {0.02, 35.0}}, smooth, 8);
    for (int q = 0; q < 4; ++q) {   // escalier de chaque côté, avec ses portes
        const Front f{0, 0, q * kPi / 2};
        constexpr double at[8] = {64.5, 59.5, 52.0, 47.0, 42.0, 37.0, 32.0, 25.8}, up[8] = {0, 4.0, 4.0, 8.4, 12.4, 16.0, 19.2, 23.3};
        stairs(m, f, 1.6, at[0], at[1], 0, 4.0, 14, smooth);
        for (int k = 2; k < 7; ++k) {
            stairs(m, f, 1.3, at[k] + 2.6, at[k] - 1.0, up[k], k < 6 ? up[k + 1] : 22.0, 14, smooth);
            for (double s : {-1.0, 1.0}) ramp(m, f, s * 1.6, 0.5, at[k] + 2.6, at[k] - 1.0, up[k], k < 6 ? up[k + 1] : 22.0, 0.5, stone);
            const double y = at[k] - 1.6, z = k < 6 ? up[k + 1] : 22.0;
            m.wall(-2.1, 2.1, -0.9, 0.9, z, z + 3.9, {Opening{Opening::Pointed, 0, 1.0, z, z + 1.5}}, stone, dark, [&](double u, double v, double e) { return f(u, y + v, e); });
            const P c = f(0, y, 0);
            m.lathe(c.x, c.y, {{1.5, z + 3.9}, {1.1, z + 4.6}, {0.3, z + 5.2}, {0.02, z + 6.0}}, smooth, 4, kPi / 4);
        }
    }
}

// ---- Mont-Saint-Michel ----

/** @brief Hauteurs comptées depuis le sable, vers 5,5 m d'altitude : sol de l'abbatiale à 78,60 m, archange à 157,10 m. */
constexpr double kMontFloor = 73.1, kMontTop = 151.6;
/** @brief Distance du rivage à la croisée du transept, selon la direction (rad, 0 vers l'est). */
double montShore(double a) {
    constexpr double r[12] = {152, 148, 122, 108, 110, 118, 128, 138, 148, 152, 158, 158};   // tous les 30°, de l'est vers le nord
    const double t = std::fmod(a / (2 * kPi) + 2, 1.0) * 12;
    const int k = int(t) % 12;
    const double f = (1 - qCos((t - int(t)) * kPi)) / 2;
    return r[k] + (r[(k + 1) % 12] - r[k]) * f;
}
/** @brief Part de village, 1 au sud et à l'est, 0 sur les escarpements du nord et de l'ouest. */
double montTown(double a) { const double d = std::remainder(a + 0.72, 2 * kPi); return qBound(0.0, (1.75 - qAbs(d)) / 0.35, 1.0); }
/** @brief Hauteur du rocher. */
double montGround(double x, double y) {
    const double a = std::atan2(y, x), s = qHypot(x, y) / montShore(a), town = montTown(a);
    if (s >= 1) return -3;
    const double wild = 68 * qPow(1 - s, 0.92) + (2.6 * qSin(x * 0.19 + 1.3 + qSin(y * 0.11)) * qSin(y * 0.16) + 1.7 * qSin(x * 0.43 - y * 0.31) + 1.2 * qSin(y * 0.52 + x * 0.24)) * qMin(1.0, (1 - s) * 6), calm = 5.5 + 66 * qPow(1 - s, 1.42);
    return wild + (calm - wild) * town;
}
/** @brief Toit à deux pans sur un rectangle, pignons compris. */
void gabled(Shaper& m, double x0, double x1, double y0, double y1, double h, double rise, bool alongX, const Skin& roof, const Skin& wall, double over = 0.35) {
    const auto at = [&](double u, double v, double z) { return alongX ? P{u, v, z} : P{v, u, z}; };
    const double u0 = alongX ? x0 : y0, u1 = alongX ? x1 : y1, v0 = alongX ? y0 : x0, v1 = alongX ? y1 : x1, mid = (v0 + v1) / 2, drop = over * rise / (mid - v0);
    for (double s : {-1.0, 1.0}) {
        const double v = s < 0 ? v0 - over : v1 + over;
        m.quad(at(u0 - 0.15, v, h - drop), at(u1 + 0.15, v, h - drop), at(u1 + 0.15, mid, h + rise), at(u0 - 0.15, mid, h + rise), at(0, s * rise, 0) + P{0, 0, (v1 - v0) / 2}, roof);
        const double u = s < 0 ? u0 : u1;
        m.quad(at(u, v0, h), at(u, v1, h), at(u, mid, h + rise), at(u, mid, h + rise), at(s, 0, 0), wall);
    }
}
/** @brief Rangée de fenêtres en creux sur un mur. */
void windowed(Shaper& m, const Front& f, double u0, double u1, double h0, double h1, int count, double half, double sill, double spring, Opening::Shape shape, const Skin& wall, const Skin& dark) {
    QList<Opening> list;
    for (int k = 0; k < count; ++k) list.append({shape, u0 + (u1 - u0) * (k + 0.5) / count, half, sill, spring});
    niches(m, u0, u1, h0, h1, list, 0.5, wall, dark, f);
}
void montSaintMichel(QList<ModelVertex>& out) {
    // Sol de l'abbatiale à 78,60 m d'altitude, tour de 34,70 m, flèche de 39,80 m, 157,10 m en tout ; église de 70 à 80 m ; murs de la nef de 17 m, choeur de 25 m sous voûte ; Merveille longue de plus de 75 m à vingt contreforts ;
    // îlot de 960 m de tour. Plan des bâtiments, tracé des remparts, place des tours et relief du rocher : estimés d'après des descriptions. Les maisons du village sont inventées, sauf leur disposition générale.
    Shaper m{out};
    constexpr Paint granite{188, 176, 154}, grey{166, 158, 144}, slate{78, 84, 94};
    const Skin stone = masonry(granite), old = masonry(grey), smooth = plain(granite), ledge = plain(dim(granite, 1.08)), roof = plain(slate), lead = plain({112, 124, 128}), dark = plain({50, 52, 58}), gilt = plain({228, 184, 72});
    const double f0 = kMontFloor;

    // Rocher : des anneaux de la crête au rivage, teintés d'herbe ou de granite.
    {
        constexpr int sides = 120, rows = 26;
        const qsizetype from = out.size();
        for (int k = 0; k < rows; ++k)
            for (int i = 0; i < sides; ++i) {
                const auto at = [&](int row, int side) {
                    const double a = 2 * kPi * (side % sides) / sides, s = 0.10 + 0.90 * row / rows, r = montShore(a) * s * 0.9995;
                    return P{r * qCos(a), r * qSin(a), row == rows ? -4.0 : montGround(r * qCos(a), r * qSin(a))};
                };
                const P a = at(k, i), b = at(k, i + 1), c = at(k + 1, i + 1), d = at(k + 1, i), mid = (a + c) * 0.5;
                const double angle = std::atan2(mid.y, mid.x), town = montTown(angle), pick = double((quint32(k * 7919 + i * 104729 + k * i * 31) * 2654435761u) >> 24) / 255.0;
                const double patch = 0.5 + 0.28 * qSin(mid.x * 0.085 + 1.7 * qSin(mid.y * 0.06)) + 0.24 * qSin(mid.y * 0.11 - mid.x * 0.05) + 0.22 * (pick - 0.5), s = qHypot(mid.x, mid.y) / montShore(angle);   // taches d'herbe
                const bool north = angle > 0.9 && angle < 2.75, green = s < (town > 0.5 ? 0.97 : north ? 0.90 : 0.80) && patch > (town > 0.5 ? 0.05 : north ? 0.30 : 0.50);
                m.quad(a, b, c, d, {mid.x * 0.01, mid.y * 0.01, 1}, plain(green ? dim({92, 106, 66}, 0.90 + 0.16 * pick) : dim({130, 120, 104}, 0.86 + 0.20 * pick)));
            }
        soften(m, from, 0.88);
    }
    // Bois du versant nord.
    for (int k = 0; k < 150; ++k) {
        const double a = 0.95 + 1.75 * std::fmod(k * 0.6180339, 1.0), s = 0.46 + 0.42 * std::fmod(k * 0.7548777, 1.0), r = montShore(a) * s, x = r * qCos(a), y = r * qSin(a), q = 2.3 + 1.7 * std::fmod(k * 0.5698403, 1.0);
        ball(m, {x, y, montGround(x, y) + q * 0.9}, q, q, q * 1.15, plain(dim({70, 92, 50}, 0.82 + 0.36 * std::fmod(k * 0.381966, 1.0))), 7, 4);
    }

    // Jardins plantés entre le village et l'abbaye.
    for (int k = 0; k < 70; ++k) {
        const double a = -1.95 + 1.85 * std::fmod(k * 0.6180339, 1.0), s = 0.33 + 0.17 * std::fmod(k * 0.7548777, 1.0), r = montShore(a) * s, x = r * qCos(a), y = r * qSin(a), q = 1.2 + 1.5 * std::fmod(k * 0.5698403, 1.0);
        ball(m, {x, y, montGround(x, y) + q * 0.9}, q, q, q * 1.2, plain(dim({78, 98, 54}, 0.84 + 0.34 * std::fmod(k * 0.381966, 1.0))), 7, 4);
    }

    // --- Remparts : du sud-ouest au nord-est, par le sud et l'est. Ils montent vers la tour Nord.
    const auto rampart = [&](double a) { const double up = qBound(0.0, (a - 0.05) / 0.75, 1.0), r = montShore(a) * (0.992 - 0.28 * up); return P{r * qCos(a), r * qSin(a), 13.5 + 24 * up}; };
    constexpr double first = -2.05, last = 0.80;
    constexpr int pieces = 46;
    for (int k = 0; k < pieces; ++k) {
        const P a = rampart(first + (last - first) * k / pieces), b = rampart(first + (last - first) * (k + 1) / pieces), u = unitOf(P{b.x - a.x, b.y - a.y, 0}), n{u.y, -u.x, 0};   // n : vers la mer
        const auto at = [&](const P& p, double away, double h) { return P{p.x + n.x * away, p.y + n.y * away, h}; };
        const double low = qMin(-3.0, montGround(a.x, a.y)) - 2;
        m.quad(at(a, 0.5, low), at(b, 0.5, low), at(b, 0, b.h), at(a, 0, a.h), n, old);
        m.quad(at(a, 0, a.h - 1.1), at(b, 0, b.h - 1.1), at(b, 0.7, b.h), at(a, 0.7, a.h), n - P{0, 0, 0.6}, dark);   // ombre des mâchicoulis
        m.quad(at(a, 0.7, a.h), at(b, 0.7, b.h), at(b, 0.7, b.h + 1.1), at(a, 0.7, a.h + 1.1), n, old);
        m.quad(at(a, 0.2, a.h), at(b, 0.2, b.h), at(b, 0.2, b.h + 1.1), at(a, 0.2, a.h + 1.1), n * -1.0, old);
        m.quad(at(a, 0.2, a.h + 1.1), at(b, 0.2, b.h + 1.1), at(b, 0.7, b.h + 1.1), at(a, 0.7, a.h + 1.1), {0, 0, 1}, ledge);
        m.quad(at(a, -2.6, a.h), at(b, -2.6, b.h), at(b, 0.2, b.h), at(a, 0.2, a.h), {0, 0, 1}, smooth);
        m.quad(at(a, -2.6, a.h - 9), at(b, -2.6, b.h - 9), at(b, -2.6, b.h), at(a, -2.6, a.h), n * -1.0, old);
        const int merlons = qMax(1, qRound(norm(b - a) / 2.4));
        for (int q = 0; q < merlons; ++q) { const P c = mix(a, b, (q + 0.3) / merlons), d = mix(a, b, (q + 0.8) / merlons); m.beam(at(c, 0.45, c.h + 1.5), at(d, 0.45, d.h + 1.5), 0.5, 0.9, old, true); }
    }
    const auto tower = [&](double x, double y, double r, double h, bool cone) {
        m.lathe(x, y, {{r * 1.10, -5}, {r, 4}, {r, h - 1.2}, {r + 0.75, h}, {r + 0.75, h + 1.2}, {r + 0.25, h + 1.2}, {r + 0.25, h}}, old, 20);
        disc(m, x, y, r + 0.3, 0, h, smooth, 20);
        for (int k = 0; k < 12; ++k) { const double a = k * kPi / 6; const P c{x + (r + 0.5) * qCos(a), y + (r + 0.5) * qSin(a), h + 1.6}, t{-qSin(a) * r * 0.14, qCos(a) * r * 0.14, 0}; m.beam(c - t, c + t, 0.5, 0.9, old, true); }
        for (int k = 0; k < 6; ++k) { const double a = k * kPi / 3 + 0.4; const Front f{x + (r + 0.03) * qCos(a), y + (r + 0.03) * qSin(a), a + kPi / 2}; m.quad(f(-0.25, 0, h * 0.55), f(0.25, 0, h * 0.55), f(0.25, 0, h * 0.55 + 1.5), f(-0.25, 0, h * 0.55 + 1.5), f.out(), dark); }
        if (cone) m.lathe(x, y, {{r + 0.1, h}, {r * 0.1, h + r * 1.7}, {0.02, h + r * 1.9}}, roof, 20);
    };
    for (double a : {-1.95, -1.72, -1.42, -1.10, -0.74}) { const P c = rampart(a); tower(c.x, c.y, a == -1.95 ? 5.6 : 4.8, c.h + 2.5, a == -1.95); }   // du Roi, de l'Arcade, de la Liberté, Basse, de la Reine
    { const P c = rampart(-0.22); tower(c.x + 3, c.y, 8.4, c.h + 1.5, false); }   // bastion Boucle
    { const P c = rampart(last); tower(c.x, c.y, 6.2, c.h + 4, false); }   // tour Nord
    { const double a = -2.72, r = montShore(a) * 0.97, x = r * qCos(a), y = r * qSin(a); tower(x, y, 7.2, 14, false); m.lathe(x, y, {{1.8, 14}, {1.8, 19.5}, {2.1, 19.7}, {0.05, 23}}, old, 12); }   // tour Gabriel, à l'ouest
    {   // porte du Roi, caserne des Fanils, chapelle Saint-Aubert
        const P c = rampart(first);
        m.block(c.x - 7, c.x + 1.5, c.y - 3.5, c.y + 4.5, -4, 15, stone, 0.2);
        gabled(m, c.x - 7, c.x + 1.5, c.y - 3.5, c.y + 4.5, 15, 6, true, roof, stone);
        m.pierced(-1.7, 1.7, 0, 5, {Opening{Opening::Round, 0, 1.5, 0, 2.8}}, {0, -1, 0}, ledge, [&](double u, double h) { return P{c.x - 3 + u, c.y - 3.62, h}; });
        m.quad({c.x - 4.5, c.y - 3.56, 0}, {c.x - 1.5, c.y - 3.56, 0}, {c.x - 1.5, c.y - 3.56, 4.3}, {c.x - 4.5, c.y - 3.56, 4.3}, {0, -1, 0}, dark);
        m.block(-112, -84, -93, -83, -4, 15, stone); gabled(m, -112, -84, -93, -83, 15, 5, true, roof, stone);
        m.block(-84, -76, 84, 89, -3, 14, old); gabled(m, -84, -76, 84, 89, 14, 3, true, roof, old);
    }

    // --- Village : maisons serrées, en gradins entre les remparts et l'abbaye.
    int seed = 0;
    const auto pick = [&](int k) { return double((quint32(seed * 131 + k * 977 + 7) * 2654435761u) >> 24) / 255.0; };
    const auto house = [&](double x, double y, double turn, double w, double d, double tall) {
        ++seed;
        const double ground = montGround(x, y), base = ground - 5, eave = ground + tall, rise = d * (0.52 + 0.16 * pick(1));
        constexpr Paint tones[5] = {{196, 184, 162}, {178, 168, 150}, {214, 206, 188}, {168, 158, 142}, {204, 190, 166}};
        const Skin wall = plain(tones[seed * 7 % 5]), top = plain(dim(seed % 9 == 0 ? Paint{122, 92, 74} : slate, 0.88 + 0.28 * pick(2)));
        const Front f{x, y, turn};
        const P a = f(-w / 2, d / 2, 0), b = f(w / 2, d / 2, 0), c = f(w / 2, -d / 2, 0), e = f(-w / 2, -d / 2, 0), ridge0 = f(-w / 2, 0, eave + rise), ridge1 = f(w / 2, 0, eave + rise), lift{0, 0, 1}, side = b - a;
        const auto up = [&](const P& p, double h) { return P{p.x, p.y, h}; };
        m.quad(up(a, base), up(b, base), up(b, eave), up(a, eave), f.out(), wall);
        m.quad(up(c, base), up(e, base), up(e, eave), up(c, eave), f.out() * -1.0, wall);
        m.quad(up(b, base), up(c, base), up(c, eave), up(b, eave), side, wall);
        m.quad(up(e, base), up(a, base), up(a, eave), up(e, eave), side * -1.0, wall);
        m.quad(up(b, eave), up(c, eave), ridge1, ridge1, side, wall);
        m.quad(up(e, eave), up(a, eave), ridge0, ridge0, side * -1.0, wall);
        m.quad(f(-w / 2 - 0.2, d / 2 + 0.4, eave - 0.4), f(w / 2 + 0.2, d / 2 + 0.4, eave - 0.4), f(w / 2 + 0.2, 0, eave + rise), f(-w / 2 - 0.2, 0, eave + rise), f.out() * rise + lift * (d / 2), top);
        m.quad(f(-w / 2 - 0.2, -d / 2 - 0.4, eave - 0.4), f(w / 2 + 0.2, -d / 2 - 0.4, eave - 0.4), f(w / 2 + 0.2, 0, eave + rise), f(-w / 2 - 0.2, 0, eave + rise), f.out() * -rise + lift * (d / 2), top);
        const P flue = f((seed % 2 ? 0.42 : -0.42) * w, 0, 0);
        m.block(flue.x - 0.5, flue.x + 0.5, flue.y - 0.5, flue.y + 0.5, eave + rise * 0.5, eave + rise + 1.4, wall);
        const int levels = qMax(1, int(tall / 2.9)), across = qMax(2, qRound(w / 2.6));
        for (int k = 0; k < levels; ++k) for (int i = 0; i < across; ++i) { const double u = -w / 2 + w * (i + 0.5) / across, h = ground + 1.0 + 2.9 * k; m.quad(f(u - 0.42, d / 2 + 0.04, h), f(u + 0.42, d / 2 + 0.04, h), f(u + 0.42, d / 2 + 0.04, h + 1.35), f(u - 0.42, d / 2 + 0.04, h + 1.35), f.out(), dark); }
    };
    constexpr double row[5] = {0.905, 0.815, 0.72, 0.63, 0.55};
    for (int r = 0; r < 5; ++r) {
        const double from = r == 0 ? -1.98 : -1.95 + 0.10 * r, to = (r < 3 ? 0.10 : -0.12) - 0.05 * r;
        for (double a = from; a < to;) {
            ++seed;
            const double w = 6.2 + 4.2 * pick(3), radius = montShore(a) * row[r] + 1.6 * (pick(4) - 0.5), step = (w + 0.5 + (r > 2 ? 5.5 * pick(5) : pick(5) < 0.16 ? 4.0 : 0.0)) / radius, mid = a + w / 2 / radius;
            const double x = radius * qCos(mid), y = radius * qSin(mid);
            const bool chapel = qAbs(mid + 0.52) < 0.11 && r >= 1 && r <= 2;   // place de l'église paroissiale
            if (!chapel) house(x, y, mid + kPi / 2 + 0.10 * (pick(6) - 0.5), w, 7.5 + 2.2 * pick(7), 7.0 + 3.6 * pick(8) - 0.5 * r);
            a += step;
        }
    }
    {   // église paroissiale Saint-Pierre
        const double a = -0.52, r = montShore(a) * 0.75, x = r * qCos(a), y = r * qSin(a), g = montGround(x, y);
        m.block(x - 9, x + 9, y - 4.5, y + 4.5, g - 8, g + 8, stone); gabled(m, x - 9, x + 9, y - 4.5, y + 4.5, g + 8, 5.5, true, roof, stone);
        m.block(x - 3, x + 2, y + 4, y + 9, g - 8, g + 14, stone); gabled(m, x - 3, x + 2, y + 4, y + 9, g + 14, 4.5, true, roof, stone);
    }

    // --- Abbaye : soubassements autour du sommet.
    const auto buttresses = [&](const Front& f, double u0, double u1, int count, double h0, double h1, double wide, double deep) {
        for (int k = 0; k < count; ++k) {
            const double u = u0 + (u1 - u0) * k / qMax(1, count - 1), knee = h0 + (h1 - h0) * 0.62;
            for (const auto& b : {std::pair<double, double>{0, 1}, {1, 0.62}}) {
                const double low = b.first > 0 ? knee : h0, high = b.first > 0 ? h1 : knee, v = deep * b.second;
                m.quad(f(u - wide / 2, v, low), f(u + wide / 2, v, low), f(u + wide / 2, v, high - v * 0.8), f(u - wide / 2, v, high - v * 0.8), f.out(), stone);
                m.quad(f(u - wide / 2, v, high - v * 0.8), f(u + wide / 2, v, high - v * 0.8), f(u + wide / 2, 0, high), f(u - wide / 2, 0, high), f.out() + P{0, 0, 1}, ledge);
                for (double s : {-1.0, 1.0}) m.quad(f(u + s * wide / 2, 0, low), f(u + s * wide / 2, v, low), f(u + s * wide / 2, v, high - v * 0.8), f(u + s * wide / 2, 0, high), f(s, 0, 0) - f(0, 0, 0), stone);
            }
        }
    };
    m.block(-58, -30, -17, 15, 24, f0, stone);   // terrasse de l'Ouest et logis de Robert de Torigni
    buttresses({-58, -1, -kPi / 2}, -15, 15, 6, 24, f0 - 2, 1.8, 2.2);
    buttresses({-44, -17, 0}, -13, 13, 6, 26, f0 - 2, 1.8, 2.0);
    for (double h : {44.0, 56.0}) for (int k = 0; k < 5; ++k) { const Front f{-58.04, -1, -kPi / 2}; const double u = -12 + 6 * k; m.quad(f(u - 0.7, 0, h), f(u + 0.7, 0, h), f(u + 0.7, 0, h + 3.4), f(u - 0.7, 0, h + 3.4), f.out(), dark); }
    m.block(-30, 42, -15, 15, 24, f0, stone);
    for (const auto& e : {std::pair<P, P>{{-58, -17, 0}, {-34, -17, 0}}, {{-58, -17, 0}, {-58, 15, 0}}, {{-58, 15, 0}, {-34, 15, 0}}}) m.beam(e.first + P{0, 0, f0 + 0.6}, e.second + P{0, 0, f0 + 0.6}, 0.6, 1.2, ledge, true);

    // La Merveille, au nord : cloître à l'ouest, réfectoire à l'est, trois étages de salles dessous.
    {
        constexpr double x0 = -24, mid = 13, x1 = 52, y0 = 14, y1 = 32;
        const double foot = 30, hall = f0 + 10.5;
        m.quad({x0, y1, foot - 8}, {x1, y1, foot - 8}, {x1, y1, foot + 1}, {x0, y1, foot + 1}, {0, 1, 0}, stone);
        for (const auto& part : {std::pair<double, double>{x0, mid}, {mid, x1}}) {
            const Front f{(part.first + part.second) / 2, y1, kPi};
            const double l = (part.second - part.first) / 2;
            const bool east = part.first > 0;
            windowed(m, f, -l, l, foot + 1, foot + 16, 9, 0.55, foot + 8, foot + 11.5, Opening::Round, stone, dark);
            windowed(m, f, -l, l, foot + 16, f0 - 11, 9, 0.95, foot + 20, foot + 26, Opening::Pointed, stone, dark);
            windowed(m, f, -l, l, f0 - 11, f0 - 1, 9, 0.8, f0 - 9, f0 - 5, Opening::Pointed, stone, dark);
            if (east) windowed(m, f, -l, l, f0 - 1, hall, 27, 0.32, f0 + 1, f0 + 7.5, Opening::Round, stone, dark);
            else windowed(m, f, -l, l, f0 - 1, f0 + 4.6, 9, 0.7, f0 + 1, f0 + 2.4, Opening::Pointed, stone, dark);
            buttresses(f, -l + 1, l - 1, 10, foot - 8, east ? hall - 2 : f0 + 1, 1.5, 2.3);
        }
        for (double x : {x0, x1}) { const Front f{x, (y0 + y1) / 2, x < 0 ? -kPi / 2 : kPi / 2}; windowed(m, f, -9, 9, foot - 8, x < 0 ? f0 + 4.6 : hall, 3, 1.1, f0 - 9, f0 - 3, Opening::Pointed, stone, dark); buttresses(f, -8, 8, 4, foot - 8, f0 - 2, 1.5, 2.0); }
        // Réfectoire.
        m.quad({mid, y0, f0}, {x1, y0, f0}, {x1, y0, hall}, {mid, y0, hall}, {0, -1, 0}, stone);
        m.quad({mid, y0, f0}, {mid, y1, f0}, {mid, y1, hall}, {mid, y0, hall}, {-1, 0, 0}, stone);
        gabled(m, mid, x1, y0, y1, hall, 11.5, true, roof, stone);
        // Cloître : jardin suspendu, galeries à colonnettes.
        const Rect court{x0 + 4.6, mid - 4.6, y0 + 3.8, y1 - 4.0};
        m.quad({x0, y0, f0}, {mid, y0, f0}, {mid, y1, f0}, {x0, y1, f0}, {0, 0, 1}, plain({96, 124, 72}));
        frame(m, court, {{0, f0 + 3.3}, {4.0, f0 + 6.2}}, roof, true);
        frame(m, court, {{4.0, f0 + 6.2}, {4.0, f0}}, stone);
        for (int side = 0; side < 4; ++side) { const bool x = side < 2; const int n = x ? 20 : 8; for (int k = 0; k <= n; ++k) { const double t = double(k) / n; const P c = x ? P{court.x0 + (court.x1 - court.x0) * t, side ? court.y1 : court.y0, 0} : P{side == 2 ? court.x0 : court.x1, court.y0 + (court.y1 - court.y0) * t, 0}; m.beam({c.x, c.y, f0}, {c.x, c.y, f0 + 3.4}, 0.3, 0.3, ledge); } }
        tower(x1 + 1.5, y1 - 2, 2.3, hall + 4, true);   // tourelle des Corbins
    }
    // Logis abbatiaux et salle de Belle-Chaise, au sud et à l'est ; Châtelet à deux tours.
    struct Lodge { double x0, x1, y0, y1, top, rise; bool alongX; } const lodges[] = {{-4, 14, -31, -15, 62, 8, true}, {14, 33, -35, -18, 66, 9.5, true}, {33, 50, -33, -14, 61, 9, true}, {46, 60, -14, 8, 65, 9, false}, {-28, -4, -27, -15, 55, 6, true}};
    for (const Lodge& l : lodges) {
        const double low = qMin(montGround(l.x0, l.y0), montGround(l.x1, l.y0)) - 6, cx = (l.x0 + l.x1) / 2, cy = (l.y0 + l.y1) / 2, w = (l.x1 - l.x0) / 2, d = (l.y1 - l.y0) / 2;
        const Front south{cx, l.y0, 0}, east{l.x1, cy, kPi / 2}, west{l.x0, cy, -kPi / 2};
        m.block(l.x0 + 0.6, l.x1 - 0.6, l.y0 + 0.6, l.y1, low, l.top, stone);
        for (const auto& e : {std::pair<Front, double>{south, w}, {east, d}, {west, d}}) {
            const int n = qMax(2, qRound(e.second / 2.4));
            windowed(m, e.first, -e.second, e.second, low, l.top - 15, n, 0.5, l.top - 21, l.top - 18.5, Opening::Round, stone, dark);
            windowed(m, e.first, -e.second, e.second, l.top - 15, l.top - 7.5, n, 0.7, l.top - 13, l.top - 10.5, Opening::Pointed, stone, dark);
            windowed(m, e.first, -e.second, e.second, l.top - 7.5, l.top, n, 0.6, l.top - 5.5, l.top - 2.6, Opening::Flat, stone, dark);
        }
        buttresses(south, -w + 1, w - 1, qMax(3, qRound(w / 2.4) + 1), low, l.top - 6, 1.4, 1.8);
        gabled(m, l.x0, l.x1, l.y0, l.y1, l.top, l.rise, l.alongX, roof, stone);
        for (double s : {-0.6, 0.6}) { const double x = l.alongX ? cx + s * w : cx, y = l.alongX ? cy : cy + s * d; m.block(x - 0.8, x + 0.8, y - 0.6, y + 0.6, l.top + l.rise * 0.6, l.top + l.rise + 2.4, stone); }
    }
    m.block(56, 66, 7, 20, 26, 58, stone); gabled(m, 56, 66, 7, 20, 58, 5, false, roof, stone);
    for (double y : {9.5, 17.5}) tower(67, y, 2.6, 60, false);

    // --- Abbatiale. Nef romane à bas-côtés, transept, tour et flèche, choeur flamboyant.
    const double eave = f0 + 17;
    for (double s : {-1.0, 1.0}) {
        const double turn = s < 0 ? 0 : kPi;
        windowed(m, {-20, s * 10.5, turn}, -13.5, 13.5, f0, f0 + 9, 4, 0.9, f0 + 3, f0 + 5.8, Opening::Round, stone, dark);
        m.quad({-33.5, s * 11, f0 + 8.8}, {-6.5, s * 11, f0 + 8.8}, {-6.5, s * 5.2, f0 + 12}, {-33.5, s * 5.2, f0 + 12}, {0, s, 2}, roof);
        windowed(m, {-20, s * 5.2, turn}, -13.5, 13.5, f0 + 9, eave, 4, 0.9, f0 + 12.6, f0 + 14.6, Opening::Round, stone, dark);
        buttresses({-20, s * 10.5, turn}, -13, 13, 5, f0, f0 + 8.4, 1.0, 0.9);
        // Bras du transept.
        const double reach = s < 0 ? 21 : 15;
        const Front end{0, s * reach, turn};
        windowed(m, end, -6.5, 6.5, f0 - 8, eave, 2, 1.3, f0 + 4, f0 + 11, s < 0 ? Opening::Round : Opening::Pointed, stone, dark);
        buttresses(end, -5.8, 5.8, 3, f0 - 8, eave - 2, 1.3, 1.2);
        for (double x : {-6.5, 6.5}) m.quad({x, s * 5, f0 - 8}, {x, s * reach, f0 - 8}, {x, s * reach, eave}, {x, s * 5, eave}, {x, 0, 0}, stone);
        gabled(m, -6.5, 6.5, qMin(s * 2, s * reach), qMax(s * 2, s * reach), eave, 7, false, roof, stone);
    }
    gabled(m, -33.5, -5, -5.2, 5.2, eave, 6.5, true, roof, stone);
    {   // façade classique de 1780
        const Front west{-33.5, 0, -kPi / 2};
        windowed(m, west, -10.5, 10.5, f0, f0 + 9, 3, 1.5, f0 + 0.01, f0 + 4.6, Opening::Round, stone, dark);
        windowed(m, west, -5.2, 5.2, f0 + 9, eave, 1, 1.5, f0 + 10.5, f0 + 13.2, Opening::Round, stone, dark);
        for (double u : {-10.2, -5.2, 5.2, 10.2}) { const P c = west(u, 0.35, 0); m.block(c.x - 0.4, c.x + 0.4, c.y - 0.6, c.y + 0.6, f0, f0 + 9, ledge); }
        m.block(-34.3, -33.2, -11, 11, f0 + 8.8, f0 + 9.6, ledge, 0, true);
    }
    // Tour-clocher : deux étages de baies, balustrade, puis la flèche de cuivre.
    const double belfry = f0 + 34.7, half = 6.2;
    for (int q = 0; q < 4; ++q) {
        const P side = Shaper::turned({0, -half, 0}, q);
        const Front f{side.x, side.y, q * kPi / 2};
        m.quad(f(-half, 0, eave - 4), f(half, 0, eave - 4), f(half, 0, eave + 3), f(-half, 0, eave + 3), f.out(), stone);
        windowed(m, f, -half, half, eave + 3, eave + 9.5, 4, 0.75, eave + 4.2, eave + 7.2, Opening::Round, stone, dark);
        windowed(m, f, -half, half, eave + 9.5, belfry, 3, 1.05, eave + 10.8, belfry - 2.6, Opening::Round, stone, dark);
        for (double h : {eave + 3, eave + 9.5}) m.beam(f(-half, 0.15, h), f(half, 0.15, h), 0.5, 0.5, ledge);
        const P c = Shaper::turned({half - 0.3, -half + 0.3, 0}, q);   // pinacles d'angle
        m.block(c.x - 1.1, c.x + 1.1, c.y - 1.1, c.y + 1.1, eave, belfry + 2.4, stone);
        m.lathe(c.x, c.y, {{1.25, belfry + 2.4}, {0.55, belfry + 5.8}, {0.04, belfry + 9.5}}, lead, 8);
        m.lattice(f(-half, 0.1, belfry + 0.6), f(half, 0.1, belfry + 0.6), f(half, 0.1, belfry + 1.9), f(-half, 0.1, belfry + 1.9), granite, Lattice::Diamond, 9, 1, 0.2);
        // Lucarne au pied de la flèche.
        m.block(side.x * 0.62 - 1.0, side.x * 0.62 + 1.0, side.y * 0.62 - 1.0, side.y * 0.62 + 1.0, belfry, belfry + 5.5, lead, 0.1);
        m.lathe(side.x * 0.62, side.y * 0.62, {{1.45, belfry + 5.5}, {0.03, belfry + 10}}, lead, 4, kPi / 4);
    }
    m.block(-half - 0.45, half + 0.45, -half - 0.45, half + 0.45, belfry - 0.5, belfry + 0.6, ledge, 0, true);
    m.lathe(0, 0, {{5.3, belfry + 0.6}, {4.3, belfry + 5.0}, {3.3, belfry + 9.5}, {2.25, belfry + 17}, {1.35, belfry + 25.5}, {0.65, belfry + 33.5}, {0.32, belfry + 38.2}}, lead, 8, kPi / 8);
    for (int k = 0; k < 8; ++k) {   // crochets sur les arêtes
        const double a = kPi / 8 + k * kPi / 4;
        for (int i = 0; i < 9; ++i) { const double h = belfry + 7 + 3.3 * i, r = 3.75 * qPow(1 - (h - belfry - 5) / 36.5, 1.05) + 0.15; m.lathe(r * qCos(a), r * qSin(a), {{0.22, h}, {0.26, h + 0.35}, {0.03, h + 0.9}}, lead, 4); }
    }
    {   // l'archange : ailes et épée levées
        const double h = kMontTop - 4.1;
        m.lathe(0, 0, {{0.5, h - 0.4}, {0.5, h}}, lead, 8);
        m.figure(0, 0, h, 2.9, gilt, 0.16);
        for (double s : {-1.0, 1.0}) m.quad({-0.15, s * 0.2, h + 1.5}, {-0.35, s * 1.25, h + 2.1}, {-0.35, s * 1.05, h + 3.3}, {-0.15, s * 0.25, h + 2.5}, {-1, 0, 0}, gilt);
        limb(m, {0.1, -0.4, h + 2.2}, {0.2, -0.65, h + 3.0}, 0.16, 0.12, gilt, 5);
        limb(m, {0.2, -0.65, h + 2.9}, {0.2, -0.45, kMontTop}, 0.07, 0.03, gilt, 4);
    }
    // Choeur : vaisseau haut, abside à pans, chapelles rayonnantes, arcs-boutants à pinacles.
    const double high = f0 + 26, cx = 25;
    QList<P> wall{{6.2, -5.6, 0}, {13, -5.6, 0}, {19, -5.6, 0}, {cx, -5.6, 0}}, outer{{6.5, -13.2, 0}, {13, -13.2, 0}, {19, -13.2, 0}, {cx, -13.2, 0}};
    for (int k = 1; k < 6; ++k) { const double a = -kPi / 2 + kPi * k / 6; wall.append({cx + 6.0 * qCos(a), 5.6 * qSin(a), 0}); outer.append({cx + 14.5 * qCos(a), 13.2 * qSin(a), 0}); }
    for (double x : {cx, 19.0, 13.0, 6.2}) { wall.append({x, 5.6, 0}); outer.append({x, 13.2, 0}); }
    const auto face = [](const P& a, const P& b) { return Front{(a.x + b.x) / 2, (a.y + b.y) / 2, std::atan2(b.y - a.y, b.x - a.x)}; };
    for (qsizetype k = 0; k + 1 < wall.size(); ++k) {
        const P a = wall[k], b = wall[k + 1], c = outer[k], d = outer[k + 1], up{0, 0, 1};
        const double l = norm(b - a) / 2, w = norm(d - c) / 2;
        windowed(m, face(c, d), -w, w, f0 - 14, f0 + 10, 1, qMin(1.7, w * 0.6), f0 + 2, f0 + 6, Opening::Pointed, stone, dark);
        m.quad(c + up * (f0 + 10), d + up * (f0 + 10), b + up * (f0 + 12), a + up * (f0 + 12), (c + d - a - b) * 0.1 + up * 2, lead);
        windowed(m, face(a, b), -l, l, f0 + 10, high, 1, qMin(1.9, l * 0.66), f0 + 13.5, high - 5, Opening::Pointed, stone, dark);
        m.beam(a + up * (high + 0.6), b + up * (high + 0.6), 0.35, 1.2, ledge, true);
        m.quad(a + up * high, b + up * high, P{qMin(b.x, cx), 0, high + 7.5}, P{qMin(a.x, cx), 0, high + 7.5}, (a + b) * 0.5 - P{qMin((a.x + b.x) / 2, cx), 0, 0} + up * 4, roof);
    }
    for (qsizetype k = 1; k + 1 < wall.size(); ++k) {
        const P a = wall[k], c = outer[k], up{0, 0, 1}, n = unitOf(c - a), p = c + n * 0.9;
        m.block(p.x - 0.75, p.x + 0.75, p.y - 0.75, p.y + 0.75, f0 - 20, f0 + 18.5, stone, 0.15);
        m.lathe(p.x, p.y, {{0.95, f0 + 18.5}, {0.45, f0 + 20.6}, {0.03, f0 + 24}}, ledge, 4, kPi / 4);
        for (const auto& h : {std::pair<double, double>{14, 18}, {17.5, 23.5}}) {   // deux volées courbes
            P before = p + up * (f0 + h.first);
            for (int i = 1; i <= 5; ++i) { const double t = i / 5.0; const P now = mix(p, a, t) + up * (f0 + h.first + (h.second - h.first) * qSin(t * kPi / 2)); m.beam(before, now, 0.6, 0.75, ledge); before = now; }
        }
        const P q = mix(a, c, 0.5);
        m.block(q.x - 0.45, q.x + 0.45, q.y - 0.45, q.y + 0.45, f0 + 10, f0 + 20.3, stone);
        m.lathe(q.x, q.y, {{0.6, f0 + 20.3}, {0.03, f0 + 23.5}}, ledge, 4, kPi / 4);
        m.lathe(a.x, a.y, {{0.5, high - 3}, {0.5, high + 2}, {0.03, high + 4.8}}, ledge, 4, kPi / 4);
    }
}

// ---- Potala ----

/** @brief Colline Rouge, au-dessus de la place du sud : une crête est-ouest, raide au sud, plus douce au nord. */
double marpoRi(double x, double y) {
    const double e = qAbs(x) / 212, crest = e < 1 ? 68 * qPow(1 - qPow(e, 2.6), 0.9) : 0, side = y < 0 ? -y / 104 : y / 112;
    if (e >= 1 || side >= 1) return -3;
    const double low = qMin(1.0, (1 - qMax(e, side)) * 6);
    return crest * qPow(1 - qPow(side, 1.5), 1.05) + low * (1.8 * qSin(x * 0.17 + qSin(y * 0.13)) * qSin(y * 0.15) + 1.2 * qSin(x * 0.39 - y * 0.27));
}
/** @brief Toit doré à la chinoise : avant-toit relevé, pente creuse, faîtage et épis. */
void goldenRoof(Shaper& m, double x, double y, double w, double d, double h, double tall, const Skin& gold, const Skin& wall) {
    const double eave = h + 0.34 * tall, top = h + 0.80 * tall, out_ = 1.9, ridge = qMax(0.5, w / 2 - d * 0.42);
    m.block(x - w / 2, x + w / 2, y - d / 2, y + d / 2, h - 0.5, eave + 0.8, wall);
    constexpr int n = 6;
    const auto ring = [&](double t, int k) {   // angle k d'un rectangle qui se resserre vers le faîtage
        const double a = (w / 2 + out_) + (ridge - w / 2 - out_) * t, b = (d / 2 + out_) * (1 - t) + 0.05, sx = k == 1 || k == 2 ? 1 : -1, sy = k > 1 ? 1 : -1;
        return P{x + sx * a, y + sy * b, eave + (top - eave) * (0.45 * t + 0.55 * t * t) + 1.0 * qPow(1 - t, 4)};
    };
    const auto middle = [&](double t, int k) { P c = (ring(t, k) + ring(t, (k + 1) % 4)) * 0.5; c.h -= 0.9 * qPow(1 - t, 4); return c; };   // le milieu d'un bord est plus bas que ses angles
    for (int k = 0; k < 4; ++k) {
        const P away = (ring(0, k) + ring(0, (k + 1) % 4)) * 0.5 - P{x, y, 0};
        for (int i = 0; i < n; ++i) {
            const double t = double(i) / n, u = double(i + 1) / n;
            const P face{away.x, away.y, 6};
            m.quad(ring(t, k), middle(t, k), middle(u, k), ring(u, k), face, gold);
            m.quad(middle(t, k), ring(t, (k + 1) % 4), ring(u, (k + 1) % 4), middle(u, k), face, gold);
        }
        m.quad(ring(0, k), middle(0, k), {x, y, eave + 0.3}, {x, y, eave + 0.3}, {0, 0, -1}, wall);
        m.quad(middle(0, k), ring(0, (k + 1) % 4), {x, y, eave + 0.3}, {x, y, eave + 0.3}, {0, 0, -1}, wall);
    }
    m.beam({x - ridge - 0.5, y, top + 0.2}, {x + ridge + 0.5, y, top + 0.2}, 0.5, 0.8, gold, true);
    for (double s : {-1.0, 0.0, 1.0}) m.lathe(x + s * ridge, y, {{0.42, top + 0.5}, {0.5, top + 0.9}, {0.2, top + 1.2}, {0.3, top + 1.5}, {0.03, s == 0 ? h + tall : h + 0.94 * tall}}, gold, 8);
}
void potala(QList<ModelVertex>& out) {
    // 117 m et treize niveaux, comptés ici depuis la place du sud ; 360 à 400 m d'est en ouest ; murs en fruit, épais de 3 à 5 m ; sept toits dorés ; palais Rouge au centre, palais Blanc à l'est et sa cour Deyangshar, ailes blanches à l'ouest.
    // Largeur et hauteur de chaque corps, tracé des escaliers et relief de la colline : estimés d'après des descriptions, à vérifier. Le village de Shöl et son enceinte, au pied, restent ceux de la carte.
    Shaper m{out};
    constexpr Paint lime{240, 236, 226}, crimson{128, 42, 34}, penbe{94, 34, 30}, ochre{216, 164, 78};
    const Skin white = plain(lime), red = plain(crimson), fringe = plain(penbe), yellow = plain(ochre), gold = plain({224, 176, 66}), black = plain({38, 32, 30}), pane = plain({96, 66, 46}), flat = plain({176, 160, 136}), cloth = plain({234, 226, 210});

    {   // colline
        constexpr int nx = 84, ny = 44;
        const qsizetype from = out.size();
        const auto at = [&](int i, int j) { const double x = -214 + 428.0 * i / nx, y = -106 + 220.0 * j / ny; return P{x, y, marpoRi(x, y)}; };
        for (int i = 0; i < nx; ++i) for (int j = 0; j < ny; ++j) {
            const P a = at(i, j), b = at(i + 1, j), c = at(i + 1, j + 1), d = at(i, j + 1);
            if (qMax(qMax(a.h, b.h), qMax(c.h, d.h)) <= -3) continue;
            const double pick = double((quint32(i * 7919 + j * 104729 + i * j * 31) * 2654435761u) >> 24) / 255.0, patch = 0.5 + 0.3 * qSin(a.x * 0.07 + 1.6 * qSin(a.y * 0.06)) + 0.25 * qSin(a.y * 0.12) + 0.25 * (pick - 0.5);
            m.quad(a, b, c, d, {0, 0, 1}, plain(patch > (a.y > 30 ? 0.42 : 0.80) ? dim({110, 116, 74}, 0.9 + 0.16 * pick) : dim({158, 132, 102}, 0.86 + 0.20 * pick)));
        }
        soften(m, from, 0.86);
    }
    for (int k = 0; k < 90; ++k) {   // arbres du versant nord et du pied de la colline
        const double x = -185 + 370 * std::fmod(k * 0.6180339, 1.0), y = k % 3 ? 62 + 42 * std::fmod(k * 0.7548777, 1.0) : -98 + 7 * std::fmod(k * 0.7548777, 1.0), q = 1.8 + 1.5 * std::fmod(k * 0.5698403, 1.0);
        if (k % 3 == 0 && qAbs(x) < 60) continue;
        ball(m, {x, y, qMax(0.0, marpoRi(x, y)) + q}, q, q, q * 1.25, plain(dim({84, 104, 56}, 0.84 + 0.34 * std::fmod(k * 0.381966, 1.0))), 7, 4);
    }

    // Corps de bâtiment : murs en fruit, fenêtres noires évasées vers le bas dans la partie haute, frise de branchages pourpre.
    struct Wing { double x0, x1, y0, y1, low, top, lean; int floors; bool crimson; };   // emprise en haut ; lean : élargissement au pied
    const auto wing = [&](const Wing& b) {
        const Skin& wall = b.crimson ? red : white;
        const P lo[4] = {{b.x0 - b.lean, b.y0 - b.lean * 1.5, b.low}, {b.x1 + b.lean, b.y0 - b.lean * 1.5, b.low}, {b.x1 + b.lean, b.y1 + b.lean, b.low}, {b.x0 - b.lean, b.y1 + b.lean, b.low}};
        const P hi[4] = {{b.x0, b.y0, b.top}, {b.x1, b.y0, b.top}, {b.x1, b.y1, b.top}, {b.x0, b.y1, b.top}};
        constexpr double storey = 4.3;
        for (int k = 0; k < 4; ++k) {
            const int j = (k + 1) % 4;
            const Front f{(hi[k].x + hi[j].x) / 2, (hi[k].y + hi[j].y) / 2, k * kPi / 2};
            const double l = norm(hi[j] - hi[k]), slope = (k == 0 ? 1.5 : 1.0) * b.lean / (b.top - b.low);
            m.quad(lo[k], lo[j], hi[j], hi[k], f.out(), wall);
            const auto on = [&](double u, double v, double h) { return f(u, v + slope * (b.top - h), h); };   // point sur le mur incliné
            m.quad(on(-l / 2, 0.14, b.top - 2.3), on(l / 2, 0.14, b.top - 2.3), on(l / 2, 0.14, b.top - 0.2), on(-l / 2, 0.14, b.top - 0.2), f.out(), fringe);   // frise, entre deux filets blancs
            for (double h : {b.top - 2.5, b.top - 0.1}) m.beam(on(-l / 2, 0.2, h), on(l / 2, 0.2, h), 0.5, 0.36, cloth);
            const int n = qMax(1, qRound(l / 4.4));
            for (int r = 0; r < b.floors; ++r)
                for (int i = 0; i < n; ++i) {
                    const double u = -l / 2 + l * (i + 0.5) / n, h = b.top - 5.9 - storey * r, w = r == 0 ? 0.85 : r < 3 ? 0.68 : 0.5, t = r < 3 ? 2.2 : 1.6;
                    if (h < b.low + 2) break;
                    m.quad(on(u - w - 0.5, 0.05, h - 0.25), on(u + w + 0.5, 0.05, h - 0.25), on(u + w + 0.18, 0.05, h + t + 0.15), on(u - w - 0.18, 0.05, h + t + 0.15), f.out(), black);
                    m.quad(on(u - w, 0.09, h), on(u + w, 0.09, h), on(u + w, 0.09, h + t), on(u - w, 0.09, h + t), f.out(), pane);
                    m.quad(on(u - w - 0.35, 0.65, h + t), on(u + w + 0.35, 0.65, h + t), on(u + w + 0.35, 0.05, h + t + 0.5), on(u - w - 0.35, 0.05, h + t + 0.5), f.out() + P{0, 0, 1}, cloth);   // auvent
                }
        }
        m.quad({b.x0, b.y0, b.top - 0.9}, {b.x1, b.y0, b.top - 0.9}, {b.x1, b.y1, b.top - 0.9}, {b.x0, b.y1, b.top - 0.9}, {0, 0, 1}, flat);
        for (const P& c : hi) {   // étendard aux angles
            const double x = c.x + (c.x > (b.x0 + b.x1) / 2 ? -1 : 1), y = c.y + (c.y > (b.y0 + b.y1) / 2 ? -1 : 1);
            m.lathe(x, y, {{0.55, b.top - 0.9}, {0.55, b.top + 1.6}, {0.62, b.top + 1.7}, {0.3, b.top + 2.1}, {0.03, b.top + 2.9}}, b.crimson ? gold : fringe, 8);
        }
    };
    // Ailes de l'ouest : collège Namgyal et logements des moines.
    wing({-158, -112, -18, 22, 26, 72, 4.5, 4, false});
    wing({-114, -76, -24, 26, 26, 82, 5.0, 4, false});
    wing({-78, -38, -27, 30, 26, 90, 5.5, 5, false});
    // Socle blanc du palais Rouge, d'où l'on déroulait les grands thangkas, puis le palais.
    wing({-44, 36, -42, 20, 14, 62, 6.5, 1, false});
    wing({-36, 30, -30, 42, 52, 106, 3.4, 8, true});
    // Corps jaune qui joint les deux palais, palais Blanc et ses appartements du Soleil.
    wing({28, 42, -26, 24, 36, 92, 3.0, 6, false});
    m.block(29.5, 40.5, -25, -12, 91, 96.5, yellow, 0.2);
    wing({40, 98, -24, 34, 28, 98, 5.5, 7, false});
    wing({47, 92, -14, 30, 97, 102.5, 0.2, 1, false});
    m.block(50, 66, -17.5, -13.8, 97.1, 100.8, yellow, 0.15);
    m.block(73, 89, -17.5, -13.8, 97.1, 100.8, yellow, 0.15);
    // Galerie vitrée au milieu de la façade du palais Rouge.
    for (int k = 0; k < 5; ++k) {
        const double h = 69 + 6.0 * k, v = 30 + 3.4 * 1.5 * (106 - h) / 54;
        m.block(-10, 4, -v - 0.9, -v + 1.5, h, h + 4.2, fringe, 0.1, true);
        for (int i = 0; i < 6; ++i) m.quad({-9 + 2.1 * i, -v - 0.95, h + 0.9}, {-7.5 + 2.1 * i, -v - 0.95, h + 0.9}, {-7.5 + 2.1 * i, -v - 0.88, h + 3.3}, {-9 + 2.1 * i, -v - 0.88, h + 3.3}, {0, -1, 0}, i % 2 ? pane : black);
        m.block(-10.7, 4.7, -v - 1.5, -v + 1, h + 4.2, h + 4.7, cloth, 0, true);
    }
    // Cour Deyangshar et bâtiments de l'est.
    wing({96, 138, -22, 26, 24, 66, 5.0, 2, false});
    for (double y : {-20.5, 22.0}) { m.block(98, 138, y, y + 3.5, 65, 70.5, white, 0.1); m.block(97.6, 138.4, y - 0.4, y + 3.9, 69.3, 70.7, fringe, 0, true); }
    wing({134, 160, -20, 24, 20, 77, 4.0, 4, false});
    // Bastions ronds aux deux bouts.
    const auto bastion = [&](double x, double y, double r, double low, double top) {
        m.lathe(x, y, {{r * 1.22, low}, {r, top - 2.4}}, white, 28);
        m.lathe(x, y, {{r + 0.1, top - 2.4}, {r + 0.05, top - 0.3}}, fringe, 28);
        m.lathe(x, y, {{r + 0.3, top - 0.3}, {r + 0.3, top}, {r - 0.5, top}, {r - 0.5, top - 0.9}}, cloth, 28);
        disc(m, x, y, r, 0, top - 0.9, flat, 28);
        for (int k = 0; k < 9; ++k) { const double a = 2 * kPi * k / 9 + 0.3; const Front f{x + (r + 0.45) * qCos(a), y + (r + 0.45) * qSin(a), a + kPi / 2}; m.quad(f(-0.8, 0.1, top - 7.2), f(0.8, 0.1, top - 7.2), f(0.55, 0, top - 4.9), f(-0.55, 0, top - 4.9), f.out(), black); }
    };
    bastion(168, -12, 10, 10, 60);
    bastion(-166, -10, 11, 12, 62);
    bastion(-120, -38, 8, 8, 50);

    // Escaliers en zigzag sur le versant sud : murs blancs à merlons, liseré pourpre.
    const auto flight = [&](const P& a, const P& b, double wide) {
        const P u = unitOf(P{b.x - a.x, b.y - a.y, 0}), n{-u.y, u.x, 0};
        const double l = norm(P{b.x - a.x, b.y - a.y, 0});
        const int steps = qMax(4, qRound(qAbs(b.h - a.h) / 0.45));
        for (int k = 0; k < steps; ++k) {
            const P p = mix(a, b, double(k) / steps), q = mix(a, b, double(k + 1) / steps), e = n * (wide / 2), hi{0, 0, q.h - p.h};
            m.quad(p - e, p + e, p + e + hi, p - e + hi, u * -1.0, flat);
            m.quad(p - e + hi, p + e + hi, q + e, q - e, {0, 0, 1}, flat);
        }
        for (double s : {-1.0, 1.0}) {
            const P e = n * (s * wide / 2), t = n * (s * 0.9), up{0, 0, 1};
            const auto foot = [&](const P& p) { return P{p.x + t.x * 1.6, p.y + t.y * 1.6, qMax(-6.0, qMin(p.h, marpoRi(p.x, p.y)) - 9)}; };
            m.quad(foot(a + e), foot(b + e), b + e + t + up * 1.3, a + e + t + up * 1.3, n * s, white);
            m.quad(a + e, b + e, b + e + up * 1.3, a + e + up * 1.3, n * -s, white);
            m.quad(a + e + up * 1.3, b + e + up * 1.3, b + e + t + up * 1.3, a + e + t + up * 1.3, up, white);
            m.beam(a + e + t * 1.03 + up * 0.7, b + e + t * 1.03 + up * 0.7, 0.14, 0.6, fringe);
            const int count = qMax(2, qRound(l / 3.4));
            for (int k = 0; k < count; ++k) { const P p = mix(a, b, (k + 0.25) / count) + e + t * 0.5 + up * 1.6, q = mix(a, b, (k + 0.75) / count) + e + t * 0.5 + up * 1.6; m.beam(p, q, 0.8, 0.8, white, true); }
        }
    };
    const auto landing = [&](const P& c, double r) { m.block(c.x - r, c.x + r, c.y - r, c.y + r, qMax(-6.0, qMin(c.h, marpoRi(c.x, c.y)) - 10), c.h + 0.05, white, -0.6); };
    const P start{0, -108, 0.2}, fork{0, -94, 11}, east1{74, -76, 29}, east2{26, -62, 42}, east3{112, -41, 57}, west1{-66, -77, 29}, west2{-24, -62, 42}, west3{-104, -44, 54};
    flight(start, fork, 9);
    flight(fork, east1, 7); flight(east1, east2, 6); flight(east2, east3, 6);
    flight(fork, west1, 7); flight(west1, west2, 6); flight(west2, west3, 6);
    for (const P& c : {fork, east1, west1, east2, west2, east3, west3}) landing(c, 4.6);
    flight({east3.x, east3.y, east3.h}, {112, -27, 65}, 6);

    // Terrasse du palais Rouge : sept toits dorés, cylindres de victoire.
    const double deck = 105.1;
    struct Roof { double x, y, w, d, tall; } const roofs[] = {{-3, 31, 17, 11, 11.9}, {-25, 30, 13, 9, 10.4}, {18, 30, 13, 9, 10.0}, {-27, 10, 11, 8, 8.6}, {20, 9, 11, 8, 8.6}, {-26, -12, 10, 7, 7.6}, {19, -13, 10, 7, 7.6}};
    for (const Roof& r : roofs) goldenRoof(m, r.x, r.y, r.w, r.d, deck, r.tall, gold, red);
    for (double x : {-24.0, -14.0, 8.0, 18.0}) m.lathe(x, -28.6, {{0.8, deck}, {0.8, deck + 2.6}, {0.95, deck + 2.7}, {0.95, deck + 3.0}, {0.3, deck + 3.4}, {0.03, deck + 4.4}}, gold, 10);
    for (double s : {-1.0, 1.0}) m.figure(-3 + s * 2.2, -29, deck, 1.9, gold, 0.3);   // gazelles
    m.lathe(-3, -29, {{0.3, deck}, {1.0, deck + 1.2}, {1.0, deck + 1.9}, {0.05, deck + 2.9}}, gold, 12);
}

} // namespace

/**
 * @details Positions : Wikipédia, Structurae et Waymarking, relevées le 1er janvier 2027, sauf Ahu Tongariki, de mémoire. Caps : celui de Kukulkan vient d'une mesure publiée (111,72° pour l'axe perpendiculaire), celui du pont du Forth
 * des deux extrémités données par Structurae, celui du torii de la ligne vers le sanctuaire, celui de Tongariki du coucher du Soleil au solstice d'hiver austral. Les autres sont estimés : à recaler dans data/monuments.json.
 */
bool setWallTrace(const QList<double>& east, const QList<double>& north) {
    if (east.size() < 2 || east.size() != north.size() || east.size() > 400) return false;
    WallTrace w;
    for (qsizetype i = 0; i < east.size(); ++i) {
        if (!(qHypot(east[i], north[i]) < 4000)) return false;
        if (w.nodes.isEmpty() || qHypot(east[i] - w.nodes.last().x, north[i] - w.nodes.last().y) > 1) w.nodes.append({east[i], north[i]});
    }
    if (w.nodes.size() < 2) return false;
    layWall(w);
    if (w.line.size() < 8 || w.line.size() > 1600) return false;
    wallTrace() = w;
    return true;
}

QList<ModelSite> heritageSites() {
    return {
        {"Taj Mahal", 27.175000, 78.042110, 0, 96, 96, 73, 0, {{-44, -44}, {44, -44}, {44, 44}, {-44, 44}}, tajMahal},
        {"Opéra de Sydney", -33.856810, 151.215140, 12, 122, 184, 65, 0, {{-35, -50}, {35, -50}, {30, 40}, {-30, 40}}, sydneyOpera},
        {"Statue de la Liberté", 40.689170, -74.044440, 145, 92, 92, 92.99, 0, {{-25, -25}, {25, -25}, {25, 25}, {-25, 25}}, liberty},
        {"Christ rédempteur", -22.951944, -43.210556, 80, 29, 16, 38, 0, {{-5, -5}, {5, -5}, {5, 5}, {-5, 5}}, corcovado},
        {"Pyramide de Kukulcán", 20.682950, -88.568650, 21.7, 64, 64, 30, 0, {{-27, -27}, {27, -27}, {27, 27}, {-27, 27}}, kukulkan},
        {"Ahu Tongariki", -27.125800, -109.276900, 295, 200, 20, 12.3, 0, {{-40, 0}, {-12, 0}, {12, 0}, {40, 0}}, tongariki},
        {"Stonehenge", 51.178890, -1.826110, 50, 38, 38, 6.6, 0, {{-11, -11}, {11, -11}, {11, 11}, {-11, 11}}, stonehenge},
        {"Pont du Forth", 56.000420, -3.388730, -15, 42, 2660, 111.7, 48, {{0, -450}, {0, -150}, {0, 150}, {0, 450}}, forthBridge},
        {"Tour de Pise", 43.723060, 10.396390, 180, 17, 17, 56.7, 0, {{-6, -6}, {6, -6}, {6, 6}, {-6, 6}}, pisa},
        {"Parthénon", 37.971500, 23.726600, 77, 34, 73, 19.7, 0, {{-15, -34}, {15, -34}, {15, 34}, {-15, 34}}, parthenon},
        {"Vieux pont de Mostar", 43.337280, 17.815030, 75, 20, 54, 28.5, 20, {{0, -9}, {0, -3}, {0, 3}, {0, 9}}, mostar},
        {"Temple du Ciel", 39.882200, 116.406600, 0, 92, 92, 38.2, 0, {{-32, -32}, {32, -32}, {32, 32}, {-32, 32}}, templeOfHeaven},
        {"Torii d'Itsukushima", 34.297220, 132.318200, 138, 25, 12, 16.7, 0, {{-5.5, -4.6}, {5.5, -4.6}, {5.5, 4.6}, {-5.5, 4.6}}, torii},
        {"Angkor Vat", 13.412500, 103.866670, 90, 196, 262, 65, 0, {{-85, -115}, {85, -115}, {85, 80}, {-85, 80}}, angkor},
        {"Borobudur", -7.607950, 110.203810, 0, 130, 130, 35, 0, {{-55, -55}, {55, -55}, {55, 55}, {-55, 55}}, borobudur},
        {"Mont-Saint-Michel", 48.636030, -1.511390, 0, 330, 330, 151.6, 0, {{-155, -70}, {-95, 105}, {120, 115}, {40, -165}}, montSaintMichel},
        {"Potala", 29.657780, 91.116940, 0, 430, 224, 117, 0, {{-150, -110}, {-50, -110}, {50, -110}, {150, -110}}, potala},
        {"Grande pyramide de Gizeh", 29.979200, 31.134200, 0, 231, 231, 138.8, 0, {{-115.5, -115.5}, {115.5, -115.5}, {115.5, 115.5}, {-115.5, 115.5}}, greatPyramid},
        {"Trésor de Pétra", 30.322000, 35.451700, 0, 34, 24, 39.5, 0, {{-17, -12}, {17, -12}, {17, 12}, {-17, 12}}, petraTreasury},
        {"Grande Muraille de Mutianyu", 40.439850, 116.563100, 0, 1260, 1800, 14.7, 0, {{-60, -130}, {-85, 15}, {70, -215}, {-205, 120}}, mutianyuWall, wallPosts}};
}

} // namespace gf
