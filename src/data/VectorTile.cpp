/**
 * @file
 * @brief Implémentation du décodage des bâtiments.
 */
#include "VectorTile.h"
#include "Mvt.h"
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
        BuildingFoot foot;
        for (int k = 0; k < BuildingFoot::kPoints; ++k) geo(outer[outer.size() * k / BuildingFoot::kPoints], foot.lat[k], foot.lon[k]);
        out.feet.append(foot);
        out.outlines.append(shape);

        // Aspect : attributs, lieu, emprise et hauteur. La couleur d'une façade photographiée est étendue aux murs que personne n'a vus.
        const double unit = metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), 1) / extent;
        const quint32 draw = quint32(qRound(outer[0].x)) * 73856093u ^ quint32(qRound(outer[0].y)) * 19349663u ^ (quint32(id.x) * 83492791u + quint32(id.y));
        const quint8 seed = quint8((draw * 2654435761u) >> 24);
        BuildingTraits traits = shape.traits;
        const bool everyday = traits.use == BuildingUse::Home || traits.use == BuildingUse::Office || traits.use == BuildingUse::Industry || traits.use == BuildingUse::Farm || traits.use == BuildingUse::Annex;
        if (traits.landmark == Landmark::None && !everyday) traits.landmark = knownLandmark(tileLat(id.y + cy, id.z), tileLon(id.x + cx, id.z), top);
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
        const double base = bottom > 0 ? bottom : -kFoundation;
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
        builder.feature(rings, top, qBound(0.0, found[MinHeight], top - 0.5), found[Height] > 0 ? 1.0 : found[Floors] > 0 ? 2.0 : 10.0, traits, list);
    }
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
 * @details Dans l'ordre : l'architecture écrite, la religion, l'usage du bâtiment, puis des noms sans équivoque. Un doute rend None : l'édifice garde sa famille générale.
 */
Landmark landmarkOf(const QJsonObject& tags) {
    const QString architecture = tag(tags, "building:architecture"), building = tag(tags, "building"), historic = tag(tags, "historic"), religion = tag(tags, "religion"), civilization = tag(tags, "historic:civilization"),
                  castle = tag(tags, "castle_type"), start = tag(tags, "start_date");
    const QString names = tag(tags, "name") + QLatin1Char('|') + tag(tags, "name:en") + QLatin1Char('|') + tag(tags, "name:fr");
    int year = 0;   // « 1163 », « 1163-03 », « C12 » : seule une année écrite en tête compte
    if (start.size() >= 4) { bool ok = false; const int y = start.left(4).toInt(&ok); if (ok) year = y; }
    const bool ancient = anyOf(civilization, {"roman", "greek"});
    if (anyOf(architecture, {"gothic"})) return Landmark::Gothic;
    if (anyOf(architecture, {"islamic", "mughal", "ottoman", "moorish", "mudejar", "persian", "timurid"})) return Landmark::Islamic;
    if (anyOf(names, {"amphitheatr", "amphithéâtre", "anfiteatro", "colosseum", "colosseo", "colisée"}) && (ancient || !historic.isEmpty())) return Landmark::Arena;
    if (building == QLatin1String("amphitheatre") && !historic.isEmpty()) return Landmark::Arena;
    if (anyOf(names, {"arènes de", "arena di"}) && !historic.isEmpty()) return Landmark::Arena;
    if (building == QLatin1String("pagoda") || building == QLatin1String("shrine") || religion == QLatin1String("buddhist") || religion == QLatin1String("shinto") || religion == QLatin1String("taoist") || anyOf(names, {"pagoda", "pagode"})) return Landmark::Pagoda;
    if (building == QLatin1String("mosque") || religion == QLatin1String("muslim")) return Landmark::Islamic;
    if (anyOf(architecture, {"ancient_greek", "ancient_roman", "greek_revival"}) || ((building == QLatin1String("temple") || anyOf(names, {"temple"})) && ancient)) return Landmark::Temple;
    if (building == QLatin1String("cathedral") && architecture.isEmpty() && ((year >= 1140 && year < 1560) || anyOf(names, {"notre-dame"}))) return Landmark::Gothic;
    if ((building == QLatin1String("church") || religion == QLatin1String("christian")) && architecture.isEmpty() && year >= 1160 && year < 1540) return Landmark::Gothic;
    if (anyOf(castle, {"defensive", "fortress", "burg"}) || historic == QLatin1String("fort") || historic == QLatin1String("city_gate") || historic == QLatin1String("citywalls") || building == QLatin1String("fort")) return Landmark::Fortress;
    if (tag(tags, "man_made") == QLatin1String("tower") && (tag(tags, "tower:construction") == QLatin1String("lattice") || anyOf(tag(tags, "building:material"), {"steel", "iron"}))) return Landmark::Iron;
    if (anyOf(names, {"tour eiffel", "eiffel tower"})) return Landmark::Iron;
    return Landmark::None;
}
/** @brief Vrai pour un repère nommé. */
bool namedLandmark(const QJsonObject& tags) {
    if (tag(tags, "name").isEmpty()) return false;
    const QString building = tag(tags, "building"), historic = tag(tags, "historic"), tourism = tag(tags, "tourism");
    for (const char* v : {"cathedral", "church", "temple", "mosque", "synagogue", "castle", "palace", "pagoda", "shrine", "amphitheatre"}) if (building == QLatin1String(v)) return true;
    for (const char* v : {"monument", "castle", "cathedral", "fort", "city_gate"}) if (historic == QLatin1String(v)) return true;
    return tourism == QLatin1String("museum") || tourism == QLatin1String("attraction") || tag(tags, "amenity") == QLatin1String("place_of_worship");
}
/** @brief Ce qu'un monument transmet à ses parties. Un musée ou une attraction sans autre précision ne transmet rien : son bâtiment peut être moderne. */
BuildingTraits landmarkTraits(const QJsonObject& tags) {
    BuildingTraits t;
    t.landmark = landmarkOf(tags);
    const QString building = tag(tags, "building"), historic = tag(tags, "historic"), material = tag(tags, "building:material");
    for (const char* v : {"cathedral", "church", "temple", "mosque", "synagogue", "pagoda", "shrine"}) if (building == QLatin1String(v)) t.use = BuildingUse::Religious;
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
        landmark = landmark || namedLandmark(tags);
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
        const BuildingTraits traits = landmarkTraits(tags);
        if (traits.use == BuildingUse::Unknown && traits.landmark == Landmark::None) continue;
        const QString type = element.value(QStringLiteral("type")).toString();
        if (type == QLatin1String("node")) { if (element.contains(QStringLiteral("lat"))) out.zones.append(LandmarkZone{{local(element)}, traits}); continue; }
        QList<QList<RingPoint>> lines;
        if (type == QLatin1String("way")) lines.append(lineOf(element.value(QStringLiteral("geometry")).toArray()));
        else for (const QJsonValue& m : element.value(QStringLiteral("members")).toArray()) {
            const QJsonObject member = m.toObject();
            const QString role = member.value(QStringLiteral("role")).toString();
            if (role == QLatin1String("outer") || role == QLatin1String("outline")) lines.append(lineOf(member.value(QStringLiteral("geometry")).toArray()));
        }
        for (const QList<RingPoint>& ring : joinRings(lines)) out.zones.append(LandmarkZone{ring, traits});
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
    for (const QJsonValue& value : elements) {
        const QJsonObject element = value.toObject();
        if (element.value(QStringLiteral("type")).toString() != QLatin1String("way")) continue;
        const QJsonObject tags = tagsOf(element);
        const QString part = tags.value(QStringLiteral("building:part")).toString().toLower();
        if (hasParts ? part.isEmpty() || part == QLatin1String("roof") : tags.value(QStringLiteral("name")).toString().isEmpty()) continue;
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
        shape.traits.landmark = landmarkOf(tags);
        if (material == QLatin1String("stone") || material == QLatin1String("limestone")) shape.traits.wall = WallMaterial::Stone;
        else if (material == QLatin1String("brick")) shape.traits.wall = WallMaterial::Brick;
        else if (material == QLatin1String("wood") || material == QLatin1String("timber")) shape.traits.wall = WallMaterial::Wood;
        else if (material == QLatin1String("concrete")) shape.traits.wall = WallMaterial::Concrete;
        if (roof == QLatin1String("slate")) shape.traits.roof = RoofMaterial::Slate;
        else if (roof == QLatin1String("tile") || roof == QLatin1String("tiles")) shape.traits.roof = RoofMaterial::Tile;
        else if (roof == QLatin1String("metal") || roof == QLatin1String("copper") || roof == QLatin1String("zinc")) shape.traits.roof = RoofMaterial::Zinc;
        else if (roof == QLatin1String("concrete")) shape.traits.roof = RoofMaterial::Concrete;
        readColor(tags.value(QStringLiteral("building:colour")).toString().toLatin1(), shape.traits.color);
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
    for (const BuildingOutline& shape : base.outlines) {
        bool replaced = false;
        if (!shape.rings.isEmpty() && !shape.rings.first().isEmpty()) {
            const QList<RingPoint>& ring = shape.rings.first();
            const double baseArea = qAbs(area2(ring)) / 2;
            double groundPartsArea = 0;
            for (const BuildingOutline& part : detailed.outlines) {
                if (part.bottom > 0.1 || part.rings.isEmpty() || part.rings.first().isEmpty()) continue;
                const QList<RingPoint>& partRing = part.rings.first();
                RingPoint center;
                for (const RingPoint& point : partRing) { center.x += point.x; center.y += point.y; }
                center.x /= partRing.size();
                center.y /= partRing.size();
                if (contains(ring, center)) groundPartsArea += qAbs(area2(partRing)) / 2;
            }
            replaced = baseArea > 0 && groundPartsArea >= baseArea * 0.6;
        }
        if (replaced) continue;
        BuildingOutline kept = shape;
        dressFromZones(detailed.zones, kept);
        combined.outlines.append(kept);
    }
    combined.outlines.append(detailed.outlines);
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
    for (const BuildingOutline& o : in.outlines) builder.noteSides(o);
    for (int i = 0; i < int(in.outlines.size()); ++i) builder.add(in.outlines[i], known.contains(i) ? &fixes[known.value(i)] : nullptr);
    out.first.append(0);
    for (const Cell& c : std::as_const(cells)) {
        out.vertices.append(c);
        out.first.append(int(out.vertices.size()));
    }
}

} // namespace gf
