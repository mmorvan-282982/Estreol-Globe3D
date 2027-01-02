/**
 * @file
 * @brief Construction des arbres et peinture des feuillages.
 */
#include "TreeModels.h"
#include "core/Geo.h"
#include <algorithm>
#include <cstring>
#include <functional>
#include <utility>

namespace gf {
namespace {

/** @brief Suite de nombres d'apparence aléatoire, toujours la même pour une même graine. */
struct Random {
    quint32 state;
    /** @brief Nombre suivant, de 0 à 1. */
    double operator()() { state = state * 1664525u + 1013904223u; return double(state >> 8) / 16777216.0; }
    /** @brief Nombre suivant entre deux bornes. */
    double operator()(double a, double b) { return a + (b - a) * (*this)(); }
};

/** @brief Touffe de feuillage au bout d'une branche. */
struct Clump { Vec3d center; double wide, tall; };

/**
 * @brief Construit un arbre à un niveau de détail.
 *
 * Les calculs se font dans un arbre haut de 1 et large de @c spread ; la largeur est ramenée à 1 à l'écriture.
 */
struct Sculptor {
    TreeModels& out;
    const Species& sp;
    int detail;   ///< 0 = fin, 2 = simple
    Random random;
    Vec3d heart;   ///< Centre de la couronne

    void vertex(const Vec3d& p, const Vec3d& n, double u, double v, LeafKind layer, double branch, double phase, double light, double leaf) {
        const Vec3d m = normalize(n);
        const auto byte = [](double x) { return quint8(qBound(0, qRound(x * 255), 255)); };
        TreeVertex t = {{float(p.x / double(sp.spread)), float(p.y / double(sp.spread)), float(p.z)},
                        {qint8(qRound(m.x * 127)), qint8(qRound(m.y * 127)), qint8(qRound(m.z * 127)), qint8(qRound(qBound(0.0, leaf, 1.0) * 127))},
                        {quint16(qBound(0.0, u, 1.0) * 65535), quint16(qBound(0.0, v, 1.0) * 65535)}, {quint8(layer), byte(branch), byte(phase - std::floor(phase)), byte(light)}};
        out.vertices.append(t);
    }
    /** @brief Relie deux rangées de sommets par des triangles. */
    void strip(int from, int columns, int rows) {
        for (int r = 0; r + 1 < rows; ++r)
            for (int c = 0; c + 1 < columns; ++c) {
                const int a = from + r * columns + c, b = a + 1, d = a + columns, e = d + 1;
                for (int i : {a, b, d, b, e, d}) out.indices.append(quint32(i));
            }
    }
    /** @brief Ajoute un tronc ou une branche, le long d'une ligne brisée. */
    void tube(const QList<Vec3d>& line, double r0, double r1, double branch0, double branch1, double phase, LeafKind layer = LeafKind::Bark) {
        const int sides = detail == 0 ? 7 : detail == 1 ? 4 : 3, from = int(out.vertices.size());
        for (qsizetype i = 0; i < line.size(); ++i) {
            const Vec3d dir = normalize(line[qMin(i + 1, line.size() - 1)] - line[qMax(i - 1, qsizetype(0))]);
            const Vec3d x = normalize(cross(dir, qFabs(dir.z) < 0.9 ? Vec3d{0, 0, 1} : Vec3d{1, 0, 0})), y = cross(dir, x);
            const double t = double(i) / double(line.size() - 1), r = r0 + (r1 - r0) * t;
            for (int k = 0; k <= sides; ++k) {
                const double a = 2 * kPi * k / sides;
                const Vec3d n = x * qCos(a) + y * qSin(a);
                vertex(line[i] + n * r, n, double(k) / sides, 1 - t, layer, branch0 + (branch1 - branch0) * t, phase, 0.75, 0);
            }
        }
        strip(from, sides + 1, int(line.size()));
    }
    /**
     * @brief Ajoute une feuille ou un rameau plat, courbé par son poids.
     *
     * @param base attache
     * @param dir direction et longueur
     * @param side demi-largeur, perpendiculaire à @p dir
     * @param droop affaissement du bout
     * @param segments nombre de morceaux
     * @param round part de l'orientation prise au centre @p from plutôt qu'à la feuille : l'ombre dessine alors le volume du feuillage
     */
    void blade(const Vec3d& base, const Vec3d& dir, const Vec3d& side, double droop, int segments, const Vec3d& from, double round, double branch, double phase, double light) {
        const int start = int(out.vertices.size());
        Vec3d face = normalize(cross(side, dir));
        if (dot(face, base + dir * 0.5 - from) < 0) face = face * -1;
        for (int i = 0; i <= segments; ++i) {
            const double t = double(i) / segments;
            const Vec3d p = base + dir * t - Vec3d{0, 0, droop * t * t};
            for (int k = 0; k < 2; ++k) {
                const Vec3d q = p + side * (k ? 1.0 : -1.0);
                const Vec3d n = normalize(q - from) * round + face * (1 - round);
                vertex(q, n, k, 1 - t, sp.leaf, branch, phase + 0.13 * k, light, 0.25 + 0.75 * t);
            }
        }
        strip(start, 2, segments + 1);
    }

    /**
     * @brief Longue feuille de graminée : une lame étroite qui s'élève, puis retombe sous son poids.
     *
     * @param root attache
     * @param turn direction (rad)
     * @param length longueur
     * @param lift angle de départ au-dessus de l'horizontale (rad)
     * @param sag affaissement du bout, rapporté à la longueur
     * @param wide largeur
     */
    void lamina(const Vec3d& root, double turn, double length, double lift, double sag, double wide, int segments, LeafKind layer, double light0, double light1, double phase) {
        const int start = int(out.vertices.size());
        const Vec3d flat{qCos(turn), qSin(turn), 0}, side{-qSin(turn), qCos(turn), 0};
        for (int i = 0; i <= segments; ++i) {
            const double t = double(i) / segments, w = layer == LeafKind::Blade ? wide * 0.5 * qPow(qSin(kPi * (0.14 + 0.84 * t)), 0.7) : wide * 0.5, slope = qSin(lift) - 2 * sag * t;
            const Vec3d p = root + flat * (length * qCos(lift) * t) + Vec3d{0, 0, length * (qSin(lift) * t - sag * t * t)};
            const Vec3d n = normalize(flat * -slope + Vec3d{0, 0, qCos(lift) + 0.35});
            for (int k = 0; k < 2; ++k) vertex(p + side * (k ? w : -w), normalize(n + side * (k ? 0.35 : -0.35)), k, 1 - t, layer, 0.05 + 0.25 * t, phase, light0 + (light1 - light0) * t, t);
        }
        strip(start, 2, segments + 1);
    }
    /** @brief Petit panneau dressé face à une direction : épi, panicule, fleur. */
    void card(const Vec3d& foot, const Vec3d& up, double turn, double wide, LeafKind layer, double light, double phase) {
        const int start = int(out.vertices.size());
        const Vec3d side = Vec3d{qCos(turn), qSin(turn), 0} * (wide * 0.5);
        for (int i = 0; i < 2; ++i) for (int k = 0; k < 2; ++k) vertex(foot + up * double(i) + side * (k ? 1.0 : -1.0), normalize(Vec3d{-qSin(turn) * 0.4, qCos(turn) * 0.4, 1}), k, 1 - i, layer, 0.2, phase, light, 0.6);
        strip(start, 2, 2);
    }

    /** @brief Trois rangs de maïs ou de canne, plant par plant : tige, feuilles alternes, épi dans ses spathes, panicule. */
    void maize() {
        const bool cane = sp.spread < 0.9f;
        const double wide = double(sp.spread);
        const int plants = detail == 0 ? 10 : 7, leaves = detail == 0 ? 9 : 5, bends = detail == 0 ? 3 : 2;
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < plants; ++i) {
                const Vec3d foot{((i + 0.5 + random(-0.22, 0.22)) / plants - 0.5) * wide, ((j + 0.5) / 3 - 0.5) * wide + random(-0.015, 0.015), 0};
                const double tall = random(0.82, 0.93), lean = random(-0.03, 0.03), across = kPi / 2 + random(-0.55, 0.55), phase = random();
                const auto stalk = [&](double z) { return foot + Vec3d{lean * z * z, lean * 0.7 * z * z, z}; };
                tube({stalk(-0.02), stalk(tall * 0.5), stalk(tall)}, cane ? 0.0075 : 0.0062, 0.003, 0, 0.05, phase, LeafKind::Blade);
                for (int k = 0; k < leaves; ++k) {
                    const double t = (k + 0.5) / leaves, z = tall * (0.10 + 0.84 * t), size = (cane ? 0.46 : 0.40) * (0.45 + 0.75 * qSin(kPi * (0.18 + 0.66 * t))) * random(0.88, 1.12) * (detail ? 1.15 : 1.0);
                    lamina(stalk(z), across + (k % 2 ? kPi : 0) + random(-0.28, 0.28), size, random(0.85, 1.10) + 0.18 * t, 0.62 - 0.20 * t, (cane ? 0.026 : 0.041) * (detail ? 1.5 : 1.0), bends, LeafKind::Blade, 0.35 + 0.55 * t, 0.55 + 0.45 * t, phase + k * 0.13);
                }
                if (!cane && detail == 0) {   // épi, à mi-hauteur
                    const double a = across + (i % 2 ? 0.3 : kPi + 0.3), z = tall * random(0.40, 0.47);
                    const Vec3d at = stalk(z), dir{qCos(a) * 0.45, qSin(a) * 0.45, 1};
                    lamina(at, a, 0.15, 1.25, 0.05, 0.034, 1, LeafKind::Blade, 0.7, 0.8, phase);
                    card(at + dir * 0.06, dir * 0.055, a + kPi / 2, 0.022, LeafKind::Panicle, 0.85, phase);   // soies
                }
                if (!cane || i % 4 == 0)
                    for (int k = 0; k < (detail == 0 ? 2 : 1); ++k) card(stalk(tall - 0.01), {lean + random(-0.02, 0.02), random(-0.02, 0.02), random(0.070, 0.095)}, phase * 6 + k * kPi / 2, cane ? 0.14 : 0.055, LeafKind::Panicle, 1, phase);
            }
    }
    /** @brief Touffes de riz repiquées en lignes : lames arquées, et panicules qui pendent quand le riz est mûr. Le riz en herbe a les pieds dans l'eau. */
    void paddy() {
        const bool young = sp.leaf == LeafKind::Paddy;
        const double wide = double(sp.spread), unit = wide / 2.4;   // hauteurs de plante par mètre
        const int lines = detail == 0 ? 8 : 6, along = detail == 0 ? 11 : 7, blades = detail == 0 ? (young ? 7 : 8) : 5;
        if (young) {   // nappe d'eau ; tree.vert l'enfouit si le sol est en pente
            const int start = int(out.vertices.size());
            for (int k = 0; k < 4; ++k) vertex({(k & 1 ? 0.5 : -0.5) * wide, (k & 2 ? 0.5 : -0.5) * wide, 0.10}, {0, 0, 1}, k & 1, k >> 1, LeafKind::Water, 0, 0, 1, 0);
            strip(start, 2, 2);
        }
        for (int j = 0; j < lines; ++j)
            for (int i = 0; i < along; ++i) {
                const Vec3d foot{((i + 0.5 + random(-0.12, 0.12)) / along - 0.5) * wide, ((j + 0.5 + random(-0.08, 0.08)) / lines - 0.5) * wide, -0.02};
                const double turn = random(0, 2 * kPi), phase = random(), vigour = random(0.86, 1.08);
                for (int k = 0; k < blades; ++k) {
                    const double a = turn + k * 2.39996, lift = random(young ? 1.12 : 1.02, 1.45);
                    lamina(foot + Vec3d{qCos(a), qSin(a), 0} * (0.015 * unit), a, vigour * random(0.82, 1.08), lift, random(0.10, young ? 0.26 : 0.34), (detail ? 0.022 : 0.013) * unit * (young ? 1.0 : 1.15), detail == 0 ? 3 : 2, LeafKind::Blade, 0.35, 1.0, phase + k * 0.11);
                }
                for (int k = 0; !young && k < (detail == 0 ? 4 : 2); ++k) {   // la panicule pend au bout d'une tige courbée
                    const double a = turn + 1.1 + k * 1.7, out_ = random(0.10, 0.20) * unit * 0.8, z = vigour * random(0.72, 0.90);
                    const Vec3d top = foot + Vec3d{qCos(a) * out_, qSin(a) * out_, z};
                    card(top + Vec3d{qCos(a) * 0.06 * unit, qSin(a) * 0.06 * unit, -0.20}, Vec3d{-qCos(a) * 0.06 * unit, -qSin(a) * 0.06 * unit, 0.24}, a + kPi / 2, 0.050 * unit * (detail ? 1.4 : 1.0), LeafKind::Panicle, 1, phase);
                }
            }
    }
    /** @brief Épis de blé dressés au-dessus de la masse du champ : ils donnent sa silhouette. */
    void standingEars() {
        const double wide = double(sp.spread), unit = wide / 2.4;
        const int n = detail == 0 ? 280 : 60;
        for (int i = 0; i < n; ++i) {
            const double a = random(0, 2 * kPi), lean = random(0.02, 0.10), z = random(0.66, 0.84), tall = random(0.20, 0.25);
            const Vec3d foot{(std::fmod(i * 0.7548777, 1.0) - 0.5) * wide, (std::fmod(i * 0.5698403, 1.0) - 0.5) * wide, z};
            card(foot, {qCos(a) * lean * unit * 0.3, qSin(a) * lean * unit * 0.3, tall}, random(0, kPi), 0.060 * unit * (detail ? 1.7 : 1.0), LeafKind::Ear, 1, random());
        }
    }
    /** @brief Petites fleurs : pâquerettes dans le gazon, boutons-d'or dans une prairie. */
    void flowers(int count, double low, double high, double size) {
        const double wide = double(sp.spread), unit = wide / 2.4;
        for (int i = 0; i < count; ++i) {
            const double z = random(low, high), x = random(-0.5, 0.5) * wide, y = random(-0.5, 0.5) * wide, h = size * 0.5 * unit, a = random(0, kPi);
            const int start = int(out.vertices.size());
            for (int k = 0; k < 4; ++k) {
                const double u = k & 1 ? h : -h, v = k & 2 ? h : -h;
                vertex({x + u * qCos(a) - v * qSin(a), y + u * qSin(a) + v * qCos(a), z + 0.15 * v / unit}, {0, 0, 1}, k & 1, k >> 1, LeafKind::Daisy, 0, a, 1, 0.4);
            }
            strip(start, 2, 2);
        }
    }

    /** @brief Direction au hasard, sans préférence. */
    Vec3d anywhere() {
        const double z = random(-1, 1), a = random(0, 2 * kPi), r = qSqrt(1 - z * z);
        return {r * qCos(a), r * qSin(a), z};
    }

    /**
     * @brief Garnit des touffes de rameaux et les relie au tronc.
     *
     * @param clumps touffes
     * @param cards rameaux par touffe au niveau le plus fin
     * @param size longueur d'un rameau rapportée à la touffe
     * @param hang part de rameaux qui pendent, de 0 à 1
     * @param trunk rayon du tronc
     */
    void foliage(const QList<Clump>& clumps, int cards, double size, double hang, double trunk) {
        static const double kFew[3] = {1, 0.42, 0.09}, kLarge[3] = {1, 1.45, 2.6};
        const double wide = double(sp.spread) * 0.5;
        for (qsizetype c = 0; c < clumps.size(); ++c) {
            const Clump& k = clumps[c];
            const double phase = random(), out_ = qMin(1.0, qHypot(k.center.x, k.center.y) / wide), sway = 0.25 + 0.6 * out_;
            if (detail < 2 && trunk > 0) {   // branche porteuse, qui part du tronc plus bas que la touffe
                const double z = qMax(double(sp.bare) * 0.75, k.center.z - qMax(k.tall, 0.5 * qHypot(k.center.x, k.center.y)));
                const Vec3d a{0, 0, z}, b = k.center - Vec3d{0, 0, k.tall * 0.4};
                const Vec3d mid = (a + b) * 0.5 + Vec3d{0, 0, 0.12 * (b.z - a.z)};
                tube({a, mid, b}, trunk * 0.42, trunk * 0.10, 0, sway * 0.8, phase);
            }
            const int n = qMax(2, qRound(cards * kFew[detail]));
            const double length_ = qMin((k.wide + k.tall) * 0.5 * size * kLarge[detail], double(sp.spread) * 0.62);   // sans dépasser la largeur d'un cyprès
            for (int i = 0; i < n; ++i) {
                Vec3d d = anywhere();
                if (d.z < -0.35) d.z *= -0.6;   // peu de feuilles sous la touffe, à l'ombre
                d = normalize(d);
                const double deep = detail == 2 ? 0.35 : std::cbrt(random(0.10, 1.0));
                const Vec3d at = k.center + Vec3d{d.x * k.wide, d.y * k.wide, d.z * k.tall} * (deep * 0.80);
                Vec3d grow = normalize(d + anywhere() * 0.75 + Vec3d{0, 0, 0.25});
                if (random() < hang) grow = normalize(Vec3d{grow.x * 0.35, grow.y * 0.35, -1});
                const double l = length_ * random(0.8, 1.25);
                const Vec3d side = normalize(cross(grow, anywhere() + d * 0.3)) * (l * 0.5);
                const Vec3d tip = at + grow * (l * 0.5) - heart;
                const double depth = qMin(1.0, qSqrt(tip.x * tip.x / (wide * wide) + tip.y * tip.y / (wide * wide) + tip.z * tip.z / qMax(0.01, (1 - heart.z) * (1 - heart.z))));
                const double light = (0.30 + 0.70 * qPow(depth, 1.4)) * (0.55 + 0.45 * deep) * (0.78 + 0.22 * d.z);
                // Une orientation moyenne entre la touffe et l'arbre entier : on lit les deux volumes.
                blade(at - grow * (l * 0.35), grow * l, side, l * 0.10, 1, k.center * 0.62 + heart * 0.38, 0.80, sway, phase + 0.2 * random(), qBound(0.12, light, 1.0));
            }
        }
    }

    /** @brief Touffes réparties dans une couronne dont la largeur suit un profil. */
    template <class Profile>
    QList<Clump> crown(int count, double wide, double tall, const Profile& profile) {
        const double z0 = double(sp.bare), span = 1 - z0, r = double(sp.spread) * 0.5;
        QList<Clump> list = {{{0, 0, z0 + span * 0.40}, r * 0.52, span * 0.30}, {{0, 0, z0 + span * 0.72}, r * 0.42, span * 0.20}};   // le cœur, pour ne pas voir au travers
        for (int i = 0; i < count; ++i) {
            const double t = (i + 0.5) / count, a = i * 2.39996 + random(-0.35, 0.35), edge = profile(t);
            const double w = wide * r * random(0.85, 1.2), h = tall * span * random(0.85, 1.15);
            const double off = qMax(0.0, edge * r - w * 0.9) * random(0.78, 1.12);
            list.append(Clump{{off * qCos(a), off * qSin(a), qMin(z0 + t * span, 1 - h * 0.9)}, w, h});
        }
        return list;
    }

    /** @brief Tronc légèrement irrégulier, du sol à une hauteur donnée. */
    void trunk(double top, double radius, double lean = 0) {
        QList<Vec3d> line;
        const int n = detail == 0 ? 6 : detail == 1 ? 3 : 2;
        const double a = random(0, 2 * kPi);
        for (int i = 0; i < n; ++i) {
            const double t = double(i) / (n - 1), b = lean * t * t;
            line.append({b * qCos(a), b * qSin(a), top * t - (i ? 0 : 0.03)});   // un peu enterré : le sol n'est jamais tout à fait plat
        }
        tube(line, radius, radius * 0.35, 0, 0.05, 0);
        if (detail == 0) {   // empattement des racines
            const int from = int(out.vertices.size()) - 8 * n;
            for (int k = 0; k < 8 && from >= 0; ++k)
                for (float& v : {std::ref(out.vertices[from + k].pos[0]), std::ref(out.vertices[from + k].pos[1])}) v *= 1.5f;
        }
    }

    void build() {
        const double r = double(sp.spread) * 0.5, z0 = double(sp.bare), span = 1 - z0;
        const double meters = 0.5 * double(sp.low + sp.high), base = sp.form == TreeForm::Palm ? 0.18 / meters : (0.10 + 0.012 * meters) / meters;
        heart = {0, 0, z0 + span * 0.42};
        switch (sp.form) {
            case TreeForm::Round:
                trunk(0.86, base);
                foliage(crown(19, 0.40, 0.17, [](double t) { return qPow(qSin(kPi * qMin(1.0, 0.16 + 0.80 * t)), 0.55); }), 40, 0.50, 0, base);
                break;
            case TreeForm::Oval:
                trunk(0.90, base);
                foliage(crown(20, 0.44, 0.13, [](double t) { return qPow(qSin(kPi * (0.20 + 0.74 * t)), 0.75); }), 38, 0.52, 0, base);
                break;
            case TreeForm::Weeping:
                trunk(0.88, base * 0.9);
                foliage(crown(18, 0.36, 0.14, [](double t) { return qPow(qSin(kPi * (0.22 + 0.74 * t)), 0.8); }), 38, 0.62, 0.55, base * 0.8);
                break;
            case TreeForm::Column:
                trunk(0.92, base * 0.8);
                foliage(crown(20, 0.70, 0.10, [](double t) { return 0.45 + 0.55 * qSin(kPi * qMin(1.0, 0.18 + 0.72 * t)); }), 28, 0.62, 0, 0);
                break;
            case TreeForm::Umbrella: {
                heart = {0, 0, z0 + span * 0.15};
                trunk(z0 + span * 0.45, base * 1.15, 0.03);
                QList<Clump> tops = {{{0, 0, 1 - span * 0.30}, r * 0.44, span * 0.28}};
                for (int i = 0; i < 12; ++i) {
                    const double a = i * 2.39996, f = qSqrt((i + 1.2) / 12.6) * 0.72;
                    tops.append({{r * f * qCos(a), r * f * qSin(a), 1 - span * (0.30 + 0.34 * f * f) + random(-0.02, 0.02)}, r * random(0.30, 0.40), span * random(0.20, 0.27)});
                }
                foliage(tops, 44, 0.48, 0, base);
                break;
            }
            case TreeForm::Tuft: {   // pins : étages de touffes aplaties, séparées par du vide
                trunk(0.93, base, 0.02);
                QList<Clump> tufts = {{{0, 0, 0.93}, r * 0.42, span * 0.11}};
                for (int i = 0; i < 20; ++i) {
                    const double t = (i + 0.5) / 20, a = i * 2.39996 + random(-0.4, 0.4), f = qPow(qSin(kPi * (0.22 + 0.68 * t)), 0.7) * random(0.45, 0.78);
                    tufts.append({{r * f * qCos(a), r * f * qSin(a), z0 + span * (0.05 + 0.84 * t)}, r * random(0.30, 0.44), span * random(0.075, 0.115)});
                }
                foliage(tufts, 34, 0.68, 0, base);
                break;
            }
            case TreeForm::Bush:
                heart = {0, 0, 0.25};
                foliage([&] {
                    QList<Clump> list = {{{0, 0, 0.58}, r * 0.55, 0.40}};
                    for (int i = 0; i < 8; ++i) {
                        const double a = i * 2.39996, f = random(0.40, 0.66);
                        list.append({{r * f * qCos(a), r * f * qSin(a), random(0.26, 0.55)}, r * random(0.32, 0.46), random(0.24, 0.36)});
                    }
                    return list;
                }(), 34, 0.52, 0, detail == 0 ? base * 0.6 : 0);
                break;
            case TreeForm::Row: {   // un morceau de rang : piquets, ceps et haie de feuilles
                if (detail < 2)
                    for (int i = 0; i < 4; ++i) { const double x = (i - 1.5) * 0.25 * double(sp.spread); tube({{x, 0, -0.03}, {x + 0.03, 0.01, 0.30}, {x, 0, 0.60}}, 0.028, 0.018, 0, 0, 0); }
                static const int kCards[3] = {150, 48, 10};
                static const double kSize[3] = {0.34, 0.52, 0.95};
                for (int i = 0; i < kCards[detail]; ++i) {
                    const Vec3d at{((i + 0.5) / kCards[detail] - 0.5) * double(sp.spread), random(-0.09, 0.09), random(0.38, detail == 2 ? 0.6 : 0.86)};
                    const Vec3d grow = normalize(Vec3d{random(-0.7, 0.7), at.y * 5, 0.8});
                    const double l = kSize[detail] * random(0.8, 1.2);
                    const Vec3d side = normalize(Vec3d{1, random(-0.6, 0.6), random(-0.3, 0.3)}) * (l * 0.5);
                    blade(at - grow * (l * 0.4), grow * l, side, 0, 1, {at.x, 0, 0.35}, 0.7, 0.3, random(), 0.45 + 0.5 * at.z);
                }
                break;
            }
            case TreeForm::Patch: case TreeForm::Furrows: {   // carré d'herbe, semé partout ou en trois rangs
                const bool rows = sp.form == TreeForm::Furrows;
                if (detail < 2 && sp.leaf == LeafKind::Corn) { maize(); break; }
                if (detail < 2 && (sp.leaf == LeafKind::Rice || sp.leaf == LeafKind::Paddy)) { paddy(); break; }
                if (sp.leaf == LeafKind::Paddy) {   // de loin aussi, l'eau brille entre les rangs
                    const int start = int(out.vertices.size());
                    for (int k = 0; k < 4; ++k) vertex({(k & 1 ? 0.5 : -0.5) * double(sp.spread), (k & 2 ? 0.5 : -0.5) * double(sp.spread), 0.10}, {0, 0, 1}, k & 1, k >> 1, LeafKind::Water, 0, 0, 1, 0);
                    strip(start, 2, 2);
                }
                if (detail < 2 && sp.leaf == LeafKind::Ears) standingEars();
                const bool turf = sp.leaf == LeafKind::Turf, meadow = sp.leaf == LeafKind::Grass && sp.barkColor[1] > 0.4f;
                if (detail == 0 && turf) flowers(int(random(0, 7)), 1.05, 1.35, 0.028);
                if (detail == 0 && meadow) flowers(int(random(3, 12)), 0.75, 1.05, 0.034);
                static const int kEven[3] = {8, 5, 3}, kLawn[3] = {13, 7, 3}, kAlong[3] = {11, 6, 3};
                static const double kBroad[3] = {0.21, 0.31, 0.52};
                const int across = rows ? 3 : turf ? kLawn[detail] : kEven[detail], along = rows ? kAlong[detail] : turf ? kLawn[detail] : kEven[detail];
                const double wide = double(sp.spread);
                for (int j = 0; j < across; ++j)
                    for (int i = 0; i < along; ++i)
                        for (int k = 0; k < (detail == 2 ? 1 : 2); ++k) {
                            const double loose = rows ? 0.10 : 0.80, x = ((i + 0.5 + random(-0.4, 0.4)) / along - 0.5) * wide, y = ((j + 0.5 + random(-0.5, 0.5) * loose) / across - 0.5) * wide;
                            const double turn = rows ? k * 1.5 + random(-0.35, 0.35) : random(0, kPi), half = kBroad[detail] * wide * 0.5 * (rows && detail < 2 ? 0.8 : 1.0);
                            const double top = random(0.80, 1.0), tilt = random(-0.22, 0.22) * qMin(1.0, wide * 0.4);
                            const Vec3d side = Vec3d{qCos(turn), qSin(turn), 0} * half, lean = Vec3d{-qSin(turn), qCos(turn), 0} * tilt;
                            blade({x, y, -0.02}, lean + Vec3d{0, 0, top}, side, 0, 1, {x, y, -4}, 0.85, 0, random(), 0.92);
                        }
                if (sp.leaf == LeafKind::Paddy) break;   // l'eau se voit d'en haut
                // Vu d'en haut, un champ montre le dessus des plantes : le haut du dessin est posé à plat, par morceaux inclinés.
                if (sp.leaf == LeafKind::Ears && detail == 0) break;   // de près, les épis dressés suffisent
                const bool top = turf || sp.leaf == LeafKind::Grass;   // l'herbe a son propre dessin vu d'en haut
                const int caps = detail == 0 ? 6 : detail == 1 ? 4 : 2, lanes = rows ? 3 : caps;
                for (int j = 0; j < lanes; ++j)
                    for (int i = 0; i < caps; ++i) {
                        const double x = ((i + 0.5 + random(-0.2, 0.2)) / caps - 0.5) * wide, y = ((j + 0.5) / lanes - 0.5) * wide, z = random(0.62, 0.84), half = wide * 0.62 / caps, deep = wide * (rows ? 0.12 : 0.62 / lanes);
                        const double tx = random(-0.12, 0.12) * qMin(1.0, wide * 0.4), ty = random(-0.12, 0.12) * qMin(1.0, wide * 0.4), phase = random(), from = random(0, 0.12);
                        const int start = int(out.vertices.size());
                        for (int k = 0; k < 4; ++k) {
                            const double a = k & 1 ? 1 : -1, b = k & 2 ? 1 : -1;
                            vertex({x + a * half, y + b * deep, z + a * tx + b * ty}, {a * 0.12, b * 0.12, 1}, k & 1, top ? double(k >> 1) : from + (k & 2 ? 0.34 : 0.02), top ? LeafKind::TurfTop : sp.leaf, 0, phase, 0.95, 0.5);
                        }
                        strip(start, 2, 2);
                    }
                break;
            }
            case TreeForm::Cone: {   // branches en étages, qui plient sous leur poids
                trunk(0.98, base * 0.75);
                static const int kTiers[3] = {30, 18, 7}, kArms[3] = {9, 7, 4};
                heart = {0, 0, z0 + span * 0.25};
                for (int i = 0; i < kTiers[detail]; ++i) {
                    const double tier = (i + 0.3) / kTiers[detail];
                    const int arms = qMax(4, kArms[detail] - int(tier * 3));
                    for (int k = 0; k < arms; ++k) {
                        const double t = qBound(0.0, tier + random(-0.6, 0.6) / kTiers[detail], 0.97), z = z0 + span * t, reach = r * (qPow(1 - t, 0.85) * 0.97 + 0.05);
                        const double a = 2 * kPi * (k + random(-0.25, 0.25)) / arms + i * 1.3, l = reach * random(0.70, 1.18), lift = -0.30 + 0.85 * t;
                        const Vec3d flat{qCos(a), qSin(a), 0}, dir = normalize(flat + Vec3d{0, 0, lift}) * l;
                        // Le rameau est assez large pour toucher ses voisins, et incliné pour se voir aussi de côté.
                        const double w = qMin(qMax(l * 0.42, span * 0.75 / kTiers[detail]), reach * 0.8) * (detail == 2 ? 1.5 : 1.12), tilt = random(-0.45, 0.45), light = 0.50 + 0.45 * t + random(-0.06, 0.06), phase = random();
                        const Vec3d side = (Vec3d{-flat.y, flat.x, 0} * qCos(tilt) + Vec3d{0, 0, 1} * qSin(tilt)) * w;
                        blade(Vec3d{0, 0, z} - dir * 0.14, dir * 1.14, side, l * 0.24 * (1 - 0.6 * t), detail == 0 ? 3 : detail == 1 ? 2 : 1, {0, 0, z - reach * 0.9}, 0.72, 0.30 + 0.35 * (1 - t), phase, light);
                        // Rameaux qui pendent sous la branche : ils ferment la silhouette vue de côté.
                        blade(Vec3d{0, 0, z} - dir * 0.22, dir * 1.16, Vec3d{0, 0, 1} * qMin(qMax(l * 0.24, span * 0.85 / kTiers[detail]), reach * 0.7), l * 0.30 * (1 - 0.6 * t), detail == 0 ? 2 : 1, {0, 0, z - reach * 0.6}, 0.85,
                              0.30 + 0.35 * (1 - t), phase, light * 0.92);
                        // Rameaux face au dehors : ils cachent le tronc quand la branche pointe vers le regard.
                        const double fall = qMax(l * 0.55, span * 1.5 / kTiers[detail]), broad = qMin(fall * 0.42, reach * 0.55);
                        blade(Vec3d{0, 0, z + fall * 0.35} + flat * (l * 0.22), flat * qMin(fall * 0.45, reach * 0.5) - Vec3d{0, 0, fall}, Vec3d{-flat.y, flat.x, 0} * broad, 0, 1, {0, 0, z - reach * 0.5}, 0.85,
                              0.30, phase, light * 0.80);
                    }
                }
                blade({0, 0, 0.93}, {0, 0, 0.075}, {0.012, 0, 0}, 0, 1, {0, 0, 0.8}, 0.6, 0.3, 0, 1);
                break;
            }
            case TreeForm::Palm: case TreeForm::Banana: {
                const bool palm = sp.form == TreeForm::Palm;
                const double lean = palm ? 0.05 : 0, a0 = random(0, 2 * kPi);
                QList<Vec3d> stem;
                const int n = detail == 0 ? 8 : 4;
                for (int i = 0; i < n; ++i) { const double t = double(i) / (n - 1), b = lean * t * t; stem.append({b * qCos(a0), b * qSin(a0), z0 * t - (i ? 0 : 0.02)}); }
                tube(stem, palm ? base * 1.15 : 0.035, palm ? base * 0.8 : 0.022, 0, 0, 0);
                const Vec3d top = stem.last();
                heart = top;
                const int fronds = palm ? (detail == 0 ? 26 : detail == 1 ? 15 : 8) : detail == 2 ? 6 : 9;
                for (int i = 0; i < fronds; ++i) {
                    const double t = (i + 0.5) / fronds, a = i * 2.39996 + a0, lift = palm ? 1.25 - 1.55 * t : 1.7 - 1.1 * t, l = r * (palm ? 1.12 : 1.0) * random(0.9, 1.08);
                    const Vec3d flat{qCos(a), qSin(a), 0}, dir = normalize(flat + Vec3d{0, 0, lift}) * (l * 1.2);
                    const Vec3d side = (Vec3d{-flat.y, flat.x, 0} + Vec3d{0, 0, random(-0.35, 0.35)}) * (l * (palm ? 0.24 : 0.26) * (detail == 2 ? 1.4 : 1));
                    blade(top, dir, side, l * (palm ? 0.62 : 0.75), detail == 0 ? 6 : detail == 1 ? 3 : 2, top - Vec3d{0, 0, l * 0.5}, 0.45, palm ? 0.65 : 0.5, random(), 1 - 0.45 * t);
                }
                break;
            }
        }
    }
};

/** @brief Toile de peinture : clarté, transparence, bois, présence. */
struct Canvas {
    static constexpr int kSide = TreeModels::kLeafSide;
    QList<float> px = QList<float>(qsizetype(kSide) * kSide * 4, 0.f);
    void blend(int x, int y, double cover, double bright, double glow, double wood) {
        if (x < 0 || y < 0 || x >= kSide || y >= kSide || cover <= 0) return;
        float* p = &px[(qsizetype(y) * kSide + x) * 4];
        const float a = float(qMin(1.0, cover));
        // Couleurs pondérées par la présence, séparées à la fin.
        p[0] = p[0] * (1 - a) + float(bright) * a;
        p[1] = p[1] * (1 - a) + float(glow) * a;
        p[2] = p[2] * (1 - a) + float(wood) * a;
        p[3] = p[3] * (1 - a) + a;
    }
    /** @brief Trait effilé : tige ou aiguille. */
    void stroke(double x0, double y0, double x1, double y1, double w0, double w1, double bright, double wood) {
        const double dx = x1 - x0, dy = y1 - y0, l2 = qMax(1e-6, dx * dx + dy * dy), pad = qMax(w0, w1) + 1.5;
        for (int y = int(qMin(y0, y1) - pad); y <= int(qMax(y0, y1) + pad); ++y)
            for (int x = int(qMin(x0, x1) - pad); x <= int(qMax(x0, x1) + pad); ++x) {
                const double t = qBound(0.0, ((x + 0.5 - x0) * dx + (y + 0.5 - y0) * dy) / l2, 1.0), d = qHypot(x + 0.5 - x0 - t * dx, y + 0.5 - y0 - t * dy);
                blend(x, y, qBound(0.0, w0 + (w1 - w0) * t - d + 0.5, 1.0), bright, 1 - wood, wood);
            }
    }
    /**
     * @brief Feuille.
     *
     * @param lobes 0 pour un bord lisse, sinon nombre de lobes par côté
     * @param bright clarté ; négative pour un épi, une fleur ou une capsule, peints de la seconde couleur de l'espèce
     */
    void leaf(double x0, double y0, double angle, double length, double width, int lobes, double bright) {
        const double c = qCos(angle), s = qSin(angle);
        const int pad = int(length + width) + 2;
        for (int y = int(y0) - pad; y <= int(y0) + pad; ++y)
            for (int x = int(x0) - pad; x <= int(x0) + pad; ++x) {
                const double u = ((x + 0.5 - x0) * c + (y + 0.5 - y0) * s) / length, v = (-(x + 0.5 - x0) * s + (y + 0.5 - y0) * c) / (width * 0.5);
                if (u < -0.02 || u > 1.02) continue;
                double edge = qPow(qMax(0.0, qSin(kPi * qPow(qBound(0.0, u, 1.0), lobes ? 1.25 : 0.85))), lobes ? 0.6 : 0.8);
                if (lobes) edge *= 0.70 + 0.30 * qCos(2 * kPi * lobes * (u + 0.10 * qFabs(v)));
                const double cover = qBound(0.0, (edge - qFabs(v)) * width * 0.5 + 0.5, 1.0);
                if (cover <= 0) continue;
                const double rib = qExp(-v * v * 90), vein = 0.5 + 0.5 * qCos(2 * kPi * (u * 6 - qFabs(v) * 1.4));
                if (bright < 0) { blend(x, y, cover, -bright * (0.9 + 0.2 * edge), 0.2, 1); continue; }
                blend(x, y, cover, bright * (0.93 + 0.18 * rib + 0.06 * vein) * (v > 0 ? 1.0 : 0.90), 1 - 0.45 * rib - 0.12 * vein, 0);
            }
    }
};

} // namespace

void TreeModels::build() {
    vertices.clear();
    indices.clear();
    for (int s = 0; s < kSpecies; ++s)
        for (int v = 0; v < kVariants; ++v)
            for (int d = 0; d < kDetails; ++d) {
                Range& r = ranges[s][v][d];
                r.first = int(indices.size());
                Sculptor{*this, species(s), d, Random{quint32(s * 7919 + v * 104729 + 17)}, {}}.build();
                r.count = int(indices.size()) - r.first;
            }
}

/**
 * @details Un rameau part du milieu du bord bas et monte. Il porte des rameaux secondaires, garnis de feuilles dont la forme dépend du
 * feuillage. Chaque feuille a sa propre clarté. Les pixels vides prennent la couleur moyenne : les niveaux réduits n'ont ainsi pas de bord noir.
 */
QByteArray paintLeaves(LeafKind kind) {
    constexpr int n = Canvas::kSide;
    Canvas c;
    Random random{quint32(kind) * 2741u + 5u};
    const auto bright = [&] { return random(0.70, 1.12); };
    const auto twig = [&](const auto& use, int pairs, double spreadAngle, double longest, double taper) {   // rameau et ses ramifications
        for (int i = 0; i < pairs * 2 + 1; ++i) {
            const double t = 0.06 + 0.86 * i / (pairs * 2.0), y = 246 - 226 * t, x = 128 + 5 * qSin(t * 5);
            const int sign = i == pairs * 2 ? 0 : i % 2 ? 1 : -1;
            const double a = -kPi / 2 + sign * (spreadAngle + random(-0.12, 0.12)), l = longest * (1 - taper * t) * random(0.88, 1.08) * (sign ? 1 : 0.4);
            use(x, y, a, l);
        }
    };
    switch (kind) {
        case LeafKind::Bark: {
            // Écorce : fissures verticales, faites de bruit étiré, sans raccord visible d'un tour à l'autre.
            const auto noise = [](double x, double y, int px, int py, quint32 seed) {
                const auto at = [&](int i, int j) { return Random{quint32((i % px + px) % px) * 374761393u ^ quint32((j % py + py) % py) * 668265263u ^ seed}(); };
                const double fx = std::floor(x), fy = std::floor(y), u = x - fx, v = y - fy, a = u * u * (3 - 2 * u), b = v * v * (3 - 2 * v);
                const int i = int(fx), j = int(fy);
                return (at(i, j) * (1 - a) + at(i + 1, j) * a) * (1 - b) + (at(i, j + 1) * (1 - a) + at(i + 1, j + 1) * a) * b;
            };
            for (int y = 0; y < n; ++y)
                for (int x = 0; x < n; ++x) {
                    const double u = double(x) / n, v = double(y) / n, bend = noise(u * 6, v * 5, 6, 5, 3u) * 0.9;
                    const double crack = qFabs(noise(u * 20 + bend, v * 4, 20, 4, 11u) * 2 - 1), grain = noise(u * 48, v * 40, 48, 40, 29u);
                    c.blend(x, y, 1, 0.55 + 0.50 * qMin(1.0, crack * 2.4) + 0.20 * (grain - 0.5), 0, 1);
                }
            break;
        }
        case LeafKind::ShortNeedle: case LeafKind::Scale: {
            const bool scale = kind == LeafKind::Scale;
            c.stroke(128, 256, 128, 14, 3.5, 1, 0.8, 1);
            const auto needles = [&](double x0, double y0, double a, double l, double size) {
                for (double t = 0; t < l; t += scale ? 2.0 : 1.7)
                    for (int side : {-1, 1}) {
                        const double x = x0 + qCos(a) * t, y = y0 + qSin(a) * t, b = a + side * (scale ? 0.55 : 0.95) + random(-0.2, 0.2), s = size * random(0.8, 1.15) * (1 - 0.45 * t / l);
                        c.stroke(x, y, x + qCos(b) * s, y + qSin(b) * s, scale ? 1.9 : 1.15, scale ? 1.0 : 0.5, bright(), 0);
                    }
            };
            twig([&](double x, double y, double a, double l) {
                c.stroke(x, y, x + qCos(a) * l, y + qSin(a) * l, 1.6, 0.7, 0.75, 1);
                needles(x, y, a, l, scale ? 11 : 12);
            }, scale ? 12 : 11, 0.95, 116, 0.72);
            needles(128, 246, -kPi / 2, 236, 12);
            break;
        }
        case LeafKind::LongNeedle:
            c.stroke(128, 256, 128, 60, 2.6, 1.6, 0.8, 1);
            twig([&](double x, double y, double a, double l) {
                const double ex = x + qCos(a) * l, ey = y + qSin(a) * l;
                c.stroke(x, y, ex, ey, 1.4, 0.9, 0.8, 1);
                for (int k = 0; k < 96; ++k) {   // bouquet d'aiguilles au bout de chaque ramification
                    const double back = random(0, 26), b = a + random(-1.45, 1.45), s = random(26, 46);
                    c.stroke(ex - qCos(a) * back, ey - qSin(a) * back, ex - qCos(a) * back + qCos(b) * s, ey - qSin(a) * back + qSin(b) * s, 1.2, 0.5, bright(), 0);
                }
            }, 4, 0.95, 74, 0.45);
            break;
        case LeafKind::Frond:
            c.stroke(128, 256, 128, 6, 4, 1.2, 1.05, 0.4);
            for (int i = 0; i < 58; ++i) {
                const double t = 0.10 + 0.88 * i / 58, y = 250 - 244 * t, l = 122 * qPow(qSin(kPi * qMin(0.985, 0.16 + 0.80 * t)), 0.6);
                for (int side : {-1, 1}) {
                    const double b = bright(), a = -kPi / 2 + side * (1.12 - 0.45 * t + random(-0.07, 0.07)), mx = 128 + qCos(a) * l * 0.55, my = y + qSin(a) * l * 0.55;
                    c.stroke(128, y, mx, my, 1.5, 1.9, b, 0);
                    c.stroke(mx, my, mx + qCos(a + side * 0.28) * l * 0.45, my + qSin(a + side * 0.28) * l * 0.45, 1.9, 0.4, b * 0.95, 0);
                }
            }
            break;
        case LeafKind::Grass: case LeafKind::Ears: case LeafKind::Blossom: case LeafKind::Spikes: {
            // Une touffe vue de côté : brins courbes, sombres au pied, et selon la plante un épi, des fleurs ou un épi floral.
            const bool grass = kind == LeafKind::Grass, ears = kind == LeafKind::Ears, blossom = kind == LeafKind::Blossom;
            const int stems = grass ? 120 : ears ? 74 : blossom ? 46 : 70;
            for (int i = 0; i < stems; ++i) {
                double x = 256.0 * (i * 0.6180340 - std::floor(i * 0.6180340)), y = 256;
                const double high = random(grass ? 90 : 170, grass ? 250 : 236), bend = random(-1, 1) * (grass ? 34 : ears ? 16 : 22), b = bright(), w = grass ? random(1.6, 2.8) : 1.5;
                constexpr int kParts = 5;
                for (int k = 0; k < kParts; ++k) {
                    const double t = (k + 1.0) / kParts, nx = x + bend * (2 * t - 1.0 / kParts) / kParts, ny = 256 - high * t;
                    c.stroke(x, y, nx, ny, w * (1 - 0.8 * (t - 1.0 / kParts)), w * (1 - 0.8 * t), b * (0.45 + 0.60 * t), 0);
                    if (!grass && k > 0 && k < 4 && random() < 0.75) c.stroke(nx, ny, nx + random(-26, 26), ny - random(4, 34), 2.6, 0.6, b * (0.5 + 0.5 * t), 0);
                    x = nx; y = ny;
                }
                if (ears) for (int k = 0; k < 7; ++k) c.stroke(x, y + 14 - 4 * k, x + (k % 2 ? 1 : -1) * random(5, 11), y - 20 - 4 * k, 0.9, 0.3, 0.95, 1);   // barbes
                if (ears) c.leaf(x - bend * 0.03, y + 26, -kPi / 2 + bend * 0.012, 46, 11, 4, bright()), c.leaf(x - bend * 0.03, y + 24, -kPi / 2 + bend * 0.012, 42, 7, 4, -bright());
                if (blossom) for (int k = 0; k < 26; ++k) c.leaf(x + random(-13, 13), y + random(-12, 40), random(0, 6.28), 9, 8, 0, -bright());
                if (kind == LeafKind::Spikes) for (int k = 0; k < 14; ++k) c.leaf(x + random(-2, 2), y + 4 * k - 8, -kPi / 2 + (k % 2 ? 0.8 : -0.8), 10, 6, 0, -bright());
            }
            break;
        }
        case LeafKind::Blade: {
            // Une lame de graminée sur toute la largeur : nervure claire, stries fines, bord un peu plus sombre, pointe desséchée.
            for (int y = 0; y < n; ++y)
                for (int x = 0; x < n; ++x) {
                    const double u = (x + 0.5) / n * 2 - 1, t = 1 - (y + 0.5) / n, rib = qExp(-u * u * 160), stripe = 0.5 + 0.5 * qCos(u * 46);
                    c.blend(x, y, 1, (0.80 + 0.20 * t) * (1.0 + 0.30 * rib + 0.07 * stripe - 0.16 * u * u), 0.95 - 0.55 * rib, qMax(0.0, t - 0.93) * 6);
                }
            break;
        }
        case LeafKind::Ear: {
            // Épi de blé barbu : tige, épillets en chevron, longues barbes.
            c.stroke(128, 256, 128, 150, 5, 5, 0.9, 0.6);
            for (int k = 0; k < 11; ++k) {
                const double y = 168 - 11.5 * k;
                for (int side : {-1, 1}) {
                    c.stroke(128 + side * 10, y - 8, 128 + side * random(34, 58), y - random(70, 96), 2.4, 1.0, 1.05, 1);
                    c.leaf(128 + side * 3, y, -kPi / 2 + side * 0.42, 34, 21, 0, -random(0.82, 1.08));
                }
            }
            c.leaf(128, 52, -kPi / 2, 30, 18, 0, -1.0);
            break;
        }
        case LeafKind::Panicle:
            // Panicule lâche, chargée de grains. Le haut du dessin est l'attache pour le riz, qui pend, et la pointe pour le maïs, qui se dresse.
            c.stroke(128, 256, 128, 6, 4, 2, 0.9, 1);
            for (int k = 0; k < 26; ++k) {
                const double y = 236 - 8.6 * k, l = 62 * qSin(kPi * (0.15 + 0.75 * k / 26.0)), a = -kPi / 2 + (k % 2 ? 1 : -1) * random(0.35, 0.75);
                c.stroke(128, y, 128 + qCos(a) * l, y + qSin(a) * l, 2.2, 1.2, 0.9, 1);
                for (double t = 0.2; t < 1.02; t += 0.15) c.leaf(128 + qCos(a) * l * t, y + qSin(a) * l * t, a + random(-0.7, 0.7), 17, 9, 0, -random(0.8, 1.12));
            }
            break;
        case LeafKind::Rice: case LeafKind::Paddy: {
            // Vus de loin : trois touffes côte à côte, lames en gerbe ; mûres, leurs panicules dorées retombent.
            const bool ripe = kind == LeafKind::Rice;
            for (int p = 0; p < 3; ++p) {
                const double x0 = 43 + 85 * p + random(-5, 5);
                for (int k = 0; k < 22; ++k) {
                    const double s = random(-1, 1), high = random(150, 236), b = bright();
                    double x = x0 + s * 8, y = 256;
                    for (int q = 1; q <= 6; ++q) {
                        const double t = q / 6.0, nx = x0 + s * (8 + 46 * t * t), ny = 256 - high * (t - 0.22 * qAbs(s) * t * t);
                        c.stroke(x, y, nx, ny, 3.0 * (1.05 - 0.8 * (t - 1 / 6.0)), 3.0 * (1.05 - 0.9 * t), b * (0.42 + 0.62 * t), 0);
                        x = nx; y = ny;
                    }
                }
                for (int k = 0; ripe && k < 9; ++k) {
                    const double s = random(-1, 1), x = x0 + s * 30, y = random(28, 78);
                    for (int q = 0; q < 9; ++q) c.leaf(x + s * q * 2.6 + random(-3, 3), y + q * 6.5, kPi / 2 - s * 0.5 + random(-0.5, 0.5), 15, 8, 0, -random(0.85, 1.12));
                }
            }
            break;
        }
        case LeafKind::Turf:
            // Gazon tondu : brins courts, serrés, coupés net à la même hauteur, avec quelques tiges sèches au pied.
            for (int i = 0; i < 210; ++i) {
                const double x = 256.0 * (i * 0.6180340 - std::floor(i * 0.6180340)), high = random(120, 238), bend = random(-1, 1) * 30, b = bright(), w = random(2.4, 4.0);
                double px = x, py = 256;
                for (int q = 1; q <= 4; ++q) {
                    const double t = q / 4.0, nx = x + bend * t * t, ny = 256 - high * t;
                    c.stroke(px, py, nx, ny, w * (1 - 0.35 * (t - 0.25)), w * (1 - 0.45 * t), b * (0.40 + 0.66 * t), 0);
                    px = nx; py = ny;
                }
            }
            for (int i = 0; i < 16; ++i) { const double x = random(0, 256); c.stroke(x, 256, x + random(-40, 40), random(180, 225), 2.0, 1.0, 0.55, 0.5); }
            break;
        case LeafKind::TurfTop:
            // Herbe vue d'en haut : pointes courtes dans tous les sens, plus sombres dessous. Le centre est plein, le bord ajouré : deux carrés voisins se fondent.
            for (int i = 0; i < 2600; ++i) {
                const double deep = double(i) / 2600, a = random(0, 2 * kPi), x = random(4, 252), y = random(4, 252), l = random(12, 30), edge = qMax(qAbs(x - 128), qAbs(y - 128)) / 128;
                if (edge > random(0.70, 1.15)) continue;
                c.stroke(x, y, x + qCos(a) * l, y + qSin(a) * l, 1.9, 0.5, (0.42 + 0.62 * deep) * bright(), 0);
            }
            break;
        case LeafKind::Daisy:
            for (int k = 0; k < 15; ++k) c.leaf(128, 128, 2 * kPi * k / 15 + random(-0.06, 0.06), 118, 42, 0, -random(0.92, 1.12));
            for (int k = 0; k < 60; ++k) { const double a = k * 2.39996, d = 30 * qSqrt(k / 60.0); c.leaf(128 + d * qCos(a), 128 + d * qSin(a), a, 9, 9, 0, 0.9); }
            break;
        case LeafKind::Water:
            for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) c.blend(x, y, 1, 0.5, 0, 0);
            break;
        case LeafKind::Corn:
            for (int p = 0; p < 5; ++p) {   // plants entiers : tige, longues feuilles arquées, panicule
                const double x = 26 + 51 * p + random(-9, 9), top = random(20, 46), b = random(0.85, 1.05);
                c.stroke(x, 256, x, top, 4.2, 1.6, b * 0.85, 0.15);
                for (int k = 0; k < 11; ++k) {
                    const double y = 236 - (226 - top) * k / 11.0, s = (k % 2 ? 1 : -1) * random(0.6, 1.0), l = 62 * qSin(kPi * (0.20 + 0.66 * k / 11.0)), light = random(0.8, 1.1) * (0.55 + 0.045 * k);
                    c.stroke(x, y, x + s * l * 0.45, y - l * 0.52, 2.2, 4.4, light, 0);
                    c.stroke(x + s * l * 0.45, y - l * 0.52, x + s * l * 0.88, y - l * 0.50, 4.4, 3.0, light * 1.08, 0);
                    c.stroke(x + s * l * 0.88, y - l * 0.50, x + s * l * 1.18, y - l * 0.18, 3.0, 0.5, light, 0);
                }
                for (int k = -2; k <= 2; ++k) c.stroke(x, top + 6, x + k * 5, top - 17 + 2 * k * k, 1.5, 0.7, 0.95, 1);
            }
            break;
        case LeafKind::Sunflower:
            for (int p = 0; p < 3; ++p) {
                const double x = 44 + 84 * p + random(-10, 10), top = random(44, 62);
                c.stroke(x, 256, x, top, 3.6, 2.4, 0.85, 0);
                for (int k = 0; k < 9; ++k) c.leaf(x, 236 - (180 - top * 0.5) * k / 9.0, -kPi / 2 + (k % 2 ? 1 : -1) * random(0.95, 1.35), random(44, 58), random(34, 44), 0, bright() * (0.6 + 0.045 * k));
                for (int k = 0; k < 20; ++k) c.leaf(x, top, 2 * kPi * k / 20, 36, 11, 0, -random(0.9, 1.15));
                for (int k = 0; k < 70; ++k) { const double a = k * 2.39996, d = 15 * qSqrt(k / 70.0); c.leaf(x + d * qCos(a), top + d * qSin(a), a, 5, 5, 0, -random(0.12, 0.26)); }
            }
            break;
        case LeafKind::Bolls:
            for (int i = 0; i < 95; ++i) c.leaf(random(4, 252), random(40, 250), random(-3.0, 0.2), random(24, 34), random(20, 28), 3, bright() * 0.95);
            for (int i = 0; i < 34; ++i) {
                const double x = random(10, 246), y = random(24, 190);
                for (int k = 0; k < 4; ++k) c.leaf(x, y, k * kPi / 2 + 0.6, 10, 11, 0, -random(0.9, 1.1));
            }
            break;
        case LeafKind::Broad:
            c.stroke(128, 256, 128, 30, 4, 2, 0.95, 0.3);
            for (int i = 0; i < 9; ++i) {
                const double y = 226 - 21 * i;
                c.leaf(128, y, -kPi / 2 + (i == 8 ? 0 : i % 2 ? 1 : -1) * random(0.75, 1.0), random(92, 118) * (1 - 0.035 * i), random(42, 54), 0, bright());
            }
            break;
        default: {
            const bool lobed = kind == LeafKind::Lobed, compound = kind == LeafKind::Compound, vine = kind == LeafKind::Vine, tiny = kind == LeafKind::Small;
            const double length_ = lobed ? 36 : compound ? 40 : vine ? 50 : tiny ? 21 : 33, width = lobed ? 25 : vine ? 50 : tiny ? 10 : 20, step = tiny ? 8 : compound ? 21 : vine ? 25 : 14.5;
            c.stroke(128, 256, 128, 26, 3.5, 1.4, 0.8, 1);
            const auto grow = [&](double x, double y, double a) {
                if (!compound) { c.leaf(x, y, a, length_ * random(0.8, 1.15), width * random(0.85, 1.12), lobed ? 4 : vine ? 2 : 0, bright()); return; }
                const double b = bright();
                c.stroke(x, y, x + qCos(a) * length_, y + qSin(a) * length_, 0.9, 0.6, 0.9, 0.3);
                for (int k = 1; k <= 6; ++k)
                    for (int side : {-1, 1}) c.leaf(x + qCos(a) * length_ * k / 6.0, y + qSin(a) * length_ * k / 6.0, a + side * (k == 6 ? 0.35 : 1.05), 15, 8, 0, b * random(0.92, 1.08));
            };
            twig([&](double x, double y, double a, double l) {
                c.stroke(x, y, x + qCos(a) * l, y + qSin(a) * l, 1.5, 0.8, 0.8, 1);
                int k = 0;
                for (double t = step * 0.6; t < l; t += step, ++k) grow(x + qCos(a) * t, y + qSin(a) * t, a + (k % 2 ? 1 : -1) * random(0.55, 1.05));
                grow(x + qCos(a) * l, y + qSin(a) * l, a + random(-0.2, 0.2));
            }, vine ? 3 : 5, 0.88, 98, 0.45);
            break;
        }
    }
    double mean[3] = {0, 0, 0}, total = 1e-9;
    for (qsizetype i = 0; i < c.px.size(); i += 4) {
        total += double(c.px[i + 3]);
        for (int k = 0; k < 3; ++k) mean[k] += double(c.px[i + k]);
    }
    QByteArray image(c.px.size(), '\0');
    for (qsizetype i = 0; i < c.px.size(); i += 4) {
        const double a = double(c.px[i + 3]);
        for (int k = 0; k < 3; ++k) {
            const double full = (double(c.px[i + k]) + mean[k] / total * 0.02) / (a + 0.02);
            image[i + k] = char(qBound(0, qRound(full * (k == 0 ? 200 : 255)), 255));   // clarté codée sur 200, pour dépasser 1
        }
        image[i + 3] = char(qBound(0, qRound(a * 255), 255));
    }
    return image;
}

} // namespace gf
