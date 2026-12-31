/**
 * @file
 * @brief Implémentation du dessin des eaux intérieures.
 */
#include "Rivers.h"
#include "Mvt.h"
#include "Outline.h"
#include <QHash>
#include <cstring>
#include <utility>

namespace gf {
namespace {

/** @brief Élément d'une couche, avec les seuls attributs utiles. */
struct Item { int kind = 0; QByteArray type, crossing; bool dry = false; bool unpaved = false, ramp = false; int oneway = 0; QList<QList<RingPoint>> parts; };

/** @brief Lit les lignes d'un élément. Contrairement à readRings(), garde les tracés de deux points. */
bool readLines(Pbf g, QList<QList<RingPoint>>& out) {
    double x = 0, y = 0;
    while (!g.bad && g.p < g.end) {
        const quint64 head = g.varint();
        const int command = int(head & 7);
        if (command == 7) continue;
        if (command != 1 && command != 2) return false;
        for (quint64 k = head >> 3; k > 0 && !g.bad; --k) {
            const quint64 dx = g.varint(), dy = g.varint();
            x += double(qint64(dx >> 1) ^ -qint64(dx & 1));
            y += double(qint64(dy >> 1) ^ -qint64(dy & 1));
            if (command == 1) out.append(QList<RingPoint>());
            if (out.isEmpty()) return false;
            out.last().append(RingPoint{x, y});
        }
    }
    return !g.bad;
}

/**
 * @brief Parcourt une couche.
 *
 * @param tile tuile entière
 * @param name couche cherchée
 * @param use fonction appelée pour chaque élément, avec l'étendue de la tuile
 * @return faux si la tuile est illisible
 */
template <class Use>
bool eachItem(const QByteArray& tile, const QByteArray& name, const Use& use) {
    const quint8* data = reinterpret_cast<const quint8*>(tile.constData());
    Pbf t{data, data + tile.size()};
    while (t.next()) {
        if (t.field != 3 || t.wire != 2) { t.skip(); continue; }
        const Pbf layer = t.bytes();
        bool wanted = false;
        for (Pbf l = layer; !wanted && l.next();) {
            if (l.field == 1 && l.wire == 2) wanted = l.bytes().is(name);
            else l.skip();
        }
        if (!wanted) continue;
        QList<int> roles;
        QList<QByteArray> texts;
        QList<quint8> truths;
        double extent = 4096;
        for (Pbf l = layer; l.next();) {
            if (l.field == 3 && l.wire == 2) {
                const Pbf k = l.bytes();
                roles.append(k.is("class") ? 1 : k.is("brunnel") ? 2 : k.is("intermittent") ? 3 : k.is("surface") ? 4 : k.is("ramp") ? 5 : k.is("oneway") ? 6 : 0);
            } else if (l.field == 4 && l.wire == 2) {
                QByteArray text;
                bool truth = false;
                for (Pbf v = l.bytes(); v.next();) {
                    if (v.field == 1 && v.wire == 2) { const Pbf s = v.bytes(); text = QByteArray(reinterpret_cast<const char*>(s.p), s.end - s.p); truth = text == QByteArray("1") || text == QByteArray("yes"); }
                    else if (v.field >= 4 && v.wire == 0) truth = v.varint() != 0;
                    else if (v.field == 3 && v.wire == 1 && v.end - v.p >= 8) { double d; std::memcpy(&d, v.p, 8); v.p += 8; truth = d != 0; }
                    else v.skip();
                }
                texts.append(text);
                truths.append(quint8(truth));
            } else if (l.field == 5 && l.wire == 0) extent = double(l.varint());
            else l.skip();
        }
        if (!(extent >= 1 && extent <= 1e6)) return false;
        Pbf l = layer;
        while (l.next()) {
            if (l.field != 2 || l.wire != 2) { l.skip(); continue; }
            Item item;
            Pbf f = l.bytes(), tags{f.p, f.p}, shape{f.p, f.p};
            while (f.next()) {
                if (f.field == 2 && f.wire == 2) tags = f.bytes();
                else if (f.field == 3 && f.wire == 0) item.kind = int(f.varint());
                else if (f.field == 4 && f.wire == 2) shape = f.bytes();
                else f.skip();
            }
            if (f.bad) return false;
            while (!tags.bad && tags.p < tags.end) {
                const quint64 k = tags.varint(), v = tags.varint();
                if (k >= quint64(roles.size()) || v >= quint64(texts.size())) continue;
                const int role = roles[qsizetype(k)];
                if (role == 1) item.type = texts[qsizetype(v)];
                if (role == 2) item.crossing = texts[qsizetype(v)];
                if (role == 3) item.dry = truths[qsizetype(v)] != 0;
                if (role == 4) item.unpaved = texts[qsizetype(v)] == QByteArray("unpaved");
                if (role == 5) item.ramp = truths[qsizetype(v)] != 0;
                if (role == 6) item.oneway = truths[qsizetype(v)] != 0;   // 1 ou -1
            }
            if (item.kind != 2 && item.kind != 3) continue;
            if (!(item.kind == 3 ? readRings(shape, item.parts) : readLines(shape, item.parts))) return false;
            if (!item.parts.isEmpty()) use(item, extent);
        }
        if (l.bad) return false;
    }
    return !t.bad;
}

/** @brief Segment, en points de la grille. */
struct Segment { double ax, ay, bx, by, half = 0, speed = 0; bool river = false; int kind = 0; double along = 0; };
double away(const Segment& s, double x, double y) {
    const double dx = s.bx - s.ax, dy = s.by - s.ay, l = dx * dx + dy * dy, t = l > 0 ? qBound(0.0, ((x - s.ax) * dx + (y - s.ay) * dy) / l, 1.0) : 0;
    return qHypot(x - s.ax - t * dx, y - s.ay - t * dy);
}

/**
 * @brief Segment le plus proche de chaque point.
 *
 * @details Chaque segment marque les points qu'il traverse ; la marque passe ensuite de voisin en voisin, en deux balayages répétés, chacun gardant le segment le
 * plus proche. La distance est toujours calculée au segment lui-même : elle est exacte, et non en escalier.
 */
struct Nearest {
    int side;
    const QList<Segment>& segments;
    bool wide = false;   ///< Compare les distances aux bords, et non aux axes
    QList<int> index = QList<int>(qsizetype(side) * side, -1);
    QList<float> distance = QList<float>(qsizetype(side) * side, 1e9f);

    void offer(int x, int y, int s) {
        if (s < 0 || x < 0 || y < 0 || x >= side || y >= side) return;
        const qsizetype i = qsizetype(y) * side + x;
        if (index[i] == s) return;
        const float d = float(away(segments[s], x + 0.5, y + 0.5) - (wide ? segments[s].half : 0));
        if (d < distance[i]) { distance[i] = d; index[i] = s; }
    }
    /** @brief Marque les points que traverse un segment. */
    void mark(int s) {
        const Segment& g = segments[s];
        const double l = qHypot(g.bx - g.ax, g.by - g.ay);
        const int steps = int(qMin(l * 2, 8.0 * side)) + 1;
        for (int k = 0; k <= steps; ++k) {
            const double x = g.ax + (g.bx - g.ax) * k / steps, y = g.ay + (g.by - g.ay) * k / steps;
            if (x < -2 || y < -2 || x > side + 2 || y > side + 2) continue;
            for (int j = 0; j < 9; ++j) offer(int(std::floor(x)) + j % 3 - 1, int(std::floor(y)) + j / 3 - 1, s);
        }
    }
    void spread() {
        const auto from = [&](int x, int y, int dx, int dy) {
            const int u = x + dx, v = y + dy;
            if (u >= 0 && v >= 0 && u < side && v < side) offer(x, y, index[qsizetype(v) * side + u]);
        };
        for (int pass = 0; pass < 2; ++pass) {
            for (int y = 0; y < side; ++y) {
                for (int x = 0; x < side; ++x) { from(x, y, -1, 0); from(x, y, -1, -1); from(x, y, 0, -1); from(x, y, 1, -1); }
                for (int x = side; x-- > 0;) from(x, y, 1, 0);
            }
            for (int y = side; y-- > 0;) {
                for (int x = side; x-- > 0;) { from(x, y, 1, 0); from(x, y, 1, 1); from(x, y, 0, 1); from(x, y, -1, 1); }
                for (int x = 0; x < side; ++x) from(x, y, -1, 0);
            }
        }
    }
};

/** @brief Vrai pour une eau courante. */
bool flows(const QByteArray& type) { return type == QByteArray("river") || type == QByteArray("canal") || type == QByteArray("stream"); }

/** @brief Largeur courante d'une voie sur un pont, garde-corps compris (m). */
double roadWidth(const QByteArray& type) {
    static const struct { const char* name; double width; } kWidths[] = {{"motorway", 14}, {"trunk", 13}, {"primary", 12}, {"secondary", 11}, {"tertiary", 10}, {"minor", 8}, {"service", 6}, {"rail", 7}, {"transit", 7}, {"track", 5}, {"path", 4}};
    for (const auto& w : kWidths) if (type == QByteArray(w.name)) return w.width;
    return 8;
}

/** @brief Largeur courante de la chaussée (m), et sa matière. Une voie à sens unique d'autoroute est une chaussée à part. */
double roadway(const Item& a, int& kind) {
    static const struct { const char* name; double width; int paved; } kRoads[] = {{"motorway", 10.5, RoadImage::Lanes}, {"trunk", 9, RoadImage::Lanes}, {"primary", 7.5, RoadImage::Marked}, {"secondary", 6.5, RoadImage::Marked},
        {"tertiary", 6, RoadImage::Marked}, {"minor", 5, RoadImage::Plain}, {"busway", 6, RoadImage::Plain}, {"raceway", 10, RoadImage::Plain}, {"service", 3.5, RoadImage::Plain}, {"track", 2.8, RoadImage::Track}, {"path", 1.6, RoadImage::Path}};
    for (const auto& r : kRoads) {
        if (a.type != QByteArray(r.name)) continue;
        kind = r.paved;
        if (a.unpaved && kind < RoadImage::Track) kind = RoadImage::Track;
        if (kind == RoadImage::Lanes && !a.oneway) kind = RoadImage::Marked;
        if (kind == RoadImage::Marked && a.oneway) kind = RoadImage::Lanes;
        if (a.ramp && kind < RoadImage::Track) { kind = RoadImage::Plain; return qMin(r.width, 5.0); }
        return r.width;
    }
    return 0;   // rail, bac, chantier
}

quint8 encode(double linear) {   // part linéaire vers sRGB, sur 8 bits
    const double v = qBound(0.0, linear, 1.0);
    return quint8(qRound((v <= 0.0031308 ? v * 12.92 : 1.055 * qPow(v, 1 / 2.4) - 0.055) * 255));
}

QByteArray unpacked(const QByteArray& bytes) { return bytes.size() > 2 && uchar(bytes.at(0)) == 0x1f && uchar(bytes.at(1)) == 0x8b ? gunzip(bytes) : bytes; }

} // namespace

/**
 * @details Surfaces : la rive est faite des côtés qui séparent vraiment l'eau de la terre ; ceux que deux morceaux d'un même fleuve partagent, et ceux du bord de
 * tuile, n'en sont pas. Un cours d'eau connu par son seul axe reçoit une largeur courante pour sa classe. Le courant suit l'axe le plus proche, et la carte le
 * trace dans le sens de l'eau ; un lac n'en a pas. Une eau temporaire ou couverte n'est pas dessinée, un pont cache ce qui passe dessous.
 */
bool paintRivers(const QByteArray& bytes, const TileId& id, const RiverSchema& schema, RiverImage& out) {
    out = {};
    const QByteArray tile = unpacked(bytes);
    if (tile.isEmpty() && !bytes.isEmpty()) return false;
    const int n = riverSide(id.z);
    const double texel = metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), 1) / n;   // taille d'un point (m)

    QByteArray inside(qsizetype(n) * n, '\0');   // 1 = eau dormante, 2 = eau courante
    QList<Segment> shores, axes, bridges;
    bool wet = false;
    if (!eachItem(tile, schema.areas, [&](const Item& a, double extent) {
            if (a.kind != 3 || a.dry || a.type == QByteArray("ocean") || a.crossing == QByteArray("tunnel")) return;
            const double k = n / extent;
            const bool river = flows(a.type);
            wet = true;
            fillRings(a.parts, k, n, [&](qsizetype from, qsizetype to) { std::fill(inside.begin() + from, inside.begin() + to, char(river ? 2 : 1)); });
            for (const QList<RingPoint>& r : a.parts)
                for (qsizetype i = 0, j = r.size() - 1; i < r.size(); j = i++) {
                    const bool cut = (r[i].x == r[j].x && (r[i].x <= 0 || r[i].x >= extent)) || (r[i].y == r[j].y && (r[i].y <= 0 || r[i].y >= extent));   // bord de tuile
                    if (!cut) shores.append(Segment{r[j].x * k, r[j].y * k, r[i].x * k, r[i].y * k, 0, 0, river});
                }
        })) return false;
    if (id.z >= 9 && !eachItem(tile, schema.lines, [&](const Item& a, double extent) {
            if (a.kind != 2 || a.dry || a.crossing == QByteArray("tunnel")) return;
            const bool river = a.type == QByteArray("river"), canal = a.type == QByteArray("canal"), stream = a.type == QByteArray("stream");
            if (!river && !canal && !(stream && id.z >= 14)) return;   // fossés et rigoles : plus étroits qu'un point
            // De loin, un cours d'eau sans surface connue ne serait pas à l'échelle : il ne sert alors qu'à donner le courant.
            const double half = id.z >= 12 ? qMax((river ? 6.0 : canal ? 7.0 : 2.4) / 2 / texel, 0.9) : 0;
            const double k = n / extent;
            for (const QList<RingPoint>& r : a.parts)
                for (qsizetype i = 1; i < r.size(); ++i) axes.append(Segment{r[i - 1].x * k, r[i - 1].y * k, r[i].x * k, r[i].y * k, half, river ? 0.9 : canal ? 0.12 : 0.7, true});
            wet |= half > 0;
        })) return false;
    out.range = RiverImage::kReach * texel;
    if (!wet) {   // rien à montrer : quatre points transparents suffisent
        out.side = 4;
        out.rgba = QByteArray(64, '\0');
        return true;
    }
    if (id.z >= 12 && !eachItem(tile, schema.roads, [&](const Item& a, double extent) {
            const double k = n / extent;
            if (a.kind == 3 && (a.type == QByteArray("bridge") || a.type == QByteArray("pier")))
                fillRings(a.parts, k, n, [&](qsizetype from, qsizetype to) { for (qsizetype i = from; i < to; ++i) inside.data()[i] = char(inside.at(i) | 4); });
            if (a.kind != 2 || a.crossing != QByteArray("bridge")) return;
            for (const QList<RingPoint>& r : a.parts)
                for (qsizetype i = 1; i < r.size(); ++i) bridges.append(Segment{r[i - 1].x * k, r[i - 1].y * k, r[i].x * k, r[i].y * k, roadWidth(a.type) / 2 / texel});
        })) return false;

    const auto water = [&](double x, double y) { const int u = int(std::floor(x)), v = int(std::floor(y)); return u >= 0 && v >= 0 && u < n && v < n ? inside.at(qsizetype(v) * n + u) & 3 : -1; };
    // De l'eau des deux côtés : limite entre deux morceaux d'un même fleuve, et non rive. Un côté peut ne l'être qu'en partie.
    QList<Segment> banks;
    for (const Segment& g : std::as_const(shores)) {
        const double l = qHypot(g.bx - g.ax, g.by - g.ay);
        if (l < 1e-9) continue;
        const double nx = (g.by - g.ay) / l * 1.2, ny = -(g.bx - g.ax) / l * 1.2;
        const int steps = int(qMin(l / 1.5, 4.0 * n)) + 1;
        int from = -1;
        for (int k = 0; k <= steps; ++k) {
            const double t = (k + 0.5) / steps, x = g.ax + (g.bx - g.ax) * t, y = g.ay + (g.by - g.ay) * t;
            const bool real = k < steps && !(water(x + nx, y + ny) > 0 && water(x - nx, y - ny) > 0);
            if (real && from < 0) from = k;
            if (real || from < 0) continue;
            const double a = double(from) / steps, b = double(k) / steps;
            banks.append(Segment{g.ax + (g.bx - g.ax) * a, g.ay + (g.by - g.ay) * a, g.ax + (g.bx - g.ax) * b, g.ay + (g.by - g.ay) * b, 0, 0, g.river});
            from = -1;
        }
    }
    Nearest shore{n, banks, false}, axis{n, axes, false};
    for (int s = 0; s < int(banks.size()); ++s) shore.mark(s);
    for (int s = 0; s < int(axes.size()); ++s) axis.mark(s);
    shore.spread();
    axis.spread();

    const qsizetype cells = qsizetype(n) * n;
    QList<float> level(cells), east(cells, 0.f), north(cells, 0.f), weight(cells, 0.f), deck(cells, 0.f);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const qsizetype i = qsizetype(y) * n + x;
            const int kind = inside.at(i) & 3, s = shore.index[i], a = axis.index[i];
            double d = kind ? double(qMin(shore.distance[i], 1e6f)) : -double(qMin(shore.distance[i], 1e6f));
            if (a >= 0 && axes[a].half > 0) d = qMax(d, axes[a].half - double(axis.distance[i]));
            level[i] = float(d);
            if (inside.at(i) & 4) deck[i] = 1;
            if (d < -4) continue;
            const bool river = kind ? kind == 2 : (s >= 0 && banks[s].river) || (a >= 0 && double(axis.distance[i]) < axes[a].half + 4);
            weight[i] = 1;
            if (!river) continue;
            const Segment* g = a >= 0 && double(axis.distance[i]) * texel < 600 ? &axes[a] : s >= 0 ? &banks[s] : nullptr;   // sans axe, on longe la rive, lentement
            if (!g) continue;
            const double l = qMax(1e-9, qHypot(g->bx - g->ax, g->by - g->ay)), speed = g->speed > 0 ? g->speed : 0.15;
            east[i] = float((g->bx - g->ax) / l * speed);
            north[i] = float(-(g->by - g->ay) / l * speed);   // y va vers le sud dans la tuile
        }
    // Le courant tourne peu à peu : moyenne glissante, en ligne puis en colonne, des seuls points en eau.
    constexpr int kBlur = 4;
    for (QList<float>* v : {&east, &north, &weight}) {
        QList<float> t(cells);
        for (int pass = 0; pass < 2; ++pass) {
            for (int y = 0; y < n; ++y)
                for (int x = 0, w = pass ? n : 1; x < n; ++x) {
                    const qsizetype i = pass ? qsizetype(x) * n + y : qsizetype(y) * n + x;   // « x » parcourt la colonne au second passage
                    float sum = 0;
                    for (int k = -kBlur; k <= kBlur; ++k) sum += (*v)[i + qsizetype(qBound(0, x + k, n - 1) - x) * w];
                    t[i] = sum / (2 * kBlur + 1);
                }
            std::swap(*v, t);
        }
    }
    for (const Segment& b : std::as_const(bridges)) {
        const double reach = b.half + 1;
        for (int y = qMax(0, int(qMin(b.ay, b.by) - reach)); y <= qMin(n - 1, int(qMax(b.ay, b.by) + reach)); ++y)
            for (int x = qMax(0, int(qMin(b.ax, b.bx) - reach)); x <= qMin(n - 1, int(qMax(b.ax, b.bx) + reach)); ++x) {
                float& v = deck[qsizetype(y) * n + x];
                v = qMax(v, float(qBound(0.0, b.half - away(b, x + 0.5, y + 0.5) + 0.5, 1.0)));
            }
    }

    out.side = n;
    out.any = true;
    out.rgba.resize(cells * 4);
    quint8 table[1025];   // conversion en sRGB, calculée une fois
    for (int k = 0; k <= 1024; ++k) table[k] = encode(k / 1024.0);
    const auto code = [&](double v) { return char(table[qBound(0, qRound(v * 1024), 1024)]); };
    for (qsizetype i = 0; i < cells; ++i) {
        const double w = weight[i] > 0.01f ? double(weight[i]) * RiverImage::kFastest : 1e9;
        char* p = out.rgba.data() + i * 4;
        p[0] = code(0.5 + 0.5 * double(east[i]) / w);
        p[1] = code(0.5 + 0.5 * double(north[i]) / w);
        p[2] = code(double(deck[i]));
        p[3] = char(qBound(0, qRound((0.5 + double(level[i]) / (2 * RiverImage::kReach)) * 255), 255));
    }
    return true;
}

/**
 * @details Chaque point garde la voie dont le bord est le plus proche. Aux carrefours, reconnus aux points où trois tronçons se touchent, le marquage s'arrête.
 */
bool paintRoads(const QByteArray& bytes, const TileId& id, const QByteArray& layer, RoadImage& out) {
    out = {};
    const QByteArray tile = unpacked(bytes);
    if (tile.isEmpty() && !bytes.isEmpty()) return false;
    const int n = RoadImage::kSide;
    const double texel = metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), 1) / n;
    QList<Segment> roads;
    QHash<quint64, int> meetings;   // nombre de tronçons par point
    const auto spot = [](const RingPoint& p) { return quint64(quint32(qRound(p.x) + 1000000)) << 32 | quint32(qRound(p.y) + 1000000); };
    if (!eachItem(tile, layer, [&](const Item& a, double extent) {
            int kind = 0;
            const double width = a.kind == 2 && a.crossing != QByteArray("tunnel") ? roadway(a, kind) : 0, k = n / extent;
            if (width <= 0) return;
            for (const QList<RingPoint>& r : a.parts) {
                double along = 0;
                for (qsizetype i = 1; i < r.size(); ++i) {
                    Segment s{r[i - 1].x * k, r[i - 1].y * k, r[i].x * k, r[i].y * k, width / 2 / texel, 0, false, kind, along};
                    const double l = qHypot(s.bx - s.ax, s.by - s.ay) * texel;
                    if (l <= 0) continue;
                    along += l;
                    roads.append(s);
                    if (kind == RoadImage::Path) continue;   // un sentier ne coupe pas le marquage
                    ++meetings[spot(r[i - 1])];
                    ++meetings[spot(r[i])];
                }
            }
        })) return false;
    out.texel = texel;
    if (roads.isEmpty()) {
        out.side = 4;
        out.rgba = QByteArray(64, '\0');
        return true;
    }
    Nearest near{n, roads, true};
    for (int s = 0; s < int(roads.size()); ++s) near.mark(s);
    near.spread();
    QList<quint8> crossing(qsizetype(n) * n, 0);
    double extent = 4096;
    eachItem(tile, layer, [&](const Item&, double e) { extent = e; });
    for (auto it = meetings.cbegin(); it != meetings.cend(); ++it) {
        if (it.value() < 3) continue;
        const double x = (double(it.key() >> 32) - 1000000) * n / extent, y = (double(it.key() & 0xffffffffu) - 1000000) * n / extent, r = 8.0 / texel;
        for (int v = qMax(0, int(y - r)); v <= qMin(n - 1, int(y + r)); ++v)
            for (int u = qMax(0, int(x - r)); u <= qMin(n - 1, int(x + r)); ++u)
                if (qHypot(u + 0.5 - x, v + 0.5 - y) < r) crossing[qsizetype(v) * n + u] = 1;
    }
    out.side = n;
    out.any = true;
    out.rgba.resize(qsizetype(n) * n * 4);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const qsizetype i = qsizetype(y) * n + x;
            char* p = out.rgba.data() + i * 4;
            p[0] = p[1] = p[2] = p[3] = 0;
            const int s = near.index[i];
            const double edge = -double(near.distance[i]) * texel;   // positive sur la chaussée (m)
            if (s < 0 || edge < -RoadImage::kReach) continue;
            const Segment& g = roads[s];
            const double l = qMax(1e-9, qHypot(g.bx - g.ax, g.by - g.ay)), px = x + 0.5 - g.ax, py = y + 0.5 - g.ay;
            const double ahead = g.along + (px * (g.bx - g.ax) + py * (g.by - g.ay)) / l * texel, side = (px * (g.by - g.ay) - py * (g.bx - g.ax)) / l * texel;
            const int kind = crossing.at(i) && (g.kind == RoadImage::Marked || g.kind == RoadImage::Lanes) ? int(RoadImage::Plain) : g.kind;
            p[0] = char(encode(kind / 8.0));
            p[1] = char(encode(ahead / RoadImage::kPeriod - std::floor(ahead / RoadImage::kPeriod)));
            p[2] = char(encode(0.5 + side / (2 * RoadImage::kReach)));
            p[3] = char(qBound(1, qRound((0.5 + edge / (2 * RoadImage::kReach)) * 255), 255));
        }
    return true;
}

QByteArray roadMask(const QByteArray& tile, const QByteArray& layer, int side, double metres) {
    QByteArray out;
    if (layer.isEmpty() || tile.isEmpty()) return out;
    eachItem(tile, layer, [&](const Item& a, double extent) {
        int kind = 0;
        const double half = a.kind == 2 && a.crossing != QByteArray("tunnel") ? roadway(a, kind) / 2 / metres : 0, k = side / extent;
        if (half <= 0) return;
        if (out.isEmpty()) out = QByteArray(qsizetype(side) * side, '\0');
        for (const QList<RingPoint>& r : a.parts)
            for (qsizetype i = 1; i < r.size(); ++i) {
                const Segment s{r[i - 1].x * k, r[i - 1].y * k, r[i].x * k, r[i].y * k};
                const double reach = qMax(half, 0.7);
                for (int y = qMax(0, int(qMin(s.ay, s.by) - reach)); y <= qMin(side - 1, int(qMax(s.ay, s.by) + reach)); ++y)
                    for (int x = qMax(0, int(qMin(s.ax, s.bx) - reach)); x <= qMin(side - 1, int(qMax(s.ax, s.bx) + reach)); ++x)
                        if (away(s, x + 0.5, y + 0.5) < reach) out.data()[qsizetype(y) * side + x] = 1;
            }
    });
    return out;
}

QByteArray waterMask(const QByteArray& tile, const QByteArray& layer, int side) {
    QByteArray out;
    if (layer.isEmpty() || tile.isEmpty()) return out;
    eachItem(tile, layer, [&](const Item& a, double extent) {
        if (a.kind != 3 || a.dry || a.crossing == QByteArray("tunnel")) return;
        if (out.isEmpty()) out = QByteArray(qsizetype(side) * side, '\0');
        fillRings(a.parts, side / extent, side, [&](qsizetype from, qsizetype to) { std::fill(out.begin() + from, out.begin() + to, char(1)); });
    });
    return out;
}

} // namespace gf
