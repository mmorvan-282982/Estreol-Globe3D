/**
 * @file
 * @brief Implémentation du décodage des bâtiments.
 */
#include "VectorTile.h"
#include "HarbourModels.h"
#include "Mvt.h"
#include "OpenModels.h"
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace gf {
namespace {

constexpr double kDefaultHeight = 5.0;   ///< Hauteur d'un bâtiment sans information (m)
constexpr double kFloorHeight = 3.0;   ///< Hauteur d'un étage (m)
constexpr double kFoundation = 4.0;   ///< Prolongement des murs sous le sol (m), contre les jours dans les pentes

/**
 * @brief Lit une valeur d'attribut sous forme de nombre.
 *
 * @details Le format prévoit sept types. Un texte est converti s'il commence par un nombre ; « true » vaut 1.
 *
 * @param v message de la valeur
 * @return le nombre, 0 à défaut
 */
double number(Pbf v) {
    double out = 0;
    while (v.next()) {
        if (v.field == 1 && v.wire == 2) {
            const Pbf t = v.bytes();
            const QByteArray text(reinterpret_cast<const char*>(t.p), t.end - t.p);
            out = text == QByteArray("true") ? 1.0 : std::strtod(text.constData(), nullptr);
        } else if (v.field == 2 && v.wire == 5 && v.end - v.p >= 4) {
            float f;
            std::memcpy(&f, v.p, 4);
            v.p += 4;
            out = double(f);
        } else if (v.field == 3 && v.wire == 1 && v.end - v.p >= 8) {
            std::memcpy(&out, v.p, 8);
            v.p += 8;
        } else if ((v.field == 4 || v.field == 5 || v.field == 7) && v.wire == 0) {
            out = double(qint64(v.varint()));
        } else if (v.field == 6 && v.wire == 0) {
            const quint64 z = v.varint();
            out = double(qint64(z >> 1) ^ -qint64(z & 1));
        } else v.skip();
    }
    return qIsFinite(out) ? out : 0;
}

/** @brief Lit une valeur d'attribut sous forme de texte ; vide si ce n'en est pas un. */
QByteArray text(Pbf v) {
    QByteArray out;
    while (v.next()) {
        if (v.field == 1 && v.wire == 2) {
            const Pbf t = v.bytes();
            out = QByteArray(reinterpret_cast<const char*>(t.p), t.end - t.p);
        } else v.skip();
    }
    return out;
}

/** @brief Lit une couleur « #rrvvbb » ; sans effet sur un autre texte. */
void readColor(const QByteArray& t, quint8 out[3]) {
    if (t.size() != 7 || t.at(0) != '#') return;
    char* end = nullptr;
    const long v = std::strtol(t.constData() + 1, &end, 16);
    if (end != t.constData() + 7) return;
    for (int k = 0; k < 3; ++k) out[k] = quint8(qMax(1l, v >> (16 - 8 * k) & 255));
}

/**
 * @brief Double de l'aire signée d'un contour.
 *
 * @details Formule du lacet ; positive pour un contour horaire à l'écran, car y croît vers le bas.
 *
 * @param r contour
 * @return deux fois l'aire signée
 */
double area2(const QList<RingPoint>& r) {
    double a = 0;
    for (qsizetype i = 0, j = r.size() - 1; i < r.size(); j = i++) a += r[j].x * r[i].y - r[i].x * r[j].y;
    return a;
}

/**
 * @brief Côté d'un point par rapport à une droite.
 *
 * @details Produit vectoriel de deux côtés du triangle a, b, c.
 *
 * @param a origine
 * @param b point de la droite
 * @param c point testé
 * @return une valeur positive si le triangle a, b, c est horaire à l'écran
 */
double turn(const RingPoint& a, const RingPoint& b, const RingPoint& c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

bool contains(const QList<RingPoint>& ring, const RingPoint& point);

/** @brief Volumes d'une cellule en cours de construction. */
using Cell = QList<BuildingVertex>;

/** @brief Construit les volumes d'une tuile. */
struct Builder {
    TileId id;   ///< Tuile
    double extent;   ///< Côté de la tuile, dans ses unités
    BuildingMesh& out;   ///< Résultat
    QList<Cell>& cells;   ///< Sommets, une liste par cellule
    QSet<quint64> single = {}, shared = {};   ///< Côtés vus une fois, puis côtés communs à deux bâtiments

    /** @brief Clé d'un côté, la même dans les deux sens de parcours. */
    static quint64 sideKey(const RingPoint& a, const RingPoint& b) {
        const auto pack = [](const RingPoint& p) { return quint64(quint32(qRound(p.x) + 32768) & 0xffffu) << 16 | (quint32(qRound(p.y) + 32768) & 0xffffu); };
        const quint64 p = pack(a), q = pack(b);
        return qMin(p, q) << 32 | qMax(p, q);
    }
    /** @brief Note les côtés d'un bâtiment. Un mur commun à deux bâtiments est mitoyen : la part qui dépasse n'a pas de fenêtre. */
    void noteSides(const BuildingOutline& o) {
        if (o.traits.model) return;
        for (const QList<RingPoint>& r : o.rings)
            for (qsizetype i = 0, j = r.size() - 1; i < r.size(); j = i++) {
                const quint64 key = sideKey(r[j], r[i]);
                (single.contains(key) ? shared : single).insert(key);
            }
    }
    /** @brief Façade d'un mur : ce que ses sommets ont en commun. */
    struct Skin {
        quint8 look[4], tint[4];
        double bays, storey;   ///< Travées sur la longueur ; hauteur d'un étage (m)
        double from = 0;   ///< Travée au début du mur
        void dress(BuildingVertex& v, double t) const {
            v.cell[0] = float(from + t * bays);
            v.cell[1] = float(double(v.height) / storey);
            std::copy(look, look + 4, v.look);
            std::copy(tint, tint + 4, v.tint);
        }
    };
    /** @brief Place d'un mur dans son pan : une suite de murs presque alignés, comme une abside, une tour ronde ou un amphithéâtre. */
    struct Run { double start, length; double before[2], after[2]; int id; };   ///< Début et longueur totale, en unités ; orientation est et nord à chaque bout ; numéro du pan
    /** @brief Pans de tous les contours, un élément par mur, dans l'ordre des murs. */
    static QList<Run> runsOf(const QList<QList<RingPoint>>& rings) {
        QList<Run> out;
        const double limit = qCos(28 * kDeg);
        int id = 0;
        for (const QList<RingPoint>& r : rings) {
            const int n = int(r.size()), first = int(out.size());
            QList<double> nx(n), ny(n), l(n);
            for (int i = 0; i < n; ++i) {
                const RingPoint &a = r[(i + n - 1) % n], &b = r[i];
                l[i] = qHypot(b.x - a.x, b.y - a.y);
                nx[i] = l[i] > 0 ? (b.y - a.y) / l[i] : 0;
                ny[i] = l[i] > 0 ? (b.x - a.x) / l[i] : 0;
            }
            const auto joined = [&](int i) { const int j = (i + 1) % n; return l[i] > 0 && l[j] > 0 && nx[i] * nx[j] + ny[i] * ny[j] > limit; };   // le mur i se poursuit dans le suivant
            int from = 0;   // premier mur après un angle ; 0 sur un contour entièrement courbe
            for (int i = 0; i < n; ++i) if (!joined(i)) { from = (i + 1) % n; break; }
            for (int i = 0; i < n; ++i) out.append(Run{0, l[i], {nx[i], ny[i]}, {nx[i], ny[i]}, 0});
            for (int k = 0; k < n;) {
                int count = 1;
                while (k + count < n && joined((from + k + count - 1) % n)) ++count;
                double total = 0;
                for (int q = 0; q < count; ++q) { Run& w = out[first + (from + k + q) % n]; w.start = total; w.id = id; total += w.length; }
                for (int q = 0; q < count; ++q) out[first + (from + k + q) % n].length = total;
                ++id;
                k += count;
            }
            for (int i = 0; i < n; ++i) {   // orientation commune au joint : la lumière tourne sans facette
                if (!joined(i)) continue;
                const int j = (i + 1) % n;
                const double x = nx[i] + nx[j], y = ny[i] + ny[j], q = qHypot(x, y);
                Run &a = out[first + i], &b = out[first + j];
                a.after[0] = b.before[0] = x / q;
                a.after[1] = b.before[1] = y / q;
            }
        }
        return out;
    }
    /**
     * @brief Travées et options d'un mur de monument.
     *
     * @details Les travées se comptent sur le pan entier : les arcades d'un amphithéâtre ne sont pas coupées à chaque point du contour. Un mur commun à deux
     * parties garde ses ouvertures, car seule la part qui dépasse se voit : les fenêtres hautes d'une nef, au-dessus du bas-côté.
     */
    static Skin monumentSkin(const FacadeLook& f, const Run& run, double own, double unit, double top, bool main, quint8 seed) {
        const double length = run.length * unit, bay = double(facadeModel(f.style).bay);
        const int bays = qBound(1, qRound(length / bay), 250);
        const bool blank = length < 0.55 * bay;
        const double count = blank ? length / bay : double(bays);
        Skin s{{quint8(int(f.style) + 1), quint8(f.storeys), quint8(bays), quint8((blank ? BlankFacade : 0) | (main ? DoorFacade : 0))}, {f.wall[0], f.wall[1], f.wall[2], seed}, count, top / f.storeys};
        s.bays *= own / run.length;   // part du pan que ce mur occupe
        s.from = run.start / run.length * count;
        return s;
    }

    /** @brief Travées et options d'un mur. */
    Skin skinOf(const FacadeLook& f, const RingPoint& a, const RingPoint& b, double unit, double top, bool main, quint8 seed) const {
        const double length = qHypot(b.x - a.x, b.y - a.y) * unit, bay = double(facadeModel(f.style).bay);
        const int bays = qBound(1, qRound(length / bay), 250);
        const bool blank = length < 0.62 * bay || shared.contains(sideKey(a, b));
        const int flags = (blank ? BlankFacade : 0) | (f.shops && length > 4 ? ShopFacade : 0) | (main ? DoorFacade : 0);
        return Skin{{quint8(int(f.style) + 1), quint8(f.storeys), quint8(bays), quint8(flags)}, {f.wall[0], f.wall[1], f.wall[2], seed}, blank ? length / bay : double(bays), top / f.storeys};
    }

    /**
     * @brief Construit un toit à deux pans.
     *
     * @details Le faîte relie les milieux du pignon et du côté opposé. Chaque pan est un quadrilatère incliné ; un triangle ferme chaque
     * pignon. Rien n'est ajouté si le mur désigné n'est pas un côté entier du rectangle.
     *
     * @param cell sommets à compléter
     * @param ring contour
     * @param corners indices des quatre coins
     * @param fix hauteur des murs, du faîte, et mur en pignon
     * @param look aspect du bâtiment
     * @param seed tirage propre au bâtiment
     * @param vertex fabrique de sommets
     * @return faux si le toit doit rester plat
     */
    template <class Make>
    bool gabled(Cell& cell, const QList<RingPoint>& ring, const QList<int>& corners, const BuildingFix& fix, const FacadeLook& look, quint8 seed, const Make& vertex) const {
        const int from = int((fix.gable + ring.size() - 1) % ring.size());   // le mur k va du point k - 1 au point k
        int first = -1;
        for (int k = 0; k < 4; ++k)
            if (corners[k] == from && corners[(k + 1) % 4] == fix.gable) first = k;
        if (first < 0) return false;
        const RingPoint c[4] = {ring[corners[first]], ring[corners[(first + 1) % 4]], ring[corners[(first + 2) % 4]], ring[corners[(first + 3) % 4]]};
        const RingPoint m{(c[0].x + c[1].x) / 2, (c[0].y + c[1].y) / 2}, n{(c[2].x + c[3].x) / 2, (c[2].y + c[3].y) / 2};
        const double unit = metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), 1) / extent, high = fix.top + fix.ridge;
        const auto slope = [&](const RingPoint& a, const RingPoint& b, const RingPoint& ridgeB, const RingPoint& ridgeA) {   // a, b : bas du pan
            const double dx = b.x - a.x, dy = b.y - a.y, l = qHypot(dx, dy);
            const double run = qFabs((ridgeA.x - a.x) * dy - (ridgeA.y - a.y) * dx) / l * unit, tilt = qHypot(run, fix.ridge);
            const double out_ = fix.ridge / tilt, up = run / tilt;
            const BuildingVertex p = vertex(a, dy / l * out_, dx / l * out_, up, fix.top), q = vertex(b, dy / l * out_, dx / l * out_, up, fix.top);
            const BuildingVertex r = vertex(ridgeB, dy / l * out_, dx / l * out_, up, high), s = vertex(ridgeA, dy / l * out_, dx / l * out_, up, high);
            for (const BuildingVertex& v : {p, q, r, p, r, s}) cell.append(v);
        };
        slope(c[1], c[2], n, m);
        slope(c[3], c[0], m, n);
        const auto end = [&](const RingPoint& a, const RingPoint& b, const RingPoint& t, int wall) {
            const double dx = b.x - a.x, dy = b.y - a.y, l = qHypot(dx, dy);
            BuildingVertex v[3] = {vertex(a, dy / l, dx / l, 0, fix.top), vertex(b, dy / l, dx / l, 0, fix.top), vertex(t, dy / l, dx / l, 0, high)};
            const Skin skin = skinOf(look, a, b, unit, fix.top, false, seed);
            for (int k = 0; k < 3; ++k) skin.dress(v[k], k == 2 ? 0.5 : double(k));
            for (const BuildingFix::Photo& p : fix.photos)
                for (int k = 0; k < 3 && p.wall == wall; ++k) { v[k].wall[0] = k == 2 ? 0.5f : float(k); v[k].wall[1] = v[k].height / float(high); v[k].wall[2] = float(p.image + 1); }
            for (const BuildingVertex& q : v) cell.append(q);
        };
        end(c[0], c[1], m, fix.gable);
        end(c[2], c[3], n, -1);
        return true;
    }

    /**
     * @brief Construit un bâtiment dont le toit a été mesuré.
     *
     * @details Les faces sont prêtes ; chaque mur monte jusqu'au toit, qui peut être en pente. Une photo de rue garde sa place : elle couvre le mur
     * du sol à la hauteur estimée avec elle.
     */
    template <class Make>
    void measured(Cell& cell, const BuildingOutline& shape, const BuildingFix* fix, double base, const FacadeLook& look, quint8 seed, int main, const QList<Run>& runs, const Make& vertex) const {
        const double unit = metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), 1) / extent;
        for (const RoofFace& f : shape.roof->faces) {
            const auto point = [&](qsizetype k) {
                const bool curved = f.smooth.size() == f.points.size();
                BuildingVertex v = curved ? vertex(f.points[k], f.smooth[k].x, f.smooth[k].y, f.smooth[k].z, double(f.heights[k]))
                                          : vertex(f.points[k], f.normal[0], f.normal[1], f.normal[2], double(f.heights[k]));
                if (f.roof) v.wall[2] = -1;
                return v;
            };
            for (qsizetype k = 1; k + 1 < f.points.size(); ++k) { cell.append(point(0)); cell.append(point(k)); cell.append(point(k + 1)); }
        }
        int wall = -1;
        for (const QList<RingPoint>& r : shape.rings)
            for (qsizetype i = 0, j = r.size() - 1; i < r.size(); j = i++) {
                ++wall;
                const double dx = r[i].x - r[j].x, dy = r[i].y - r[j].y, l = qHypot(dx, dy);
                if (!(l > 0) || wall >= shape.roof->walls.size()) continue;
                const BuildingFix::Photo* photo = nullptr;
                if (fix) for (const BuildingFix::Photo& p : fix->photos) if (p.wall == wall) photo = &p;
                const double full = fix ? qMax(1.0, fix->top + (wall == fix->gable ? fix->ridge : 0.0)) : 1;
                const double high = fix ? fix->top : shape.top;
                const Run* const run = runs.isEmpty() ? nullptr : &runs[wall];
                const Skin skin = run ? monumentSkin(look, *run, l, unit, high, run->id == main, seed) : skinOf(look, r[j], r[i], unit, high, wall == main, seed);
                for (const RoofShape::Span& s : shape.roof->walls[wall]) {
                    const auto point = [&](double t, double h) {
                        BuildingVertex v = vertex({r[j].x + dx * t, r[j].y + dy * t}, run ? run->before[0] * (1 - t) + run->after[0] * t : dy / l, run ? run->before[1] * (1 - t) + run->after[1] * t : dx / l, 0, h);
                        skin.dress(v, t);
                        if (photo) { v.wall[0] = float(t); v.wall[1] = float(h / full); v.wall[2] = float(photo->image + 1); }
                        return v;
                    };
                    const BuildingVertex a = point(s.t0, base), b = point(s.t1, base), c = point(s.t0, s.h0), d = point(s.t1, s.h1);
                    for (const BuildingVertex& v : {a, b, c, b, d, c}) cell.append(v);
                }
            }
    }

    // ---- Volumes des monuments : toits, dômes, pyramides, ruines ----

    using Rings = QList<QList<RingPoint>>;
    /** @brief Étage d'une surface tendue entre plusieurs contours de même nombre de points. */
    struct Level { Rings rings; double h; double lift = 0; };   ///< Contours ; hauteur (m) ; relèvement des angles (m)
    /** @brief Habillage d'une surface. */
    struct Cover {
        enum Kind { Wall, Slope, Plain } kind = Wall;   ///< Travées et étages ; matière suivie au mètre ; teinte seule
        bool roofing = false;   ///< Slope : couverture de la famille plutôt que ses murs
        bool converge = false;   ///< Slope : les motifs se resserrent vers le sommet, comme les côtes d'un dôme
        bool smooth = false;   ///< Lumière adoucie d'un étage à l'autre
        FacadeStyle style = FacadeStyle::Gothic;
        quint8 tint[3] = {128, 128, 128};
        int storeys = 1;   ///< Wall : étages de la façade
        double y0 = 0, scale = 1, shift = 0;   ///< Wall : étage = shift + (hauteur - y0) / scale
        bool door = false;
        int open = 0;   ///< Slope : dessin de treillis (Lattice), 0 pour une surface pleine
        int drum = 0;   ///< Wall : baies du tambour sur le tour ; -1 pour une par pan ; 0 pour un mur ordinaire
    };
    static Cover paint(const quint8 c[3], double k = 1) {
        Cover o;
        o.kind = Cover::Plain;
        for (int i = 0; i < 3; ++i) o.tint[i] = quint8(qBound(0.0, c[i] * k, 255.0));
        return o;
    }
    /** @brief Contours sans leurs points alignés. */
    static Rings cleaned(const Rings& rings) {
        Rings out;
        for (const QList<RingPoint>& r : rings) {
            QList<RingPoint> kept;
            for (int i : ringCorners(r)) kept.append(r[i]);
            out.append(kept.size() >= 3 && qAbs(area2(kept) / area2(r) - 1) < 0.015 ? kept : r);
        }
        return out;
    }
    /** @brief Écarte les murs de @p d unités, vers l'extérieur si @p d est positif ; faux si un mur disparaît ou si deux murs se croisent. */
    static bool offset(const Rings& in, double d, Rings& out) {
        out = {};
        for (const QList<RingPoint>& r : in) {
            const qsizetype n = r.size();
            QList<RingPoint> o(n), side(n);
            for (qsizetype i = 0, j = n - 1; i < n; j = i++) {
                const double dx = r[i].x - r[j].x, dy = r[i].y - r[j].y, l = qHypot(dx, dy);
                if (!(l > 0)) return false;
                side[i] = {dy / l, -dx / l};
            }
            for (qsizetype i = 0; i < n; ++i) {
                const RingPoint &a = side[i], &b = side[(i + 1) % n];
                const double k = d / qMax(0.25, 1 + a.x * b.x + a.y * b.y);
                o[i] = {r[i].x + (a.x + b.x) * k, r[i].y + (a.y + b.y) * k};
            }
            for (qsizetype i = 0, j = n - 1; i < n; j = i++)
                if ((o[i].x - o[j].x) * (r[i].x - r[j].x) + (o[i].y - o[j].y) * (r[i].y - r[j].y) <= 0) return false;
            out.append(o);
        }
        if (d >= 0) return true;
        double left = 0;   // la cour ne doit pas avoir mangé le bâtiment
        for (const QList<RingPoint>& r : out) left += area2(r);
        if (!(left > 0)) return false;
        QList<RingPoint> a, b;
        for (const QList<RingPoint>& r : out) for (qsizetype i = 0, j = r.size() - 1; i < r.size(); j = i++) { a.append(r[j]); b.append(r[i]); }
        if (a.size() > 300) return false;
        for (qsizetype i = 0; i < a.size(); ++i)
            for (qsizetype j = i + 1; j < a.size(); ++j)
                if (turn(a[i], b[i], a[j]) * turn(a[i], b[i], b[j]) < 0 && turn(a[j], b[j], a[i]) * turn(a[j], b[j], b[i]) < 0) return false;
        return true;
    }
    /** @brief Plus grand retrait possible, en unités : la demi-largeur du bâtiment. */
    static double halfWidth(const Rings& rings) {
        double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300, low = 0;
        for (const RingPoint& p : rings.first()) { x0 = qMin(x0, p.x); x1 = qMax(x1, p.x); y0 = qMin(y0, p.y); y1 = qMax(y1, p.y); }
        double high = qMax(x1 - x0, y1 - y0) / 2;
        Rings unused;
        for (int k = 0; k < 13; ++k) { const double d = (low + high) / 2; (offset(rings, -d, unused) ? low : high) = d; }
        return low * 0.998;
    }
    static RingPoint middleOf(const QList<RingPoint>& r) {
        double x = 0, y = 0, sum = 0;
        for (qsizetype i = 0, j = r.size() - 1; i < r.size(); j = i++) { const double c = (r[j].x - r[0].x) * (r[i].y - r[0].y) - (r[i].x - r[0].x) * (r[j].y - r[0].y); x += (r[j].x + r[i].x - 2 * r[0].x) * c; y += (r[j].y + r[i].y - 2 * r[0].y) * c; sum += c; }
        return sum != 0 ? RingPoint{r[0].x + x / (3 * sum), r[0].y + y / (3 * sum)} : r[0];
    }
    /** @brief Contour extérieur réduit autour de son centre. */
    static Rings scaled(const Rings& rings, double k) {
        const RingPoint c = middleOf(rings.first());
        QList<RingPoint> o;
        for (const RingPoint& p : rings.first()) o.append({c.x + (p.x - c.x) * k, c.y + (p.y - c.y) * k});
        return {o};
    }

    /** @brief Tend une surface entre des contours successifs, du bas vers le haut. */
    template <class Make>
    void loft(Cell& cell, const QList<Level>& levels, const Cover& c, const FacadeLook& look, quint8 seed, const Make& vertex) const {
        const double unit = metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), 1) / extent;
        const Rings& base = levels.first().rings;
        const QList<Run> runs = runsOf(base);
        const FacadeModel& model = facadeModel(c.style);
        int main = -1, wall = -1;
        double longest = 0;
        for (qsizetype i = 0; c.door && i < base.first().size(); ++i) if (runs[i].length > longest) { longest = runs[i].length; main = runs[i].id; }
        for (qsizetype q = 0; q < base.size(); ++q) {
            const QList<RingPoint>& r = base[q];
            const qsizetype n = r.size();
            const int start = wall + 1;
            for (qsizetype i = 0, j = n - 1; i < n; j = i++) {
                ++wall;
                const Run& run = runs[wall];
                const double dx = r[i].x - r[j].x, dy = r[i].y - r[j].y, l = qHypot(dx, dy);
                if (!(l > 0)) continue;
                const double ox = dy / l, oy = -dx / l;
                // Pente de chaque tronçon : part horizontale et part verticale de la normale.
                QList<double> flat, up, along(1, 0.0);
                for (qsizetype k = 0; k + 1 < levels.size(); ++k) {
                    const QList<RingPoint> &a = levels[k].rings[q], &b = levels[k + 1].rings[q];
                    const double in = ((a[i].x + a[j].x - b[i].x - b[j].x) * ox + (a[i].y + a[j].y - b[i].y - b[j].y) * oy) / 2 * unit, rise = levels[k + 1].h - levels[k].h, s = qMax(1e-9, qHypot(in, rise));
                    flat.append(rise / s); up.append(in / s); along.append(along.last() + s);
                }
                const bool cornerA = runs[start + (j - 0)].id != run.id, cornerB = runs[start + (i + 1) % n].id != run.id;
                const double length = l * unit;
                QList<double> ts{0.0, 1.0};
                double lift = 0;
                for (const Level& v : levels) lift = qMax(lift, v.lift);
                if (lift > 0) {   // points serrés près des angles, là où l'avant-toit se relève
                    ts = {0.0};
                    const double reach = qMin(3.5, length * 0.45);
                    for (double t : {0.2, 0.45, 1.0}) ts.append(reach * t / length);
                    for (double t : {1.0, 0.45, 0.2, 0.0}) ts.append(1 - reach * t / length);
                }
                const auto raised = [&](double t) {
                    const double reach = qMin(3.5, length * 0.45), a = cornerA ? qMax(0.0, 1 - t * length / reach) : 0, b = cornerB ? qMax(0.0, 1 - (1 - t) * length / reach) : 0;
                    return qMax(a, b) * qMax(a, b);
                };
                Skin skin = c.kind != Cover::Wall ? Skin{{0, 0, 0, 0}, {c.tint[0], c.tint[1], c.tint[2], seed}, 1, 1} : isLandmark(c.style) ? monumentSkin(look, run, l, unit, 1, run.id == main, seed) : skinOf(look, r[j], r[i], unit, 1, run.id == main, seed);
                if (c.kind == Cover::Wall) skin.look[1] = quint8(qBound(1, c.storeys, 250));
                if (c.drum != 0 && c.kind == Cover::Wall) {
                    skin.look[0] = quint8(int(c.style) + 1); skin.look[1] = 1; skin.look[2] = quint8(qMax(1, c.drum)); skin.look[3] = DrumFacade;
                    skin.bays = c.drum < 0 ? 1 : l / run.length * c.drum;
                    skin.from = c.drum < 0 ? 0 : run.start / run.length * c.drum;
                }
                if (c.kind == Cover::Slope) { skin.look[0] = quint8(int(c.style) + 1); skin.look[1] = 250; skin.look[2] = 250; skin.look[3] = c.roofing ? RoofFacade : 0; }
                if (c.open) { skin.look[1] = quint8(c.open); skin.look[2] = 56; skin.look[3] = LatticeFacade; }
                const double bays = qMax(1.0, std::round(run.length * unit / double(model.bay)));
                for (qsizetype k = 0; k + 1 < levels.size(); ++k) {
                    if (along[k + 1] - along[k] < 1e-6) continue;
                    const auto point = [&](qsizetype level, double t) {
                        const Level& v = levels[level];
                        const RingPoint &a = v.rings[q][j], &b = v.rings[q][i], p{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
                        double f = flat[k], z = up[k];
                        const qsizetype other = level == k ? k - 1 : k + 1;
                        if (c.smooth && other >= 0 && other < flat.size()) { f += flat[other]; z += up[other]; }
                        const double east = (run.before[0] * (1 - t) + run.after[0] * t) * f, north = (run.before[1] * (1 - t) + run.after[1] * t) * f, s = qMax(1e-9, qSqrt(east * east + north * north + z * z));
                        BuildingVertex w = vertex(p, east / s, north / s, z / s, v.h + v.lift * raised(t));
                        std::copy(skin.look, skin.look + 4, w.look);
                        std::copy(skin.tint, skin.tint + 4, w.tint);
                        if (c.kind == Cover::Wall) { w.cell[0] = float(skin.from + t * skin.bays); w.cell[1] = float(c.shift + (v.h - c.y0) / c.scale); }
                        else if (c.kind == Cover::Slope) {
                            w.cell[0] = float(c.converge ? (run.start + t * l) / run.length * bays : (run.start * unit + ((p.x - r[j].x) * dx + (p.y - r[j].y) * dy) / l * unit) / double(model.bay) + 64);
                            w.cell[1] = float(along[level] / double(model.storey));
                        }
                        return w;
                    };
                    for (qsizetype s = 0; s + 1 < ts.size(); ++s) {
                        const BuildingVertex a = point(k, ts[s]), b = point(k, ts[s + 1]), d = point(k + 1, ts[s]), e = point(k + 1, ts[s + 1]);
                        for (const BuildingVertex& v : {a, b, d, b, e, d}) cell.append(v);
                    }
                }
            }
        }
    }
    /** @brief Ferme un contour par un plan horizontal ; @p up vaut -1 pour un plafond. */
    template <class Make>
    static void lid(Cell& cell, const Rings& rings, double h, const quint8 tint[3], double light, const Make& vertex, double up = 1) {
        for (const RingPoint& p : triangulate(rings)) {
            BuildingVertex v = vertex(p, 0, 0, up, h);
            for (int k = 0; k < 3; ++k) v.tint[k] = quint8(qBound(0.0, tint[k] * light, 255.0));
            cell.append(v);
        }
    }
    /** @brief Barre à trois faces : faîtage ou arêtier. */
    template <class Make>
    void bar(Cell& cell, const RingPoint& a, double ha, const RingPoint& b, double hb, double wide, double tall, const quint8 tint[3], double light, const Make& vertex) const {
        const double unit = metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), 1) / extent, dx = b.x - a.x, dy = b.y - a.y, l = qHypot(dx, dy);
        if (l * unit < 0.05) return;
        const double ox = dy / l, oy = -dx / l, w = wide / 2 / unit;
        const auto at = [&](const RingPoint& p, double s, double h, double e, double n, double u) {
            BuildingVertex v = vertex({p.x + ox * w * s, p.y + oy * w * s}, e, n, u, h);
            for (int k = 0; k < 3; ++k) v.tint[k] = quint8(qBound(0.0, tint[k] * light, 255.0));
            return v;
        };
        for (double s : {1.0, -1.0}) {
            const double e = ox * s, n = -oy * s;
            const BuildingVertex p = at(a, s, ha - 0.3, e, n, 0), q = at(b, s, hb - 0.3, e, n, 0), t = at(a, s * 0.7, ha + tall, e, n, 0), o = at(b, s * 0.7, hb + tall, e, n, 0);
            for (const BuildingVertex& v : {p, q, t, q, o, t}) cell.append(v);
        }
        const BuildingVertex p = at(a, -0.7, ha + tall, 0, 0, 1), q = at(a, 0.7, ha + tall, 0, 0, 1), t = at(b, -0.7, hb + tall, 0, 0, 1), o = at(b, 0.7, hb + tall, 0, 0, 1);
        for (const BuildingVertex& v : {p, q, t, q, o, t}) cell.append(v);
    }
    /** @brief Fût mince à profil : flèche, épi de faîtage. */
    template <class Make>
    void finial(Cell& cell, const RingPoint& c, double h, double tall, double radius, const quint8 tint[3], const FacadeLook& look, const Make& vertex) const {
        const double unit = metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), 1) / extent;
        const double profile[][2] = {{0, 1}, {0.10, 1.15}, {0.16, 0.45}, {0.30, 0.42}, {0.34, 0.85}, {0.38, 0.38}, {0.50, 0.34}, {0.54, 0.65}, {0.58, 0.28}, {0.72, 0.22}, {0.76, 0.45}, {0.80, 0.16}, {1, 0.02}};
        QList<Level> levels;
        for (const auto& p : profile) {
            QList<RingPoint> r;
            for (int k = 0; k < 10; ++k) r.append({c.x + qCos(k * kPi / 5) * radius * p[1] / unit, c.y + qSin(k * kPi / 5) * radius * p[1] / unit});
            levels.append({{r}, h + tall * p[0]});
        }
        Cover plain = paint(tint);
        plain.smooth = true;
        loft(cell, levels, plain, look, 0, vertex);
    }

    /**
     * @brief Pose un modèle construit en mètres.
     *
     * @param c origine du modèle, en unités de la tuile
     * @param side direction de son axe x, sur la tuile ; son axe y en est la perpendiculaire vers le nord quand x va vers l'est
     * @param unit mètres par unité de la tuile, à la latitude du modèle
     */
    template <class Make>
    static void pose(Cell& cell, const QList<ModelVertex>& model, const RingPoint& c, const RingPoint& side, double unit, const Make& vertex) {
        const double ex = side.x, nx = -side.y, ey = -nx, ny = ex;   // axes x et y du modèle, en est et nord
        cell.reserve(cell.size() + model.size());
        for (const ModelVertex& m : model) {
            const double east = m.x * ex + m.y * ey, north = m.x * nx + m.y * ny;
            BuildingVertex v = vertex({c.x + east / unit, c.y - north / unit}, m.nx * ex + m.ny * ey, m.nx * nx + m.ny * ny, m.nh, m.h);
            std::copy(m.cell, m.cell + 2, v.cell);
            std::copy(m.look, m.look + 4, v.look);
            std::copy(m.tint, m.tint + 3, v.tint);
            v.tint[3] = 0;   // un grand ouvrage a partout la même nuance
            cell.append(v);
        }
    }

    /**
     * @brief Construit un monument avec la forme de son architecture ou celle que la carte écrit.
     *
     * @return faux s'il faut garder le volume simple à toit plat
     */
    template <class Make>
    bool monument(Cell& cell, const BuildingOutline& shape, const BuildingTraits& traits, FacadeLook& look, double top, quint8 seed, double lat, double lon, const Make& vertex) const {
        using S = FacadeStyle;
        const S style = look.style;
        const Rings rings = cleaned(shape.rings);
        const QList<RingPoint>& outer = rings.first();
        const double unit = metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), 1) / extent, bottom = qMax(0.0, shape.bottom), base = bottom > 0 ? bottom : -kFoundation;
        const double half = halfWidth(rings) * unit, area = qAbs(area2(outer)) / 2 * unit * unit, tall = top - bottom;
        const bool solid = rings.size() == 1, compact = solid && area < 5.6 * half * half, vague = shape.uncertainty > 5 || qAbs(top - kDefaultHeight) < 0.05;   // les cartes mondiales écrivent 5 m à défaut de mesure
        const Heritage place = heritageOf(lat, lon);
        RoofForm form = traits.form;
        if (!(half > 0.4)) return false;

        Cover wall, roof;
        wall.style = style;
        wall.door = bottom <= 0;
        roof.kind = Cover::Slope;
        roof.roofing = true;
        roof.style = isLandmark(style) ? style : S::Gothic;
        std::copy(look.roof, look.roof + 3, roof.tint);
        const auto shell = [&](double upTo) {   // murs droits, étages comptés depuis le sol
            wall.storeys = qBound(1, qRound(upTo / double(facadeModel(style).storey)), 250);
            wall.scale = upTo > 0.5 ? upTo / wall.storeys : double(facadeModel(style).storey);   // un toit peut descendre jusqu'au sol
            if (upTo > base + 0.05) loft(cell, {{rings, base}, {rings, upTo}}, wall, look, seed, vertex);
        };
        const auto inset = [&](double metres) { Rings o; return offset(rings, -metres / unit, o) ? o : Rings(); };

        // --- Pyramide, à degrés en Amérique centrale.
        if (style == S::Pyramid) {
            if (!solid) return false;
            Cover stoneFace = roof;
            stoneFace.roofing = traits.glass;
            std::copy(look.wall, look.wall + 3, stoneFace.tint);
            const double high = vague && area > 400 ? half * (place == Heritage::MesoAmerica ? 0.85 : 1.27) : top;
            QList<Level> levels{{rings, base}};
            if (place == Heritage::MesoAmerica && !traits.glass) {
                for (int k = 0; k < 9; ++k) { const double s = 1 - 0.75 * k / 9.0; levels.append({scaled(rings, s - 0.02), high * (k + 1) / 9.0}); if (k < 8) levels.append({scaled(rings, s - 0.75 / 9), high * (k + 1) / 9.0}); }
                levels[0].h = 0;
                loft(cell, levels, stoneFace, look, seed, vertex);
                lid(cell, levels.last().rings, high, look.wall, 0.9, vertex);
                // Petit temple au sommet.
                const Rings shrine = scaled(rings, 0.14);
                loft(cell, {{shrine, high}, {shrine, high + 0.16 * high}}, stoneFace, look, seed, vertex);
                lid(cell, shrine, high * 1.16, look.wall, 0.9, vertex);
            } else {
                levels = {{rings, traits.glass ? 0.0 : -1.0}, {scaled(rings, 0.004), high}};
                loft(cell, levels, stoneFace, look, seed, vertex);
            }
            return true;
        }

        // --- Ruine : murs épais, sans toit, au sommet irrégulier.
        if (style == S::Ruin) {
            const double thick = qMin(0.85, half * 0.35), height = vague ? 2.5 + 1.1 * seed / 255.0 : qMin(top, 14.0);
            const Rings inner = inset(thick);
            if (inner.isEmpty()) return false;
            const bool quad = solid && outer.size() == 4;
            const double e0 = qHypot(outer[0].x - outer.last().x, outer[0].y - outer.last().y), e1 = qHypot(outer[1].x - outer[0].x, outer[1].y - outer[0].y);
            const bool andes = place == Heritage::Andes, thatched = quad && andes && seed % 13 == 0;
            const QList<Run> runs = runsOf(rings);
            wall.storeys = 1;
            int main = 0, index = -1;
            for (int i = 0; i < int(outer.size()); ++i) if (runs[i].length > runs[main].length) main = i;
            for (qsizetype q = 0; q < rings.size(); ++q) {
                const QList<RingPoint> &r = rings[q], &s = inner[q];
                for (qsizetype i = 0, j = r.size() - 1; i < r.size(); j = i++) {
                    ++index;
                    const double dx = r[i].x - r[j].x, dy = r[i].y - r[j].y, l = qHypot(dx, dy), length = l * unit;
                    if (!(l > 0)) continue;
                    const bool gable = quad && andes && length < 16 && (i % 2 == 0 ? e0 < e1 : e1 < e0);
                    const int parts = qBound(2, qRound(length / 1.0) / 2 * 2, 160);
                    const auto crest = [&](int k) {
                        const double t = double(k) / parts, pick = double((quint32(k == 0 ? 7919 * j + 7 : k == parts ? 7919 * i + 7 : 131 * k + 977 * i + 31 * seed) * 2654435761u) >> 24) / 255.0;
                        return thatched ? height + (gable ? 0.55 * length * (1 - qAbs(2 * t - 1)) : 0.0) : height * (0.78 + 0.22 * pick) + (gable ? 0.42 * length * (1 - qAbs(2 * t - 1)) * (seed % 4 == 1 ? 0.4 : 1.0) : 0.0);
                    };
                    const Skin skin = monumentSkin(look, runs[index], l, unit, double(facadeModel(style).storey), q == 0 && runs[index].id == runs[main].id, seed);
                    const auto point = [&](bool in, int k, double h, double up) {
                        const RingPoint &a = in ? s[j] : r[j], &b = in ? s[i] : r[i];
                        const double t = double(k) / parts, side = in ? -1 : 1;
                        BuildingVertex v = vertex({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}, up > 0 ? 0 : dy / l * side, up > 0 ? 0 : dx / l * side, up, h);
                        std::copy(skin.look, skin.look + 4, v.look);
                        std::copy(skin.tint, skin.tint + 4, v.tint);
                        v.look[1] = 250;
                        v.cell[0] = float(skin.from + t * skin.bays);
                        v.cell[1] = float(h / double(facadeModel(style).storey) + (h > double(facadeModel(style).storey) ? 0 : 0));
                        if (up > 0) { v.look[0] = 0; for (int c = 0; c < 3; ++c) v.tint[c] = quint8(v.tint[c] * 0.92); }
                        return v;
                    };
                    for (int k = 0; k < parts; ++k) {
                        const double a = crest(k), b = crest(k + 1);
                        for (bool in : {false, true}) { const BuildingVertex p = point(in, k, base, 0), o = point(in, k + 1, base, 0), t = point(in, k, a, 0), u = point(in, k + 1, b, 0); for (const BuildingVertex& v : {p, o, t, o, u, t}) cell.append(v); }
                        const BuildingVertex p = point(false, k, a, 1), o = point(false, k + 1, b, 1), t = point(true, k, a, 1), u = point(true, k + 1, b, 1);
                        for (const BuildingVertex& v : {p, o, t, o, u, t}) cell.append(v);
                    }
                }
            }
            if (thatched) ridged(cell, rings, height, 0.55 * qMin(e0, e1) * unit, 0.5, roof, wall, look, seed, vertex, false);
            return true;
        }

        // --- Extrême-Orient : avant-toits débordants, pente creusée, angles relevés, arêtiers.
        if ((style == S::Pagoda || style == S::Imperial) && form == RoofForm::Auto && tall > 2.2 && half > 1) {
            const bool tower = compact && tall > 2.6 * half && tall > 9;
            const double spike = tower && !traits.part && style == S::Pagoda ? qMin(0.17 * tall, 9.0) : 0;
            const double over = qMin(style == S::Imperial ? 2.3 : 1.9, 0.45 * half + 0.4), deep = qMin(half, 14.0);
            const double pitch = tower ? 0.55 : 0.68, rise = qMin(pitch * deep, 0.46 * (tall - spike));
            int tiers = 1;
            if (tower) tiers = look.storeys > 1 && traits.floors > 0 ? look.storeys : qBound(1, qRound((tall - spike - rise - 5.5) / 11.0), 6) * 2 + 1;   // toujours un nombre impair
            else if (half > 5.5 && tall > 13) tiers = 2;
            const double plinth = bottom <= 0 && !tower && style == S::Imperial && area > 180 ? qMin(1.6, 0.10 * tall) : 0;
            const double walls = top - spike - rise - plinth - bottom, story = walls / tiers, shrink = tiers > 1 ? qMin(tower ? 0.42 * half / tiers : 0.20 * half, tower ? 0.9 : 3.0) : 0;
            if (walls < 1.2) return false;
            const quint8 marble[3] = {214, 210, 200}, wood[3] = {quint8(look.wall[0] * 0.55), quint8(look.wall[1] * 0.55), quint8(look.wall[2] * 0.55)}, gold[3] = {206, 160, 66};
            if (plinth > 0) {
                Rings wide;
                if (offset(rings, (over + 1.2) / unit, wide)) { loft(cell, {{wide, base}, {wide, plinth}}, paint(marble), look, seed, vertex); lid(cell, wide, plinth, marble, 1, vertex); }
            }
            wall.storeys = tiers + (bottom > 0 ? 1 : 0);
            for (int k = 0; k < tiers; ++k) {
                Rings body, eave, next;
                if (!offset(rings, -shrink * k / unit, body) || !offset(rings, (over * (1 - 0.35 * k / tiers) - shrink * k) / unit, eave)) return false;
                const double y0 = bottom + plinth + story * k, y1 = y0 + story, low = y0 + 0.70 * story, lift = over * 0.30;
                wall.y0 = y0; wall.scale = story; wall.shift = k + (bottom > 0 ? 1 : 0); wall.door = k == 0 && bottom <= 0;
                loft(cell, {{body, k ? y0 - 0.4 * story : base}, {body, y1}}, wall, look, seed, vertex);
                // Sous-face : du mur au bord, puis la rive.
                const double edge = low + 0.16;
                Cover under = paint(wood);
                loft(cell, {{body, low + 0.05}, {eave, low, lift}}, under, look, seed, vertex);
                loft(cell, {{eave, low, lift}, {eave, edge, lift}}, paint(look.roof, 0.7), look, seed, vertex);
                QList<Level> slope{{eave, edge, lift}};
                const bool last = k == tiers - 1;
                const double reach = last ? deep - shrink * k : shrink + 0.02, high = last ? top - spike : y1 + 0.05, whole = reach + over * (1 - 0.35 * k / tiers);
                const int steps = last ? 5 : 2;
                for (int q = 1; q <= steps; ++q) {
                    const double t = double(q) / steps, in = whole * t - over * (1 - 0.35 * k / tiers);
                    Rings ring;
                    if (!offset(rings, (-shrink * k - in * (last ? 0.997 : 1)) / unit, ring)) break;
                    slope.append({ring, edge + (high - edge) * (0.62 * t + 0.38 * t * t), lift * qPow(1 - t, 3)});
                }
                if (slope.size() < 2) return false;
                loft(cell, slope, roof, look, seed, vertex);
                if (last) lid(cell, slope.last().rings, slope.last().h, look.roof, 0.85, vertex);
                // Arêtiers et faîtage.
                const QList<Run> runs = runsOf(slope.first().rings);
                const double wide = qBound(0.22, 0.05 * half, 0.5);
                int index = 0;
                for (qsizetype q = 0; q < slope.first().rings.size(); ++q) {
                    const qsizetype n = slope.first().rings[q].size();
                    for (qsizetype i = 0; i < n; ++i)
                        if (runs[index + i].id != runs[index + (i + 1) % n].id)
                            for (qsizetype s = 0; s + 1 < slope.size(); ++s) bar(cell, slope[s].rings[q][i], slope[s].h + slope[s].lift, slope[s + 1].rings[q][i], slope[s + 1].h + slope[s + 1].lift, wide, wide * 0.8, look.roof, 0.82, vertex);
                    index += int(n);
                }
                if (last && solid) {
                    const QList<RingPoint>& r = slope.last().rings.first();
                    qsizetype a = 0, b = 0;
                    double far_ = 0;
                    for (qsizetype i = 0; i < r.size(); ++i) for (qsizetype j = i + 1; j < r.size(); ++j) { const double d = qHypot(r[i].x - r[j].x, r[i].y - r[j].y); if (d > far_) { far_ = d; a = i; b = j; } }
                    if (r.size() == 4 && far_ * unit > 1.5) {
                        bar(cell, r[a], slope.last().h, r[b], slope.last().h, wide * 1.5, wide * 1.8, look.roof, 0.80, vertex);
                        for (qsizetype i : {a, b}) finial(cell, r[i], slope.last().h, wide * 4.5, wide * 1.1, look.roof, look, vertex);   // ornements de bout de faîtage
                    } else if (compact) finial(cell, middleOf(outer), slope.last().h - 0.2, spike > 0 ? spike + 0.2 : 0.10 * tall, spike > 0 ? 0.055 * spike + 0.12 : 0.05 * half + 0.15, gold, look, vertex);
                }
            }
            return true;
        }

        // --- Grès sculpté : tour en bouton de lotus, ou galerie voûtée.
        if (style == S::Khmer && form == RoofForm::Auto && half > 0.8) {
            if (compact && tall > 1.6 * half) {
                const double low = bottom + 0.40 * tall;
                shell(low);
                QList<Level> levels;
                const double scale[] = {1.06, 0.97, 0.98, 0.90, 0.90, 0.80, 0.80, 0.67, 0.67, 0.51, 0.50, 0.33, 0.30, 0.15, 0.02};   // étages en retrait
                for (int k = 0; k < 15; ++k) levels.append({scaled(rings, scale[k]), low + (top - low) * k / 14.0});
                loft(cell, levels, roof, look, seed, vertex);
                return true;
            }
            const double rise = qMin(0.75 * half, 0.38 * tall);
            shell(top - rise);
            return vaulted(cell, rings, half, top - rise, rise, roof, look, seed, vertex);
        }

        // --- Amphithéâtre : une enceinte, des gradins qui descendent vers l'arène, et le ciel au-dessus.
        if (style == S::Arena && form == RoofForm::Auto && !traits.part && bottom <= 0 && solid && area < 9 * half * half && half > 15 && area > 1500 && top > 6) {
            shell(top);
            const double crest = 0.94 * top, floor = 1.0;
            QList<Level> bowl{{rings, top}, {scaled(rings, 0.965), top}, {scaled(rings, 0.965), crest}};
            constexpr int kTiers = 5;
            for (int k = 0; k < kTiers; ++k) {   // galerie, puis cinq volées de gradins séparées par un mur
                const double s0 = 0.93 - 0.45 * k / kTiers, s1 = 0.93 - 0.45 * (k + 0.82) / kTiers, h0 = crest + (floor + 2.5 - crest) * (k + 0.25) / kTiers, h1 = crest + (floor + 2.5 - crest) * (k + 1.0) / kTiers;
                bowl.append({scaled(rings, s0), h0});
                bowl.append({scaled(rings, s1), h1});
            }
            const Rings pit = scaled(rings, 0.48);
            bowl.append({pit, floor + 2.5});
            bowl.append({pit, floor});
            loft(cell, bowl, paint(look.wall, 0.92), look, seed, vertex);
            const quint8 sand[3] = {198, 178, 140};
            lid(cell, pit, floor, sand, 1, vertex);
            return true;
        }

        // --- Arc de triomphe : le passage traverse les deux grands côtés.
        if (traits.arch && solid && outer.size() == 4 && bottom <= 0 && !traits.part && half > 1 && top > 5) {
            const RingPoint c = middleOf(outer);
            const auto side = [&](int a, int b) { return qHypot(outer[b].x - outer[a].x, outer[b].y - outer[a].y) * unit; };
            const double e0 = (side(0, 1) + side(2, 3)) / 2, e1 = (side(1, 2) + side(3, 0)) / 2;
            const int k = e0 >= e1 ? 0 : 1;   // premier point d'un grand côté
            const double wide = qMax(e0, e1), deep = qMin(e0, e1), dx = outer[k + 1].x - outer[k].x, dy = outer[k + 1].y - outer[k].y, l = qHypot(dx, dy);
            if (wide < 60 && qAbs(area / (wide * deep) - 1) < 0.15) {
                ArchPlan plan{wide, deep, top, qMin(0.34 * wide, 0.62 * top), qMin(0.62 * top, 0.62 * top)};
                std::copy(look.wall, look.wall + 3, plan.tint);
                QList<ModelVertex> body;
                buildArch(body, plan);
                pose(cell, body, c, {dx / l, dy / l}, unit, vertex);
                return true;
            }
        }

        // --- Tour de fer d'un seul tenant : le profil s'affine en courbe, et l'on voit à travers.
        if (style == S::Iron && !traits.part && bottom <= 0 && compact && top > 60) {
            const double profile[][2] = {{0, 1}, {0.06, 0.80}, {0.12, 0.64}, {0.175, 0.53}, {0.176, 0.57}, {0.195, 0.57}, {0.196, 0.50}, {0.27, 0.37}, {0.35, 0.285}, {0.351, 0.32}, {0.37, 0.32}, {0.371, 0.26}, {0.50, 0.175}, {0.65, 0.12}, {0.83, 0.085}, {0.831, 0.13}, {0.86, 0.13}, {0.861, 0.06}, {0.92, 0.04}, {1, 0.006}};
            QList<Level> levels{{rings, base}};
            for (const auto& p : profile) levels.append({scaled(rings, p[1]), top * p[0]});
            roof.roofing = false;
            roof.open = int(Lattice::Cross);
            std::copy(look.wall, look.wall + 3, roof.tint);
            loft(cell, levels, roof, look, seed, vertex);
            for (qsizetype i = 0; outer.size() <= 8 && i < outer.size(); ++i)   // arêtes pleines
                for (qsizetype s = 0; s + 1 < levels.size(); ++s) bar(cell, levels[s].rings.first()[i], levels[s].h, levels[s + 1].rings.first()[i], levels[s + 1].h, 0.9, 0.4, look.wall, 1, vertex);
            return true;
        }

        // --- Coupole seule, posée sur une église.
        if (form == RoofForm::Cupola) {
            if (!compact || tall < 1.2 * half) return false;
            cupola(cell, rings, bottom, top, look, seed, vertex);
            return true;
        }
        // --- Tranche mince d'une coupole ou d'un clocher découpés en anneaux par la carte : matière unie, une fenêtre y serait écrasée.
        const bool church = style == S::Basilica || style == S::Duomo;
        if (traits.part && bottom > 0 && tall < 2.6 && form == RoofForm::Auto) {
            const quint8* const tone = church && compact && outer.size() > 7 ? look.roof : look.wall;
            loft(cell, {{rings, bottom}, {rings, top}}, paint(tone), look, seed, vertex);
            lid(cell, rings, top, tone, 0.95, vertex);
            return true;
        }
        // --- Basilique d'un seul tenant : nef à toit bas et coupole à la croisée.
        if (church && form == RoofForm::Auto && !traits.part && bottom <= 0 && solid) {
            const bool slender = compact && tall > 4.5 * half;   // campanile
            if (slender) return false;
            if (compact && outer.size() >= 7) {   // baptistère, rotonde
                const double eaves = vague ? 1.5 * half : 0.72 * top, cap = vague ? 0.6 * half : 0.28 * top;
                shell(eaves);
                if (style == S::Duomo) { std::copy(look.wall, look.wall + 3, roof.tint); loft(cell, {{rings, eaves}, {scaled(rings, 0.05), eaves + cap}}, roof, look, seed, vertex); lid(cell, scaled(rings, 0.05), eaves + cap, look.wall, 1, vertex); }
                else domed(cell, rings, eaves, qMax(cap, 0.8 * half), false, roof, look, seed, vertex);
                return true;
            }
            double reach = 0;
            const RingPoint c = crossing(rings, reach);
            const double radius = qMin(0.90 * reach * unit, 27.0);
            const bool domedNave = half > 7 && area > 900, whole = !vague && top > 2.7 * half && top > 40;   // la hauteur donnée est celle de la croix
            const double nave = vague ? qMax(9.0, 1.75 * half) : whole && domedNave ? 0.36 * top : top;
            shell(nave);
            const double in = qMin(0.45 * half, 6.0);
            Rings ring = inset(in);
            if (!ring.isEmpty()) { roof.style = style; loft(cell, {{rings, nave}, {ring, nave + 0.42 * in}}, roof, look, seed, vertex); lid(cell, ring, nave + 0.42 * in, look.roof, 1, vertex); }
            else lid(cell, rings, nave, look.roof, 1, vertex);
            if (domedNave && style == S::Basilica) statues(cell, outer, nave, look, vertex);
            if (domedNave) cupola(cell, {domeRing(c, radius / unit, style == S::Duomo, outer)}, nave + 0.5, whole ? top : nave + (style == S::Duomo ? 2.65 : 3.3) * radius, look, seed, vertex);
            return true;
        }

        // --- Forme d'après la famille, si la carte ne dit rien.
        double rise = double(traits.rise);
        if (form == RoofForm::Auto) {
            if (traits.part || bottom > 0) return false;
            const bool slender = compact && tall > 5 * half;
            if (style == S::Palace && half > 3.5 && tall > 9) { form = RoofForm::Mansard; rise = qBound(3.0, 0.26 * tall, 8.0); }
            else if (style == S::Temple && half > 2 && tall > 6) { if (compact && outer.size() > 8) { form = RoofForm::Dome; rise = qMin(0.55 * half, 0.35 * tall); } else if (outer.size() == 4 && solid) { form = RoofForm::Gable; rise = qMin(0.30 * half, 0.25 * tall); } else return false; }
            else if ((style == S::Gothic || style == S::Church) && !slender && half > 2 && half < 28 && tall > 6) { form = RoofForm::Hip; rise = qMin(1.25 * qMin(half, 9.0), 0.40 * tall); }
            else if (style == S::Church && slender) { form = RoofForm::Spire; rise = 0.38 * tall; }
            else if (style == S::Islamic && compact && outer.size() > 8) { form = tall > 6 * half ? RoofForm::Spire : RoofForm::Dome; rise = form == RoofForm::Dome ? qMin(1.05 * half, 0.6 * tall) : 0.16 * tall; }
            else if (style == S::Islamic && solid && half > 6 && lon > -1 * kDeg) {   // salle de prière : bloc, tambour et coupole
                const double radius = qMin(0.54 * half, 17.0), drum = 0.55 * radius, block = tall > 14 ? qMax(0.48 * top, top - drum - 2.0 * radius) : top;
                shell(block);
                lid(cell, rings, block, look.wall, 0.92, vertex);
                const RingPoint c = middleOf(outer);
                QList<RingPoint> round;
                for (int k = 0; k < 32; ++k) round.append({c.x + qCos(k * kPi / 16) * radius / unit, c.y + qSin(k * kPi / 16) * radius / unit});
                loft(cell, {{{round}, block}, {{round}, block + drum}}, paint(look.wall), look, seed, vertex);
                domed(cell, {round}, block + drum, tall > 14 ? qMax(0.7 * radius, top - block - drum) : 0.95 * radius, place != Heritage::MiddleEast, roof, look, seed, vertex);
                return true;
            } else return false;
        }
        if (form == RoofForm::Flat) return false;
        if (!(rise > 0)) rise = form == RoofForm::Dome ? half : form == RoofForm::Onion ? 1.6 * half : form == RoofForm::Spire ? qMax(half, 0.35 * tall) : form == RoofForm::Mansard ? qMin(0.30 * tall, 6.0) : qMin(0.7 * half, 0.45 * tall);
        rise = qMin(rise, tall);
        const double eaves = top - rise;
        if (!solid && form != RoofForm::Mansard) form = RoofForm::Hip;
        shell(eaves);
        if (form == RoofForm::Dome || form == RoofForm::Onion) { domed(cell, rings, eaves, rise, form == RoofForm::Onion, roof, look, seed, vertex); return true; }
        if (form == RoofForm::Spire) { loft(cell, {{rings, eaves}, {scaled(rings, 0.004), top}}, roof, look, seed, vertex); return true; }
        if (form == RoofForm::Gable && outer.size() == 4) { ridged(cell, rings, eaves, rise, style == S::Temple ? 0.6 : 0.25, roof, wall, look, seed, vertex, true); return true; }
        if (style == S::Basilica && traits.part && bottom <= 0 && half > 7 && eaves > 25) statues(cell, outer, eaves, look, vertex);
        const double deep = form == RoofForm::Mansard ? qMin(0.42 * rise, 0.7 * half) : church ? qMin(half, 7.0) : half;
        Rings ring = inset(deep * 0.998);
        if (ring.isEmpty()) ring = inset(deep * 0.9);
        if (ring.isEmpty()) { lid(cell, rings, eaves, look.roof, 1, vertex); return true; }
        loft(cell, {{rings, eaves}, {ring, top}}, roof, look, seed, vertex);
        const quint8 zinc[3] = {138, 144, 148};
        lid(cell, ring, top, form == RoofForm::Mansard && style == S::Palace ? zinc : look.roof, 1, vertex);
        return true;
    }
    /** @brief Statues de pierre alignées sur le plus long mur : la façade d'une basilique. */
    template <class Make>
    void statues(Cell& cell, const QList<RingPoint>& ring, double h, const FacadeLook& look, const Make& vertex) const {
        const double unit = metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), 1) / extent;
        qsizetype b = 0;
        double longest = 0;
        for (qsizetype i = 0, j = ring.size() - 1; i < ring.size(); j = i++) { const double l = qHypot(ring[i].x - ring[j].x, ring[i].y - ring[j].y); if (l > longest) { longest = l; b = i; } }
        const RingPoint p = ring[(b + ring.size() - 1) % ring.size()], q = ring[b];
        const int count = qBound(0, qRound(longest * unit / double(facadeModel(look.style).bay)), 24);
        const double dx = (q.x - p.x) / longest, dy = (q.y - p.y) / longest, back = 0.7 / unit;
        const double profile[][2] = {{0, 0.75}, {0.10, 0.75}, {0.101, 0.52}, {0.35, 0.50}, {0.55, 0.40}, {0.72, 0.56}, {0.80, 0.42}, {0.84, 0.17}, {0.87, 0.26}, {0.95, 0.24}, {1, 0.03}};
        for (int k = 0; k <= count && count > 2; ++k) {
            const double t = qBound(1.0 / unit, longest * k / count, longest - 1.0 / unit);
            const RingPoint c{p.x + dx * t - dy * back, p.y + dy * t + dx * back};
            QList<Level> levels;
            for (const auto& f : profile) {
                QList<RingPoint> r;
                for (int a = 0; a < 8; ++a) { const double u = qCos(a * kPi / 4) * f[1] * 1.15 / unit, v = qSin(a * kPi / 4) * f[1] * 0.85 / unit; r.append({c.x + dx * u - dy * v, c.y + dy * u + dx * v}); }
                levels.append({{r}, h + 5.2 * f[0]});
            }
            Cover plain = paint(look.wall, 0.96);
            plain.smooth = true;
            loft(cell, levels, plain, look, 0, vertex);
        }
    }
    /** @brief Point le plus loin de tous les murs, et cette distance : la croisée d'une église en croix. */
    static RingPoint crossing(const Rings& rings, double& reach) {
        const QList<RingPoint>& r = rings.first();
        double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
        for (const RingPoint& p : r) { x0 = qMin(x0, p.x); x1 = qMax(x1, p.x); y0 = qMin(y0, p.y); y1 = qMax(y1, p.y); }
        RingPoint best{(x0 + x1) / 2, (y0 + y1) / 2};
        reach = 0;
        const auto clear = [&](const RingPoint& p) {
            double d = 1e300;
            for (const QList<RingPoint>& w : rings)
                for (qsizetype i = 0, j = w.size() - 1; i < w.size(); j = i++) {
                    const double dx = w[i].x - w[j].x, dy = w[i].y - w[j].y, l2 = dx * dx + dy * dy, t = l2 > 0 ? qBound(0.0, ((p.x - w[j].x) * dx + (p.y - w[j].y) * dy) / l2, 1.0) : 0;
                    d = qMin(d, qHypot(p.x - w[j].x - t * dx, p.y - w[j].y - t * dy));
                }
            return d;
        };
        double span = qMax(x1 - x0, y1 - y0) / 2;
        for (int pass = 0; pass < 4; ++pass, span /= 6) {
            const RingPoint c = best;
            for (int a = -12; a <= 12; ++a)
                for (int b = -12; b <= 12; ++b) {
                    const RingPoint p{c.x + a * span / 12, c.y + b * span / 12};
                    if (!contains(r, p)) continue;
                    const double d = clear(p);
                    if (d > reach) { reach = d; best = p; }
                }
        }
        return best;
    }
    /** @brief Contour d'une coupole : octogone aligné sur le plus long mur en Toscane, cercle ailleurs. */
    static QList<RingPoint> domeRing(const RingPoint& c, double radius, bool octagon, const QList<RingPoint>& host) {
        double angle = 0, longest = 0;
        for (qsizetype i = 0, j = host.size() - 1; i < host.size(); j = i++) { const double l = qHypot(host[i].x - host[j].x, host[i].y - host[j].y); if (l > longest) { longest = l; angle = qAtan2(host[i].y - host[j].y, host[i].x - host[j].x); } }
        const int n = octagon ? 8 : 32;
        QList<RingPoint> out;
        for (int k = 0; k < n; ++k) { const double a = angle + (k + 0.5) * 2 * kPi / n; out.append({c.x + radius * qCos(a), c.y + radius * qSin(a)}); }
        return out;
    }
    /**
     * @brief Coupole d'église : tambour, calotte à nervures, lanterne et croix.
     *
     * @details Proportions relevées sur Saint-Pierre de Rome et sur Santa Maria del Fiore, puis appliquées aux autres : le tambour prend 30 % ou 16 % de la hauteur
     * au-dessus de la nef, la calotte monte à 66 %, la lanterne finit.
     */
    template <class Make>
    void cupola(Cell& cell, const Rings& plan, double h0, double top, const FacadeLook& look, quint8 seed, const Make& vertex) const {
        const double unit = metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), 1) / extent, tall = top - h0;
        const bool tuscan = look.style == FacadeStyle::Duomo;
        const RingPoint c = middleOf(plan.first());
        const double radius = qHypot(plan.first()[0].x - c.x, plan.first()[0].y - c.y);   // unités
        const auto at = [&](double f) { return h0 + tall * f; };
        const Cover stoneTint = paint(look.wall);
        Cover roof, wall;
        roof.kind = Cover::Slope; roof.roofing = true; roof.converge = !tuscan; roof.smooth = true;
        wall.style = roof.style = isLandmark(look.style) ? look.style : FacadeStyle::Basilica;
        std::copy(look.roof, look.roof + 3, roof.tint);
        const auto storey = [&](double s, double f0, double f1, int bays) {   // étage percé de baies
            wall.drum = bays; wall.y0 = at(f0); wall.scale = tall * (f1 - f0); wall.shift = 0;
            loft(cell, {{scaled(plan, s), at(f0)}, {scaled(plan, s), at(f1)}}, wall, look, seed, vertex);
        };
        const auto belt = [&](double s, double f0, double f1) {   // anneau de pierre, fermé au-dessus
            loft(cell, {{scaled(plan, s), at(f0)}, {scaled(plan, s), at(f1)}}, stoneTint, look, seed, vertex);
            lid(cell, scaled(plan, s), at(f1), look.wall, 0.95, vertex);
        };
        const double spring = tuscan ? 0.165 : 0.30, crown = 0.657, wide = tuscan ? 0.985 : 0.90, neck = tuscan ? 0.13 : 0.14;
        if (tuscan) { storey(1, -0.04, 0.15, -1); belt(1.035, 0.15, spring); }
        else {
            belt(1.05, -0.03, 0.045);
            storey(0.92, 0.045, 0.23, 16);
            for (int k = 0; k < 16; ++k) {   // contreforts à colonnes du tambour
                const double a = k * kPi / 8, ux = qCos(a), uy = qSin(a), in = radius * 0.88, out_ = radius * 1.05, half = radius * 0.055;
                const Rings pier{{{c.x + ux * in + uy * half, c.y + uy * in - ux * half}, {c.x + ux * out_ + uy * half, c.y + uy * out_ - ux * half}, {c.x + ux * out_ - uy * half, c.y + uy * out_ + ux * half}, {c.x + ux * in - uy * half, c.y + uy * in + ux * half}}};
                loft(cell, {{pier, at(0.045)}, {pier, at(0.225)}}, stoneTint, look, seed, vertex);
            }
            belt(1.07, 0.22, 0.245);
            loft(cell, {{scaled(plan, 0.93), at(0.245)}, {scaled(plan, 0.93), at(spring - 0.01)}}, stoneTint, look, seed, vertex);
            belt(0.955, spring - 0.012, spring);
        }
        // Calotte : arc plus grand que le demi-cercle, donc légèrement brisé ; « en cinquième aigu » à Florence.
        const double bend = tuscan ? 1.6 : 1.14, end = neck / wide, high = qSqrt(bend * bend - (bend - 1 + end) * (bend - 1 + end));
        QList<Level> shell;
        for (int k = 0; k <= 12; ++k) { const double a = std::asin(high / bend) * k / 12, s = bend * qCos(a) - (bend - 1); shell.append({scaled(plan, wide * s), at(spring + (crown - spring) * bend * qSin(a) / high)}); }
        loft(cell, shell, roof, look, seed, vertex);
        const qsizetype n = plan.first().size(), ribs = tuscan ? n : 16;
        for (qsizetype k = 0; k < ribs; ++k)
            for (qsizetype s = 0; s + 1 < shell.size(); ++s) {
                const qsizetype i = k * n / ribs;
                bar(cell, shell[s].rings.first()[i], shell[s].h, shell[s + 1].rings.first()[i], shell[s + 1].h, radius * unit * (tuscan ? 0.060 : 0.050) * (1 - 0.45 * double(s) / 12), radius * unit * 0.028, look.wall, 1.0, vertex);
            }
        // Lanterne, cône, boule et croix.
        belt(neck * 1.25, crown - 0.005, crown + 0.02);
        storey(neck * 0.78, crown + 0.02, 0.84, 8);
        belt(neck * 1.0, 0.838, 0.855);
        loft(cell, {{scaled(plan, neck * 0.80), at(0.855)}, {scaled(plan, neck * 0.42), at(0.895)}, {scaled(plan, neck * 0.10), at(0.945)}}, tuscan ? stoneTint : paint(look.roof), look, seed, vertex);
        const quint8 gold[3] = {206, 160, 66};
        const double ball = qMax(0.35, radius * unit * 0.045), mid = at(0.945) + ball * 0.8;
        QList<Level> globe;
        for (int k = 0; k <= 6; ++k) globe.append({scaled(plan, qMax(0.02, qSin(k * kPi / 6)) * ball / (radius * unit)), mid - ball * qCos(k * kPi / 6)});
        Cover gilt = paint(gold);
        gilt.smooth = true;
        loft(cell, globe, gilt, look, seed, vertex);
        const double arm = (top - mid - ball) * 0.32 / unit, low = mid + ball * 0.8, thin = qMax(0.18, ball * 0.22);
        const Rings post = scaled(plan, thin / 2 / (radius * unit));
        loft(cell, {{post, low}, {post, top}}, gilt, look, seed, vertex);
        bar(cell, {c.x - arm, c.y}, low + (top - low) * 0.62 + 0.3, {c.x + arm, c.y}, low + (top - low) * 0.62 + 0.3, thin, thin * 0.2, gold, 1, vertex);
    }

    /** @brief Coupole, ou bulbe si @p onion. */
    template <class Make>
    void domed(Cell& cell, const Rings& rings, double h, double rise, bool onion, Cover roof, const FacadeLook& look, quint8 seed, const Make& vertex) const {
        QList<Level> levels;
        if (onion) { const double p[][2] = {{0, 0.94}, {0.08, 1.05}, {0.18, 1.12}, {0.30, 1.12}, {0.42, 1.02}, {0.54, 0.84}, {0.65, 0.62}, {0.76, 0.39}, {0.87, 0.18}, {1, 0.01}}; for (const auto& q : p) levels.append({scaled(rings, q[1]), h + rise * q[0]}); }
        else for (int k = 0; k <= 10; ++k) levels.append({scaled(rings, qMax(0.01, qCos(k * kPi / 20))), h + rise * qSin(k * kPi / 20)});
        roof.converge = roof.smooth = true;
        loft(cell, levels, roof, look, seed, vertex);
        const quint8 gold[3] = {206, 160, 66};
        finial(cell, middleOf(rings.first()), h + rise * 0.99, rise * 0.22, rise * 0.03 + 0.08, gold, look, vertex);
    }
    /** @brief Voûte longue au profil arrondi. */
    template <class Make>
    bool vaulted(Cell& cell, const Rings& rings, double half, double h, double rise, Cover roof, const FacadeLook& look, quint8 seed, const Make& vertex) const {
        const double unit = metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), 1) / extent;
        QList<Level> levels;
        for (int k = 0; k <= 5; ++k) { Rings r; if (offset(rings, -half * 0.997 * (1 - qCos(k * kPi / 10)) / unit, r)) levels.append({r, h + rise * qSin(k * kPi / 10)}); }
        roof.smooth = true;
        if (levels.size() > 1) loft(cell, levels, roof, look, seed, vertex);
        if (!levels.isEmpty()) lid(cell, levels.last().rings, levels.last().h, look.roof, 1, vertex);
        return true;
    }
    /** @brief Toit à deux pans sur un quadrilatère, faîte dans la longueur ; pignons fermés par un fronton si @p gables. */
    template <class Make>
    void ridged(Cell& cell, const Rings& rings, double h, double rise, double over, const Cover& roof, Cover wall, const FacadeLook& look, quint8 seed, const Make& vertex, bool gables) const {
        const double unit = metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), 1) / extent;
        const QList<RingPoint>& r = rings.first();
        const int k = qHypot(r[1].x - r[0].x, r[1].y - r[0].y) < qHypot(r[2].x - r[1].x, r[2].y - r[1].y) ? 0 : 1;   // petit côté : du point k au suivant
        const RingPoint a = r[k], b = r[k + 1], c = r[(k + 2) % 4], d = r[(k + 3) % 4], m{(a.x + b.x) / 2, (a.y + b.y) / 2}, n{(c.x + d.x) / 2, (c.y + d.y) / 2};
        const double l = qHypot(n.x - m.x, n.y - m.y), ex = (n.x - m.x) / l * over / unit, ey = (n.y - m.y) / l * over / unit;
        const FacadeModel& model = facadeModel(roof.style);
        const auto pane = [&](RingPoint p, RingPoint q, RingPoint top1, RingPoint top0) {   // p, q : égout ; top0 au-dessus de p
            const double dx = q.x - p.x, dy = q.y - p.y, w = qHypot(dx, dy), run = qAbs((top0.x - p.x) * dy - (top0.y - p.y) * dx) / w * unit, s = qHypot(run, rise), drop = over * rise / run;
            const double ox = dy / w, oy = -dx / w;
            const double sx = dx / w * over / unit, sy = dy / w * over / unit;
            const RingPoint pe{p.x - sx + ox * over / unit, p.y - sy + oy * over / unit}, qe{q.x + sx + ox * over / unit, q.y + sy + oy * over / unit};
            const auto at = [&](const RingPoint& g, double hh, double u, double v) {
                BuildingVertex o = vertex(g, ox * rise / s, -oy * rise / s, run / s, hh);
                o.look[0] = quint8(int(roof.style) + 1); o.look[1] = o.look[2] = 250; o.look[3] = RoofFacade;
                std::copy(roof.tint, roof.tint + 3, o.tint);
                o.cell[0] = float(u / double(model.bay) + 64); o.cell[1] = float(v / double(model.storey));
                return o;
            };
            const double length = w * unit + 2 * over, slope = s * (1 + over / run);
            const BuildingVertex A = at(pe, h - drop + 0.12, 0, 0), B = at(qe, h - drop + 0.12, length, 0), C = at(top1, h + rise + 0.12, length, slope), D = at(top0, h + rise + 0.12, 0, slope);
            for (const BuildingVertex& v : {A, B, D, B, C, D}) cell.append(v);
        };
        const RingPoint m2{m.x - ex, m.y - ey}, n2{n.x + ex, n.y + ey};
        pane(b, c, n2, m2);
        pane(d, a, m2, n2);
        bar(cell, m2, h + rise, n2, h + rise, 0.35, 0.28, look.roof, 0.9, vertex);
        if (!gables) return;
        const auto end = [&](const RingPoint& p, const RingPoint& q, const RingPoint& t) {
            const double dx = q.x - p.x, dy = q.y - p.y, w = qHypot(dx, dy);
            const RingPoint g[3] = {p, q, t};
            for (int i = 0; i < 3; ++i) {
                BuildingVertex v = vertex(g[i], dy / w, dx / w, 0, i == 2 ? h + rise : h);
                v.look[0] = quint8(int(wall.style) + 1); v.look[1] = 250; v.look[2] = 1; v.look[3] = BlankFacade;
                std::copy(look.wall, look.wall + 3, v.tint); v.tint[3] = seed;
                v.cell[0] = float((i == 0 ? 0 : i == 1 ? 1 : 0.5) * w * unit / double(facadeModel(wall.style).bay));
                v.cell[1] = float(1.1 + (i == 2 ? rise : 0) / double(facadeModel(wall.style).storey));
                cell.append(v);
            }
        };
        end(a, b, m);
        end(c, d, n);
    }

    /**
     * @brief Ajoute un polygone extrudé.
     *
     * @details Un bâtiment coupé par le bord figure dans deux tuiles : seuls les morceaux centrés dans celle-ci sont gardés. Pose
     * ensuite le toit, découpé en triangles, puis un mur par côté. Les contours extérieurs sont horaires et les trous
     * antihoraires, donc la matière est toujours à droite et la normale sortante à gauche. Les murs descendent un peu sous le
     * sol.
     *
     * @param shape contour horaire, puis trous antihoraires, et hauteurs
     * @param fix amélioration tirée de photos de rue, ou nullptr
     */
    void add(const BuildingOutline& shape, const BuildingFix* fix) {
        const QList<QList<RingPoint>>& rings = shape.rings;
        double top = fix ? fix->top : shape.top;
        const double bottom = shape.bottom;
        const QList<RingPoint>& outer = rings.first();
        double x0 = outer[0].x, x1 = x0, y0 = outer[0].y, y1 = y0;
        for (const RingPoint& p : outer) { x0 = qMin(x0, p.x); x1 = qMax(x1, p.x); y0 = qMin(y0, p.y); y1 = qMax(y1, p.y); }
        const double cx = (x0 + x1) / 2 / extent, cy = (y0 + y1) / 2 / extent;
        if (cx < 0 || cx >= 1 || cy < 0 || cy >= 1) return;
        const int side = 1 << (kBuildingCell - id.z);
        Cell& cell = cells[int(cy * side) * side + int(cx * side)];

        const float index = float(out.feet.size());
        const auto geo = [&](const RingPoint& p, double& lat, double& lon) {
            lat = tileLat(id.y + p.y / extent, id.z);
            lon = tileLon(id.x + p.x / extent, id.z);
        };
        const ModelSite* const site = shape.traits.model > 0 && shape.traits.model <= modelSites().size() ? &modelSites()[shape.traits.model - 1] : nullptr;
        const double turn = site ? site->bearing * kDeg : 0, metre = site ? 1 / (metersPerPixel(id.z, site->lat * kDeg, 1) / extent) : 1;   // unités par mètre
        const RingPoint origin = site ? RingPoint{(lonToTile(site->lon * kDeg, id.z) - id.x) * extent, (latToTile(site->lat * kDeg, id.z) - id.y) * extent} : RingPoint{};
        const RingPoint side_{qCos(turn), qSin(turn)};   // axe x du modèle, sur la tuile
        BuildingFoot foot;
        for (int k = 0; k < BuildingFoot::kPoints; ++k)
            if (site) { const double x = site->feet[k][0] * metre, y = site->feet[k][1] * metre; geo({origin.x + x * side_.x + y * side_.y, origin.y + x * side_.y - y * side_.x}, foot.lat[k], foot.lon[k]); }
            else geo(outer[outer.size() * k / BuildingFoot::kPoints], foot.lat[k], foot.lon[k]);
        out.feet.append(foot);
        out.outlines.append(shape);

        // Aspect : attributs, lieu, emprise et hauteur. La couleur d'une façade photographiée est étendue aux murs que personne n'a vus.
        const double unit = metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), 1) / extent;
        const quint32 draw = quint32(qRound(outer[0].x)) * 73856093u ^ quint32(qRound(outer[0].y)) * 19349663u ^ (quint32(id.x) * 83492791u + quint32(id.y));
        const quint8 seed = quint8((draw * 2654435761u) >> 24);
        BuildingTraits traits = shape.traits;
        const double midLat = tileLat(id.y + cy, id.z), midLon = tileLon(id.x + cx, id.z), ground = qAbs(area2(outer)) / 2 * unit * unit;
        if (traits.use != BuildingUse::Home && traits.use != BuildingUse::Farm)
            if (const LandmarkSite* known = knownLandmark(midLat, midLon, top, ground)) {
                if (traits.landmark == Landmark::None || known->glass) traits.landmark = known->kind;
                traits.glass = traits.glass || known->glass;
                for (int k = 0; k < 3; ++k) {
                    if (known->wall && traits.landmark == known->kind) traits.color[k] = quint8(known->wall >> (16 - 8 * k));
                    if (known->roof && traits.landmark == known->kind) traits.roofColor[k] = quint8(known->roof >> (16 - 8 * k));
                }
            }
        if (traits.glass) { traits.color[0] = 205; traits.color[1] = 212; traits.color[2] = 216; }
        FacadeLook look = chooseFacade(traits, foot.lat[0], foot.lon[0], qAbs(area2(outer)) / 2 * unit * unit, top - (bottom > 0 ? bottom : 0), draw);
        if (bottom > 0) look.storeys = qBound(1, qRound(top / double(facadeModel(look.style).storey)), 250);   // les étages se comptent depuis le sol
        if (fix && !fix->photos.isEmpty()) averageColor(fix->photos, look.wall);
        int main = -1;   // porte d'entrée : sur le plus long mur libre
        double longest = 0;
        for (qsizetype i = 0, j = outer.size() - 1; i < outer.size(); j = i++) {
            const double l = qHypot(outer[i].x - outer[j].x, outer[i].y - outer[j].y);
            if (l > longest && !shared.contains(sideKey(outer[j], outer[i]))) { longest = l; main = int(i); }
        }
        const QList<Run> runs = isLandmark(look.style) ? runsOf(rings) : QList<Run>();
        if (!runs.isEmpty()) {   // portail d'un monument : sur le plus long pan du contour extérieur
            longest = 0;
            for (qsizetype i = 0; i < outer.size(); ++i) if (runs[i].length > longest) { longest = runs[i].length; main = runs[i].id; }
        }
        if (bottom > 0) main = -1;

        const auto place = [&](double v) { return quint16(qRound(qBound(0.0, (v / extent + 0.5) / 2, 1.0) * 65535)); };
        const auto vertex = [&](const RingPoint& p, double east, double north, double up, double height) {
            double lat = 0, lon = 0;
            geo(p, lat, lon);
            const Vec3d q = toEcef({lat, lon, 0}) - out.center;
            return BuildingVertex{{float(q.x), float(q.y), float(q.z)},
                                  {qint8(qRound(east * 127)), qint8(qRound(north * 127)), qint8(qRound(up * 127)), 0}, float(height), index, {place(p.x), place(p.y)}, {0, 0, 0}, {0, 0}, {0, 0, 0, 0}, {look.roof[0], look.roof[1], look.roof[2], seed}};
        };
        if (site) {
            QList<ModelVertex> body;
            site->build(body);
            const qsizetype from = cell.size();
            pose(cell, body, origin, side_, 1 / metre, vertex);
            if (site->posts) {   // l'ouvrage épouse le relief : chaque sommet suit le sol de son propre point d'appui
                const int first = int(out.anchors.size());
                for (const QList<double>& p : site->posts()) {
                    BuildingFoot f;
                    for (int k = 0; k < BuildingFoot::kPoints; ++k) { const double x = p[0] * metre, y = p[1] * metre; geo({origin.x + x * side_.x + y * side_.y, origin.y + x * side_.y - y * side_.x}, f.lat[k], f.lon[k]); }
                    out.anchors.append(f);
                }
                for (qsizetype i = 0; i < body.size(); ++i) if (body[i].post >= 0) cell[from + i].index = float(-1 - first - body[i].post);
            }
            return;
        }
        if (shape.traits.quay || shape.traits.lighthouse) {   // port : construit en mètres autour de son centre
            const RingPoint middle{(x0 + x1) / 2, (y0 + y1) / 2};
            QList<ModelVertex> body;
            if (shape.traits.lighthouse) {
                TowerPlan plan;
                plan.height = top;
                buildLighthouse(body, plan);
                Beacon b = shape.beacon;
                double la = 0, lo = 0;
                geo(middle, la, lo);
                b.lat = la / kDeg; b.lon = lo / kDeg;
                b.lamp = float(lampHeight(plan));
                out.beacons.append(b);
            } else {
                QList<RingPoint> metres;
                for (const RingPoint& p : outer) metres.append({(p.x - middle.x) * unit, (middle.y - p.y) * unit});
                buildQuay(metres, Quay(shape.traits.quay), body);
            }
            pose(cell, body, middle, {1, 0}, unit, vertex);
            return;
        }
        const double base = bottom > 0 ? bottom : -kFoundation;
        // Un toit mesuré l'emporte, sauf s'il ne peut pas être vrai : verre traversé par le laser, intérieur d'une ruine.
        const bool shaped = isLandmark(look.style) || traits.arch || look.style == FacadeStyle::Church || traits.form != RoofForm::Auto, open = look.style == FacadeStyle::Ruin || look.style == FacadeStyle::Pyramid;
        if (shaped && (!shape.roof || open) && !(fix && !fix->photos.isEmpty()) && monument(cell, shape, traits, look, top, seed, midLat, midLon, vertex)) return;
        if (shape.roof) { measured(cell, shape, fix, base, look, seed, main, runs, vertex); return; }
        const QList<int> corners = fix && fix->gable >= 0 && rings.size() == 1 ? ringCorners(outer) : QList<int>();
        const bool pitched = corners.size() == 4 && gabled(cell, outer, corners, *fix, look, seed, vertex);
        if (!pitched)
            for (const RingPoint& p : triangulate(rings)) cell.append(vertex(p, 0, 0, 1, top));
        int wall = -1;
        for (const QList<RingPoint>& r : rings)
            for (qsizetype i = 0, j = r.size() - 1; i < r.size(); j = i++) {
                ++wall;
                const double dx = r[i].x - r[j].x, dy = r[i].y - r[j].y, l = qHypot(dx, dy);
                if (!(l > 0)) continue;
                const Run* const run = runs.isEmpty() ? nullptr : &runs[wall];
                BuildingVertex a = vertex(r[j], run ? run->before[0] : dy / l, run ? run->before[1] : dx / l, 0, base), b = vertex(r[i], run ? run->after[0] : dy / l, run ? run->after[1] : dx / l, 0, base);
                BuildingVertex c = a, d = b;
                c.height = d.height = float(top);
                const Skin skin = run ? monumentSkin(look, *run, l, unit, top, run->id == main, seed) : skinOf(look, r[j], r[i], unit, top, wall == main, seed);
                skin.dress(a, 0); skin.dress(b, 1); skin.dress(c, 0); skin.dress(d, 1);
                if (fix)
                    for (const BuildingFix::Photo& p : fix->photos) {
                        if (p.wall != wall) continue;
                        // La photo couvre le mur du sol au sommet ; le prolongement sous le sol répète sa dernière ligne.
                        const float full = float(top + (pitched && wall == fix->gable ? fix->ridge : 0.0)), image = float(p.image + 1);
                        BuildingVertex* const ends[] = {&a, &b, &c, &d};
                        for (int k = 0; k < 4; ++k) { ends[k]->wall[0] = float(k & 1); ends[k]->wall[1] = ends[k]->height / full; ends[k]->wall[2] = image; }
                    }
                for (const BuildingVertex& v : {a, b, c, b, d, c}) cell.append(v);
            }
    }

    /** @brief Couleur médiane des photos d'un bâtiment : elle ignore fenêtres sombres et reflets. */
    void averageColor(const QList<BuildingFix::Photo>& photos, quint8 wall[3]) const {
        QList<int> v[3];
        for (const BuildingFix::Photo& p : photos) {
            const QByteArray image = out.facades.value(p.image);
            for (qsizetype i = 0; i + 3 < image.size(); i += 4 * 61) {
                const uchar* c = reinterpret_cast<const uchar*>(image.constData()) + i;
                if (c[3] > 200 && c[0] + c[1] + c[2] > 240) for (int k = 0; k < 3; ++k) v[k].append(c[k]);
            }
        }
        if (v[0].size() < 50) return;
        for (int k = 0; k < 3; ++k) { std::nth_element(v[k].begin(), v[k].begin() + v[k].size() / 2, v[k].end()); wall[k] = quint8(v[k][v[k].size() / 2]); }
    }

    /**
     * @brief Ajoute un élément, qui peut réunir plusieurs polygones.
     *
     * @details Un contour de même sens que le premier commence un polygone, un contour de sens opposé est un trou du précédent.
     * Certains producteurs inversent la convention : tout est retourné si le premier contour n'est pas horaire.
     *
     * @param rings contours de l'élément
     * @param top hauteur du toit (m)
     * @param bottom hauteur du bas (m)
     * @param uncertainty écart type de la hauteur (m)
     * @param traits usage, matériaux et date
     * @param[in,out] list bâtiments à construire ; ils ne le sont qu'une fois tous les côtés connus
     */
    void feature(QList<QList<RingPoint>>& rings, double top, double bottom, double uncertainty, const BuildingTraits& traits, QList<BuildingOutline>& list) {
        QList<QList<RingPoint>> polygon;
        const bool flip = !rings.isEmpty() && area2(rings.first()) < 0;
        for (QList<RingPoint>& r : rings) {
            if (flip) std::reverse(r.begin(), r.end());
            const double a = area2(r);
            if (qFabs(a) < 2) continue;   // plus petit qu'une unité de la tuile
            if (a > 0) {
                if (!polygon.isEmpty()) list.append(BuildingOutline{polygon, top, bottom, uncertainty, {}, traits});
                polygon = {};
            } else if (polygon.isEmpty()) continue;
            polygon.append(r);
        }
        if (!polygon.isEmpty()) list.append(BuildingOutline{polygon, top, bottom, uncertainty, {}, traits});
    }
};

/**
 * @brief Ajoute la pyramide du Louvre si la carte ne la donne pas : elle manque souvent aux couches de bâtiments.
 *
 * @details Base de 35,4 m et hauteur de 21,6 m, dans l'axe du palais ; cotes et position de mémoire, à vérifier.
 */
void addGlassPyramid(const TileId& id, double extent, QList<BuildingOutline>& list) {
    constexpr double kLat = 48.86102 * kDeg, kLon = 2.33587 * kDeg, kSide = 35.4, kTurn = 26 * kDeg;
    const double x = (lonToTile(kLon, id.z) - id.x) * extent, y = (latToTile(kLat, id.z) - id.y) * extent, unit = metersPerPixel(id.z, kLat, 1) / extent;
    if (x < 0 || y < 0 || x >= extent || y >= extent || list.isEmpty()) return;
    for (const BuildingOutline& o : std::as_const(list)) {
        RingPoint c;
        for (const RingPoint& p : o.rings.first()) { c.x += p.x / double(o.rings.first().size()); c.y += p.y / double(o.rings.first().size()); }
        const double area = qAbs(area2(o.rings.first())) / 2 * unit * unit;
        if (qHypot(c.x - x, c.y - y) * unit < 14 && area > 500 && area < 2500) return;
    }
    BuildingOutline o;
    QList<RingPoint> ring;
    for (int k = 0; k < 4; ++k) { const double a = kTurn + (k * 90 - 135) * kDeg; ring.append({x + qCos(a) * kSide / qSqrt(2.0) / unit, y + qSin(a) * kSide / qSqrt(2.0) / unit}); }
    o.rings = {ring};
    o.top = 21.6;
    o.uncertainty = 1;
    o.traits.landmark = Landmark::Pyramid;
    o.traits.glass = true;
    list.append(o);
}

/**
 * @brief Marque comme parties les volumes d'un même édifice découpé par la carte : ceux qui flottent, et ceux qui les portent.
 *
 * @details Une partie ne reçoit pas de coupole ni de combles déduits : ils sont censés être dessinés par ses voisines.
 */
void markParts(QList<BuildingOutline>& list) {
    for (qsizetype i = 0; i < list.size(); ++i) {
        if (list[i].bottom < 0.5 || list[i].rings.isEmpty()) continue;
        list[i].traits.part = true;
        const RingPoint c = Builder::middleOf(list[i].rings.first());
        for (BuildingOutline& o : list) if (o.bottom < 0.5 && !o.rings.isEmpty() && contains(o.rings.first(), c)) o.traits.part = true;
    }
}
/**
 * @brief Pose les grandes coupoles connues sur leur église.
 *
 * @details Les volumes ronds que la carte empile à cet endroit sont remplacés. Sans eux, le centre est ramené à la croisée de l'église. L'église redescend à la hauteur de sa nef si la carte lui
 * donne celle de la croix. Rien n'est ajouté sans église dessous, ni sur un toit mesuré par LiDAR.
 */
void addDomes(const TileId& id, double extent, QList<BuildingOutline>& list) {
    int count = 0;
    const DomeSite* const sites = domeSites(count);
    for (qsizetype i = list.size() - 1; i >= 0; --i) if (list[i].traits.added) list.removeAt(i);
    for (int k = 0; k < count; ++k) {
        const DomeSite& s = sites[k];
        const double unit = metersPerPixel(id.z, s.lat * kDeg, 1) / extent, radius = s.radius / unit;
        RingPoint c{(lonToTile(s.lon * kDeg, id.z) - id.x) * extent, (latToTile(s.lat * kDeg, id.z) - id.y) * extent};
        if (c.x < 0 || c.y < 0 || c.x >= extent || c.y >= extent) continue;
        // Volumes ronds déjà présents : tambour, calotte, lanterne.
        double widest = 0;
        const auto stacked = [&](const BuildingOutline& o, double& size) {
            const QList<RingPoint>& r = o.rings.first();
            const RingPoint m = Builder::middleOf(r);
            size = qSqrt(qAbs(area2(r)) / 2 / kPi);
            return qHypot(m.x - c.x, m.y - c.y) < 1.1 * radius && size < 1.35 * radius && o.top > 1.12 * s.nave;
        };
        RingPoint found = c;
        for (const BuildingOutline& o : std::as_const(list)) { double size = 0; if (stacked(o, size) && size > widest && size > 0.5 * radius) { widest = size; found = Builder::middleOf(o.rings.first()); } }
        const BuildingOutline* host = nullptr;
        double most = 0;
        for (const BuildingOutline& o : std::as_const(list)) { double size = 0; const double a = qAbs(area2(o.rings.first())) / 2; if (a > most && a > kPi * radius * radius * 0.8 && !stacked(o, size) && contains(o.rings.first(), found)) { most = a; host = &o; } }
        if ((!host && widest <= 0) || (host && host->roof)) continue;
        if (widest > 0) c = found;
        else {
            double reach = 0;
            const RingPoint cross = Builder::crossing(host->rings, reach);
            if (reach > 0.5 * radius && reach < 2 * radius && qHypot(cross.x - c.x, cross.y - c.y) * unit < 40) c = cross;
        }
        const QList<RingPoint> line = host ? host->rings.first() : QList<RingPoint>();
        for (qsizetype i = list.size() - 1; i >= 0; --i) {
            BuildingOutline& o = list[i];
            double size = 0;
            if (stacked(o, size)) { list.removeAt(i); continue; }
            if (!contains(o.rings.first(), c)) continue;
            o.traits.part = true;
            if (o.bottom < 0.5 && (o.top > 1.12 * s.nave || o.top < 0.4 * s.nave)) { o.top = s.nave; o.uncertainty = 1; }
            if (o.bottom < 0.5 && o.traits.form == RoofForm::Auto) { o.traits.form = RoofForm::Hip; o.traits.rise = 2.8f; }
        }
        BuildingOutline dome;
        dome.rings = {Builder::domeRing(c, radius, s.kind == Landmark::Duomo, line)};
        dome.bottom = s.nave - 1;
        dome.top = s.top;
        dome.uncertainty = 1;
        dome.traits.landmark = s.kind;
        dome.traits.form = RoofForm::Cupola;
        dome.traits.part = dome.traits.added = true;
        for (int q = 0; q < 3; ++q) { if (s.wall) dome.traits.color[q] = quint8(s.wall >> (16 - 8 * q)); if (s.roof) dome.traits.roofColor[q] = quint8(s.roof >> (16 - 8 * q)); }
        list.append(dome);
    }
}

/**
 * @brief Pose les monuments et les ponts ajourés dont le centre est dans la tuile, à la place des volumes pleins de la carte.
 *
 * @details Tout ce qui est centré dans l'emprise d'un monument est retiré. Sous un pont, seuls partent les volumes du pont lui-même : ceux qui flottent ou qui atteignent le tablier ; un bâtiment
 * plus bas reste. Refaire l'opération sur une liste déjà traitée donne le même résultat.
 */
void addModels(const TileId& id, double extent, QList<BuildingOutline>& list) {
    for (qsizetype i = list.size() - 1; i >= 0; --i) if (list[i].traits.model) list.removeAt(i);
    const QList<ModelSite>& all = modelSites();
    for (qsizetype k = 0; k < all.size(); ++k) {
        const ModelSite& s = all[k];
        const double unit = metersPerPixel(id.z, s.lat * kDeg, 1) / extent, turn = s.bearing * kDeg;
        const RingPoint c{(lonToTile(s.lon * kDeg, id.z) - id.x) * extent, (latToTile(s.lat * kDeg, id.z) - id.y) * extent}, side{qCos(turn), qSin(turn)};
        if (c.x < 0 || c.y < 0 || c.x >= extent || c.y >= extent) continue;
        const auto place = [&](double x, double y) { return RingPoint{c.x + (x * side.x + y * side.y) / unit, c.y + (x * side.y - y * side.x) / unit}; };
        const double w = s.width / 2, l = s.length / 2;
        const QList<RingPoint> ring{place(-w, l), place(w, l), place(w, -l), place(-w, -l)};
        for (qsizetype i = list.size() - 1; i >= 0; --i) {
            const BuildingOutline& o = list[i];
            if (o.rings.isEmpty() || o.rings.first().isEmpty()) continue;
            if (contains(ring, Builder::middleOf(o.rings.first())) && (s.deck <= 0 || o.bottom > 3 || o.top > 0.9 * s.deck)) list.removeAt(i);
        }
        BuildingOutline o;
        o.rings = {ring};
        o.top = s.top;
        o.uncertainty = 1;
        o.traits.model = qint8(k + 1);
        list.append(o);
    }
}
/** @brief Vrai si une tuile ne contient que des ouvrages ajoutés. */
bool onlyModels(const QList<BuildingOutline>& list) {
    return !list.isEmpty() && std::all_of(list.begin(), list.end(), [](const BuildingOutline& o) { return o.traits.model != 0; });
}

/**
 * @brief Construit les bâtiments d'une couche de la tuile.
 *
 * @details Premier passage : noms des attributs, valeurs et étendue, qui peuvent suivre les éléments. Second passage : chaque
 * élément. La hauteur vient de son attribut, sinon du nombre d'étages, sinon d'une valeur par défaut.
 *
 * @param layer message de la couche
 * @param id tuile
 * @param schema noms des attributs
 * @param[in,out] out résultat
 * @param[in,out] cells sommets par cellule
 * @return faux si la couche est illisible
 */
bool readLayer(const Pbf& layer, const TileId& id, const BuildingSchema& schema, BuildingMesh& out, QList<Cell>& cells) {
    enum Role { None, Height, MinHeight, Floors, Hidden, Year, Usage, Nature, Walls, Roofs, Shade, kRoles };
    QList<int> roles;
    QList<double> values;
    QList<QByteArray> texts;
    double extent = 4096;
    for (Pbf l = layer; l.next();) {
        if (l.field == 3 && l.wire == 2) {
            const Pbf k = l.bytes();
            roles.append(k.is(schema.height) ? Height : k.is(schema.minHeight) ? MinHeight : k.is(schema.floors) ? Floors : k.is(schema.hidden) ? Hidden : k.is(schema.year) ? Year : k.is(schema.usage) ? Usage
                         : k.is(schema.nature) ? Nature : k.is(schema.walls) ? Walls : k.is(schema.roofs) ? Roofs : k.is(schema.color) ? Shade : None);
        } else if (l.field == 4 && l.wire == 2) { const Pbf v = l.bytes(); values.append(number(v)); texts.append(text(v)); }
        else if (l.field == 5 && l.wire == 0) extent = double(l.varint());
        else l.skip();
        if (l.bad) return false;
    }
    if (!(extent >= 1 && extent <= 1e6)) return false;
    out.extent = extent;
    Builder builder{id, extent, out, cells};
    QList<BuildingOutline> list;
    for (Pbf l = layer; l.next();) {
        if (l.field != 2 || l.wire != 2) { l.skip(); continue; }
        double found[kRoles] = {};
        QByteArray words[kRoles];
        int kind = 0;
        QList<QList<RingPoint>> rings;
        for (Pbf f = l.bytes(); f.next();) {
            if (f.field == 2 && f.wire == 2) {
                for (Pbf t = f.bytes(); !t.bad && t.p < t.end;) {
                    const quint64 k = t.varint(), v = t.varint();
                    if (!t.bad && k < quint64(roles.size()) && v < quint64(values.size())) { const int role = roles[qsizetype(k)]; found[role] = values[qsizetype(v)]; words[role] = texts[qsizetype(v)]; }
                }
            } else if (f.field == 3 && f.wire == 0) kind = int(f.varint());
            else if (f.field == 4 && f.wire == 2) { if (!readRings(f.bytes(), rings)) rings = {}; }
            else f.skip();
        }
        if (kind != 3 || found[Hidden] != 0) continue;
        const double height = found[Height] > 0 ? found[Height] : found[Floors] > 0 ? found[Floors] * kFloorHeight : kDefaultHeight;
        const double top = qBound(1.0, height, 1000.0);
        BuildingTraits traits;
        traits.use = buildingUse(words[Usage], words[Nature]);
        traits.wall = wallMaterial(words[Walls]);
        traits.roof = roofMaterial(words[Roofs]);
        traits.year = qint16(found[Year] >= 1000 && found[Year] <= 2100 ? found[Year] : 0);
        traits.floors = qint16(qBound(0.0, found[Floors], 200.0));
        readColor(words[Shade], traits.color);
        traits.arch = words[Nature] == QByteArray("Arc de triomphe");
        builder.feature(rings, top, qBound(0.0, found[MinHeight], top - 0.5), found[Height] > 0 ? 1.0 : found[Floors] > 0 ? 2.0 : 10.0, traits, list);
    }
    addGlassPyramid(id, extent, list);
    markParts(list);
    addDomes(id, extent, list);
    addModels(id, extent, list);
    for (const BuildingOutline& o : std::as_const(list)) builder.noteSides(o);
    for (const BuildingOutline& o : std::as_const(list)) builder.add(o, nullptr);
    return true;
}


/** @brief Vrai si un point est dans un contour, par le nombre de côtés croisés. */
bool contains(const QList<RingPoint>& ring, const RingPoint& point) {
    bool inside = false;
    for (qsizetype i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
        const RingPoint& a = ring[i];
        const RingPoint& b = ring[j];
        if (((a.y > point.y) != (b.y > point.y)) &&
            point.x < (b.x - a.x) * (point.y - a.y) / (b.y - a.y) + a.x) inside = !inside;
    }
    return inside;
}

/** @brief Valeur d'un attribut OSM, en minuscules. */
QString tag(const QJsonObject& tags, const char* key) { return tags.value(QLatin1String(key)).toString().trimmed().toLower(); }
/** @brief Vrai si un texte contient l'un des mots. */
bool anyOf(const QString& text, std::initializer_list<const char*> words) {
    for (const char* w : words) if (text.contains(QString::fromUtf8(w))) return true;
    return false;
}
/**
 * @brief Architecture d'un monument d'après ses attributs OSM.
 *
 * @details Dans l'ordre : l'architecture écrite, les ruines et pyramides, la religion, l'usage du bâtiment, puis des noms sans équivoque. L'aire culturelle tranche ce qui change d'un pays à l'autre :
 * un palais, un château ou un temple. Un doute rend None : l'édifice garde sa famille générale.
 */
Landmark landmarkOf(const QJsonObject& tags, double lat, double lon) {
    const Heritage place = heritageOf(lat, lon);
    const QString architecture = tag(tags, "building:architecture"), building = tag(tags, "building"), historic = tag(tags, "historic"), religion = tag(tags, "religion"), civilization = tag(tags, "historic:civilization"),
                  castle = tag(tags, "castle_type"), start = tag(tags, "start_date");
    const QString names = tag(tags, "name") + QLatin1Char('|') + tag(tags, "name:en") + QLatin1Char('|') + tag(tags, "name:fr");
    int year = 0;   // « 1163 », « 1163-03 », « C12 » : seule une année écrite en tête compte
    if (start.size() >= 4) { bool ok = false; const int y = start.left(4).toInt(&ok); if (ok) year = y; }
    const bool ancient = anyOf(civilization, {"roman", "greek"});
    // En Toscane, une cathédrale est de marbre polychrome, romane ou gothique ; ailleurs en Italie, elle est plutôt Renaissance ou baroque.
    const double north = lat / kDeg, east = lon / kDeg;
    const bool christian = religion == QLatin1String("christian") || building == QLatin1String("cathedral") || building == QLatin1String("basilica") || building == QLatin1String("church");
    const bool grand = building == QLatin1String("cathedral") || building == QLatin1String("basilica") || anyOf(names, {"basilica", "basilique", "duomo", "cathedral", "cattedrale"});
    if (christian && grand && north > 42.9 && north < 44.2 && east > 10.0 && east < 12.1 && !anyOf(architecture, {"baroque", "neoclassic"})) return Landmark::Duomo;
    if (anyOf(architecture, {"gothic"})) return Landmark::Gothic;
    if (christian && anyOf(architecture, {"baroque", "renaissance", "neoclassic", "neo-classic", "classicism", "rococo", "neo-renaissance", "neo-byzantine"})) return Landmark::Basilica;
    if (christian && grand && north > 36 && north < 45.2 && east > 7 && east < 18.7 && architecture.isEmpty() && !(year >= 1140 && year < 1420)) return Landmark::Basilica;
    if (christian && architecture.isEmpty() && (building == QLatin1String("basilica") || (grand && anyOf(names, {"basili"}))) && !(year >= 1140 && year < 1500)) return Landmark::Basilica;
    if (anyOf(architecture, {"islamic", "mughal", "ottoman", "moorish", "mudejar", "persian", "timurid"})) return Landmark::Islamic;
    if (anyOf(names, {"amphitheatr", "amphithéâtre", "anfiteatro", "colosseum", "colosseo", "colisée"}) && (ancient || !historic.isEmpty())) return Landmark::Arena;
    if (building == QLatin1String("amphitheatre") && !historic.isEmpty()) return Landmark::Arena;
    if (anyOf(names, {"arènes de", "arena di"}) && !historic.isEmpty()) return Landmark::Arena;
    if (building == QLatin1String("pyramid") || anyOf(names, {"pyramid", "pirámide"})) return building == QLatin1String("museum") ? Landmark::None : Landmark::Pyramid;
    const bool eastern = place == Heritage::Japan || place == Heritage::China;
    if (anyOf(architecture, {"khmer", "dravidian", "nagara", "hindu"}) || religion == QLatin1String("hindu") || religion == QLatin1String("jain")) return Landmark::Khmer;
    if (building == QLatin1String("ruins") || tag(tags, "ruins") == QLatin1String("yes") || historic == QLatin1String("ruins") || historic == QLatin1String("archaeological_site")) return ancient && building == QLatin1String("temple") ? Landmark::Temple : Landmark::Ruin;
    if (place == Heritage::SouthAsia && building == QLatin1String("temple") && religion.isEmpty()) return Landmark::Khmer;
    if (building == QLatin1String("temple") && eastern && !ancient) return Landmark::Pagoda;
    if (building == QLatin1String("palace") || historic == QLatin1String("palace") || historic == QLatin1String("castle") || building == QLatin1String("castle")) {
        if (place == Heritage::China) return Landmark::Imperial;
        if (place == Heritage::Japan) return Landmark::Pagoda;
    }
    if (building == QLatin1String("pagoda") || (building == QLatin1String("shrine") && eastern) || religion == QLatin1String("buddhist") || religion == QLatin1String("shinto") || religion == QLatin1String("taoist") || anyOf(names, {"pagoda", "pagode"})) return Landmark::Pagoda;
    if ((building == QLatin1String("palace") || historic == QLatin1String("palace")) && (place == Heritage::MiddleEast || place == Heritage::SouthAsia)) return Landmark::Islamic;
    if (building == QLatin1String("mosque") || religion == QLatin1String("muslim")) return Landmark::Islamic;
    if (anyOf(architecture, {"ancient_greek", "ancient_roman", "greek_revival"}) || ((building == QLatin1String("temple") || anyOf(names, {"temple"})) && ancient)) return Landmark::Temple;
    if (building == QLatin1String("cathedral") && architecture.isEmpty() && ((year >= 1140 && year < 1560) || anyOf(names, {"notre-dame"}))) return Landmark::Gothic;
    if ((building == QLatin1String("church") || religion == QLatin1String("christian")) && architecture.isEmpty() && year >= 1160 && year < 1540) return Landmark::Gothic;
    if (anyOf(castle, {"defensive", "fortress", "burg"}) || historic == QLatin1String("fort") || historic == QLatin1String("city_gate") || historic == QLatin1String("citywalls") || building == QLatin1String("fort")) return Landmark::Fortress;
    if (building == QLatin1String("palace") || historic == QLatin1String("palace") || historic == QLatin1String("manor") || anyOf(castle, {"stately", "palace", "manor", "schloss", "hunting"}) ||
        anyOf(architecture, {"baroque", "renaissance", "rococo", "classicism", "neoclassic", "neo-classic", "beaux-arts", "second_empire", "palladian", "georgian", "victorian"})) return Landmark::Palace;
    if (historic == QLatin1String("castle") || building == QLatin1String("castle")) {   // sans type : le mot du pays, puis l'âge
        if (anyOf(names, {"château fort", "fort ", "fortress", "forteresse", "burg", "castle", "castillo", "castello", "castelo", "donjon", "citadel"}) && !(year >= 1550)) return Landmark::Fortress;
        if (anyOf(names, {"château", "palais", "palace", "palazzo", "palacio", "schloss", "manoir"}) || year >= 1500) return Landmark::Palace;
    }
    if (tag(tags, "man_made") == QLatin1String("tower") && (tag(tags, "tower:construction") == QLatin1String("lattice") || anyOf(tag(tags, "building:material"), {"steel", "iron"}))) return Landmark::Iron;
    if (anyOf(names, {"tour eiffel", "eiffel tower"})) return Landmark::Iron;
    return Landmark::None;
}
/** @brief Forme d'un toit d'après l'attribut OSM « roof:shape ». */
RoofForm roofForm(const QString& shape) {
    static const struct { const char* name; RoofForm form; } kShapes[] = {
        {"flat", RoofForm::Flat}, {"gabled", RoofForm::Gable}, {"pitched", RoofForm::Gable}, {"saltbox", RoofForm::Gable}, {"hipped", RoofForm::Hip}, {"half-hipped", RoofForm::Hip}, {"side_hipped", RoofForm::Hip},
        {"mansard", RoofForm::Mansard}, {"gambrel", RoofForm::Mansard}, {"pyramidal", RoofForm::Spire}, {"cone", RoofForm::Spire}, {"conical", RoofForm::Spire}, {"spire", RoofForm::Spire}, {"dome", RoofForm::Dome}, {"round", RoofForm::Dome}, {"onion", RoofForm::Onion}};
    for (const auto& s : kShapes) if (shape == QLatin1String(s.name)) return s.form;
    return RoofForm::Auto;
}
/** @brief Vrai pour un repère nommé. */
bool namedLandmark(const QJsonObject& tags) {
    if (tag(tags, "name").isEmpty()) return false;
    const QString building = tag(tags, "building"), historic = tag(tags, "historic"), tourism = tag(tags, "tourism");
    for (const char* v : {"cathedral", "basilica", "church", "temple", "mosque", "synagogue", "castle", "palace", "pagoda", "shrine", "amphitheatre", "pyramid", "ruins"}) if (building == QLatin1String(v)) return true;
    for (const char* v : {"monument", "castle", "cathedral", "fort", "city_gate", "palace", "manor", "ruins", "archaeological_site"}) if (historic == QLatin1String(v)) return true;
    return tourism == QLatin1String("museum") || tourism == QLatin1String("attraction") || tag(tags, "amenity") == QLatin1String("place_of_worship");
}
/** @brief Ce qu'un monument transmet à ses parties. Un musée ou une attraction sans autre précision ne transmet rien : son bâtiment peut être moderne. */
BuildingTraits landmarkTraits(const QJsonObject& tags, double lat, double lon) {
    BuildingTraits t;
    t.landmark = landmarkOf(tags, lat, lon);
    t.arch = anyOf(tag(tags, "name") + QLatin1Char('|') + tag(tags, "name:en") + QLatin1Char('|') + tag(tags, "name:fr"), {"arc de triomphe", "triumphal arch", "arco trionfale", "arc de triomf", "arco di trionfo", "triumphbogen"});
    const QString building = tag(tags, "building"), historic = tag(tags, "historic"), material = tag(tags, "building:material");
    for (const char* v : {"cathedral", "basilica", "church", "temple", "mosque", "synagogue", "pagoda", "shrine"}) if (building == QLatin1String(v)) t.use = BuildingUse::Religious;
    if (t.use == BuildingUse::Unknown && !building.isEmpty() && tag(tags, "amenity") == QLatin1String("place_of_worship")) t.use = BuildingUse::Religious;
    if (t.use == BuildingUse::Unknown && (building == QLatin1String("castle") || building == QLatin1String("palace") || (!building.isEmpty() && (historic == QLatin1String("monument") || historic == QLatin1String("castle"))))) t.use = BuildingUse::Monument;
    if (material == QLatin1String("stone") || material == QLatin1String("limestone")) t.wall = WallMaterial::Stone;
    readColor(tag(tags, "building:colour").toLatin1(), t.color);
    return t;
}
/** @brief Assemble des lignes bout à bout en contours fermés ; un contour resté ouvert est abandonné. */
QList<QList<RingPoint>> joinRings(QList<QList<RingPoint>> lines) {
    const auto same = [](const RingPoint& a, const RingPoint& b) { return qAbs(a.x - b.x) < 1e-3 && qAbs(a.y - b.y) < 1e-3; };
    QList<QList<RingPoint>> out;
    while (!lines.isEmpty()) {
        QList<RingPoint> ring = lines.takeAt(0);
        if (ring.size() < 2) continue;
        for (bool grown = true; grown && !same(ring.first(), ring.last());) {
            grown = false;
            for (qsizetype i = 0; i < lines.size() && !grown; ++i) {
                QList<RingPoint> next = lines[i];
                if (next.size() < 2) continue;
                if (same(next.last(), ring.last())) std::reverse(next.begin(), next.end());
                if (!same(next.first(), ring.last())) continue;
                for (qsizetype k = 1; k < next.size(); ++k) ring.append(next[k]);
                lines.removeAt(i);
                grown = true;
            }
        }
        if (ring.size() < 4 || !same(ring.first(), ring.last())) continue;
        ring.removeLast();
        out.append(ring);
    }
    return out;
}
/**
 * @brief Complète l'aspect d'un volume avec le plus petit monument qui le contient ; ce que le volume dit déjà de lui-même est gardé.
 *
 * @details Un monument nettement plus petit que le volume, comme une chapelle dans un hôpital, ne compte pas. Un simple point doit tomber dans le volume.
 */
void dressFromZones(const QList<LandmarkZone>& zones, BuildingOutline& shape) {
    if (shape.rings.isEmpty() || shape.rings.first().isEmpty()) return;
    const QList<RingPoint>& ring = shape.rings.first();
    const double size = qAbs(area2(ring)) / 2;
    RingPoint middle;
    for (const RingPoint& p : ring) { middle.x += p.x / double(ring.size()); middle.y += p.y / double(ring.size()); }
    const LandmarkZone* best = nullptr;
    double least = 0;
    for (const LandmarkZone& z : zones) {
        if (z.ring.isEmpty()) continue;
        const bool point = z.ring.size() < 3;
        const double area = point ? size : qAbs(area2(z.ring)) / 2;
        if (point ? !contains(ring, z.ring.first()) : area < 0.3 * size || !contains(z.ring, middle)) continue;
        if (!best || area < least) { best = &z; least = area; }
    }
    if (!best) return;
    BuildingTraits& t = shape.traits;
    const BuildingTraits& from = best->traits;
    if (t.use == BuildingUse::Unknown) t.use = from.use;
    if (t.landmark == Landmark::None) t.landmark = from.landmark;
    t.arch = t.arch || (from.arch && !t.part);
    if (t.wall == WallMaterial::Unknown) t.wall = from.wall;
    if (t.color[0] + t.color[1] + t.color[2] == 0) std::copy(from.color, from.color + 3, t.color);
}

} // namespace

/**
 * @brief Découpe un polygone en triangles.
 *
 * @details Relie d'abord chaque trou au contour par un pont invisible, du plus à droite au plus à gauche, ce qui donne un seul
 * contour. Coupe ensuite les « oreilles » : trois points consécutifs, convexes, dont le triangle ne contient aucun autre sommet.
 * Si un contour mal formé n'a plus d'oreille, un sommet est retiré d'office, donc le calcul se termine toujours.
 *
 * @param rings contour extérieur puis trous, sans répéter le premier point
 * @return les sommets des triangles, trois par trois
 */
QList<RingPoint> triangulate(const QList<QList<RingPoint>>& rings) {
    QList<RingPoint> out;
    if (rings.isEmpty()) return out;
    QList<RingPoint> ring = rings.first();
    if (area2(ring) < 0) std::reverse(ring.begin(), ring.end());

    const auto rightmost = [](const QList<RingPoint>& r) {
        qsizetype best = 0;
        for (qsizetype i = 1; i < r.size(); ++i) if (r[i].x > r[best].x) best = i;
        return best;
    };
    QList<QList<RingPoint>> holes;
    for (qsizetype i = 1; i < rings.size(); ++i) {
        holes.append(rings[i]);
        if (area2(holes.last()) > 0) std::reverse(holes.last().begin(), holes.last().end());
    }
    std::sort(holes.begin(), holes.end(), [&](const QList<RingPoint>& a, const QList<RingPoint>& b) { return a[rightmost(a)].x > b[rightmost(b)].x; });
    for (const QList<RingPoint>& hole : std::as_const(holes)) {
        const qsizetype from = rightmost(hole), n = ring.size();
        const RingPoint h = hole[from];
        // Sommet du contour le plus proche dont le segment vers le trou ne coupe aucun côté, vu depuis l'intérieur.
        qsizetype to = -1;
        double nearest = 0;
        for (qsizetype i = 0; i < n; ++i) {
            const RingPoint &c = ring[i], &before = ring[(i + n - 1) % n], &after = ring[(i + 1) % n];
            const double d = (c.x - h.x) * (c.x - h.x) + (c.y - h.y) * (c.y - h.y);
            if (to >= 0 && d >= nearest) continue;
            const bool convex = turn(before, c, after) >= 0, left = turn(before, c, h) >= 0, right = turn(c, after, h) >= 0;
            if (convex ? !(left && right) : !(left || right)) continue;
            bool clear = true;
            for (qsizetype j = 0; j < n && clear; ++j) {
                const RingPoint &p = ring[j], &q = ring[(j + 1) % n];
                clear = !((turn(h, c, p) > 0) != (turn(h, c, q) > 0) && turn(h, c, p) != 0 && turn(h, c, q) != 0 &&
                          (turn(p, q, h) > 0) != (turn(p, q, c) > 0) && turn(p, q, h) != 0 && turn(p, q, c) != 0);
            }
            if (clear) { to = i; nearest = d; }
        }
        if (to < 0) continue;   // trou hors du contour : ignoré
        QList<RingPoint> joined;
        for (qsizetype i = 0; i <= to; ++i) joined.append(ring[i]);
        for (qsizetype i = 0; i <= hole.size(); ++i) joined.append(hole[(from + i) % hole.size()]);
        for (qsizetype i = to; i < n; ++i) joined.append(ring[i]);
        ring = std::move(joined);
    }

    qsizetype n = ring.size();
    QList<qsizetype> next(n), previous(n);
    for (qsizetype i = 0; i < n; ++i) { next[i] = (i + 1) % n; previous[i] = (i + n - 1) % n; }
    qsizetype at = 0, tried = 0;
    while (n >= 3) {
        const qsizetype a = previous[at], c = next[at];
        const RingPoint &A = ring[a], &B = ring[at], &C = ring[c];
        const double t = turn(A, B, C);
        bool ear = t > 0;
        for (qsizetype i = next[c]; ear && i != a; i = next[i]) {
            const RingPoint& P = ring[i];
            const bool corner = (P.x == A.x && P.y == A.y) || (P.x == B.x && P.y == B.y) || (P.x == C.x && P.y == C.y);
            ear = corner || !(turn(A, B, P) >= 0 && turn(B, C, P) >= 0 && turn(C, A, P) >= 0);
        }
        const bool stuck = tried > n;
        if (!ear && t != 0 && !stuck) { at = c; ++tried; continue; }
        if (ear || (stuck && t > 0)) { out.append(A); out.append(B); out.append(C); }
        next[a] = c;
        previous[c] = a;
        at = c;
        tried = 0;
        --n;
    }
    return out;
}

/**
 * @brief Décode une tuile vectorielle et construit les volumes.
 *
 * @details Décompresse au besoin, cherche la couche des bâtiments, puis range les sommets par cellule du niveau kBuildingCell :
 * une tuile plus grossière peut ainsi n'être dessinée qu'en partie.
 *
 * @param bytes tuile, éventuellement compressée en gzip ; vide si la zone n'a rien
 * @param id adresse de la tuile, au niveau kBuildingCell ou plus grossier
 * @param schema noms des attributs
 * @param[out] out volumes ; sans sommet si la tuile n'a pas de bâtiment
 * @return faux si la tuile est illisible
 */
bool decodeBuildings(const QByteArray& bytes, const TileId& id, const BuildingSchema& schema, BuildingMesh& out) {
    out = {};
    if (id.z > kBuildingCell || id.z < kBuildingCell - 4) return false;
    const double lat = tileLat(id.y + 0.5, id.z), lon = tileLon(id.x + 0.5, id.z);
    out.center = toEcef({lat, lon, 0});
    out.up = geodeticUp(lat, lon);
    out.id = id;
    QByteArray tile = bytes;
    if (tile.size() > 2 && uchar(tile.at(0)) == 0x1f && uchar(tile.at(1)) == 0x8b) {
        tile = gunzip(bytes);
        if (tile.isEmpty()) return false;
    }
    const int side = 1 << (kBuildingCell - id.z);
    QList<Cell> cells(qsizetype(side) * side);
    const quint8* data = reinterpret_cast<const quint8*>(tile.constData());
    Pbf t{data, data + tile.size()};
    while (t.next()) {
        if (t.field != 3 || t.wire != 2) { t.skip(); continue; }
        const Pbf layer = t.bytes();
        bool wanted = false;
        for (Pbf l = layer; !wanted && l.next();) {
            if (l.field == 1 && l.wire == 2) wanted = l.bytes().is(schema.layer);
            else l.skip();
        }
        if (wanted && !readLayer(layer, id, schema, out, cells)) return false;
    }
    if (t.bad) return false;
    if (out.outlines.isEmpty()) {   // tuile vide, en pleine mer ou en pleine campagne : un pont peut quand même y passer
        QList<BuildingOutline> list;
        addModels(id, out.extent, list);
        Builder builder{id, out.extent, out, cells};
        for (const BuildingOutline& o : std::as_const(list)) builder.add(o, nullptr);
    }
    {   // Ports : mêmes tuiles, autres couches
        QList<BuildingOutline> quays;
        readQuays(tile, id, out.extent, quays);
        Builder builder{id, out.extent, out, cells};
        for (const BuildingOutline& o : std::as_const(quays)) builder.add(o, nullptr);
    }
    out.onlyModels = onlyModels(out.outlines);
    out.first.append(0);
    for (const Cell& c : std::as_const(cells)) {
        out.vertices.append(c);
        out.first.append(int(out.vertices.size()));
    }
    return true;
}

bool decodeOsmLandmarkParts(const QByteArray& bytes, const TileId& id, BuildingMesh& out) {
    out = {};
    if (id.z > kBuildingCell || id.z < kBuildingCell - 4) return false;
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(bytes, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) return false;
    const QJsonArray elements = document.object().value(QStringLiteral("elements")).toArray();
    const auto tagsOf = [](const QJsonObject& element) { return element.value(QStringLiteral("tags")).toObject(); };
    bool landmark = false, hasParts = false;
    for (const QJsonValue& value : elements) {
        const QJsonObject element = value.toObject();
        const QJsonObject tags = tagsOf(element);
        landmark = landmark || namedLandmark(tags) || tag(tags, "man_made") == QLatin1String("lighthouse");
        hasParts = hasParts || !tags.value(QStringLiteral("building:part")).toString().isEmpty();
    }
    const double lat = tileLat(id.y + 0.5, id.z), lon = tileLon(id.x + 0.5, id.z);
    out.center = toEcef({lat, lon, 0});
    out.up = geodeticUp(lat, lon);
    out.id = id;
    out.extent = 4096;
    if (!landmark) return true;

    const auto local = [&](const QJsonObject& point) {
        return RingPoint{(lonToTile(point.value(QStringLiteral("lon")).toDouble() * kDeg, id.z) - id.x) * out.extent, (latToTile(point.value(QStringLiteral("lat")).toDouble() * kDeg, id.z) - id.y) * out.extent};
    };
    const auto lineOf = [&](const QJsonArray& geometry) {
        QList<RingPoint> line;
        for (const QJsonValue& p : geometry) if (p.isObject()) line.append(local(p.toObject()));
        return line;
    };
    for (const QJsonValue& value : elements) {   // emprises : point, chemin fermé, ou relation dont les bords sont en morceaux
        const QJsonObject element = value.toObject();
        const QJsonObject tags = tagsOf(element);
        if (!namedLandmark(tags)) continue;
        const BuildingTraits traits = landmarkTraits(tags, lat, lon);
        if (traits.use == BuildingUse::Unknown && traits.landmark == Landmark::None && !traits.arch) continue;
        const QString type = element.value(QStringLiteral("type")).toString();
        if (type == QLatin1String("node")) { if (element.contains(QStringLiteral("lat"))) out.zones.append(LandmarkZone{{local(element)}, traits}); continue; }
        QList<QList<RingPoint>> lines;
        if (type == QLatin1String("way")) lines.append(lineOf(element.value(QStringLiteral("geometry")).toArray()));
        else for (const QJsonValue& m : element.value(QStringLiteral("members")).toArray()) {
            const QJsonObject member = m.toObject();
            const QString role = member.value(QStringLiteral("role")).toString();
            if (role == QLatin1String("outer") || role == QLatin1String("outline")) lines.append(lineOf(member.value(QStringLiteral("geometry")).toArray()));
        }
        const double unit = metersPerPixel(id.z, lat, 1) / out.extent;
        for (const QList<RingPoint>& ring : joinRings(lines)) if (qAbs(area2(ring)) / 2 * unit * unit < 2.5e6) out.zones.append(LandmarkZone{ring, traits});
    }

    QList<BuildingOutline> shapes;
    const auto numeric = [](const QJsonValue& value) {
        QString text = value.toString().trimmed();
        text.remove(QLatin1String("m"), Qt::CaseInsensitive);
        bool ok = false;
        double result = text.toDouble(&ok);
        if (!ok) result = value.toDouble();
        return ok || value.isDouble() ? result : 0.0;
    };
    for (const QJsonValue& value : elements) {   // phares : un point, ou le centre de leur contour
        const QJsonObject element = value.toObject();
        const QJsonObject tags = tagsOf(element);
        if (tag(tags, "man_made") != QLatin1String("lighthouse")) continue;
        QList<RingPoint> line = element.contains(QStringLiteral("lat")) ? QList<RingPoint>{local(element)} : lineOf(element.value(QStringLiteral("geometry")).toArray());
        if (line.isEmpty()) continue;
        if (line.size() > 1) line.removeLast();   // un chemin fermé répète son premier point
        RingPoint c;
        for (const RingPoint& q : std::as_const(line)) { c.x += q.x / double(line.size()); c.y += q.y / double(line.size()); }
        bool known = false;   // déjà construit d'après ses propres cotes
        for (const ModelSite& s : modelSites()) known = known || qHypot((lonToTile(s.lon * kDeg, id.z) - id.x) * out.extent - c.x, (latToTile(s.lat * kDeg, id.z) - id.y) * out.extent - c.y) * metersPerPixel(id.z, lat, 1) / out.extent < 150;
        if (known) continue;
        BuildingOutline o;
        const double height = numeric(tags.value(QStringLiteral("height"))), r = 3 / (metersPerPixel(id.z, lat, 1) / out.extent);
        for (int k = 0; k < 8; ++k) o.rings.isEmpty() ? o.rings.append(QList<RingPoint>{{c.x + r, c.y}}) : o.rings[0].append({c.x + r * qCos(k * kPi / 4), c.y + r * qSin(k * kPi / 4)});
        o.top = height > 5 ? qMin(height, 120.0) : 20.0;
        o.uncertainty = height > 5 ? 1 : 10;
        o.traits.lighthouse = true;
        const double period = numeric(tags.value(QStringLiteral("seamark:light:period"))), group = numeric(tags.value(QStringLiteral("seamark:light:group"))), range = numeric(tags.value(QStringLiteral("seamark:light:range")));
        const QString color = tag(tags, "seamark:light:colour");
        if (period >= 2 && period <= 120) o.beacon.period = float(period);
        if (group >= 1) o.beacon.flashes = quint8(qMin(group, 4.0));
        if (range > 0) o.beacon.reach = float(qBound(3.0, range * 1.852, 65.0));
        if (color == QLatin1String("red")) { o.beacon.color[1] = 0.16f; o.beacon.color[2] = 0.10f; }
        if (color == QLatin1String("green")) { o.beacon.color[0] = 0.16f; o.beacon.color[1] = 1.f; o.beacon.color[2] = 0.45f; }
        shapes.append(o);
    }
    for (const QJsonValue& value : elements) {
        const QJsonObject element = value.toObject();
        if (element.value(QStringLiteral("type")).toString() != QLatin1String("way")) continue;
        const QJsonObject tags = tagsOf(element);
        const QString part = tags.value(QStringLiteral("building:part")).toString().toLower();
        if (hasParts ? part.isEmpty() || (part == QLatin1String("roof") && roofForm(tag(tags, "roof:shape")) == RoofForm::Auto) : tags.value(QStringLiteral("name")).toString().isEmpty()) continue;
        const QJsonArray geometry = element.value(QStringLiteral("geometry")).toArray();
        QList<RingPoint> ring;
        for (const QJsonValue& pointValue : geometry) {
            const QJsonObject point = pointValue.toObject();
            const double x = lonToTile(point.value(QStringLiteral("lon")).toDouble() * kDeg, id.z);
            const double y = latToTile(point.value(QStringLiteral("lat")).toDouble() * kDeg, id.z);
            ring.append({(x - id.x) * out.extent, (y - id.y) * out.extent});
        }
        if (ring.size() > 1 && qFuzzyCompare(ring.first().x + 1, ring.last().x + 1) && qFuzzyCompare(ring.first().y + 1, ring.last().y + 1)) ring.removeLast();
        if (ring.size() < 3) continue;
        if (area2(ring) < 0) std::reverse(ring.begin(), ring.end());   // OSM n'impose aucun sens de parcours

        BuildingOutline shape;
        shape.rings.append(ring);
        const double height = numeric(tags.value(QStringLiteral("height")));
        const double floors = numeric(tags.value(QStringLiteral("building:levels")));
        if (height <= 0 && floors <= 0) continue;
        shape.top = qBound(1.0, height > 0 ? height : floors * kFloorHeight, 1000.0);
        shape.bottom = qBound(0.0, numeric(tags.value(QStringLiteral("min_height"))), shape.top - 0.1);
        shape.uncertainty = height > 0 ? 1.0 : 2.0;
        shape.traits.floors = qint16(qBound(0, qRound(floors), 200));
        const QString building = tags.value(QStringLiteral("building")).toString().toLower();
        const QString material = tags.value(QStringLiteral("building:material")).toString().toLower();
        const QString roof = tags.value(QStringLiteral("roof:material")).toString().toLower();
        if (building == QLatin1String("cathedral") || building == QLatin1String("church") || building == QLatin1String("temple") ||
            building == QLatin1String("mosque") || building == QLatin1String("synagogue")) shape.traits.use = BuildingUse::Religious;
        else if (building == QLatin1String("castle") || building == QLatin1String("palace") || tags.value(QStringLiteral("historic")).toString().size()) shape.traits.use = BuildingUse::Monument;
        shape.traits.landmark = landmarkOf(tags, lat, lon);
        if (material == QLatin1String("stone") || material == QLatin1String("limestone")) shape.traits.wall = WallMaterial::Stone;
        else if (material == QLatin1String("brick")) shape.traits.wall = WallMaterial::Brick;
        else if (material == QLatin1String("wood") || material == QLatin1String("timber")) shape.traits.wall = WallMaterial::Wood;
        else if (material == QLatin1String("concrete")) shape.traits.wall = WallMaterial::Concrete;
        if (roof == QLatin1String("slate")) shape.traits.roof = RoofMaterial::Slate;
        else if (roof == QLatin1String("tile") || roof == QLatin1String("tiles")) shape.traits.roof = RoofMaterial::Tile;
        else if (roof == QLatin1String("metal") || roof == QLatin1String("copper") || roof == QLatin1String("zinc")) shape.traits.roof = RoofMaterial::Zinc;
        else if (roof == QLatin1String("concrete")) shape.traits.roof = RoofMaterial::Concrete;
        readColor(tags.value(QStringLiteral("building:colour")).toString().toLatin1(), shape.traits.color);
        shape.traits.part = !part.isEmpty();
        shape.traits.form = roofForm(tag(tags, "roof:shape"));
        shape.traits.rise = float(qBound(0.0, numeric(tags.value(QStringLiteral("roof:height"))), shape.top));
        shape.traits.glass = shape.traits.landmark == Landmark::Pyramid && material == QLatin1String("glass");
        readColor(tags.value(QStringLiteral("roof:colour")).toString().toLatin1(), shape.traits.roofColor);
        dressFromZones(out.zones, shape);   // une partie n'a souvent que sa hauteur : le reste vient du monument
        shapes.append(shape);
    }
    const int side = 1 << (kBuildingCell - id.z);
    QList<Cell> cells(qsizetype(side) * side);
    Builder builder{id, out.extent, out, cells};
    for (const BuildingOutline& shape : std::as_const(shapes)) builder.noteSides(shape);
    for (const BuildingOutline& shape : std::as_const(shapes)) builder.add(shape, nullptr);
    out.first.append(0);
    for (const Cell& cell : std::as_const(cells)) {
        out.vertices.append(cell);
        out.first.append(int(out.vertices.size()));
    }
    return true;
}

void mergeLandmarkBuildings(const BuildingMesh& base, const BuildingMesh& detailed, BuildingMesh& out) {
    BuildingMesh combined;
    combined.center = base.center;
    combined.up = base.up;
    combined.id = base.id;
    combined.extent = base.extent;
    combined.facades = base.facades;
    combined.onlyModels = base.onlyModels && detailed.outlines.isEmpty();
    for (const BuildingOutline& shape : base.outlines) {
        BuildingOutline kept = shape;
        bool replaced = false;
        if (!shape.rings.isEmpty() && !shape.rings.first().isEmpty()) {
            const QList<RingPoint>& ring = shape.rings.first();
            const double baseArea = qAbs(area2(ring)) / 2;
            double groundPartsArea = 0, lowest = 1e9;   // sommet de la plus basse partie
            for (const BuildingOutline& part : detailed.outlines) {
                if (part.rings.isEmpty() || part.rings.first().isEmpty()) continue;
                const QList<RingPoint>& partRing = part.rings.first();
                RingPoint center;
                for (const RingPoint& point : partRing) { center.x += point.x; center.y += point.y; }
                center.x /= partRing.size();
                center.y /= partRing.size();
                if (!contains(ring, center)) continue;
                if (part.bottom <= 0.1) groundPartsArea += qAbs(area2(partRing)) / 2;
                lowest = qMin(lowest, part.bottom > 0.1 ? part.bottom : part.top);
            }
            replaced = baseArea > 0 && groundPartsArea >= baseArea * 0.35;
            // Le contour général porte la hauteur du point le plus haut : gardé, il cacherait ses propres parties.
            if (!replaced && !shape.roof && lowest < 1e9) { kept.traits.part = true; if (lowest > 3) kept.top = qMin(kept.top, lowest); }
        }
        if (replaced && !shape.roof) continue;   // un toit mesuré par LiDAR vaut mieux que des boîtes
        dressFromZones(detailed.zones, kept);
        combined.outlines.append(kept);
    }
    for (const BuildingOutline& part : detailed.outlines) {
        bool covered = false;
        if (!part.rings.isEmpty() && !part.rings.first().isEmpty()) {
            RingPoint center;
            for (const RingPoint& p : part.rings.first()) { center.x += p.x / double(part.rings.first().size()); center.y += p.y / double(part.rings.first().size()); }
            for (const BuildingOutline& shape : base.outlines) covered = covered || (shape.roof && !shape.rings.isEmpty() && contains(shape.rings.first(), center));
        }
        if (!covered) combined.outlines.append(part);
    }
    addDomes(base.id, base.extent, combined.outlines);
    addModels(base.id, base.extent, combined.outlines);
    rebuildBuildings(combined, {}, base.facades, out);
}

/**
 * @brief Coins utiles d'un contour.
 *
 * @details Un point est retiré quand la direction y tourne de moins de 8° : les relevés ajoutent souvent des points le long d'un mur droit.
 */
QList<int> ringCorners(const QList<RingPoint>& ring) {
    QList<int> out;
    const int n = int(ring.size());
    for (int i = 0; i < n; ++i) {
        const RingPoint &p = ring[(i + n - 1) % n], &c = ring[i], &q = ring[(i + 1) % n];
        const double ax = c.x - p.x, ay = c.y - p.y, bx = q.x - c.x, by = q.y - c.y;
        if (qFabs(qAtan2(ax * by - ay * bx, ax * bx + ay * by)) > 8 * kDeg) out.append(i);
    }
    return out;
}

/**
 * @brief Refait les volumes d'une tuile avec des hauteurs, toits et photos améliorés.
 *
 * @details Repasse par le même constructeur que le décodage : les bâtiments sans amélioration sont identiques à l'original. L'ordre des
 * bâtiments est conservé, donc leurs numéros aussi.
 */
void rebuildBuildings(const BuildingMesh& in, const QList<BuildingFix>& fixes, const QList<QByteArray>& facades, BuildingMesh& out) {
    out = {};
    out.center = in.center;
    out.up = in.up;
    out.id = in.id;
    out.extent = in.extent;
    out.facades = facades;
    QHash<int, int> known;
    for (int i = 0; i < int(fixes.size()); ++i) known.insert(fixes[i].building, i);
    const int side = 1 << (kBuildingCell - in.id.z);
    QList<Cell> cells(qsizetype(side) * side);
    Builder builder{in.id, in.extent, out, cells};
    out.onlyModels = in.onlyModels;
    for (const BuildingOutline& o : in.outlines) builder.noteSides(o);
    for (int i = 0; i < int(in.outlines.size()); ++i) builder.add(in.outlines[i], known.contains(i) ? &fixes[known.value(i)] : nullptr);
    out.first.append(0);
    for (const Cell& c : std::as_const(cells)) {
        out.vertices.append(c);
        out.first.append(int(out.vertices.size()));
    }
}

} // namespace gf
