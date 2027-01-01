/**
 * @file
 * @brief Outils de construction des modèles en mètres : points, matières, poutres, blocs, voûtes, surfaces de révolution.
 *
 * Réservé à OpenModels.cpp et HeritageModels.cpp. Les noms sont courts : ils restent dans gf::model.
 */
#pragma once
#include "OpenModels.h"
#include "VectorTile.h"
#include "core/Geo.h"
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace gf::model {

struct P { double x, y, h; };
inline P operator+(const P& a, const P& b) { return {a.x + b.x, a.y + b.y, a.h + b.h}; }
inline P operator-(const P& a, const P& b) { return {a.x - b.x, a.y - b.y, a.h - b.h}; }
inline P operator*(const P& a, double k) { return {a.x * k, a.y * k, a.h * k}; }
inline double dot(const P& a, const P& b) { return a.x * b.x + a.y * b.y + a.h * b.h; }
inline P cross(const P& a, const P& b) { return {a.y * b.h - a.h * b.y, a.h * b.x - a.x * b.h, a.x * b.y - a.y * b.x}; }
inline double norm(const P& a) { return qSqrt(dot(a, a)); }
inline P unitOf(const P& a) { const double l = norm(a); return l > 0 ? a * (1 / l) : P{0, 0, 1}; }
inline P mix(const P& a, const P& b, double t) { return a + (b - a) * t; }

struct Paint { quint8 r, g, b; };
constexpr Paint kEiffel{138, 110, 82}, kEiffelDark{112, 88, 66}, kStone{214, 202, 178}, kConcrete{198, 195, 188}, kAsphalt{74, 75, 78}, kGilt{212, 168, 72}, kSlate{84, 90, 100};

/** @brief Matière d'une surface : ce que ses sommets ont en commun. */
struct Skin {
    quint8 look[4], tint[3];
    double bay = 1, storey = 1;   ///< Taille d'un motif (m)
};
/** @brief Métal ou béton peint : teinte seule. */
inline Skin plain(const Paint& c) { return {{quint8(int(FacadeStyle::Iron) + 1), 1, 1, PlainFacade}, {c.r, c.g, c.b}, 5, 8}; }
/** @brief Mur sans ouverture d'une famille de façades : l'appareil de pierre vient de sa texture. */
inline Skin masonry(const Paint& c, FacadeStyle style = FacadeStyle::Classical) {
    const FacadeModel& m = facadeModel(style);
    return {{quint8(int(style) + 1), 250, 250, BlankFacade}, {c.r, c.g, c.b}, double(m.bay), double(m.storey)};
}

/** @brief Passage percé dans un mur : milieu, demi-largeur, seuil et naissance de l'arc (m). */
struct Opening {
    enum Shape { Round, Pointed, Flat } shape;
    double at, half, sill, spring;
    double crown() const { return shape == Round ? spring + half : shape == Pointed ? spring + half * 1.55 : spring; }
    /** @brief Bord du passage, du pied gauche au pied droit. */
    QList<RingPoint> edge() const {
        QList<RingPoint> o{{at - half, sill}};
        const int n = shape == Round ? 18 : 8;
        if (shape == Flat) { o.append({at - half, spring}); o.append({at + half, spring}); }
        else if (shape == Round) for (int k = 0; k <= n; ++k) { const double a = kPi - k * kPi / n; o.append({at + half * qCos(a), spring + half * qSin(a)}); }
        else {   // deux arcs de cercle qui se croisent au sommet
            const double rise = half * 1.55, r = (half * half + rise * rise) / (2 * half), end = std::asin(rise / r);
            for (int k = 0; k <= n; ++k) { const double a = end * k / n; o.append({at - half + r * (1 - qCos(a)), spring + r * qSin(a)}); }
            for (int k = n - 1; k >= 0; --k) { const double a = end * k / n; o.append({at + half - r * (1 - qCos(a)), spring + r * qSin(a)}); }
        }
        o.append({at + half, sill});
        return o;
    }
};

/** @brief Assemble les triangles d'un modèle. */
struct Shaper {
    QList<ModelVertex>& out;

    /** @brief Triangle ; @p face donne le côté visible, car l'ordre des points ne compte pas. */
    void triangle(const P& a, const P& b, const P& c, const P& face, const Skin& s, const RingPoint cells[3]) {
        P n = cross(b - a, c - a);
        if (norm(n) < 1e-9) return;
        n = unitOf(n);
        if (dot(n, face) < 0) n = n * -1.0;
        const P points[3] = {a, b, c};
        for (int k = 0; k < 3; ++k) {
            ModelVertex v{points[k].x, points[k].y, points[k].h, n.x, n.y, n.h, {float(cells[k].x), float(cells[k].y)}, {}, {}};
            std::copy(s.look, s.look + 4, v.look);
            std::copy(s.tint, s.tint + 3, v.tint);
            out.append(v);
        }
    }
    /** @brief Quadrilatère a, b (bas), c, d (haut, c au-dessus de b), habillé en mètres. */
    void quad(const P& a, const P& b, const P& c, const P& d, const P& face, const Skin& s) {
        const P u = unitOf(b - a), up = unitOf((d - a) - u * dot(d - a, u));
        const bool upright = qAbs(up.h) > 0.5;
        const auto cell = [&](const P& p) {   // sur un mur, les assises suivent la hauteur : elles se raccordent d'un mur à l'autre
            const double along = qAbs(u.h) > 0.9 ? p.x + p.y : qAbs(u.x) > qAbs(u.y) ? p.x : p.y;
            return RingPoint{(along + 512 * s.bay) / s.bay - 448, (upright ? p.h : dot(p - a, up)) / s.storey};
        };
        const RingPoint q[4] = {cell(a), cell(b), cell(c), cell(d)};
        const RingPoint first[3] = {q[0], q[1], q[2]}, second[3] = {q[0], q[2], q[3]};
        triangle(a, b, c, face, s, first);
        triangle(a, c, d, face, s, second);
    }
    /** @brief Panneau ajouré : @p across motifs sur la largeur, @p rows sur la hauteur ; @p bar est l'épaisseur des barres, en part de motif. */
    void lattice(const P& a, const P& b, const P& c, const P& d, const Paint& color, Lattice kind, int across, int rows, double bar) {
        const Skin s{{quint8(int(FacadeStyle::Iron) + 1), quint8(kind), quint8(qBound(1, qRound(bar * 510), 255)), LatticeFacade}, {color.r, color.g, color.b}};
        const P face = cross(b - a, d - a);
        for (int k = 0; k < rows; ++k) {
            const double t0 = double(k) / rows, t1 = double(k + 1) / rows;
            // Un trapèze coupé en deux triangles briserait les diagonales : quatre triangles autour de son milieu les gardent presque droites.
            const P p[4] = {mix(a, d, t0), mix(b, c, t0), mix(b, c, t1), mix(a, d, t1)}, m = (p[0] + p[1] + p[2] + p[3]) * 0.25;
            const RingPoint q[4] = {{0, double(k)}, {double(across), double(k)}, {double(across), k + 1.0}, {0, k + 1.0}}, o{across / 2.0, k + 0.5};
            for (int i = 0; i < 4; ++i) { const RingPoint cells[3] = {q[i], q[(i + 1) % 4], o}; triangle(p[i], p[(i + 1) % 4], m, face, s, cells); }
        }
    }
    /** @brief Poutre de section rectangulaire entre deux points ; @p wide est horizontal. */
    void beam(const P& a, const P& b, double wide, double tall, const Skin& s, bool ends = false) {
        const P axis = unitOf(b - a);
        const P side = unitOf(qAbs(axis.h) > 0.98 ? P{1, 0, 0} : cross(axis, P{0, 0, 1})), up = cross(side, axis);
        const P u = side * (wide / 2), v = up * (tall / 2);
        const P c[4] = {P{0, 0, 0} - u - v, u - v, u + v, v - u};
        for (int k = 0; k < 4; ++k) { const P e = c[k], f = c[(k + 1) % 4]; quad(a + e, a + f, b + f, b + e, e + f, s); }
        if (!ends) return;
        quad(a + c[0], a + c[1], a + c[2], a + c[3], axis * -1.0, s);
        quad(b + c[0], b + c[1], b + c[2], b + c[3], axis, s);
    }
    /** @brief Suite de poutres. */
    void rope(const QList<P>& line, double thick, const Skin& s) { for (qsizetype k = 0; k + 1 < line.size(); ++k) beam(line[k], line[k + 1], thick, thick, s); }
    /** @brief Bloc droit ou en tronc de pyramide : @p inset est le retrait du haut (m). */
    void block(double x0, double x1, double y0, double y1, double h0, double h1, const Skin& s, double inset = 0, bool under = false) {
        const P a[4] = {{x0, y0, h0}, {x1, y0, h0}, {x1, y1, h0}, {x0, y1, h0}};
        const P b[4] = {{x0 + inset, y0 + inset, h1}, {x1 - inset, y0 + inset, h1}, {x1 - inset, y1 - inset, h1}, {x0 + inset, y1 - inset, h1}};
        const P m = (a[0] + a[2]) * 0.5;
        for (int k = 0; k < 4; ++k) { const int j = (k + 1) % 4; quad(a[k], a[j], b[j], b[k], (a[k] + a[j]) * 0.5 - m, s); }
        quad(b[0], b[1], b[2], b[3], {0, 0, 1}, s);
        if (under) quad(a[0], a[1], a[2], a[3], {0, 0, -1}, s);
    }
    /** @brief Dalle carrée percée en son milieu. */
    void ring(double half, double hole, double h0, double h1, const Skin& s) {
        for (int k = 0; k < 4; ++k) {
            const P a = turned({-half, -half, 0}, k), b = turned({half, -half, 0}, k), c = turned({hole, -hole, 0}, k), d = turned({-hole, -hole, 0}, k), z0{0, 0, h0}, z1{0, 0, h1};
            quad(a + z1, b + z1, c + z1, d + z1, {0, 0, 1}, s);
            quad(a + z0, b + z0, c + z0, d + z0, {0, 0, -1}, s);
            quad(a + z0, b + z0, b + z1, a + z1, (a + b) * 0.5, s);
            if (hole > 0) quad(d + z0, c + z0, c + z1, d + z1, (a + b) * -0.5, s);
        }
    }
    /** @brief Surface de révolution : rayons et hauteurs, de bas en haut. */
    void lathe(double x, double y, const QList<RingPoint>& profile, const Skin& s, int sides = 12, double turn = 0) {
        for (qsizetype k = 0; k + 1 < profile.size(); ++k)
            for (int i = 0; i < sides; ++i) {
                const double a = turn + i * 2 * kPi / sides, b = turn + (i + 1) * 2 * kPi / sides, m = (a + b) / 2;
                const auto at = [&](double t, const RingPoint& p) { return P{x + qCos(t) * p.x, y + qSin(t) * p.x, p.y}; };
                const double slope = profile[k].x - profile[k + 1].x, rise = profile[k + 1].y - profile[k].y;
                const qsizetype first = out.size();
                quad(at(a, profile[k]), at(b, profile[k]), at(b, profile[k + 1]), at(a, profile[k + 1]), {qCos(m) * qMax(rise, 1e-3), qSin(m) * qMax(rise, 1e-3), slope}, s);
                for (qsizetype q = first; sides >= 10 && q < out.size(); ++q) {   // lumière adoucie autour de l'axe : une colonne est ronde
                    ModelVertex& v = out[q];
                    const double r = qHypot(v.x - x, v.y - y), l = qHypot(slope, rise);
                    if (r > 1e-6 && l > 1e-6) { v.nx = (v.x - x) / r * rise / l; v.ny = (v.y - y) / r * rise / l; v.nh = slope / l; }
                }
            }
    }
    /** @brief Quart de tour, @p k fois. */
    static P turned(P p, int k) { for (; k > 0; --k) p = {-p.y, p.x, p.h}; return p; }

    /**
     * @brief Face plane percée de passages. @p place envoie (u, h) dans le repère du modèle.
     *
     * @details Un passage posé sur le bas de la face échancre son contour ; un passage plus haut y fait un trou.
     */
    template <class Place>
    void pierced(double u0, double u1, double h0, double h1, const QList<Opening>& openings, const P& face, const Skin& s, const Place& place) {
        QList<QList<RingPoint>> rings(1);
        QList<RingPoint>& border = rings.first();
        border.append({u0, h0});
        for (const Opening& o : openings) if (o.sill <= h0 + 1e-6) { Opening cut = o; cut.sill = h0; border.append(cut.edge()); }
        for (const RingPoint& p : {RingPoint{u1, h0}, RingPoint{u1, h1}, RingPoint{u0, h1}}) border.append(p);
        for (const Opening& o : openings) if (o.sill > h0 + 1e-6) rings.append(o.edge());
        const QList<RingPoint> t = triangulate(rings);
        for (qsizetype k = 0; k + 2 < t.size(); k += 3) {
            RingPoint cells[3];
            for (int i = 0; i < 3; ++i) cells[i] = {(t[k + i].x + 512 * s.bay) / s.bay - 448, t[k + i].y / s.storey};
            triangle(place(t[k].x, t[k].y), place(t[k + 1].x, t[k + 1].y), place(t[k + 2].x, t[k + 2].y), face, s, cells);
        }
    }
    /** @brief Parois et voûte d'un passage. @p place envoie (u, v, h) dans le repère du modèle, v le long du passage ; @p walls faux ne garde que la voûte. */
    template <class Place>
    void tunnel(const Opening& o, double v0, double v1, const Skin& s, const Place& place, bool walls = true, bool floor = false) {
        const QList<RingPoint> e = o.edge();
        const P middle = place(o.at, (v0 + v1) / 2, (o.sill + o.spring) / 2);
        for (qsizetype k = 0; k + 1 < e.size(); ++k) {
            if (!walls && (k == 0 || k + 2 == e.size())) continue;
            const P a = place(e[k].x, v0, e[k].y), b = place(e[k].x, v1, e[k].y), c = place(e[k + 1].x, v1, e[k + 1].y), d = place(e[k + 1].x, v0, e[k + 1].y);
            quad(a, b, c, d, middle - (a + c) * 0.5, s);
        }
        if (floor) quad(place(o.at - o.half, v0, o.sill), place(o.at + o.half, v0, o.sill), place(o.at + o.half, v1, o.sill), place(o.at - o.half, v1, o.sill), {0, 0, 1}, s);
    }
    /** @brief Mur épais percé de passages. @p place envoie (u, v, h) dans le repère du modèle. */
    template <class Place>
    void wall(double u0, double u1, double v0, double v1, double h0, double h1, const QList<Opening>& openings, const Skin& s, const Skin& inside, const Place& place) {
        const P o = place(0, 0, 0), eu = place(1, 0, 0) - o, ev = place(0, 1, 0) - o;
        pierced(u0, u1, h0, h1, openings, ev * -1.0, s, [&](double u, double h) { return place(u, v0, h); });
        pierced(u0, u1, h0, h1, openings, ev, s, [&](double u, double h) { return place(u, v1, h); });
        quad(place(u0, v0, h0), place(u0, v1, h0), place(u0, v1, h1), place(u0, v0, h1), eu * -1.0, s);
        quad(place(u1, v0, h0), place(u1, v1, h0), place(u1, v1, h1), place(u1, v0, h1), eu, s);
        quad(place(u0, v0, h1), place(u1, v0, h1), place(u1, v1, h1), place(u0, v1, h1), {0, 0, 1}, s);
        for (const Opening& p : openings) tunnel(p, v0, v1, inside, place, true, p.sill > h0 + 1e-6);
    }
    /** @brief Archivolte : bandeau en saillie qui suit l'arc d'un passage, du côté @p v et vers @p out_. */
    template <class Place>
    void archivolt(const Opening& o, double band, double v, double proud, const Skin& s, const Place& place) {
        Opening wide = o;
        wide.half += band;
        const QList<RingPoint> a = o.edge(), b = wide.edge();
        const P ev = unitOf(place(0, proud, 0) - place(0, 0, 0));
        for (qsizetype k = 1; k + 2 < a.size(); ++k) {
            const P p = place(a[k].x, v + proud, a[k].y), q = place(a[k + 1].x, v + proud, a[k + 1].y), r = place(b[k + 1].x, v + proud, b[k + 1].y), t = place(b[k].x, v + proud, b[k].y);
            quad(p, q, r, t, ev, s);
            quad(t, r, place(b[k + 1].x, v, b[k + 1].y), place(b[k].x, v, b[k].y), (r + t - p - q), s);
            quad(p, q, place(a[k + 1].x, v, a[k + 1].y), place(a[k].x, v, a[k].y), (p + q - r - t), s);
        }
    }
    /** @brief Silhouette sculptée, faite de volumes ronds : un corps et une tête. */
    void figure(double x, double y, double h, double tall, const Skin& s, double wide = 0.17) {
        lathe(x, y, {{wide * 1.15 * tall, h}, {wide * tall, h + 0.35 * tall}, {wide * 1.2 * tall, h + 0.66 * tall}, {wide * 0.55 * tall, h + 0.80 * tall}, {wide * 0.35 * tall, h + 0.83 * tall}, {wide * 0.50 * tall, h + 0.88 * tall}, {wide * 0.50 * tall, h + 0.94 * tall}, {wide * 0.30 * tall, h + 0.985 * tall}, {0.01, h + tall}}, s, 10);
    }
};

} // namespace gf::model
