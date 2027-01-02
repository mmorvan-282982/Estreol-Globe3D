/**
 * @file
 * @brief Géométrie des phares et des quais, et rythme des feux.
 *
 * @details Positions des phares de France : page Wikipédia « Lighthouses in France » (décembre 2026), converties en degrés décimaux. Autres positions, hauteurs non publiées dans les sources
 * consultées, silhouettes, couleurs et rythmes : de mémoire, à vérifier dans un livre des feux. Ce dessin ne sert pas à la navigation.
 */
#include "HarbourModels.h"
#include "ModelShaper.h"
#include "Mvt.h"
#include <iterator>

namespace gf {
using namespace model;
namespace {

constexpr Paint kSteel{96, 100, 104}, kIronDark{44, 46, 50}, kTimber{126, 104, 78}, kTimberDark{84, 68, 52}, kCoping{196, 190, 176}, kQuayStone{158, 152, 140}, kRubber{30, 30, 32};
Paint toneOf(const quint8 c[3], double k = 1) { return {quint8(qBound(0.0, c[0] * k, 255.0)), quint8(qBound(0.0, c[1] * k, 255.0)), quint8(qBound(0.0, c[2] * k, 255.0))}; }

/** @brief Cotes de la partie haute, qui grandit peu avec la tour. */
struct Head { double lantern, gallery, lamp, base; };   ///< Rayon de la lanterne ; hauteur de la galerie ; de la lampe ; du vitrage
Head headOf(const TowerPlan& p) {
    const double k = qBound(0.55, p.height / 42, 1.35);
    Head h;
    h.lantern = 1.75 * k;
    h.gallery = p.height - 7.6 * k;
    h.base = h.gallery + 1.3 * k;
    h.lamp = h.gallery + 2.9 * k;
    return h;
}
double footOf(const TowerPlan& p) { return p.foot > 0 ? p.foot : qBound(1.9, 1.5 + p.height * 0.075, 7.0); }
double headRadius(const TowerPlan& p) { return p.head > 0 ? p.head : qMax(footOf(p) * 0.62, headOf(p).lantern * 1.15); }

/** @brief Phare connu : place, tour et feu. */
struct Light { const char* name; double lat, lon; TowerPlan plan; float period; quint8 flashes, panels; quint8 color; float miles; };   ///< color : 0 blanc, 1 rouge
using T = TowerKind;
#define WHITE {236, 232, 222}
#define GRANITE {186, 176, 158}
#define RED {176, 40, 34}
#define BLACK {38, 38, 42}
#define GREY {120, 122, 124}
const Light kLights[] = {
    {"Phare de Cordouan", 45.58634, -1.17347, {T::Cordouan, 68, 8.0, 3.2, {222, 210, 184}, GRANITE, BLACK}, 12, 3, 1, 0, 19},
    {"Phare de l'Île Vierge", 48.63886, -4.56750, {T::Round, 82.5, 6.6, 3.4, {200, 190, 170}, GRANITE, BLACK}, 5, 1, 4, 0, 27},
    {"Phare de Gatteville", 49.69642, -1.26591, {T::Round, 75, 4.9, 3.0, {190, 182, 166}, GRANITE, BLACK}, 10, 2, 2, 0, 28},
    {"Phare d'Eckmühl", 47.78876, -4.37284, {T::Octagon, 65, 4.6, 3.0, {176, 168, 152}, GRANITE, BLACK}, 5, 1, 2, 0, 23},
    {"Phare du Créac'h", 48.45951, -5.12928, {T::Bands, 55, 5.3, 3.5, WHITE, BLACK, BLACK}, 10, 2, 2, 0, 32},
    {"Phare de Saint-Mathieu", 48.33000, -4.77083, {T::Round, 37, 4.2, 2.7, WHITE, RED, RED}, 15, 1, 2, 0, 29},
    {"Phare d'Ar-Men", 48.05000, -4.99833, {T::Rock, 33.5, 3.6, 2.9, WHITE, BLACK, BLACK}, 20, 3, 1, 0, 23},
    {"Phare de la Jument", 48.41667, -5.13306, {T::Rock, 48, 5.2, 3.7, GREY, GRANITE, RED}, 15, 3, 1, 1, 22},
    {"Phare de la Vieille", 48.04056, -4.75639, {T::Square, 27, 3.4, 2.9, GRANITE, BLACK, BLACK}, 12, 3, 1, 0, 18},
    {"Phare de Kéréon", 48.44167, -5.02944, {T::Rock, 41, 4.9, 3.5, GREY, GRANITE, BLACK}, 24, 3, 1, 0, 17},
    {"Phare du Petit Minou", 48.33667, -4.61417, {T::Round, 26, 3.0, 2.1, {206, 200, 186}, RED, RED}, 6, 2, 1, 0, 19},
    {"Phare des Roches-Douvres", 49.10500, -2.81389, {T::Round, 65, 5.4, 3.5, {198, 146, 124}, GRANITE, {70, 96, 84}}, 5, 1, 4, 0, 24},
    {"Phare des Héaux de Bréhat", 48.90833, -3.08750, {T::Rock, 57, 6.8, 3.1, GREY, GRANITE, BLACK}, 15, 4, 1, 0, 15},
    {"Phare des Sept-Îles", 48.87861, -3.49000, {T::Round, 20, 2.9, 2.3, GREY, GRANITE, BLACK}, 20, 3, 1, 0, 24},
    {"Phare de Ploumanac'h", 48.83750, -3.48333, {T::Square, 15, 3.0, 2.6, {198, 142, 122}, GRANITE, {150, 104, 88}}, 4, 1, 2, 1, 11},
    {"Phare de Goulphar", 47.31111, -3.22750, {T::Round, 53, 4.3, 2.8, {196, 188, 170}, GRANITE, BLACK}, 10, 2, 2, 0, 27},
    {"Phare du Planier", 43.19856, 5.23091, {T::Round, 72, 5.4, 3.1, WHITE, GRANITE, BLACK}, 5, 1, 4, 0, 23},
    {"Phare de l'Espiguette", 43.48778, 4.14194, {T::Square, 27, 3.2, 2.8, {196, 182, 150}, BLACK, BLACK}, 15, 3, 1, 0, 24},
    {"Phare d'Antifer", 49.68350, 0.16540, {T::Octagon, 38, 3.9, 2.9, {214, 206, 188}, GRANITE, BLACK}, 20, 1, 2, 0, 29},
    {"Phare de Dunkerque", 51.04889, 2.36417, {T::Round, 63, 4.5, 3.0, WHITE, BLACK, BLACK}, 10, 2, 2, 0, 26},
    {"Phare de l'Île d'Yeu", 46.71750, -2.38222, {T::Square, 41, 3.6, 3.0, WHITE, BLACK, BLACK}, 5, 1, 4, 0, 24},
    {"Phare de Chassiron", 46.04670, -1.41040, {T::Bands, 46, 4.2, 2.8, WHITE, BLACK, BLACK}, 10, 1, 2, 0, 28},
    {"Phare des Baleines", 46.24410, -1.56130, {T::Octagon, 57, 4.4, 2.9, {220, 210, 190}, GRANITE, BLACK}, 15, 4, 1, 0, 27},
    {"Lanterna de Gênes", 44.40440, 8.90460, {T::Square, 77, 4.5, 3.6, {206, 190, 160}, GRANITE, {96, 120, 110}}, 20, 2, 2, 0, 25},
    {"Tour d'Hercule", 43.38590, -8.40650, {T::Square, 55, 5.9, 4.8, {196, 180, 150}, GRANITE, {150, 142, 124}}, 20, 4, 1, 0, 23},
    {"Phare du Fastnet", 51.38930, -9.60270, {T::Rock, 54, 7.9, 3.2, {196, 194, 188}, GRANITE, BLACK}, 5, 1, 4, 0, 27},
    {"Phare de Bell Rock", 56.43380, -2.38720, {T::Rock, 36, 6.4, 2.6, WHITE, GRANITE, BLACK}, 5, 1, 4, 0, 18},
    {"Phare d'Eddystone", 50.18000, -4.26500, {T::Rock, 49, 6.7, 2.9, GREY, GRANITE, BLACK}, 10, 2, 2, 0, 17},
    {"Phare du cap Hatteras", 35.25060, -75.52880, {T::Spiral, 64, 5.3, 2.9, WHITE, BLACK, BLACK}, 7.5f, 1, 2, 0, 24},
    {"Phare de Portland Head", 43.62310, -70.20790, {T::Round, 24, 2.9, 2.1, WHITE, BLACK, BLACK}, 4, 1, 4, 0, 24},
    {"Phare de Pigeon Point", 37.18170, -122.39400, {T::Round, 35, 4.3, 2.7, WHITE, BLACK, BLACK}, 10, 1, 4, 0, 24},
    {"Phare du cap Byron", -28.63860, 153.63630, {T::Round, 22, 3.6, 2.8, WHITE, BLACK, GREY}, 15, 1, 2, 0, 27}};
constexpr int kLightCount = int(std::size(kLights));
/** @brief Fonction de construction du phare numéro K : ModelSite n'accepte pas de paramètre. */
template <int K> void lighthouse(QList<ModelVertex>& out) { buildLighthouse(out, kLights[K].plan); }
template <int... K> QList<ModelSite> sitesOf(std::integer_sequence<int, K...>) {
    QList<ModelSite> list;
    (list.append(ModelSite{kLights[K].name, kLights[K].lat, kLights[K].lon, 0, 26, 26, kLights[K].plan.height, 0, {{-3, -3}, {3, -3}, {3, 3}, {-3, 3}}, lighthouse<K>}), ...);
    return list;
}

double area(const QList<RingPoint>& r) { double a = 0; for (qsizetype i = 0, j = r.size() - 1; i < r.size(); j = i++) a += r[j].x * r[i].y - r[i].x * r[j].y; return a / 2; }

/** @brief Élément d'une couche vectorielle : géométrie et un attribut. */
struct Shape { int kind = 0; QByteArray type; QList<QList<RingPoint>> parts; };
/** @brief Lit une couche ; @p key nomme l'attribut utile. Une couche illisible est ignorée : un quai manquant ne doit pas priver la ville de ses maisons. */
QList<Shape> shapesOf(const Pbf& layer, const char* key, double& extent) {
    QList<Shape> out;
    QList<bool> keys;
    QList<QByteArray> values;
    extent = 4096;
    for (Pbf l = layer; l.next();) {
        if (l.field == 3 && l.wire == 2) keys.append(l.bytes().is(key));
        else if (l.field == 4 && l.wire == 2) {
            QByteArray text;
            for (Pbf v = l.bytes(); v.next();) { if (v.field == 1 && v.wire == 2) { const Pbf t = v.bytes(); text = QByteArray(reinterpret_cast<const char*>(t.p), t.end - t.p); } else v.skip(); }
            values.append(text);
        } else if (l.field == 5 && l.wire == 0) extent = double(l.varint());
        else l.skip();
        if (l.bad) return {};
    }
    if (!(extent >= 1 && extent <= 1e6)) return {};
    for (Pbf l = layer; l.next();) {
        if (l.field != 2 || l.wire != 2) { l.skip(); continue; }
        Shape s;
        Pbf geometry{nullptr, nullptr};
        for (Pbf f = l.bytes(); f.next();) {
            if (f.field == 2 && f.wire == 2) {
                for (Pbf t = f.bytes(); !t.bad && t.p < t.end;) {
                    const quint64 k = t.varint(), v = t.varint();
                    if (!t.bad && k < quint64(keys.size()) && v < quint64(values.size()) && keys[qsizetype(k)]) s.type = values[qsizetype(v)];
                }
            } else if (f.field == 3 && f.wire == 0) s.kind = int(f.varint());
            else if (f.field == 4 && f.wire == 2) geometry = f.bytes();
            else f.skip();
        }
        double x = 0, y = 0;
        bool sound = geometry.p != nullptr;
        while (sound && !geometry.bad && geometry.p < geometry.end) {
            const quint64 head = geometry.varint();
            const int command = int(head & 7);
            if (command == 7) continue;
            if (command != 1 && command != 2) { sound = false; break; }
            for (quint64 k = head >> 3; k > 0 && !geometry.bad; --k) {
                const quint64 dx = geometry.varint(), dy = geometry.varint();
                x += double(qint64(dx >> 1) ^ -qint64(dx & 1));
                y += double(qint64(dy >> 1) ^ -qint64(dy & 1));
                if (command == 1) s.parts.append(QList<RingPoint>());
                if (s.parts.isEmpty()) { sound = false; break; }
                s.parts.last().append(RingPoint{x, y});
            }
        }
        if (sound && !geometry.bad && !s.parts.isEmpty()) out.append(s);
    }
    return out;
}
/** @brief Bande de largeur donnée autour d'une ligne : un seul contour, aux angles en onglet. @p shift décale l'axe vers la gauche. */
QList<RingPoint> ribbon(const QList<RingPoint>& raw, double half, double shift = 0) {
    QList<RingPoint> line;
    for (const RingPoint& p : raw) if (line.isEmpty() || qHypot(p.x - line.last().x, p.y - line.last().y) > half * 0.4) line.append(p);
    if (line.size() < 2) return {};
    QList<RingPoint> left, right;
    for (qsizetype i = 0; i < line.size(); ++i) {
        const auto way = [&](qsizetype a, qsizetype b) { const double x = line[b].x - line[a].x, y = line[b].y - line[a].y, l = qMax(1e-9, qHypot(x, y)); return RingPoint{x / l, y / l}; };
        const RingPoint u = way(qMax(qsizetype(0), i - 1), qMax(qsizetype(1), i)), v = way(qMin(i, line.size() - 2), qMin(i + 1, line.size() - 1));
        double nx = -(u.y + v.y), ny = u.x + v.x;
        const double l = qMax(1e-6, qHypot(nx, ny)), stretch = qMin(1.8, 2 / l);   // onglet, borné dans un angle aigu
        nx *= stretch / l; ny *= stretch / l;
        left.append({line[i].x + nx * (shift + half), line[i].y + ny * (shift + half)});
        right.append({line[i].x + nx * (shift - half), line[i].y + ny * (shift - half)});
    }
    for (qsizetype i = right.size(); i-- > 0;) left.append(right[i]);
    return left;
}

} // namespace

double lampHeight(const TowerPlan& plan) { return headOf(plan).lamp; }

void buildLighthouse(QList<ModelVertex>& out, const TowerPlan& p) {
    Shaper m{out};
    const Head h = headOf(p);
    const double foot = footOf(p), head = headRadius(p), body = h.gallery;
    const Skin wall = p.kind == T::Round || p.kind == T::Bands || p.kind == T::Spiral ? plain(toneOf(p.wall)) : masonry(toneOf(p.wall)), band = plain(toneOf(p.band)), cap = plain(toneOf(p.cap)), dark = plain({34, 36, 42}), stone = masonry(toneOf(p.wall, 0.86)),
               iron = plain(kIronDark), glass{{quint8(int(FacadeStyle::Glass) + 1), 250, 200, 0}, {196, 212, 216}, 1.2, 1.6};
    const auto disc = [&](double r, double z, const Skin& s, int sides, double turn = 0) { m.lathe(0, 0, {{r, z}, {0.01, z + 0.01}}, s, sides, turn); };
    // Rayon du fût à une hauteur donnée : les tours de pleine mer s'évasent vers le pied, pour briser la houle.
    const auto radius = [&](double z) { const double t = qBound(0.0, z / body, 1.0); return p.kind == T::Rock ? head + (foot - head) * qPow(1 - t, 2.6) : foot + (head - foot) * t; };
    const int sides = p.kind == T::Octagon ? 8 : p.kind == T::Square ? 4 : 28;
    const double turn = p.kind == T::Square ? kPi / 4 : p.kind == T::Octagon ? kPi / 8 : 0, wide = p.kind == T::Square ? 1.30 : 1.0;   // un carré est inscrit dans son cercle

    if (p.kind == T::Rock) m.lathe(0, 0, {{foot * 2.3, -7}, {foot * 1.9, 0.4}, {foot * 1.25, 1.6}, {foot * 0.9, 2.0}}, plain({104, 98, 90}), 9, 0.3);   // rocher
    else m.lathe(0, 0, {{(foot + 1.4) * wide, -5}, {(foot + 1.4) * wide, 1.0}, {(foot + 0.9) * wide, 1.3}, {foot * wide, 1.3}}, stone, sides, turn);   // soubassement

    if (p.kind == T::Cordouan) {
        // Une tour Renaissance de trois étages sur une plate-forme ronde, puis le fût du XVIIIe siècle.
        m.lathe(0, 0, {{20.5, -6}, {20.5, 5.0}, {21.0, 5.0}, {21.0, 6.2}, {20.2, 6.2}, {20.2, 5.2}, {7.9, 5.2}}, stone, 40);
        const double floors[][3] = {{5.2, 15.0, 8.0}, {15.0, 24.0, 6.5}, {24.0, 32.0, 5.4}};
        for (const auto& f : floors) {
            m.lathe(0, 0, {{f[2], f[0]}, {f[2], f[1] - 1.3}, {f[2] + 0.7, f[1] - 0.9}, {f[2] + 0.7, f[1]}, {f[2] - 1.0, f[1]}}, wall, 32);
            for (int k = 0; k < 16; ++k) {
                const double a = k * kPi / 8, x = qCos(a), y = qSin(a);
                m.lathe(x * (f[2] + 0.15), y * (f[2] + 0.15), {{0.42, f[0]}, {0.36, f[1] - 1.5}, {0.52, f[1] - 1.2}}, stone, 8);
                if (k % 2) continue;
                const double b = a + kPi / 16, r = f[2] + 0.04, w = 0.75, z0 = f[0] + 2.2, z1 = f[1] - 2.6;
                const P c{qCos(b) * r, qSin(b) * r, 0}, t{-qSin(b) * w, qCos(b) * w, 0};
                m.quad(c - t + P{0, 0, z0}, c + t + P{0, 0, z0}, c + t + P{0, 0, z1}, c - t + P{0, 0, z1}, c, dark);
            }
        }
        m.lathe(0, 0, {{4.6, 32.0}, {3.3, body - 1.0}}, wall, 28);
    } else if (p.kind == T::Bands || p.kind == T::Spiral) {
        constexpr int rows = 44, around = 48;
        const qsizetype from = out.size();
        for (int r = 0; r < rows; ++r)
            for (int k = 0; k < around; ++k) {
                const double z0 = 1.3 + (body - 2.3) * r / rows, z1 = 1.3 + (body - 2.3) * (r + 1) / rows, a = 2 * kPi * k / around, b = 2 * kPi * (k + 1) / around, t = (r + 0.5) / rows;
                // Bandes régulières, ou deux rubans qui s'enroulent ; les mailles de la spirale suivent sa pente pour que son bord soit droit.
                const double slope = p.kind == T::Spiral ? 2 * kPi * 1.5 / rows : 0, s = p.kind == T::Spiral ? double(k) / around * 2 : t * 5;
                const auto at = [&](double q, double z, int row) { const double w = q + slope * row; return P{qCos(w) * radius(z), qSin(w) * radius(z), z}; };
                const double m_ = (a + b) / 2 + slope * (r + 0.5);
                m.quad(at(a, z0, r), at(b, z0, r), at(b, z1, r + 1), at(a, z1, r + 1), {qCos(m_), qSin(m_), 0}, std::fmod(s, p.kind == T::Spiral ? 1.0 : 2.0) < (p.kind == T::Spiral ? 0.5 : 1.0) ? wall : band);
            }
        for (qsizetype q = from; q < out.size(); ++q) { ModelVertex& v = out[q]; const double r = qMax(1e-6, qHypot(v.x, v.y)), l = (foot - head) / body, n = qSqrt(1 + l * l); v.nx = v.x / r / n; v.ny = v.y / r / n; v.nh = l / n; }
    } else {
        QList<RingPoint> profile;
        for (int k = 0; k <= 12; ++k) { const double z = 1.3 + (body - 2.3) * k / 12; profile.append({radius(z) * wide, z}); }
        m.lathe(0, 0, profile, wall, sides, turn);
    }
    // Fenêtres de l'escalier, l'une au-dessus de l'autre, et porte.
    const double face = p.kind == T::Square ? radius(0) * wide * 0.7071 / radius(0) : p.kind == T::Octagon ? qCos(kPi / 8) : 1;
    for (int side = 0; side < 2 && p.kind != T::Cordouan; ++side)
        for (double z = side ? 7.0 : 0.2; z < body - 4; z += qMax(5.0, body / 7)) {
            const double w = z < 1 ? 0.65 : 0.38, tall = z < 1 ? 2.4 : 1.25, r0 = radius(z) * face + 0.05, r1 = radius(z + tall) * face + 0.05, s = side ? 1 : -1;
            if (z < 1 && p.kind != T::Rock) { m.block(-1.1, 1.1, -(radius(0) * wide + 1.7), -radius(0) * face * 0.6, 0, 3.0, wall); m.quad({-0.6, -(radius(0) * wide + 1.73), 0.1}, {0.6, -(radius(0) * wide + 1.73), 0.1}, {0.6, -(radius(0) * wide + 1.73), 2.3}, {-0.6, -(radius(0) * wide + 1.73), 2.3}, {0, -1, 0}, dark); continue; }
            m.quad({-w, s * r0, z}, {w, s * r0, z}, {w, s * r1, z + tall}, {-w, s * r1, z + tall}, {0, s, 0}, dark);
        }
    // Galerie : corbeaux, dalle et garde-corps ajouré.
    const double k = h.lantern / 1.75, ledge = head * (p.kind == T::Square ? 1.15 : 1.0) + 1.0 * k;
    m.lathe(0, 0, {{head * wide, body - 1.0}, {ledge, body - 0.25}, {ledge, body}, {h.lantern, body}}, plain(toneOf(p.wall, 0.94)), p.kind == T::Square ? 4 : 28, turn);
    constexpr int rail = 16;
    for (int i = 0; i < rail; ++i) {
        const double a = 2 * kPi * i / rail, b = 2 * kPi * (i + 1) / rail, r = ledge - 0.12;
        const P c{qCos(a) * r, qSin(a) * r, body}, d{qCos(b) * r, qSin(b) * r, body}, up{0, 0, 1.05};
        m.lattice(c, d, d + up, c + up, kIronDark, Lattice::Railing, 1, 1, 0.10);
        m.beam(c + up, d + up, 0.07, 0.07, iron);
    }
    // Lanterne : soubassement, vitrage et montants, optique, coupole, boule et girouette.
    m.lathe(0, 0, {{h.lantern, body}, {h.lantern, h.base}, {h.lantern + 0.12, h.base + 0.05}}, cap, 20);
    const double eave = body + 4.6 * k;
    m.lathe(0, 0, {{h.lantern * 0.96, h.base}, {h.lantern * 0.96, eave}}, glass, 12);
    for (int i = 0; i < 12; ++i) { const double a = 2 * kPi * i / 12; const P c{qCos(a) * h.lantern, qSin(a) * h.lantern, 0}; m.beam(c + P{0, 0, h.base}, c + P{0, 0, eave}, 0.09, 0.09, cap); }
    m.lathe(0, 0, {{h.lantern * 0.30, h.base}, {h.lantern * 0.62, h.lamp - 0.9 * k}, {h.lantern * 0.70, h.lamp}, {h.lantern * 0.62, h.lamp + 0.9 * k}, {h.lantern * 0.28, eave}}, plain({250, 244, 214}), 16);
    m.lathe(0, 0, {{h.lantern + 0.30, eave - 0.05}, {h.lantern + 0.22, eave + 0.15 * k}, {h.lantern * 0.92, eave + 0.75 * k}, {h.lantern * 0.58, eave + 1.35 * k}, {h.lantern * 0.20, eave + 1.7 * k}, {0.22 * k, eave + 1.85 * k}, {0.32 * k, eave + 2.05 * k}, {0.05, eave + 2.3 * k}}, cap, 20);
    m.beam({0, 0, eave + 2.2 * k}, {0, 0, p.height}, 0.07, 0.07, iron, true);
    disc(h.lantern + 0.29, eave - 0.06, cap, 20);
}

QList<ModelSite> lighthouseSites() { return sitesOf(std::make_integer_sequence<int, kLightCount>()); }

QList<Beacon> knownBeacons() {
    QList<Beacon> out;
    const QList<ModelSite>& all = modelSites();
    const qsizetype first = all.size() - kLightCount;
    for (int k = 0; k < kLightCount; ++k) {
        const Light& l = kLights[k];
        const ModelSite& s = all[first + k];
        Beacon b;
        b.lat = s.lat; b.lon = s.lon;
        b.lamp = float(lampHeight(l.plan));
        b.period = l.period; b.flashes = l.flashes; b.panels = l.panels;
        b.reach = float(l.miles * 1.852);
        if (l.color == 1) { b.color[0] = 1.f; b.color[1] = 0.16f; b.color[2] = 0.10f; }
        out.append(b);
    }
    return out;
}

/** @details Une optique tournante porte un ou plusieurs groupes identiques de lentilles. Un observateur voit donc un groupe d'éclats à chaque passage : la rotation complète dure période × groupes. */
int beamAngles(const Beacon& b, float out[8]) {
    const int panels = qBound(1, int(b.panels), 4), flashes = qBound(1, int(b.flashes), 4);
    const double gap = qMin(2.5, double(b.period) / (flashes + 1)) / (double(b.period) * panels) * 2 * kPi;
    int n = 0;
    for (int p = 0; p < panels; ++p)
        for (int f = 0; f < flashes && n < 8; ++f) out[n++] = float(std::remainder(2 * kPi * p / panels + f * gap, 2 * kPi));
    return n;
}
double beamTurn(const Beacon& b, double seconds) { const double whole = qMax(1.0, double(b.period) * qBound(1, int(b.panels), 4)); return std::fmod(seconds / whole + qAbs(b.lat * 7.3 + b.lon * 3.1), 1.0) * 2 * kPi; }

void buildQuay(const QList<RingPoint>& raw, Quay kind, QList<ModelVertex>& out) {
    QList<RingPoint> ring = raw;
    if (ring.size() < 3) return;
    if (area(ring) < 0) std::reverse(ring.begin(), ring.end());   // sens direct : l'extérieur est à droite du parcours
    Shaper m{out};
    const bool pier = kind == Quay::Pier;
    const double top = pier ? 2.0 : 2.4, slab = 0.45;
    const Skin deck = pier ? masonry(kTimber, FacadeStyle::Barn) : masonry({150, 147, 140}), edge = pier ? plain(kTimberDark) : masonry(kCoping), wall = masonry(kQuayStone), pile = plain(kTimberDark), iron = plain(kIronDark), rubber = plain(kRubber), steel = plain(kSteel);
    // Tablier. triangulate() attend un contour horaire à l'écran, y vers le bas : on retourne y, puis on revient.
    QList<RingPoint> screen;
    for (const RingPoint& p : ring) screen.append({p.x, -p.y});
    const QList<RingPoint> t = triangulate({screen});
    for (qsizetype i = 0; i + 2 < t.size(); i += 3) {
        const RingPoint cells[3] = {{t[i].x / 5, t[i].y / 8}, {t[i + 1].x / 5, t[i + 1].y / 8}, {t[i + 2].x / 5, t[i + 2].y / 8}};
        m.triangle({t[i].x, -t[i].y, top}, {t[i + 1].x, -t[i + 1].y, top}, {t[i + 2].x, -t[i + 2].y, top}, {0, 0, 1}, deck, cells);
        if (pier) m.triangle({t[i].x, -t[i].y, top - slab}, {t[i + 1].x, -t[i + 1].y, top - slab}, {t[i + 2].x, -t[i + 2].y, top - slab}, {0, 0, -1}, pile, cells);
    }
    double walked = 0, nextPile = 1.0, nextBollard = 6.0, nextLadder = 20.0;
    for (qsizetype i = 0; i < ring.size(); ++i) {
        const RingPoint &a = ring[i], &b = ring[(i + 1) % ring.size()];
        const double l = qHypot(b.x - a.x, b.y - a.y);
        if (l < 0.05) continue;
        const P u{(b.x - a.x) / l, (b.y - a.y) / l, 0}, n{u.y, -u.x, 0};   // n : vers l'eau
        const auto at = [&](double s, double away, double h) { return P{a.x + u.x * s + n.x * away, a.y + u.y * s + n.y * away, h}; };
        m.quad(at(0, 0.06, top - slab), at(l, 0.06, top - slab), at(l, 0.06, top + 0.10), at(0, 0.06, top + 0.10), n, edge);   // rive : poutre de bois ou couronnement de pierre
        m.quad(at(0, 0.06, top + 0.10), at(l, 0.06, top + 0.10), at(l, -0.45, top + 0.10), at(0, -0.45, top + 0.10), {0, 0, 1}, edge);
        m.quad(at(0, -0.45, top), at(l, -0.45, top), at(l, -0.45, top + 0.10), at(0, -0.45, top + 0.10), n * -1.0, edge);
        if (!pier) m.quad(at(0, 0.25, -7), at(l, 0.25, -7), at(l, 0, top - slab), at(0, 0, top - slab), n, wall);   // parement, en léger fruit
        for (; nextPile < walked + l; nextPile += pier ? 4.0 : 7.0) {
            const double s = nextPile - walked;
            if (pier) { const P c = at(s, -0.35, 0); m.lathe(c.x, c.y, {{0.17, -7}, {0.17, top - slab}}, pile, 6); }
            else { const P c = at(s, 0.33, 0.9); m.beam(c - u * 0.42, c + u * 0.42, 0.28, 0.84, rubber, true); }   // défense
        }
        for (; nextBollard < walked + l; nextBollard += 14.0) {
            const P c = at(nextBollard - walked, -0.8, 0);
            const double k = pier ? 0.5 : 1;   // petites bittes sur un ponton
            m.lathe(c.x, c.y, {{0.22 * k, top}, {0.15 * k, top + 0.18 * k}, {0.14 * k, top + 0.36 * k}, {0.26 * k, top + 0.44 * k}, {0.24 * k, top + 0.54 * k}, {0.02, top + 0.58 * k}}, iron, 10);
        }
        for (; nextLadder < walked + l; nextLadder += 42.0) {
            const double s = nextLadder - walked;
            for (double side : {-0.22, 0.22}) m.beam(at(s + side, 0.34, -1.2), at(s + side, 0.34, top + 0.1), 0.05, 0.05, steel);
            for (double z = -1.0; z < top; z += 0.32) m.beam(at(s - 0.22, 0.34, z), at(s + 0.22, 0.34, z), 0.04, 0.04, steel);
        }
        walked += l;
    }
}

void readQuays(const QByteArray& tile, const TileId& id, double extent, QList<BuildingOutline>& list) {
    const quint8* data = reinterpret_cast<const quint8*>(tile.constData());
    const double unit = metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), 1) / extent;   // mètres par unité
    constexpr qsizetype kMost = 400;   // un grand port de plaisance a des centaines de pontons
    qsizetype count = 0;
    const auto add = [&](QList<RingPoint> ring, Quay kind) {
        if (ring.size() > 1 && ring.first().x == ring.last().x && ring.first().y == ring.last().y) ring.removeLast();
        if (ring.size() < 3 || ring.size() > 400 || count >= kMost) return;
        const double a = area(ring);
        if (qAbs(a) * unit * unit < 4) return;
        if (a < 0) std::reverse(ring.begin(), ring.end());   // horaire à l'écran, comme les bâtiments
        BuildingOutline o;
        o.rings = {ring};
        o.top = kind == Quay::Pier ? 2.1 : 2.5;
        o.uncertainty = 5;
        o.traits.quay = quint8(kind);
        list.append(o);
        ++count;
    };
    for (Pbf t{data, data + tile.size()}; t.next();) {
        if (t.field != 3 || t.wire != 2) { t.skip(); continue; }
        const Pbf layer = t.bytes();
        int source = 0;
        for (Pbf l = layer; !source && l.next();) {
            if (l.field == 1 && l.wire == 2) { const Pbf n = l.bytes(); source = n.is("transportation") ? 1 : n.is("water") ? 2 : n.is("construction_lineaire") || n.is("construction_surfacique") ? 3 : -1; }
            else l.skip();
        }
        if (source <= 0) continue;
        double side = 4096;
        for (const Shape& s : shapesOf(layer, source == 3 ? "nature" : "class", side)) {
            const double k = extent / side;
            const bool jetty = s.type == QByteArray("Jetée"), stage = s.type == QByteArray("Ponton");
            if (source == 1 ? s.type != QByteArray("pier") : source == 2 ? s.type != QByteArray("dock") || s.kind != 3 : !jetty && !stage && s.type != QByteArray("Quai")) continue;
            for (const QList<RingPoint>& part : s.parts) {
                QList<RingPoint> line;
                for (const RingPoint& p : part) line.append({p.x * k, p.y * k});
                if (source != 2) { add(s.kind == 3 ? line : ribbon(line, (source == 1 || stage ? 1.5 : jetty ? 3.5 : 1.6) / unit), source == 1 || stage ? Quay::Pier : Quay::Mole); continue; }
                // Bassin : un couronnement le long du bord, côté terre, sauf là où la tuile coupe l'eau.
                const double out_ = area(line) > 0 ? -1.0 : 1.0;   // le bassin est à droite d'un parcours horaire à l'écran
                QList<RingPoint> run;
                const auto flush = [&] { if (run.size() > 1) add(ribbon(run, 1.1 / unit, out_ * 1.1 / unit), Quay::Mole); run.clear(); };
                for (qsizetype i = 0; i <= line.size(); ++i) {
                    const RingPoint &a = line[(i + line.size() - 1) % line.size()], &b = line[i % line.size()];
                    const bool cut = (a.x == b.x && (a.x <= 0 || a.x >= extent)) || (a.y == b.y && (a.y <= 0 || a.y >= extent));
                    if (i == 0) { run.append(b); continue; }
                    if (cut) { flush(); run.append(b); continue; }
                    run.append(b);
                    if (run.size() > 24) { flush(); run.append(b); }   // morceaux courts : chacun suit l'altitude de son rivage
                }
                flush();
            }
        }
    }
}

} // namespace gf
