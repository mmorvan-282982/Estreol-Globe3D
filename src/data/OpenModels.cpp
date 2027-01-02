/**
 * @file
 * @brief Géométrie des monuments et des ponts ajourés.
 */
#include "OpenModels.h"
#include "HarbourModels.h"
#include "HeritageModels.h"
#include "ModelShaper.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace gf {
using namespace model;
namespace {

/** @brief Courbe passant par des points, exponentielle entre deux : le profil d'une tour qui résiste au vent. */
double curve(const QList<RingPoint>& points, double h) {
    if (h <= points.first().x) return points.first().y;
    for (qsizetype k = 0; k + 1 < points.size(); ++k)
        if (h <= points[k + 1].x) {
            const double t = (h - points[k].x) / (points[k + 1].x - points[k].x), a = points[k].y, b = points[k + 1].y;
            return a > 0.5 && b > 0.5 ? a * qPow(b / a, t) : a + (b - a) * t;
        }
    return points.last().y;
}

// ---- Tours en treillis ----

/** @brief Tronçon de tour : bas, haut, nombre de panneaux, teinte. */
struct Stage { double from, to; int panels; Paint color; };
/**
 * @brief Quatre montants inclinés, chacun fait de quatre arêtes et de quatre faces en treillis.
 *
 * @param outer demi-largeur hors tout selon la hauteur
 * @param inner demi-largeur du vide entre deux montants ; 0 : les montants se sont rejoints
 */
void legs(Shaper& m, const QList<Stage>& stages, const QList<RingPoint>& outer, const QList<RingPoint>& inner, double thick0, double thick1, double top) {
    for (const Stage& s : stages)
        for (int k = 0; k < s.panels; ++k) {
            const double h0 = s.from + (s.to - s.from) * k / s.panels, h1 = s.from + (s.to - s.from) * (k + 1) / s.panels;
            const double a0 = curve(outer, h0), a1 = curve(outer, h1), b0 = curve(inner, h0), b1 = curve(inner, h1), t = thick0 + (thick1 - thick0) * (h0 + h1) / 2 / top;
            const Skin edge = plain(s.color);
            const bool joined = b1 < 0.8;
            for (int q = 0; q < 4; ++q) {
                const auto at = [&](double x, double y, double h) { return Shaper::turned({x, y, h}, q); };
                if (joined) {   // une seule cage
                    m.beam(at(-a0, -a0, h0), at(-a1, -a1, h1), t, t, edge);
                    m.lattice(at(-a0, -a0, h0), at(a0, -a0, h0), at(a1, -a1, h1), at(-a1, -a1, h1), s.color, Lattice::Cross, a0 * 2 > 1.5 * (h1 - h0) ? 2 : 1, 1, 0.11);
                    continue;
                }
                // Montant du coin (-, -) : les deux autres faces viennent de la rotation de ses voisins, donc chaque montant dessine les siennes.
                for (const auto& c : {std::pair<bool, bool>{false, false}, {true, false}, {true, true}, {false, true}})
                    m.beam(at(c.first ? -b0 : -a0, c.second ? -b0 : -a0, h0), at(c.first ? -b1 : -a1, c.second ? -b1 : -a1, h1), t, t, edge);
                for (bool in : {false, true}) {
                    const double y0 = in ? -b0 : -a0, y1 = in ? -b1 : -a1;
                    m.lattice(at(-a0, y0, h0), at(-b0, y0, h0), at(-b1, y1, h1), at(-a1, y1, h1), s.color, Lattice::Cross, 1, 1, 0.10);
                    m.lattice(at(y0, -a0, h0), at(y0, -b0, h0), at(y1, -b1, h1), at(y1, -a1, h1), s.color, Lattice::Cross, 1, 1, 0.10);
                }
            }
        }
}

void eiffel(QList<ModelVertex>& out) {
    // Cotes publiées : 124,9 m hors tout et 74,24 m entre piliers au sol ; étages à 57,6, 115,7 et 276,1 m, larges de 70,7 et 41 m ; 330 m avec l'antenne.
    Shaper m{out};
    const QList<RingPoint> outer{{0, 62.45}, {57.6, 33.6}, {115.7, 18.3}, {196, 8.3}, {276, 4.8}}, inner{{0, 37.12}, {57.6, 19.6}, {115.7, 8.8}, {168, 2.2}, {190, 0}};
    const Skin iron = plain(kEiffel), dark = plain(kEiffelDark), stone = masonry({196, 184, 160});
    legs(m, {{0, 50, 4, kEiffel}, {50, 57.6, 1, kEiffel}, {57.6, 108.5, 5, kEiffel}, {108.5, 115.7, 1, kEiffel}, {115.7, 190, 9, kEiffel}, {190, 268, 13, kEiffel}}, outer, inner, 1.35, 0.55, 276);
    for (int q = 0; q < 4; ++q) {
        const auto at = [&](double x, double y, double h) { return Shaper::turned({x, y, h}, q); };
        // Massifs de pierre sous chaque arête d'un pilier.
        for (double x : {-62.45, -37.1}) for (double y : {-62.45, -37.1}) {
            const P c = Shaper::turned({x, y, 0}, q);
            m.block(c.x - 3.6, c.x + 3.6, c.y - 3.6, c.y + 3.6, -4, 2.6, stone, 0.7);
        }
        // Grand arc décoratif : 74 m d'ouverture, clé à 39 m, dans le plan incliné de la façade.
        const double hc = 1.9, r0 = 37.1, r1 = 40.2, belt = 50;
        const auto onFace = [&](double x, double h) { return at(x, -curve(outer, h) - 0.25, h); };
        const auto round = [&](double r, double a) { return onFace(r * qCos(a), hc + r * qSin(a)); };
        constexpr int kArc = 34;
        const double from = 0.36;   // sous cet angle, l'arc est caché par le pilier
        for (int k = 0; k < kArc; ++k) {
            const double a = from + (kPi - 2 * from) * k / kArc, b = from + (kPi - 2 * from) * (k + 1) / kArc;
            m.beam(round(r0, a), round(r0, b), 1.5, 0.5, iron);
            m.beam(round(r1, a), round(r1, b), 1.2, 0.45, iron);
            m.lattice(round(r0, a), round(r0, b), round(r1, b), round(r1, a), kEiffel, Lattice::Diamond, 1, 1, 0.13);
            // Tympan : montants fins entre l'arc et la ceinture.
            const double xa = r1 * qCos(a), xb = r1 * qCos(b), ha = hc + r1 * qSin(a), hb = hc + r1 * qSin(b);
            if (qMin(ha, hb) > 17) m.lattice(onFace(xa, ha), onFace(xb, hb), onFace(xb, belt), onFace(xa, belt), kEiffel, Lattice::Truss, 1, 2, 0.055);
        }
        // Ceintures sous les deux premiers étages, puis entretoises entre montants, au-dessus du deuxième.
        const auto girder = [&](double h0, double h1, int across, double bar) {
            const double a = curve(outer, h0), b = curve(outer, h1);
            m.lattice(at(-a, -a - 0.2, h0), at(a, -a - 0.2, h0), at(b, -b - 0.2, h1), at(-b, -b - 0.2, h1), kEiffel, Lattice::Diamond, across, 1, bar);
            m.beam(at(-a, -a - 0.2, h0), at(a, -a - 0.2, h0), 1.0, 0.7, iron);
            m.beam(at(-b, -b - 0.2, h1), at(b, -b - 0.2, h1), 1.0, 0.7, iron);
            const double c = curve(inner, h0), d = curve(inner, h1);   // la même, côté vide
            m.lattice(at(-a, -c, h0), at(a, -c, h0), at(b, -d, h1), at(-b, -d, h1), kEiffel, Lattice::Diamond, across, 1, bar);
        };
        girder(50, 56.4, 12, 0.10);
        girder(108.5, 114.6, 7, 0.11);
        for (double h : {132.0, 148.5, 165.0, 181.5}) {
            const double a = curve(outer, h), b = curve(outer, h + 2.2);
            m.lattice(at(-a, -a, h), at(a, -a, h), at(b, -b, h + 2.2), at(-b, -b, h + 2.2), kEiffel, Lattice::Diamond, 6, 1, 0.13);
        }
        // Galeries : frise pleine, garde-corps, arcature.
        for (const auto& g : {std::pair<double, double>{57.6, 35.35}, {115.7, 20.5}}) {
            const double h = g.first, w = g.second;
            m.quad(at(-w, -w, h - 1.5), at(w, -w, h - 1.5), at(w, -w, h + 0.4), at(-w, -w, h + 0.4), at(0, -1, 0), iron);
            m.lattice(at(-w, -w, h + 0.4), at(w, -w, h + 0.4), at(w, -w, h + 1.6), at(-w, -w, h + 1.6), kEiffel, Lattice::Railing, qRound(w * 2 / 1.2), 1, 0.05);
            const int consoles = qRound(w * 2 / 4.4);
            for (int k = 0; k <= consoles; ++k) {
                const double x = -w + 2 * w * k / consoles, a = curve(outer, h - 5), keep = qBound(-a, x, a);
                m.beam(at(keep, -a, h - 5), at(x, -w + 0.2, h - 1.4), 0.35, 0.5, dark);
                m.beam(at(x, -w, h + 0.4), at(x, -w, h + 4.4), 0.28, 0.28, iron);
            }
            m.beam(at(-w, -w, h + 4.5), at(w, -w, h + 4.5), 0.6, 0.5, iron);
        }
        // Pavillons vitrés du premier étage, entre les piliers.
        const Skin glazed{{quint8(int(FacadeStyle::Glass) + 1), 250, 200, 0}, {176, 160, 142}, 3.0, 2.65};
        for (int s = 0; s < 1; ++s) {
            const P a = at(-15, -31.5, 58.1), b = at(15, -21.5, 58.1);
            m.block(qMin(a.x, b.x), qMax(a.x, b.x), qMin(a.y, b.y), qMax(a.y, b.y), 58.1, 63.4, glazed);
            m.block(qMin(a.x, b.x) - 0.6, qMax(a.x, b.x) + 0.6, qMin(a.y, b.y) - 0.6, qMax(a.y, b.y) + 0.6, 63.4, 63.9, dark, 0, true);
        }
        // Encorbellement du troisième étage.
        m.lattice(at(-4.95, -4.95, 266), at(4.95, -4.95, 266), at(8, -8, 275), at(-8, -8, 275), kEiffel, Lattice::Cross, 2, 1, 0.12);
        for (double x : {-1.0, -0.33, 0.33, 1.0}) m.beam(at(4.95 * x, -4.95, 266), at(8 * x, -8, 275), 0.35, 0.5, iron);
        m.lattice(at(-6.6, -6.6, 280.6), at(6.6, -6.6, 280.6), at(6.0, -6.0, 284.4), at(-6.0, -6.0, 284.4), kEiffel, Lattice::Railing, 10, 1, 0.05);
        // Campanile : quatre arcs croisés.
        QList<P> rib;
        for (int k = 0; k <= 6; ++k) { const double a = k * kPi / 12; rib.append(at(-4.6 * qCos(a), -4.6 * qCos(a), 284 + 10 * qSin(a))); }
        m.rope(rib, 0.45, iron);
    }
    m.ring(35.35, 13.5, 57.2, 57.9, dark);
    m.ring(20.5, 5.5, 115.3, 116.0, dark);
    m.ring(13.5, 5.0, 120.6, 121.1, dark);
    const Skin cabin{{quint8(int(FacadeStyle::Glass) + 1), 250, 200, 0}, {150, 130, 108}, 3.0, 4.6};
    m.block(-11, 11, -11, 11, 116, 120.6, cabin);
    m.ring(8, 0, 275, 275.7, dark);
    m.block(-7.4, 7.4, -7.4, 7.4, 275.7, 279.8, cabin);
    m.ring(8, 0, 279.8, 280.6, dark);
    m.block(-3.4, 3.4, -3.4, 3.4, 280.6, 288, iron, 0.4);
    m.lathe(0, 0, {{2.6, 293.6}, {2.6, 296}, {1.9, 298.4}, {0.9, 300}}, iron);
    m.lathe(0, 0, {{0.95, 300}, {0.95, 311}, {0.6, 311.2}, {0.6, 320}, {0.28, 320.2}, {0.12, 330}}, plain({150, 146, 140}), 8);
}

void tokyoTower(QList<ModelVertex>& out) {
    // 332,9 m ; plates-formes vers 150 et 250 m. Écart des pieds et bandes de peinture : de mémoire, à vérifier.
    Shaper m{out};
    constexpr Paint orange{214, 70, 36}, white{232, 230, 224};
    const QList<RingPoint> outer{{0, 47}, {55, 28}, {145, 11.5}, {223, 5.2}, {253, 4.0}, {333, 0.6}}, inner{{0, 33}, {55, 17}, {110, 4.0}, {128, 0}};
    legs(m, {{0, 56, 5, orange}, {56, 145, 9, orange}, {157, 178, 3, white}, {178, 200, 3, orange}, {200, 223, 4, white}, {232, 248, 3, orange}}, outer, inner, 1.5, 0.45, 333);
    const Skin red = plain(orange), pale = plain(white), glazed{{quint8(int(FacadeStyle::Glass) + 1), 250, 200, 0}, {200, 204, 206}, 3.0, 4.5};
    for (int q = 0; q < 4; ++q) {
        const auto at = [&](double x, double y, double h) { return Shaper::turned({x, y, h}, q); };
        const double a = curve(outer, 38), b = curve(outer, 44);
        m.lattice(at(-a, -a, 38), at(a, -a, 38), at(b, -b, 44), at(-b, -b, 44), orange, Lattice::Diamond, 10, 1, 0.10);
        QList<P> arc;   // arc bas entre deux pieds
        for (int k = 0; k <= 16; ++k) { const double t = kPi * k / 16, h = 6 + 31 * qSin(t); arc.append(at(-curve(inner, h) * qCos(t) * 1.02, -curve(outer, h), h)); }
        m.rope(arc, 1.0, red);
    }
    m.block(-30, 30, -30, 30, -4, 17, Skin{{quint8(int(FacadeStyle::Concrete) + 1), 5, 200, 0}, {200, 196, 188}, 3.2, 3.4});
    m.block(-14.5, 14.5, -14.5, 14.5, 145, 147, pale, 0, true);
    m.block(-14, 14, -14, 14, 147, 156, glazed);
    m.ring(14.5, 0, 156, 157, pale);
    m.block(-7, 7, -7, 7, 223, 224.5, pale, 0, true);
    m.block(-6.6, 6.6, -6.6, 6.6, 224.5, 231, glazed);
    m.ring(7, 0, 231, 232, pale);
    for (const Stage& s : {Stage{248, 268, 1, white}, Stage{268, 290, 1, orange}, Stage{290, 312, 1, white}, Stage{312, 333, 1, orange}})
        m.lathe(0, 0, {{curve(outer, s.from) * 0.55, s.from}, {curve(outer, s.to) * 0.55, s.to}}, plain(s.color), 8);
}

// ---- Arcs et portes ----

void etoile(QList<ModelVertex>& out) {   // 49,54 × 44,82 × 22,21 m ; grande voûte 29,19 × 14,62 m, petite 18,68 × 8,44 m
    ArchPlan p{44.82, 22.21, 49.54, 14.62, 29.19};
    p.sideOpening = 8.44;
    p.sideCrown = 18.68;
    p.reliefs = true;
    buildArch(out, p);
}
void carrousel(QList<ModelVertex>& out) {   // 19 × 23 × 7,3 m ; passages : de mémoire, à vérifier
    ArchPlan p{23.0, 7.3, 15.0, 4.0, 8.2};
    p.flank = 2.7;
    p.flankCrown = 5.5;
    p.sideOpening = 2.7;
    p.sideCrown = 5.5;
    p.tint[0] = 218; p.tint[1] = 198; p.tint[2] = 172;
    buildArch(out, p);
    Shaper m{out};
    const Skin bronze = plain({86, 112, 98}), gilt = plain(kGilt), marble = plain({198, 132, 116});
    for (double y : {-3.95, 3.95}) for (double x : {-10.4, -4.0, 4.0, 10.4}) m.lathe(x, y, {{0.62, 0}, {0.62, 1.6}, {0.42, 1.8}, {0.36, 8.1}, {0.58, 8.7}}, marble, 10);
    for (double x : {-2.1, -0.75, 0.75, 2.1}) { m.block(x - 0.32, x + 0.32, -1.6, 0.7, 15.9, 17.3, bronze, 0.15); m.figure(x, -1.7, 16.7, 1.6, bronze, 0.2); m.block(x - 0.12, x + 0.12, -1.5, -1.2, 15, 16, bronze); m.block(x - 0.12, x + 0.12, 0.2, 0.5, 15, 16, bronze); }
    m.figure(0, 1.8, 15.2, 3.8, bronze);
    for (double x : {-3.6, 3.6}) m.figure(x, 0, 15, 3.4, gilt);
}
void grandeArche(QList<ModelVertex>& out) {   // 110 × 108 × 112 m ; vide de 70 m environ, de mémoire, à vérifier
    Shaper m{out};
    const Skin marble = plain({228, 228, 226}), glass{{quint8(int(FacadeStyle::Glass) + 1), 33, 200, 0}, {190, 200, 208}, 3.4, 3.44};
    const auto place = [](double u, double v, double h) { return P{u, v, h}; };
    const Opening hole{Opening::Flat, 0, 35, 0, 92};
    for (double v : {-56.0, 56.0}) m.pierced(-54, 54, 0, 110, {hole}, {0, v, 0}, marble, [&](double u, double h) { return P{u, v, h}; });
    // Côtés et parois du vide : bureaux vitrés, encadrés de marbre.
    for (double s : {-1.0, 1.0}) {
        m.quad({54 * s, -56, 0}, {54 * s, 56, 0}, {54 * s, 56, 110}, {54 * s, -56, 110}, {s, 0, 0}, glass);
        m.quad({35 * s, -56, 0}, {35 * s, 56, 0}, {35 * s, 56, 92}, {35 * s, -56, 92}, {-s, 0, 0}, glass);
    }
    m.quad({-35, -56, 92}, {35, -56, 92}, {35, 56, 92}, {-35, 56, 92}, {0, 0, -1}, marble);
    m.quad({-54, -56, 110}, {54, -56, 110}, {54, 56, 110}, {-54, 56, 110}, {0, 0, 1}, marble);
    m.tunnel(hole, -56.6, -56, marble, place);
    m.block(-54, 54, -58, 58, -4, 0.6, marble);
    // Ascenseurs panoramiques, dans le vide, tenus par un treillis.
    for (double x : {-11.0, -6.5}) m.lattice({x, 14, 0}, {x + 4, 14, 0}, {x + 4, 14, 92}, {x, 14, 92}, {214, 216, 218}, Lattice::Cross, 1, 23, 0.07);
}
void brandenburg(QList<ModelVertex>& out) {   // 62,5 × 11 × 26 m : la porte seule, sans ses ailes ; écart des colonnes estimé
    Shaper m{out};
    const Skin stone = masonry({206, 190, 158}), smooth = plain({208, 192, 160}), bronze = plain({84, 118, 102});
    constexpr double xs[] = {-20.2, -12.9, -5.65, 5.65, 12.9, 20.2};   // cinq passages, celui du milieu plus large
    for (double x : xs) {
        m.block(x - 0.85, x + 0.85, -3.7, 3.7, -4, 13.5, stone);
        for (double y : {-4.6, 4.6}) m.lathe(x, y, {{1.15, -4}, {1.15, 0.5}, {0.88, 0.7}, {0.76, 12.6}, {1.1, 13.2}, {1.1, 13.5}}, smooth, 16);
    }
    m.block(-22.4, 22.4, -5.8, 5.8, 13.5, 16.4, stone, 0, true);
    m.block(-22.9, 22.9, -6.3, 6.3, 16.4, 17.0, smooth, 0, true);
    m.block(-20.4, 20.4, -4.8, 4.8, 17.0, 19.6, stone);
    m.block(-7.6, 7.6, -5.2, 5.2, 17.0, 20.3, stone);
    for (double x : {-2.4, -0.8, 0.8, 2.4}) { m.block(x - 0.38, x + 0.38, -1.0, 1.9, 21.7, 23.2, bronze, 0.2); m.block(x - 0.15, x + 0.15, 1.2, 1.5, 20.3, 21.9, bronze); m.block(x - 0.15, x + 0.15, -0.7, -0.4, 20.3, 21.9, bronze); m.figure(x, 2.0, 22.4, 1.9, bronze, 0.2); }
    m.figure(0, -2.4, 20.6, 4.6, bronze);
    m.beam({0.8, -2.4, 21}, {0.8, -2.4, 26}, 0.16, 0.16, bronze);
}
void gatewayArch(QList<ModelVertex>& out) {   // 192 m de haut et de large ; section triangulaire de 16,5 m au pied, 5,2 m à la clé
    Shaper m{out};
    const Skin steel = plain({206, 210, 214});
    const double c = 3.0022, half = 91.2, top = 190.5;   // chaînette pondérée : ligne des centres
    const auto line = [&](double x) { return top - 21.0 * (std::cosh(c * x / half) - 1) * (top / (21.0 * (std::cosh(c) - 1))); };
    constexpr int n = 64;
    P last[3] = {};
    for (int k = 0; k <= n; ++k) {
        const double s = -1 + 2.0 * k / n, x = half * std::asinh(s * std::sinh(c)) / c, h = line(x);   // points serrés le long des jambes
        const double e = 0.05, slope = (line(x + e) - line(x - e)) / (2 * e), l = qHypot(1, slope), side = 16.5 - 11.3 * h / top, r = side / qSqrt(3.0);
        const P inward{slope / l * (slope > 0 ? 1 : 1), 0, -1 / l}, center{x, 0, h};
        const P p[3] = {center + inward * r, center + inward * (-r / 2) + P{0, side / 2, 0}, center + inward * (-r / 2) - P{0, side / 2, 0}};
        if (k) for (int i = 0; i < 3; ++i) { const int j = (i + 1) % 3; m.quad(last[i], last[j], p[j], p[i], (p[i] + p[j]) * 0.5 - center, steel); }
        std::copy(p, p + 3, last);
    }
}

// ---- Ponts ----

/** @brief Chaussée d'un pont droit : dalle, bordures et garde-corps. */
void roadway(Shaper& m, double half, double y0, double y1, double h, double thick, const Paint& steel, const Paint& road = kAsphalt) {
    const int n = qMax(1, qRound((y1 - y0) / 40));
    for (int k = 0; k < n; ++k) {
        const double a = y0 + (y1 - y0) * k / n, b = y0 + (y1 - y0) * (k + 1) / n;
        m.quad({-half, a, h}, {half, a, h}, {half, b, h}, {-half, b, h}, {0, 0, 1}, plain(road));
        m.quad({-half, a, h - thick}, {half, a, h - thick}, {half, b, h - thick}, {-half, b, h - thick}, {0, 0, -1}, plain(steel));
        for (double s : {-1.0, 1.0}) {
            m.quad({half * s, a, h - thick}, {half * s, b, h - thick}, {half * s, b, h + 0.25}, {half * s, a, h + 0.25}, {s, 0, 0}, plain(steel));
            m.quad({(half - 2.4) * s, a, h + 0.22}, {half * s, a, h + 0.22}, {half * s, b, h + 0.22}, {(half - 2.4) * s, b, h + 0.22}, {0, 0, 1}, plain({150, 146, 140}));   // trottoir
            m.lattice({half * s, a, h + 0.25}, {half * s, b, h + 0.25}, {half * s, b, h + 1.45}, {half * s, a, h + 1.45}, steel, Lattice::Railing, qMax(1, qRound((b - a) / 1.3)), 1, 0.05);
        }
    }
}
/** @brief Poutre raidissante sous un tablier : deux faces en treillis et un contreventement horizontal. */
void stiffening(Shaper& m, double half, double y0, double y1, double h, double depth, const Paint& steel) {
    const int n = qMax(1, qRound((y1 - y0) / 45));
    for (int k = 0; k < n; ++k) {
        const double a = y0 + (y1 - y0) * k / n, b = y0 + (y1 - y0) * (k + 1) / n;
        for (double s : {-1.0, 1.0}) {
            const double x = half * s;
            m.lattice({x, a, h - depth}, {x, b, h - depth}, {x, b, h}, {x, a, h}, steel, Lattice::Truss, qMax(1, qRound((b - a) / depth)), 1, 0.075);
            m.beam({x, a, h - depth}, {x, b, h - depth}, 0.7, 0.7, plain(steel));
            m.beam({x, a, h}, {x, b, h}, 0.7, 0.7, plain(steel));
        }
        m.lattice({-half, a, h - depth}, {half, a, h - depth}, {half, b, h - depth}, {-half, b, h - depth}, steel, Lattice::Cross, qMax(1, qRound(half * 2 / 14)), qMax(1, qRound((b - a) / 14)), 0.06);
    }
}

/** @brief Cotes d'un pont suspendu. */
struct Suspension {
    double main, side;   ///< Portées (m)
    double tower, deck;   ///< Hauteurs (m)
    double half;   ///< Demi-écart des câbles (m)
    double depth, low;   ///< Hauteur de la poutre raidissante ; écart entre câble et tablier au milieu (m)
    double cable, spacing;   ///< Diamètre d'un câble, écart des suspentes (m)
    double approach;   ///< Viaduc d'accès, de chaque côté (m)
    Paint steel;
    QList<double> planes;   ///< Place des nappes de câbles ; vide pour ±half
};
void suspended(Shaper& m, const Suspension& b) {
    const Skin steel = plain(b.steel);
    const double sag = b.tower - b.deck - b.low, end = b.main / 2 + b.side;
    const auto cable = [&](double y) {
        const double a = qAbs(y);
        if (a <= b.main / 2) return b.deck + b.low + sag * qPow(2 * a / b.main, 2);
        const double t = (a - b.main / 2) / b.side;
        return b.tower + (b.deck + 1 - b.tower) * t - 4 * sag * qPow(b.side / b.main, 2) * t * (1 - t);
    };
    const QList<double> planes = b.planes.isEmpty() ? QList<double>{-b.half, b.half} : b.planes;
    const auto net = [&](double y0, double y1) {
        const int n = qMax(2, qRound((y1 - y0) / 30));
        for (int k = 0; k < n; ++k) {
            const double a = y0 + (y1 - y0) * k / n, c = y0 + (y1 - y0) * (k + 1) / n;
            for (double x : planes) {
                m.beam({x, a, cable(a)}, {x, c, cable(c)}, b.cable, b.cable, steel);
                m.lattice({x, a, b.deck}, {x, c, b.deck}, {x, c, cable(c)}, {x, a, cable(a)}, b.steel, Lattice::Hangers, qMax(1, qRound((c - a) / b.spacing)), 1, 0.20 / b.spacing);
            }
        }
    };
    net(-end, -b.main / 2);
    net(-b.main / 2, b.main / 2);
    net(b.main / 2, end);
    roadway(m, b.half, -end - b.approach, end + b.approach, b.deck, 0.9, b.steel);
    stiffening(m, b.half, -end - b.approach, end + b.approach, b.deck - 0.6, b.depth, b.steel);
    for (double s : {-1.0, 1.0}) {   // massifs d'ancrage, puis piles d'accès
        m.block(-b.half - 2, b.half + 2, s > 0 ? end - 6 : -end - 22, s > 0 ? end + 22 : -end + 6, -4, b.deck - b.depth - 0.6, plain(kConcrete), 1.0);
        for (double y = end + 60; y < end + b.approach + 1; y += 45)
            for (double x : {-b.half * 0.8, b.half * 0.8}) m.beam({x, s * y, -4}, {x, s * y, b.deck - b.depth - 0.6}, 2.2, 2.2, steel);
    }
}
/** @brief Pylône d'acier : deux jambes qui s'amincissent par paliers, entretoises pleines au-dessus du tablier, croix dessous. */
void portal(Shaper& m, double y, double half, double top, double deck, double wide, double deep, const Paint& color, const QList<double>& struts, double pier) {
    const Skin steel = plain(color);
    const QList<double> steps{pier, deck + 0.02 * top, deck + (top - deck) * 0.30, deck + (top - deck) * 0.56, deck + (top - deck) * 0.80, top};
    for (double s : {-1.0, 1.0}) {
        for (qsizetype k = 0; k + 1 < steps.size(); ++k) {
            const double w = wide * (1 - 0.10 * double(k)), d = deep * (1 - 0.10 * double(k));
            m.block(half * s - w / 2, half * s + w / 2, y - d / 2, y + d / 2, steps[k], steps[k + 1], steel);
            m.block(half * s - w * 0.28, half * s + w * 0.28, y - d / 2 - 0.55, y + d / 2 + 0.55, steps[k], steps[k + 1] - 1.2, steel);   // cannelure en saillie
        }
        m.block(half * s - 2.2, half * s + 2.2, y - 3, y + 3, top, top + 1.6, steel);
    }
    const double in = half - wide / 2 + 0.6;
    for (qsizetype k = 0; k < struts.size(); ++k) {
        const double h = struts[k], tall = 9.0 - 1.0 * double(k);
        m.block(-in, in, y - deep * 0.30, y + deep * 0.30, h - tall, h, steel, 0, true);
        m.block(-in * 0.92, in * 0.92, y - deep * 0.36, y + deep * 0.36, h - tall * 0.72, h - tall * 0.28, steel, 0, true);
    }
    const double floor = deck - 10;
    for (int k = 0; k < 2; ++k) {
        const double a = pier + (floor - pier) * k / 2, b = pier + (floor - pier) * (k + 1) / 2;
        for (double q : {-0.25, 0.25}) { m.beam({-in, y + deep * q, a}, {in, y + deep * q, b}, 1.3, 2.0, steel); m.beam({in, y + deep * q, a}, {-in, y + deep * q, b}, 1.3, 2.0, steel); }
        m.beam({-in, y, b}, {in, y, b}, deep * 0.5, 2.2, steel);
    }
}
void goldenGate(QList<ModelVertex>& out) {   // 343 + 1280 + 343 m ; pylônes 227 m ; tablier large de 27 m, poutre de 7,6 m, tirant d'air de 67 m
    Shaper m{out};
    constexpr Paint orange{196, 66, 48};
    suspended(m, {1280, 343, 227, 75.5, 13.7, 7.6, 3.5, 0.92, 15.2, 200, orange, {}});
    for (double y : {-640.0, 640.0}) {
        portal(m, y, 13.7, 227, 75.5, 10, 16, orange, {116, 152, 187, 222}, 13);
        m.block(-30, 30, y - 15, y + 15, -6, 13, plain(kConcrete), 1.5);
    }
}
void lisbon(QList<ModelVertex>& out) {   // 1013 m entre pylônes, hauts de 190 m ; tablier à 70 m ; travées de rive de 483 m : de mémoire, à vérifier
    Shaper m{out};
    constexpr Paint red{184, 62, 46};
    suspended(m, {1013, 483, 190.5, 78, 11.7, 10.6, 4, 0.60, 23.0, 0, red, {}});
    for (double y : {-506.5, 506.5}) {
        for (double s : {-1.0, 1.0}) m.block(s * 11.7 - 3, s * 11.7 + 3, y - 4.5, y + 4.5, 8, 190.5, plain(red), 0.6);
        for (int k = 0; k < 7; ++k) { const double a = 8 + k * 25.5; if (k == 2) continue; for (double q : {-1.0, 1.0}) m.beam({-9 * q, y, a}, {9 * q, y, a + 24}, 1.5, 1.8, plain(red)); m.beam({-9, y, a + 25}, {9, y, a + 25}, 4, 1.8, plain(red)); }
        m.block(-24, 24, y - 13, y + 13, -6, 8, plain(kConcrete), 1);
    }
}
void brooklyn(QList<ModelVertex>& out) {   // 280 + 486,3 + 280 m, large de 26 m ; tours de granite de 84 m à deux baies en ogive, tirant d'air de 41 m
    Shaper m{out};
    constexpr Paint steel{176, 160, 136}, granite{172, 156, 134};
    Suspension b{486.3, 280, 82, 45, 12.6, 5.5, 2, 0.40, 2.3, 150, steel, {-12.6, -4.0, 4.0, 12.6}};
    suspended(m, b);
    const Skin stone = masonry(granite), cap = plain({160, 146, 126});
    for (double y : {-243.15, 243.15}) {
        const auto place = [y](double u, double v, double h) { return P{u, y + v, h}; };
        m.block(-21.5, 21.5, y - 9.2, y + 9.2, -6, 36, stone, 1.2);
        const Opening left{Opening::Pointed, -8.3, 5.15, 36, 62.5}, right{Opening::Pointed, 8.3, 5.15, 36, 62.5};
        m.wall(-19.8, 19.8, -7.4, 7.4, 36, 80, {left, right}, stone, stone, place);
        for (const Opening& o : {left, right}) { m.archivolt(o, 0.9, 7.4, 0.35, cap, place); m.archivolt(o, 0.9, -7.4, -0.35, cap, place); }
        for (double x : {-19.8, 0.0, 19.8}) m.block(x - 2.0, x + 2.0, y - 8.6, y + 8.6, 36, 78, stone, 0.35);   // contreforts
        m.block(-21.4, 21.4, y - 8.9, y + 8.9, 79, 81.4, cap, 0, true);
        m.block(-20.6, 20.6, y - 8.2, y + 8.2, 81.4, 84.3, stone);
        for (double x : b.planes)   // haubans en éventail, propres à ce pont
            for (double s : {-1.0, 1.0}) for (int k = 1; k <= 12; ++k) m.beam({x, y + s * 7.4, 80}, {x, y + s * (7.4 + 9.4 * k), 45}, 0.09, 0.09, plain(steel));
    }
}

void sydneyHarbour(QList<ModelVertex>& out) {   // arc de 503 m, sommet à 134 m ; 48,8 m de large ; tirant d'air de 49 à 52 m ; pylônes de 89 m
    Shaper m{out};
    constexpr Paint grey{118, 126, 130};
    const Skin steel = plain(grey), granite = masonry({196, 178, 148});
    const double half = 251.5, deck = 59;
    const auto low = [&](double y) { return 8 + 108 * (1 - qPow(y / half, 2)); };
    const auto high = [&](double y) { return 65 + 69 * (1 - qPow(qAbs(y / half), 2.1)); };
    constexpr int n = 28;
    for (int k = 0; k < n; ++k) {
        const double a = -half + 2 * half * k / n, b = -half + 2 * half * (k + 1) / n;
        for (double x : {-14.9, 14.9}) {
            m.beam({x, a, low(a)}, {x, b, low(b)}, 1.6, 2.6, steel);
            m.beam({x, a, high(a)}, {x, b, high(b)}, 1.4, 2.0, steel);
            m.beam({x, a, low(a)}, {x, a, high(a)}, 1.0, 1.2, steel);
            if (k < n / 2) m.beam({x, a, high(a)}, {x, b, low(b)}, 0.9, 1.2, steel); else m.beam({x, a, low(a)}, {x, b, high(b)}, 0.9, 1.2, steel);
            if (k) m.beam({x, a, qMin(low(a), deck)}, {x, a, qMax(low(a), deck)}, 0.6, 0.6, steel);   // suspente, ou poteau près des appuis
        }
        if (low(a) > deck + 8 || low(b) > deck + 8 || high(a) < 0) m.lattice({-14.9, a, low(a)}, {14.9, a, low(a)}, {14.9, b, low(b)}, {-14.9, b, low(b)}, grey, Lattice::Cross, 2, 1, 0.07);
        if (qMin(high(a), high(b)) > deck + 14) m.lattice({-14.9, a, high(a)}, {14.9, a, high(a)}, {14.9, b, high(b)}, {-14.9, b, high(b)}, grey, Lattice::Cross, 2, 1, 0.07);
    }
    m.beam({14.9, half, low(half)}, {14.9, half, high(half)}, 1.4, 1.4, steel);
    m.beam({-14.9, half, low(half)}, {-14.9, half, high(half)}, 1.4, 1.4, steel);
    roadway(m, 24.4, -half - 285, half + 285, deck, 1.6, grey);
    stiffening(m, 14.9, -half - 285, -half - 20, deck - 1.4, 9, grey);
    stiffening(m, 14.9, half + 20, half + 285, deck - 1.4, 9, grey);
    for (double s : {-1.0, 1.0}) {
        const double y = s * (half + 22);
        m.block(-34, 34, y - 17, y + 17, -6, 38, granite, 1.0);
        for (double x : {-29.5, 29.5}) {
            m.block(x - 6.6, x + 6.6, y - 9.5, y + 9.5, 38, 80, granite, 1.0);
            m.block(x - 6.4, x + 6.4, y - 9.3, y + 9.3, 80, 81.6, plain({200, 184, 156}), 0, true);
            m.block(x - 4.9, x + 4.9, y - 7.6, y + 7.6, 81.6, 89, granite, 0.6);
        }
        for (int k = 1; k <= 5; ++k) for (double x : {-14.9, 14.9}) m.block(x - 2.6, x + 2.6, s * (half + 20 + 52 * k) - 2.4, s * (half + 20 + 52 * k) + 2.4, -4, deck - 10.4, granite, 0.4);
    }
}

void millau(QList<ModelVertex>& out) {   // 204 + 6 × 342 + 204 m ; large de 32 m, épais de 4,2 m ; pente de 3,025 % ; pylônes de 87 m ; 11 paires de haubans tous les 12,51 m
    Shaper m{out};
    constexpr Paint white{226, 228, 228};
    const Skin steel = plain(white), concrete = plain({204, 200, 190}), stay = plain({236, 236, 234});
    const auto high = [](double y) { return 275 - 0.03025 * (y - 513); };   // l'axe y va vers le nord ; la chaussée monte vers le sud
    const auto bend = [](double y) { return y * y / 40000 - 18.9; };   // rayon de 20 km
    const auto at = [&](double x, double y, double h) { return P{x + bend(y), y, h}; };
    constexpr int n = 60;
    for (int k = 0; k < n; ++k) {
        const double a = -1230 + 2460.0 * k / n, b = -1230 + 2460.0 * (k + 1) / n, ha = high(a), hb = high(b);
        m.quad(at(-14, a, ha), at(14, a, ha), at(14, b, hb), at(-14, b, hb), {0, 0, 1}, plain(kAsphalt));
        m.quad(at(-2.1, a, ha + 0.1), at(2.1, a, ha + 0.1), at(2.1, b, hb + 0.1), at(-2.1, b, hb + 0.1), {0, 0, 1}, steel);
        m.quad(at(-7, a, ha - 4.2), at(7, a, ha - 4.2), at(7, b, hb - 4.2), at(-7, b, hb - 4.2), {0, 0, -1}, steel);
        for (double s : {-1.0, 1.0}) {   // caisson trapézoïdal, puis écran brise-vent translucide
            m.quad(at(7 * s, a, ha - 4.2), at(7 * s, b, hb - 4.2), at(16 * s, b, hb - 0.6), at(16 * s, a, ha - 0.6), {s, 0, -1}, steel);
            m.quad(at(14 * s, a, ha), at(14 * s, b, hb), at(16 * s, b, hb - 0.6), at(16 * s, a, ha - 0.6), {s * 0.3, 0, 1}, steel);
            m.lattice(at(15.4 * s, a, ha - 0.3), at(15.4 * s, b, hb - 0.3), at(16 * s, b, hb + 3), at(16 * s, a, ha + 3), {210, 220, 224}, Lattice::Railing, 20, 1, 0.09);
        }
    }
    for (int k = 0; k < 7; ++k) {
        const double y = 1026 - 342.0 * k, h = high(y), fork = qMax(4.0, h - 94.2);
        const P c = at(0, y, 0);
        // Pile : un fût qui s'amincit, puis deux colonnes minces sur les 90 derniers mètres.
        m.block(c.x - 9.5, c.x + 9.5, y - 8.5, y + 8.5, -6, fork, concrete, 1.4);
        for (double s : {-1.0, 1.0}) {
            m.beam({c.x, y + s * 4.8, fork - 0.5}, {c.x, y + s * 7.6, h - 4.2}, 12.0, 3.2, concrete);
            m.beam({c.x, y + s * 7.8, h}, {c.x, y + s * 1.2, h + 38}, 3.2, 2.0, steel);
            for (int q = 0; q < 11; ++q) {
                const double from = h + 40 + 3.4 * q, reach = 34 + 12.51 * q;
                m.beam({c.x, y + s * 1.2, from}, at(0, y + s * reach, high(y + s * reach)), 0.45, 0.45, stay);
            }
        }
        m.block(c.x - 1.6, c.x + 1.6, y - 1.9, y + 1.9, h + 37, h + 87, steel, 0.5);
    }
}

void pontDuGard(QList<ModelVertex>& out) {   // 6, 11 et 35 arches ; 142, 242 et 275 m ; épaisseurs 6,36, 4,56 et 3,06 m ; 48,77 m en tout. Arches égales, une simplification
    Shaper m{out};
    const Skin stone = masonry({206, 180, 132}), ledge = plain({196, 170, 124});
    const auto place = [](double u, double v, double h) { return P{v, u, h}; };
    const auto tier = [&](double length, double thick, double h0, double h1, int arches, double pier, double shift) {
        const double pitch = length / arches, half = (pitch - pier) / 2;
        QList<Opening> o;
        for (int k = 0; k < arches; ++k) o.append({Opening::Round, shift - length / 2 + pitch * (k + 0.5), half, h0, h1 - half - (h1 - h0 > 10 ? 1.9 : 1.6)});
        m.wall(shift - length / 2 - pier / 2, shift + length / 2 + pier / 2, -thick / 2, thick / 2, h0, h1, o, stone, stone, place);
        for (const Opening& a : o) if (h1 - h0 > 10) { m.archivolt(a, 1.1, thick / 2, 0.18, ledge, place); m.archivolt(a, 1.1, -thick / 2, -0.18, ledge, place); }
        m.block(-thick / 2 - 0.35, thick / 2 + 0.35, shift - length / 2 - pier / 2, shift + length / 2 + pier / 2, h1 - 0.7, h1, ledge, 0, true);
    };
    tier(142.35, 6.36, -4, 21.87, 6, 4.6, 8);
    tier(242.55, 4.56, 21.87, 41.37, 11, 4.2, 0);
    tier(275, 3.06, 41.37, 48.77, 35, 3.0, 0);
    // Les piles des étages hauts descendent jusqu'au rocher : le relief les coupe où il faut.
    for (int k = 0; k <= 11; ++k) { const double u = -242.55 / 2 + 242.55 / 11 * k; if (qAbs(u - 8) > 142.35 / 2) m.block(-2.28, 2.28, u - 2.1, u + 2.1, -4, 21.87, stone); }
    for (int k = 0; k <= 35; ++k) { const double u = -275 / 2.0 + 275 / 35.0 * k; if (qAbs(u) > 242.55 / 2 + 2) m.block(-1.53, 1.53, u - 1.5, u + 1.5, -4, 41.37, stone); }
}

void alexandre(QList<ModelVertex>& out) {   // un arc très plat de 107,5 m, 40 m de large ; pylônes de 17 m à statues dorées. Hauteurs de l'arc et du tablier : de mémoire, à vérifier
    Shaper m{out};
    constexpr Paint steel{168, 176, 164}, garland{196, 170, 104};
    const Skin rib = plain(steel), gold = plain(garland), gilt = plain(kGilt), stone = masonry(kStone), smooth = plain(kStone);
    const double half = 53.75, foot = 1.6, crown = 7.7, deck = 9.0;
    const auto arc = [&](double y) { return foot + (crown - foot) * (1 - y * y / (half * half)); };
    const auto road = [&](double y) { return deck - 0.9 * y * y / (half * half); };
    constexpr int n = 24;
    for (int k = 0; k < n; ++k) {
        const double a = -half + 2 * half * k / n, b = -half + 2 * half * (k + 1) / n;
        for (int q = 0; q < 8; ++q) {   // huit fermes sur les quinze
            const double x = -19.4 + 38.8 * q / 7;
            m.beam({x, a, arc(a)}, {x, b, arc(b)}, 0.5, 1.0, rib);
            if (road(a) - arc(a) > 1.7) m.lattice({x, a, arc(a)}, {x, b, arc(b)}, {x, b, road(b) - 0.6}, {x, a, road(a) - 0.6}, steel, Lattice::Truss, 2, 1, 0.07);
        }
        m.quad({-20, a, road(a)}, {20, a, road(a)}, {20, b, road(b)}, {-20, b, road(b)}, {0, 0, 1}, plain(kAsphalt));
        m.quad({-20, a, road(a) - 0.7}, {20, a, road(a) - 0.7}, {20, b, road(b) - 0.7}, {-20, b, road(b) - 0.7}, {0, 0, -1}, rib);
        for (double s : {-1.0, 1.0}) {
            m.quad({20 * s, a, road(a) - 0.7}, {20 * s, b, road(b) - 0.7}, {20 * s, b, road(b) + 0.2}, {20 * s, a, road(a) + 0.2}, {s, 0, 0}, rib);
            m.lathe(20.15 * s, (a + b) / 2, {{0.10, road(a) - 0.9}, {0.42, road(a) - 0.5}, {0.30, road(a)}, {0.05, road(a) + 0.15}}, gold, 8);   // guirlande
            m.lattice({19.8 * s, a, road(a) + 0.2}, {19.8 * s, b, road(b) + 0.2}, {19.8 * s, b, road(b) + 1.3}, {19.8 * s, a, road(a) + 1.3}, steel, Lattice::Railing, 5, 1, 0.09);
            if (k % 3 == 1) { m.beam({19.3 * s, a, road(a)}, {19.3 * s, a, road(a) + 4.2}, 0.22, 0.22, plain({92, 84, 62})); m.lathe(19.3 * s, a, {{0.05, road(a) + 4.0}, {0.38, road(a) + 4.4}, {0.30, road(a) + 4.8}, {0.02, road(a) + 5.0}}, plain({240, 232, 204}), 8); }
        }
    }
    for (double s : {-1.0, 1.0}) {
        const double y0 = s > 0 ? half - 0.5 : -half - 20, y1 = s > 0 ? half + 20 : -half + 0.5;
        m.block(-24, 24, y0, y1, -5, 8.1, stone);
        for (double x : {-21.0, 21.0}) {
            const double y = s * (half + 9);
            m.block(x - 2.5, x + 2.5, y - 2.5, y + 2.5, 8.1, 11, stone, 0.1);
            for (double p : {-1.75, 1.75}) for (double q : {-1.75, 1.75}) m.lathe(x + p, y + q, {{0.48, 11}, {0.38, 11.4}, {0.32, 17.4}, {0.5, 18.2}}, smooth, 10);
            m.block(x - 1.4, x + 1.4, y - 1.4, y + 1.4, 11, 18.2, stone);
            m.block(x - 2.6, x + 2.6, y - 2.6, y + 2.6, 18.2, 19.6, smooth, 0, true);
            m.block(x - 1.0, x + 1.0, y - 1.7, y + 1.7, 20.8, 22.4, gilt, 0.35);   // cheval ailé
            for (double q : {-1.2, 1.2}) m.block(x - 0.5, x + 0.5, y + q - 0.2, y + q + 0.2, 19.6, 21.2, gilt);
            m.figure(x + 0.7, y + 0.8, 19.6, 4.8, gilt, 0.13);
        }
    }
}

void towerBridge(QList<ModelVertex>& out) {   // travées de 82 + 61 + 82 m ; tours de 65 m ; passerelles à 43 m ; tablier à 8,6 m au-dessus de l'eau
    Shaper m{out};
    constexpr Paint blue{116, 160, 184}, pale{214, 222, 224}, limestone{208, 198, 174};
    const Skin stone = masonry(limestone), roof = plain(kSlate), steel = plain(blue), light = plain(pale), smooth = plain(limestone), gilt = plain(kGilt);
    // Murs à fenêtres gothiques : la famille « gothique », trois étages au-dessus du passage.
    const Skin windows{{quint8(int(FacadeStyle::Gothic) + 1), 5, 200, 0}, {limestone.r, limestone.g, limestone.b}, 5.0, 10.0};
    const double deck = 10;
    const auto place = [](double shift) { return [shift](double u, double v, double h) { return P{u, shift + v, h}; }; };
    for (double y : {-40.5, 40.5}) {
        m.block(-17, 17, y - 10.7, y + 10.7, -8, 8.6, stone, 0.6);
        const Opening arch{Opening::Pointed, 0, 4.6, deck, 16.5};
        const auto at = place(y);
        m.wall(-8.6, 8.6, -8.6, 8.6, 8.6, 26, {Opening{Opening::Pointed, 0, 4.6, 8.6, 16.5}}, stone, stone, at);
        m.archivolt(arch, 0.8, 8.6, 0.3, smooth, at);
        m.archivolt(arch, 0.8, -8.6, -0.3, smooth, at);
        m.block(-8.6, 8.6, y - 8.6, y + 8.6, 26, 46, windows);
        for (double h : {25.6, 36.0, 45.6}) m.block(-9.1, 9.1, y - 9.1, y + 9.1, h, h + 0.8, smooth, 0, true);
        for (double x : {-8.6, 8.6}) for (double v : {-8.6, 8.6}) {   // tourelles d'angle
            m.lathe(x, y + v, {{2.35, 8.6}, {2.35, 49}, {2.75, 49.4}, {2.75, 50.4}, {2.2, 50.6}, {2.2, 52}}, stone, 8, kPi / 8);
            m.lathe(x, y + v, {{2.5, 52}, {1.1, 56}, {0.12, 60}}, roof, 8, kPi / 8);
            m.lathe(x, y + v, {{0.28, 60}, {0.10, 61}, {0.02, 62}}, gilt, 6);
        }
        m.block(-7.6, 7.6, y - 7.6, y + 7.6, 46.4, 58.5, roof, 5.4);
        m.lathe(0, y, {{2.4, 58.5}, {2.4, 60}, {0.15, 63.6}, {0.05, 65}}, roof, 8);
        for (int q = 0; q < 4; ++q) { const P d = Shaper::turned({0, -7.6, 0}, q); m.block(d.x - 1.7, d.x + 1.7, y + d.y - 1.7, y + d.y + 1.7, 46.4, 51.5, stone); m.block(d.x - 1.9, d.x + 1.9, y + d.y - 1.9, y + d.y + 1.9, 51.5, 55, roof, 1.8); }
    }
    // Passerelles hautes, à jour.
    for (double x : {-5.6, 5.6}) {
        for (double s : {-1.7, 1.7}) {
            m.lattice({x + s, -32, 41}, {x + s, 32, 41}, {x + s, 32, 45}, {x + s, -32, 45}, blue, Lattice::Cross, 16, 1, 0.10);
            m.beam({x + s, -32, 41}, {x + s, 32, 41}, 0.5, 0.6, light);
            m.beam({x + s, -32, 45}, {x + s, 32, 45}, 0.5, 0.6, light);
        }
        m.block(x - 1.8, x + 1.8, -32, 32, 40.6, 41, steel, 0, true);
        m.block(x - 1.9, x + 1.9, -32, 32, 45, 45.5, plain({150, 158, 164}), 0.4, true);
    }
    // Volées basculantes : ferme en arc sous la chaussée.
    roadway(m, 7.6, -31.9, 31.9, deck, 0.7, blue);
    for (double x : {-7.2, -2.4, 2.4, 7.2})
        for (int k = 0; k < 10; ++k) {
            const double a = -31 + 6.2 * k, b = a + 6.2;
            const auto low = [&](double y) { return deck - 1.4 - 3.4 * qPow(y / 31, 2); };
            m.lattice({x, a, low(a)}, {x, b, low(b)}, {x, b, deck - 0.6}, {x, a, deck - 0.6}, blue, Lattice::Truss, 2, 1, 0.09);
            m.beam({x, a, low(a)}, {x, b, low(b)}, 0.4, 0.5, light);
        }
    // Travées suspendues : chaînes en treillis, plus hautes côté tour.
    for (double s : {-1.0, 1.0}) {
        const double from = 49.1, to = 131.4, bottom = from + 54;   // point bas de la chaîne
        roadway(m, 9, s > 0 ? from : -to, s > 0 ? to : -from, deck, 1.0, blue);
        const auto chain = [&](double y) { const double t = y < bottom ? (bottom - y) / (bottom - from) : (y - bottom) / (to - bottom); return y < bottom ? 13 + 28 * qPow(t, 1.6) : 13 + 10 * qPow(t, 1.5); };
        const auto thick = [&](double y) { const double t = y < bottom ? (bottom - y) / (bottom - from) : (y - bottom) / (to - bottom); return 0.5 + (y < bottom ? 5.5 : 3.0) * qSin(t * kPi); };
        constexpr int n = 18;
        for (int k = 0; k < n; ++k) {
            const double a = from + (to - from) * k / n, b = from + (to - from) * (k + 1) / n;
            for (double x : {-8.6, 8.6}) {
                m.beam({x, s * a, chain(a)}, {x, s * b, chain(b)}, 0.6, 0.7, steel);
                m.beam({x, s * a, chain(a) + thick(a)}, {x, s * b, chain(b) + thick(b)}, 0.6, 0.7, steel);
                m.lattice({x, s * a, chain(a)}, {x, s * b, chain(b)}, {x, s * b, chain(b) + thick(b)}, {x, s * a, chain(a) + thick(a)}, pale, Lattice::Cross, 1, 1, 0.12);
                if (k) m.beam({x, s * a, deck}, {x, s * a, chain(a)}, 0.2, 0.2, light);
            }
        }
        // Culée : petite porte à tourelles.
        const double y = s * 135.5;
        m.block(-13, 13, y - 5, y + 5, -8, 8.6, stone, 0.3);
        m.wall(-10.5, 10.5, -4, 4, 8.6, 22, {Opening{Opening::Pointed, 0, 5.4, 8.6, 13.0}}, stone, stone, place(y));
        m.block(-10.8, 10.8, y - 4.3, y + 4.3, 22, 22.8, smooth, 0, true);
        m.block(-9.6, 9.6, y - 3.6, y + 3.6, 22.8, 27, roof, 3.3);
        for (double x : {-10.5, 10.5}) for (double v : {-4.0, 4.0}) { m.lathe(x, y + v, {{1.3, 8.6}, {1.3, 25}}, stone, 8); m.lathe(x, y + v, {{1.5, 25}, {0.08, 30}}, roof, 8); }
    }
}

/** @brief Liste modifiable par placeModels(). */
QList<ModelSite>& sites() {
    // Les cotes viennent de sources publiques, citées dans le README. Le cap de l'Étoile et du Carrousel suit l'axe des Champs-Élysées, celui du pont Alexandre-III l'axe des Invalides. Les autres
    // caps, et les positions sans source, sont des estimations : à vérifier sur la photo aérienne et à corriger dans data/monuments.json.
    static QList<ModelSite> list = QList<ModelSite>{
        {"Tour Eiffel", 48.8583, 2.2945, 45, 132, 132, 330, 0, {{-50, -50}, {50, -50}, {50, 50}, {-50, 50}}, eiffel},
        {"Tour de Tokyo", 35.65861, 139.74544, 45, 100, 100, 333, 0, {{-40, -40}, {40, -40}, {40, 40}, {-40, 40}}, tokyoTower},
        {"Arc de triomphe de l'Étoile", 48.873778, 2.295028, 115.8, 46, 24, 49.54, 0, {{-20, -9}, {20, -9}, {20, 9}, {-20, 9}}, etoile},
        {"Arc de triomphe du Carrousel", 48.86170, 2.33290, 115.8, 24, 9, 19, 0, {{-10, -3}, {10, -3}, {10, 3}, {-10, 3}}, carrousel},
        {"Grande Arche de la Défense", 48.89260, 2.23590, 115.8, 110, 114, 110, 0, {{-45, -50}, {45, -50}, {45, 50}, {-45, 50}}, grandeArche},
        {"Porte de Brandebourg", 52.51628, 13.37771, 85, 46, 13, 26, 0, {{-20, -4}, {20, -4}, {20, 4}, {-20, 4}}, brandenburg},
        {"Gateway Arch", 38.62463, -90.18476, 98, 200, 20, 192, 0, {{-90, 0}, {90, 0}, {-86, 0}, {86, 0}}, gatewayArch},
        {"Golden Gate", 37.81972, -122.47861, -6.5, 30, 2366, 229, 75.5, {{0, -500}, {0, -150}, {0, 150}, {0, 500}}, goldenGate},
        {"Pont de Brooklyn", 40.70569, -73.99639, 135, 44, 1346, 84.3, 45, {{0, -160}, {0, -60}, {0, 60}, {0, 160}}, brooklyn},
        {"Tower Bridge", 51.5055, -0.075406, 24, 34, 281, 65, 10, {{0, -90}, {0, -20}, {0, 20}, {0, 90}}, towerBridge},
        {"Harbour Bridge de Sydney", -33.85222, 151.21056, 25, 72, 1073, 134, 59, {{0, -120}, {0, -40}, {0, 40}, {0, 120}}, sydneyHarbour},
        {"Viaduc de Millau", 44.07944, 3.02222, 3, 40, 2460, 409, 275, {{0, 480}, {0, 513}, {0, 560}, {0, 420}}, millau},
        {"Pont du Gard", 43.94722, 4.53528, -10, 9, 280, 48.77, 41, {{0, -15}, {0, 0}, {0, 15}, {0, 30}}, pontDuGard},
        {"Pont Alexandre-III", 48.8639, 2.3136, 4.7, 48, 148, 25, 9, {{0, -40}, {0, -15}, {0, 15}, {0, 40}}, alexandre},
        {"Pont du 25-Avril", 38.6896, -9.1771, 8, 26, 1979, 191, 78, {{0, -400}, {0, -150}, {0, 150}, {0, 400}}, lisbon}} + heritageSites() + lighthouseSites();
    return list;
}

} // namespace

const QList<ModelSite>& modelSites() { return sites(); }

int placeModels(const QByteArray& json) {
    const QJsonObject all = QJsonDocument::fromJson(json).object();
    int changed = 0;
    for (ModelSite& s : sites()) {
        const QJsonObject o = all.value(QString::fromUtf8(s.name)).toObject();
        if (o.isEmpty()) continue;
        const double lat = o.value(QStringLiteral("lat")).toDouble(s.lat), lon = o.value(QStringLiteral("lon")).toDouble(s.lon), cap = o.value(QStringLiteral("cap")).toDouble(s.bearing);
        if (!(qAbs(lat) <= 85 && qAbs(lon) <= 180 && qAbs(cap) <= 360)) continue;
        s.lat = lat;
        s.lon = lon;
        s.bearing = cap;
        if (s.posts) {   // tracé relevé sur une carte : [[lat, lon], ...], d'un bout à l'autre
            QList<double> east, north;
            for (const QJsonValue& p : o.value(QStringLiteral("trace")).toArray()) {
                const QJsonArray q = p.toArray();
                if (q.size() < 2) continue;
                east.append((q.at(1).toDouble() - lon) * kDeg * kWgsA * qCos(lat * kDeg));
                north.append((q.at(0).toDouble() - lat) * kDeg * kWgsA);
            }
            if (setWallTrace(east, north)) s.bearing = 0;
        }
        ++changed;
    }
    return changed;
}

double modelReach(const ModelSite& s) { return qBound(600.0, 40 * qMax(s.top, s.length * 0.25), 14000.0); }

void buildArch(QList<ModelVertex>& out, const ArchPlan& p) {
    Shaper m{out};
    const Paint tone{p.tint[0], p.tint[1], p.tint[2]}, pale{quint8(qMin(255, p.tint[0] + 8)), quint8(qMin(255, p.tint[1] + 8)), quint8(qMin(255, p.tint[2] + 8))};
    const Skin stone = masonry(tone), smooth = plain(pale), shade = plain({quint8(p.tint[0] * 0.90), quint8(p.tint[1] * 0.90), quint8(p.tint[2] * 0.90)});
    const double w = p.width / 2, d = p.depth / 2, h = p.height, k = h / 49.54, base = -4;
    const double body = h * 0.735;   // dessous de la grande corniche
    const auto across = [](double u, double v, double z) { return P{u, v, z}; };   // passage le long de y
    const auto along = [](double u, double v, double z) { return P{v, u, z}; };   // passage le long de x
    const Opening grand{Opening::Round, 0, p.opening / 2, base, p.crown - p.opening / 2};
    QList<Opening> front{grand};
    if (p.flank > 0) {
        const double at = (p.opening / 2 + w) / 2;
        front = {Opening{Opening::Round, -at, p.flank / 2, base, p.flankCrown - p.flank / 2}, grand, Opening{Opening::Round, at, p.flank / 2, base, p.flankCrown - p.flank / 2}};
    }
    QList<Opening> side;
    if (p.sideOpening > 0) side.append(Opening{Opening::Round, 0, p.sideOpening / 2, base, p.sideCrown - p.sideOpening / 2});
    // Quatre faces.
    for (double s : {-1.0, 1.0}) {
        m.pierced(-w, w, base, body, front, {0, s, 0}, stone, [&](double u, double z) { return P{u, s * d, z}; });
        m.pierced(-d, d, base, body, side, {s, 0, 0}, stone, [&](double u, double z) { return P{s * w, u, z}; });
    }
    // Passages. Le passage en travers perce les parois des autres : elles sont donc des faces échancrées, et seules les voûtes viennent de tunnel().
    for (const Opening& o : front) {
        m.tunnel(o, -d, d, stone, across, false);
        for (double s : {-1.0, 1.0}) m.pierced(-d, d, base, o.spring, side, {-s, 0, 0}, stone, [&](double u, double z) { return P{o.at + s * o.half, u, z}; });
    }
    for (const Opening& o : side) {
        QList<double> stops{-w};
        for (const Opening& f : std::as_const(front)) { stops.append(f.at - f.half); stops.append(f.at + f.half); }
        stops.append(w);
        for (qsizetype i = 0; i + 1 < stops.size(); i += 2) m.tunnel(o, stops[i], stops[i + 1], stone, along);
    }
    // Encadrements et bandeaux d'imposte.
    for (double s : {-1.0, 1.0}) {
        for (const Opening& o : front) m.archivolt(o, 0.085 * p.opening * (o.half < p.opening / 2 ? 0.55 : 1), s * d, s * 0.45 * k, smooth, across);
        for (const Opening& o : side) m.archivolt(o, 0.12 * p.sideOpening, s * w, s * 0.40 * k, smooth, along);
    }
    const auto band = [&](double z0, double z1, double proud) {   // moulure sur les quatre massifs, interrompue par les passages
        const double x0 = p.opening / 2, y0 = p.sideOpening / 2;
        for (double sx : {-1.0, 1.0}) for (double sy : {-1.0, 1.0}) {
            if (p.flank > 0) { const double at = front.last().at, f = front.last().half; for (const auto& e : {std::pair<double, double>{x0, at - f}, {at + f, w + proud}}) m.block(qMin(sx * e.first, sx * e.second), qMax(sx * e.first, sx * e.second), qMin(sy * (d - 0.05), sy * (d + proud)), qMax(sy * (d - 0.05), sy * (d + proud)), z0, z1, smooth, 0, true); }
            else m.block(qMin(sx * x0, sx * (w + proud)), qMax(sx * x0, sx * (w + proud)), qMin(sy * (d - 0.05), sy * (d + proud)), qMax(sy * (d - 0.05), sy * (d + proud)), z0, z1, smooth, 0, true);
            m.block(qMin(sx * (w - 0.05), sx * (w + proud)), qMax(sx * (w - 0.05), sx * (w + proud)), qMin(sy * y0, sy * d), qMax(sy * y0, sy * d), z0, z1, smooth, 0, true);
        }
    };
    band(base, 0.030 * h, 0.55 * k);
    band(0.030 * h, 0.042 * h, 0.30 * k);
    if (p.flank <= 0) band(grand.spring - 0.018 * h, grand.spring, 0.45 * k);
    // Entablement, frise, corniche, attique.
    const auto slab = [&](double z0, double z1, double proud, const Skin& s, double inset = 0) { m.block(-w - proud, w + proud, -d - proud, d + proud, z0, z1, s, inset, proud > 0); };
    slab(body, body + 0.018 * h, 0.45 * k, smooth);
    slab(body + 0.018 * h, body + 0.062 * h, 0.12 * k, p.reliefs ? shade : stone);
    slab(body + 0.062 * h, body + 0.075 * h, 0.7 * k, smooth);
    slab(body + 0.075 * h, body + 0.095 * h, 1.5 * k, smooth);
    slab(body + 0.095 * h, 0.955 * h, -0.5 * k, stone);
    slab(0.955 * h, 0.975 * h, 0.5 * k, smooth);
    slab(0.975 * h, h, 0.0, stone);
    if (!p.reliefs) return;

    // --- Arc de l'Étoile : sculptures, simplifiées en volumes.
    const double pier = (p.opening / 2 + w) / 2, face = w - p.opening / 2;
    for (double s : {-1.0, 1.0}) {
        for (double x : {-pier, pier}) {
            // Haut-relief (le Départ, le Triomphe, la Résistance, la Paix) : socle, figures serrées, figure ailée au-dessus.
            const double y = s * (d + 0.75);
            m.block(x - face * 0.36, x + face * 0.36, qMin(s * d, s * (d + 1.7)), qMax(s * d, s * (d + 1.7)), 0, 7.4, smooth, 0.12);
            for (int q = 0; q < 5; ++q) m.figure(x + (q - 2) * 1.75, y, 7.3, 6.6 + 0.8 * ((q * 2) % 3), smooth, 0.155);
            m.figure(x, y + s * 0.10, 11.4, 6.4, smooth, 0.13);
            m.beam({x + 0.4, y, 15.6}, {x + 2.1, y, 18.4}, 0.34, 0.34, smooth, true);   // bras levé
            m.beam({x - 0.4, y, 15.6}, {x - 2.0, y, 15.0}, 0.34, 0.34, smooth, true);
            m.block(x - face * 0.33, x + face * 0.33, qMin(s * d, s * (d + 0.55)), qMax(s * d, s * (d + 0.55)), 7.4, 15.2, shade, 0.5);   // fond sculpté
            // Panneau en bas-relief au-dessus.
            const double z0 = 22.6, z1 = 28.4, half = face * 0.36;
            const double a = qMin(s * d, s * (d + 0.30)), b = qMax(s * d, s * (d + 0.30));
            m.block(x - half, x + half, a, b, z0 - 0.5, z0, smooth, 0, true); m.block(x - half, x + half, a, b, z1, z1 + 0.5, smooth, 0, true);
            m.block(x - half, x - half + 0.45, a, b, z0, z1, smooth); m.block(x + half - 0.45, x + half, a, b, z0, z1, smooth);
            for (int q = 0; q < 8; ++q) m.figure(x + (q - 3.5) * (half * 2 - 1.6) / 8, s * (d - 0.12), z0 + 0.1, 3.8 + 0.8 * ((q * 5) % 3), shade, 0.12);
        }
    }
    // Frise de personnages, puis trente boucliers sur l'attique.
    const auto around = [&](int count, double proud, const auto& put) {
        const double lx = 2 * w, ly = 2 * d, total = 2 * (lx + ly);
        for (int q = 0; q < count; ++q) {
            double t = total * (q + 0.5) / count;
            if (t < lx) put(-w + t, -d - proud, false); else if ((t -= lx) < ly) put(w + proud, -d + t, true); else if ((t -= ly) < lx) put(w - t, d + proud, false); else put(-w - proud, d - (t - lx), true);
        }
    };
    around(150, 0.0, [&](double x, double y, bool) { m.figure(x, y, body + 0.019 * h, 2.0, smooth, 0.16); });
    around(30, -0.45, [&](double x, double y, bool turned) {
        const double a = turned ? 0.22 : 0.95, b = turned ? 0.95 : 0.22;
        m.block(x - a, x + a, y - b, y + b, 0.855 * h, 0.905 * h, smooth, 0.08, true);
    });
    // Rosaces en caissons sous la grande voûte.
    for (int r = 1; r < 10; ++r)
        for (int q = 0; q < 9; ++q) {
            const double a = r * kPi / 10, e = grand.half - 0.10, y = -d + p.depth * (q + 0.5) / 9;
            const P c{e * qCos(a), y, grand.spring + e * qSin(a)}, n{-qCos(a), 0, -qSin(a)}, t{-qSin(a), 0, qCos(a)}, v{0, 1, 0};
            m.quad(c + t * 0.72 + v * 0.0, c + v * 0.72, c - t * 0.72, c - v * 0.72, n, smooth);
        }
}

} // namespace gf
