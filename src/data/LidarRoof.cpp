/**
 * @file
 * @brief Implémentation de la reconstruction des toits.
 */
#include "LidarRoof.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace gf {
namespace {

/** @brief Pan de toit : hauteur = a·x + b·y + c, en mètres, x vers l'est et y vers le sud. */
struct Pane {
    double a = 0, b = 0, c = 0;
    double at(double x, double y) const { return a * x + b * y + c; }
};
/** @brief Mesure sur le toit. */
struct Sample { double x, y, z; int col, row, pane; };

/** @brief Ajuste un plan au sens des moindres carrés. */
struct Fit {
    double n = 0, x = 0, y = 0, z = 0, xx = 0, xy = 0, yy = 0, xz = 0, yz = 0;
    void add(const Sample& s) { n += 1; x += s.x; y += s.y; z += s.z; xx += s.x * s.x; xy += s.x * s.y; yy += s.y * s.y; xz += s.x * s.z; yz += s.y * s.z; }
    bool solve(Pane& p) const {
        if (n < 3) return false;
        const double sxx = xx - x * x / n, sxy = xy - x * y / n, syy = yy - y * y / n, sxz = xz - x * z / n, syz = yz - y * z / n, det = sxx * syy - sxy * sxy;
        if (det < 1e-3 * sxx * syy + 1e-9) return false;   // points alignés
        p.a = (sxz * syy - syz * sxy) / det;
        p.b = (syz * sxx - sxz * sxy) / det;
        p.c = (z - p.a * x - p.b * y) / n;
        return true;
    }
};

/** @brief Droite u·x + v·y = d. */
struct Line { double u = 1, v = 0, d = 0; double side(const RingPoint& p) const { return u * p.x + v * p.y - d; } };
using Shape = QList<RingPoint>;   ///< Polygone convexe, en mètres

/** @brief Coupe un polygone convexe par une droite. */
void cut(const Shape& in, const Line& l, Shape& low, Shape& high) {
    low.clear();
    high.clear();
    for (qsizetype i = 0; i < in.size(); ++i) {
        const RingPoint &p = in[i], &q = in[(i + 1) % in.size()];
        const double a = l.side(p), b = l.side(q);
        if (a <= 1e-6) low.append(p);
        if (a >= -1e-6) high.append(p);
        if ((a < -1e-6 && b > 1e-6) || (a > 1e-6 && b < -1e-6)) {
            const double t = a / (a - b);
            const RingPoint m{p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t};
            low.append(m);
            high.append(m);
        }
    }
    const auto surface = [](const Shape& s) {
        double a = 0;
        for (qsizetype i = 0, j = s.size() - 1; i < s.size(); j = i++) a += s[j].x * s[i].y - s[i].x * s[j].y;
        return qFabs(a) / 2;
    };
    if (low.size() < 3 || surface(low) < 1e-4) low.clear();
    if (high.size() < 3 || surface(high) < 1e-4) high.clear();
}

/** @brief Reconstruit le toit d'un bâtiment. */
struct Roofer {
    const BuildingOutline& shape;
    double unit;   ///< Mètres par unité de la tuile
    double cx = 0, cy = 0;   ///< Centre, en unités de la tuile
    double step = 1;   ///< Pas des mesures (m)
    QList<Sample> samples;
    QList<int> grid;   ///< Numéro + 1 de la mesure de chaque case
    int cols = 0, rows = 0;
    QList<Pane> panes;
    double lowest = 0, highest = 0;   ///< Bornes des mesures
    /** @brief Découpe : une droite et deux branches, ou une feuille et son pan. */
    struct Node { Line line; int low = -1, high = -1, pane = -1; };
    QList<Node> nodes;
    QList<Line> lines;   ///< Droites de coupe

    RingPoint local(const RingPoint& p) const { return {(p.x - cx) * unit, (p.y - cy) * unit}; }
    RingPoint tile(const RingPoint& p) const { return {p.x / unit + cx, p.y / unit + cy}; }

    /**
     * @brief Relève les hauteurs à l'intérieur du contour.
     *
     * @details Laisse de côté une bande de 0,7 m : au bord, le LiDAR mêle toit, mur et sol, et la carte est décalée de quelques décimètres.
     *
     * @return faux si le bâtiment est trop petit, mal couvert ou absent des mesures
     */
    bool collect(const RoofSurvey& survey, double extent) {
        const CanopyGrid& g = survey.heights;
        const int n = g.size;
        step = extent * unit / n;
        double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
        for (const RingPoint& p : shape.rings.first()) { x0 = qMin(x0, p.x); x1 = qMax(x1, p.x); y0 = qMin(y0, p.y); y1 = qMax(y1, p.y); }
        cx = (x0 + x1) / 2;
        cy = (y0 + y1) / 2;
        const auto soil = [&](double x, double y, double& out) {   // altitude du sol, interpolée
            const int m = survey.ground.size;
            if (m < 2) { out = 0; return true; }
            const double fx = qBound(0.0, x / extent * m - 0.5, m - 1.001), fy = qBound(0.0, y / extent * m - 0.5, m - 1.001);
            const int ix = int(fx), iy = int(fy);
            double sum = 0, weight = 0;
            for (int k = 0; k < 4; ++k) {
                const qsizetype i = qsizetype(iy + k / 2) * m + ix + k % 2;
                const double w = (k % 2 ? fx - ix : 1 - fx + ix) * (k / 2 ? fy - iy : 1 - fy + iy) * (survey.ground.known[i] > 0 ? 1 : 0);
                sum += w * double(survey.ground.heights[i]);
                weight += w;
            }
            out = weight > 0 ? sum / weight : 0;
            return weight > 0;
        };
        // Même référence que le moteur : le point le plus bas parmi ceux qui posent le bâtiment.
        double foot = 1e300;
        const QList<RingPoint>& outer = shape.rings.first();
        for (int k = 0; k < BuildingFoot::kPoints; ++k) {
            double z = 0;
            const RingPoint& p = outer[outer.size() * k / BuildingFoot::kPoints];
            if (!soil(p.x, p.y, z)) return false;
            foot = qMin(foot, z);
        }
        const double cell = extent / n;
        const int c0 = int(std::floor(x0 / cell)), c1 = int(std::floor(x1 / cell)), r0 = int(std::floor(y0 / cell)), r1 = int(std::floor(y1 / cell));
        cols = c1 - c0 + 1;
        rows = r1 - r0 + 1;
        if (cols < 3 || rows < 3 || qint64(cols) * rows > 400000) return false;
        grid = QList<int>(qsizetype(cols) * rows, 0);
        const double margin = 0.7 / unit;
        int inside = 0;
        for (int r = r0; r <= r1; ++r)
            for (int c = c0; c <= c1; ++c) {
                const double x = (c + 0.5) * cell, y = (r + 0.5) * cell;
                bool in = false, edge = false;
                for (const QList<RingPoint>& ring : shape.rings)
                    for (qsizetype i = 0, j = ring.size() - 1; i < ring.size() && !edge; j = i++) {
                        const RingPoint &p = ring[j], &q = ring[i];
                        if ((p.y > y) != (q.y > y) && x < p.x + (y - p.y) * (q.x - p.x) / (q.y - p.y)) in = !in;
                        const double dx = q.x - p.x, dy = q.y - p.y, t = qBound(0.0, ((x - p.x) * dx + (y - p.y) * dy) / qMax(1e-9, dx * dx + dy * dy), 1.0);
                        edge = qHypot(x - p.x - t * dx, y - p.y - t * dy) < margin;
                    }
                if (!in || edge) continue;
                ++inside;
                if (c < 0 || r < 0 || c >= n || r >= n || g.known[qsizetype(r) * n + c] < 0.5f) continue;
                double z = 0;
                if (!soil(x, y, z)) continue;
                const RingPoint p = local({x, y});
                samples.append(Sample{p.x, p.y, double(g.heights[qsizetype(r) * n + c]) + z - foot, c - c0, r - r0, -1});
                grid[qsizetype(r - r0) * cols + c - c0] = int(samples.size());
            }
        if (samples.size() < 14 || samples.size() < inside * 0.7) return false;
        QList<double> z;
        for (const Sample& s : std::as_const(samples)) z.append(s.z);
        std::sort(z.begin(), z.end());
        lowest = z[z.size() / 50];
        highest = z[z.size() - 1 - z.size() / 50];
        const double middle = z[z.size() / 2];
        // Démoli, pas encore construit, ou grue au-dessus : la carte et le LiDAR ne parlent pas du même bâtiment.
        if (middle < 1.8) return false;
        return shape.uncertainty > 5 || (middle > shape.top * 0.45 - 1 && lowest < shape.top * 2 + 4);
    }
    int sampleAt(int c, int r) const { return c < 0 || r < 0 || c >= cols || r >= rows ? 0 : grid[qsizetype(r) * cols + c]; }

    /**
     * @brief Trouve les pans du toit.
     *
     * @details Chaque point propose le plan de son voisinage. Le plan qui explique le plus de points encore libres devient un pan ; on recommence
     * sur le reste. Cheminées, antennes et branches qui dépassent n'entrent dans aucun pan : elles disparaissent du modèle.
     *
     * @return la part des points expliqués
     */
    double findPanes() {
        struct Seed { Pane pane; double error; int from; };
        QList<Seed> seeds;
        for (int i = 0; i < int(samples.size()); ++i) {
            Fit f;
            QList<int> around;
            for (int v = -2; v <= 2; ++v)
                for (int u = -2; u <= 2; ++u)
                    if (const int k = sampleAt(samples[i].col + u, samples[i].row + v)) { f.add(samples[k - 1]); around.append(k - 1); }
            Pane p;
            if (around.size() < 9 || !f.solve(p)) continue;
            double e = 0;
            for (int k : std::as_const(around)) { const double d = samples[k].z - p.at(samples[k].x, samples[k].y); e += d * d; }
            e = qSqrt(e / double(around.size()));
            if (e < 0.22 && qHypot(p.a, p.b) < 2.8) seeds.append(Seed{p, e, i});
        }
        std::stable_sort(seeds.begin(), seeds.end(), [](const Seed& a, const Seed& b) { return a.error < b.error; });
        constexpr double kNear = 0.24;
        const int total = int(samples.size()), least = qMax(7, total / 50), stride = qMax(1, total / 3000);
        int left = total;
        while (panes.size() < 16 && left >= least) {
            QList<Pane> tries;
            int free = 0;
            for (const Seed& s : std::as_const(seeds)) free += samples[s.from].pane < 0;
            if (!free) break;
            const int skip = qMax(1, free / 50);
            int k = 0;
            for (const Seed& s : std::as_const(seeds))
                if (samples[s.from].pane < 0 && k++ % skip == 0) tries.append(s.pane);
            Pane best;
            int most = 0;
            for (const Pane& p : std::as_const(tries)) {
                int count = 0;
                for (int i = 0; i < total; i += stride) count += samples[i].pane < 0 && qFabs(samples[i].z - p.at(samples[i].x, samples[i].y)) < kNear;
                if (count > most) { most = count; best = p; }
            }
            if (most * stride < least) break;
            for (int pass = 0; pass < 3; ++pass) {
                Fit f;
                for (const Sample& s : std::as_const(samples))
                    if (s.pane < 0 && qFabs(s.z - best.at(s.x, s.y)) < kNear) f.add(s);
                if (!f.solve(best)) break;
            }
            int taken = 0;
            for (Sample& s : samples)
                if (s.pane < 0 && qFabs(s.z - best.at(s.x, s.y)) < kNear) { s.pane = int(panes.size()); ++taken; }
            panes.append(best);
            left -= taken;
            if (taken < least) { panes.removeLast(); for (Sample& s : samples) if (s.pane == int(panes.size())) s.pane = -2; }   // écarté pour de bon
        }
        int explained = 0;
        for (const Sample& s : std::as_const(samples)) explained += s.pane >= 0;
        return double(explained) / total;
    }

    /**
     * @brief Régularise les pans : un toit presque plat devient plat, un pan presque parallèle à un mur le devient.
     *
     * @details C'est ce qui donne des faîtages droits et parallèles aux façades malgré le bruit des mesures.
     */
    void straighten() {
        QList<double> walls;   // directions des murs, pondérées par leur longueur
        QList<double> weights;
        for (const QList<RingPoint>& r : shape.rings)
            for (qsizetype i = 0, j = r.size() - 1; i < r.size(); j = i++) {
                walls.append(qAtan2(r[i].y - r[j].y, r[i].x - r[j].x));
                weights.append(qHypot(r[i].y - r[j].y, r[i].x - r[j].x) * unit);
            }
        for (int k = 0; k < int(panes.size()); ++k) {
            Pane& p = panes[k];
            double n = 0, x = 0, y = 0;
            for (const Sample& s : std::as_const(samples)) if (s.pane == k) { ++n; x += s.x; y += s.y; }
            if (n < 1) continue;
            x /= n;
            y /= n;
            const double z = p.at(x, y), slope = qHypot(p.a, p.b);
            if (slope < 0.045) p.a = p.b = 0;
            else {
                const double fall = qAtan2(p.b, p.a);
                double best = 9 * kDeg, turn = 0, longest = 0;
                for (qsizetype w = 0; w < walls.size(); ++w)
                    for (int q = 0; q < 4; ++q) {
                        const double d = std::remainder(walls[w] + q * kPi / 2 - fall, 2 * kPi);
                        if (qFabs(d) < best && weights[w] > longest) { longest = weights[w]; turn = d; }
                    }
                p.a = slope * qCos(fall + turn);
                p.b = slope * qSin(fall + turn);
            }
            p.c = z - p.a * x - p.b * y;
        }
        // Chaque point rejoint le pan le plus proche, puis suit la majorité de ses voisins.
        for (Sample& s : samples) {
            double best = 0.9;
            s.pane = -1;
            for (int k = 0; k < int(panes.size()); ++k) {
                const double d = qFabs(s.z - panes[k].at(s.x, s.y));
                if (d < best) { best = d; s.pane = k; }
            }
        }
        for (int pass = 0; pass < 3; ++pass) {
            const QList<Sample> old = samples;
            for (Sample& s : samples) {
                double votes[16] = {};
                for (int v = -2; v <= 2; ++v)
                    for (int u = -2; u <= 2; ++u)
                        if (const int k = sampleAt(s.col + u, s.row + v)) {
                            const int p = old[k - 1].pane;
                            if (p >= 0) votes[p] += 1 / (1.0 + qAbs(u) + qAbs(v)) / (0.15 + qFabs(s.z - panes[p].at(s.x, s.y)));
                        }
                const int best = int(std::max_element(votes, votes + 16) - votes);
                if (votes[best] > 0) s.pane = best;
            }
        }
    }

    /**
     * @brief Découpe l'emprise le long des faîtages, des arêtes et des décrochements.
     *
     * @details Deux pans qui se rejoignent se coupent selon une droite exacte, calculée et non mesurée. Un décrochement suit la direction d'un mur. À
     * chaque étape, la droite retenue est celle qui trie le mieux les points par pan ; la découpe s'arrête quand un morceau est assez pur.
     *
     * @param members points du morceau
     * @param depth profondeur
     * @return le numéro du nœud
     */
    int divide(const QList<int>& members, int depth) {
        double counts[16] = {};
        double total = 0;
        for (int i : members) if (samples[i].pane >= 0) { ++counts[samples[i].pane]; ++total; }
        int ranked[16];
        for (int k = 0; k < 16; ++k) ranked[k] = k;
        std::stable_sort(ranked, ranked + 16, [&](int a, int b) { return counts[a] > counts[b]; });
        const int self = int(nodes.size());
        nodes.append(Node{});
        nodes[self].pane = ranked[0];
        if (depth >= 9 || total < 14 || counts[ranked[0]] > 0.95 * total) return self;
        const auto disorder = [](const double* c, double n) { double s = 0; for (int k = 0; k < 16; ++k) s += c[k] * c[k]; return n > 0 ? n - s / n : 0.0; };
        const double before = disorder(counts, total);
        double gain = qMax(3.0, 0.035 * total);
        Line best;
        bool found = false;
        const auto consider = [&](const Line& l, double bonus) {
            double low[16] = {}, high[16] = {}, nl = 0, nh = 0;
            for (int i : members) {
                const Sample& s = samples[i];
                if (s.pane < 0) continue;
                if (l.u * s.x + l.v * s.y < l.d) { ++low[s.pane]; ++nl; } else { ++high[s.pane]; ++nh; }
            }
            if (nl < 5 || nh < 5) return;
            const double g = (before - disorder(low, nl) - disorder(high, nh)) * bonus;
            if (g > gain) { gain = g; best = l; found = true; }
        };
        QList<double> angles;
        for (const QList<RingPoint>& r : shape.rings)
            for (qsizetype i = 0, j = r.size() - 1; i < r.size(); j = i++) {
                double a = std::fmod(qAtan2(r[i].y - r[j].y, r[i].x - r[j].x) + 2 * kPi, kPi / 2);
                bool known = angles.size() >= 6;
                for (double o : std::as_const(angles)) known |= qFabs(std::remainder(a - o, kPi / 2)) < 4 * kDeg;
                if (!known) angles.append(a);
            }
        for (int i = 0; i < 5; ++i)
            for (int j = i + 1; j < 5; ++j) {
                const int p = ranked[i], q = ranked[j];
                if (counts[p] < 5 || counts[q] < 5) continue;
                const double u = panes[p].a - panes[q].a, v = panes[p].b - panes[q].b, l = qHypot(u, v);
                if (l > 0.06) consider(Line{u / l, v / l, (panes[q].c - panes[p].c) / l}, 1.12);   // arête exacte, préférée à égalité
            }
        for (double a : std::as_const(angles))
            for (int q = 0; q < 2; ++q) {
                const double u = qCos(a + q * kPi / 2), v = qSin(a + q * kPi / 2);
                double lo = 1e300, hi = -1e300;
                for (int i : members) { const double d = u * samples[i].x + v * samples[i].y; lo = qMin(lo, d); hi = qMax(hi, d); }
                const int tries = qMin(60, int((hi - lo) / step * 1.5));
                for (int k = 1; k < tries; ++k) consider(Line{u, v, lo + (hi - lo) * k / tries}, 1);
            }
        if (!found) return self;
        QList<int> low, high;
        for (int i : members) (best.u * samples[i].x + best.v * samples[i].y < best.d ? low : high).append(i);
        lines.append(best);
        nodes[self].line = best;
        const int a = divide(low, depth + 1), b = divide(high, depth + 1);
        nodes[self].low = a;
        nodes[self].high = b;
        return self;
    }
    /** @brief Pan à l'aplomb d'un point. */
    int paneAt(const RingPoint& p) const {
        int k = 0;
        while (nodes[k].low >= 0) k = nodes[k].line.side(p) < 0 ? nodes[k].low : nodes[k].high;
        return nodes[k].pane;
    }
    double height(int pane, const RingPoint& p) const { return qBound(qMax(shape.bottom + 0.5, lowest - 1.2), panes[pane].at(p.x, p.y), highest + 1.2); }

    /** @brief Construit les faces et le haut des murs à partir de la découpe. */
    void emitPanes(RoofShape& out) const {
        const auto slab = [&](const Shape& s, int pane) {
            RoofFace f;
            const Pane& p = panes[pane];
            const double l = qSqrt(1 + p.a * p.a + p.b * p.b);
            f.normal[0] = -p.a / l;
            f.normal[1] = p.b / l;   // y va vers le sud
            f.normal[2] = 1 / l;
            f.roof = true;
            for (const RingPoint& q : s) { f.points.append(tile(q)); f.heights.append(float(height(pane, q))); }
            out.faces.append(f);
        };
        struct Work { Shape shape; int node; };
        QList<Work> stack;
        const QList<RingPoint> triangles = triangulate(shape.rings);
        for (qsizetype i = 0; i + 2 < triangles.size(); i += 3) stack.append(Work{{local(triangles[i]), local(triangles[i + 1]), local(triangles[i + 2])}, 0});
        while (!stack.isEmpty()) {
            const Work w = stack.takeLast();
            const Node& k = nodes[w.node];
            if (k.low < 0) {
                slab(w.shape, k.pane);
                // Marche : si le voisin est plus bas de l'autre côté d'une coupe, un petit mur ferme le jour.
                for (qsizetype i = 0; i < w.shape.size(); ++i) {
                    const RingPoint &a = w.shape[i], &b = w.shape[(i + 1) % w.shape.size()];
                    bool onCut = false;
                    for (const Line& l : lines) onCut |= qFabs(l.side(a)) < 1e-4 && qFabs(l.side(b)) < 1e-4;
                    const double dx = b.x - a.x, dy = b.y - a.y, l = qHypot(dx, dy);
                    if (!onCut || l < 1e-3) continue;
                    const double nx = dy / l, ny = -dx / l;   // vers l'extérieur d'un contour horaire à l'écran
                    QList<double> stops = {0, 1};
                    for (const Line& o : lines) {
                        const double sa = o.side(a), sb = o.side(b);
                        if ((sa < -1e-4 && sb > 1e-4) || (sa > 1e-4 && sb < -1e-4)) stops.append(sa / (sa - sb));
                    }
                    std::sort(stops.begin(), stops.end());
                    for (qsizetype q = 0; q + 1 < stops.size(); ++q) {
                        const RingPoint p0{a.x + dx * stops[q], a.y + dy * stops[q]}, p1{a.x + dx * stops[q + 1], a.y + dy * stops[q + 1]};
                        const int other = paneAt({(p0.x + p1.x) / 2 + nx * 0.02, (p0.y + p1.y) / 2 + ny * 0.02});
                        const double h0 = height(k.pane, p0), h1 = height(k.pane, p1), g0 = height(other, p0), g1 = height(other, p1);
                        if (h0 - g0 < 0.04 && h1 - g1 < 0.04) continue;
                        RoofFace f;
                        f.normal[0] = nx;
                        f.normal[1] = -ny;
                        f.points = {tile(p0), tile(p1), tile(p1), tile(p0)};
                        f.heights = {float(qMin(h0, g0)), float(qMin(h1, g1)), float(h1), float(h0)};
                        out.faces.append(f);
                    }
                }
                continue;
            }
            Shape low, high;
            cut(w.shape, k.line, low, high);
            if (!low.isEmpty()) stack.append(Work{low, k.low});
            if (!high.isEmpty()) stack.append(Work{high, k.high});
        }
        // Haut des murs : suit le toit le long de chaque côté, donc un pignon apparaît de lui-même.
        for (const QList<RingPoint>& r : shape.rings)
            for (qsizetype i = 0, j = r.size() - 1; i < r.size(); j = i++) {
                const RingPoint a = local(r[j]), b = local(r[i]), in{-(b.y - a.y), b.x - a.x};   // vers l'intérieur
                const double l = qMax(1e-6, qHypot(in.x, in.y));
                QList<double> stops = {0, 1};
                for (const Line& o : lines) {
                    const double sa = o.side(a), sb = o.side(b);
                    if ((sa < 0) != (sb < 0)) stops.append(sa / (sa - sb));
                }
                std::sort(stops.begin(), stops.end());
                QList<RoofShape::Span> wall;
                for (qsizetype q = 0; q + 1 < stops.size(); ++q) {
                    if (stops[q + 1] - stops[q] < 1e-6) continue;
                    const double t = (stops[q] + stops[q + 1]) / 2;
                    const auto on = [&](double s) { return RingPoint{a.x + (b.x - a.x) * s, a.y + (b.y - a.y) * s}; };
                    const RingPoint m = on(t);
                    const int pane = paneAt({m.x + in.x / l * 0.05, m.y + in.y / l * 0.05});
                    const double h0 = height(pane, on(stops[q])), h1 = height(pane, on(stops[q + 1]));
                    if (!wall.isEmpty() && wall.last().pane == pane) { wall.last().t1 = stops[q + 1]; wall.last().h1 = h1; }
                    else wall.append(RoofShape::Span{stops[q], stops[q + 1], h0, h1, pane});
                }
                out.walls.append(wall);
            }
    }

    /**
     * @brief Construit un toit courbe : coupole, voûte, stade.
     *
     * @details Les mesures sont adoucies, puis le toit est découpé en petits carreaux dont l'orientation varie sans rupture : la lumière y glisse comme
     * sur une vraie courbe.
     */
    bool emitCurved(RoofShape& out) const {
        QList<double> soft(qsizetype(cols) * rows, 0), weight(qsizetype(cols) * rows, 0);
        for (const Sample& s : samples) { soft[qsizetype(s.row) * cols + s.col] = s.z; weight[qsizetype(s.row) * cols + s.col] = 1; }
        const auto blur = [&](int passes) {
            for (int p = 0; p < passes; ++p) {
                const QList<double> z = soft, w = weight;
                for (int r = 0; r < rows; ++r)
                    for (int c = 0; c < cols; ++c) {
                        double sum = 0, total = 0;
                        for (int v = -1; v <= 1; ++v)
                            for (int u = -1; u <= 1; ++u) {
                                if (c + u < 0 || r + v < 0 || c + u >= cols || r + v >= rows) continue;
                                const qsizetype i = qsizetype(r + v) * cols + c + u;
                                const double k = (2 - qAbs(u)) * (2 - qAbs(v)) * w[i];
                                sum += k * z[i];
                                total += k;
                            }
                        const qsizetype i = qsizetype(r) * cols + c;
                        if (total > 0) { soft[i] = sum / total; weight[i] = 1; }
                    }
            }
        };
        blur(3);
        const Sample& ref = samples.first();
        const double ox = ref.x - ref.col * step, oy = ref.y - ref.row * step;
        const auto z = [&](double x, double y) {
            const double fx = qBound(0.0, (x - ox) / step, cols - 1.001), fy = qBound(0.0, (y - oy) / step, rows - 1.001);
            const int c = int(fx), r = int(fy);
            const double u = fx - c, v = fy - r;
            const auto g = [&](int i, int j) { return soft[qsizetype(r + j) * cols + c + i]; };
            return qBound(qMax(shape.bottom + 0.5, lowest - 1.2), (g(0, 0) * (1 - u) + g(1, 0) * u) * (1 - v) + (g(0, 1) * (1 - u) + g(1, 1) * u) * v, highest + 1.2);
        };
        // L'écart entre la surface adoucie et les mesures dit si le toit est une vraie courbe ou un fouillis, par exemple des arbres.
        double error = 0;
        for (const Sample& s : samples) { const double d = s.z - z(s.x, s.y); error += d * d; }
        if (qSqrt(error / double(samples.size())) > 0.45) return false;
        const double tileSide = qMax(1.6, qSqrt(double(cols) * rows * step * step / 260));
        const QList<RingPoint> triangles = triangulate(shape.rings);
        const int nx = int(cols * step / tileSide) + 2, ny = int(rows * step / tileSide) + 2;
        const auto face = [&](const Shape& s) {
            RoofFace f;
            f.roof = true;
            f.normal[2] = 1;
            for (const RingPoint& p : s) {
                const double e = 1.2, a = (z(p.x + e, p.y) - z(p.x - e, p.y)) / (2 * e), b = (z(p.x, p.y + e) - z(p.x, p.y - e)) / (2 * e), l = qSqrt(1 + a * a + b * b);
                f.points.append(tile(p));
                f.heights.append(float(z(p.x, p.y)));
                f.smooth.append(Vec3d{-a / l, b / l, 1 / l});
            }
            out.faces.append(f);
        };
        for (qsizetype i = 0; i + 2 < triangles.size(); i += 3) {
            QList<Shape> columns;
            Shape rest = {local(triangles[i]), local(triangles[i + 1]), local(triangles[i + 2])}, low, high;
            for (int k = 1; k <= nx && !rest.isEmpty(); ++k) { cut(rest, Line{1, 0, ox + k * tileSide}, low, high); if (!low.isEmpty()) columns.append(low); rest = high; }
            if (!rest.isEmpty()) columns.append(rest);
            for (Shape column : columns) {
                for (int k = 1; k <= ny && !column.isEmpty(); ++k) { cut(column, Line{0, 1, oy + k * tileSide}, low, high); if (!low.isEmpty()) face(low); column = high; }
                if (!column.isEmpty()) face(column);
            }
        }
        for (const QList<RingPoint>& r : shape.rings)
            for (qsizetype i = 0, j = r.size() - 1; i < r.size(); j = i++) {
                const RingPoint a = local(r[j]), b = local(r[i]);
                // Mêmes coupures que les carreaux, pour que mur et toit se touchent partout.
                QList<double> stops = {0, 1};
                for (int k = 1; k <= nx; ++k) { const double t = (ox + k * tileSide - a.x) / (b.x - a.x); if (t > 0 && t < 1) stops.append(t); }
                for (int k = 1; k <= ny; ++k) { const double t = (oy + k * tileSide - a.y) / (b.y - a.y); if (t > 0 && t < 1) stops.append(t); }
                std::sort(stops.begin(), stops.end());
                QList<RoofShape::Span> wall;
                const auto h = [&](double t) { return z(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t); };
                for (qsizetype q = 0; q + 1 < stops.size(); ++q)
                    if (stops[q + 1] - stops[q] > 1e-6) wall.append(RoofShape::Span{stops[q], stops[q + 1], h(stops[q]), h(stops[q + 1]), int(q)});
                out.walls.append(wall);
            }
        return true;
    }

    /** @brief Reconstruit le toit ; faux si les mesures ne le permettent pas. */
    bool build(RoofShape& out) {
        const double explained = findPanes();
        if (panes.isEmpty() || explained < 0.72 || panes.size() > 11) {   // ni plan, ni assemblage de plans
            out = {};
            return emitCurved(out);
        }
        straighten();
        QList<int> all;
        for (int i = 0; i < int(samples.size()); ++i) all.append(i);
        divide(all, 0);
        emitPanes(out);
        return true;
    }
};

} // namespace

/**
 * @details Un bâtiment à la fois : relevé des hauteurs, recherche des pans, régularisation, puis découpe de l'emprise. Le nuage bruité devient ainsi
 * quelques grandes faces lisses aux arêtes nettes. La hauteur retenue pour les photos de rue est celle de l'égout du toit.
 */
int raiseRoofs(BuildingMesh& mesh, const RoofSurvey& survey) {
    const CanopyGrid& g = survey.heights;
    const qsizetype cells = qsizetype(g.size) * g.size;
    if (g.size < 64 || g.heights.size() != cells || g.known.size() != cells) return 0;
    RoofSurvey safe = survey;
    if (safe.ground.heights.size() != qsizetype(safe.ground.size) * safe.ground.size || safe.ground.known.size() != safe.ground.heights.size()) safe.ground = {};
    const double unit = metersPerPixel(mesh.id.z, tileLat(mesh.id.y + 0.5, mesh.id.z), 1) / mesh.extent;
    int raised = 0;
    for (BuildingOutline& o : mesh.outlines) {
        if (o.traits.model) continue;   // un ouvrage ajouré a déjà sa forme
        Roofer r{o, unit};
        RoofShape roof;
        if (!r.collect(safe, mesh.extent) || !r.build(roof)) continue;
        double low = 1e300;   // mur le plus bas : l'égout
        for (const QList<RoofShape::Span>& w : std::as_const(roof.walls))
            for (const RoofShape::Span& s : w) low = qMin(low, qMin(s.h0, s.h1));
        o.top = qMax(1.0, low);
        o.uncertainty = 0.5;
        o.roof = QSharedPointer<RoofShape>::create(std::move(roof));
        ++raised;
    }
    if (raised) {
        BuildingMesh again;
        rebuildBuildings(mesh, {}, {}, again);
        mesh = std::move(again);
    }
    return raised;
}

} // namespace gf
