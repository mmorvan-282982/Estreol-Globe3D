/**
 * @file
 * @brief Implémentation des parcelles et du semis.
 */
#include "Fields.h"
#include "Outline.h"
#include "core/Geo.h"
#include <algorithm>
#include <utility>

namespace gf {
namespace {

/** @brief Direction principale d'un nuage de points, d'après ses moments. */
struct Moments {
    double n = 0, x = 0, y = 0, xx = 0, yy = 0, xy = 0;
    void add(double a, double b) { ++n; x += a; y += b; xx += a * a; yy += b * b; xy += a * b; }
    double angle() const { const double u = xx / n - x * x / n / n, v = yy / n - y * y / n / n, w = xy / n - x * y / n / n; return 0.5 * qAtan2(2 * w, u - v); }
};

/** @brief Photo ramenée à la grille des parcelles puis adoucie, pour effacer les rangs et le grain. */
QList<float> softPhoto(const AerialImage& photo, int side) {
    QList<float> a(qsizetype(side) * side * 3), b(a.size());
    const uchar* p = reinterpret_cast<const uchar*>(photo.rgba.constData());
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) {
            const int x0 = int(qint64(x) * photo.width / side), x1 = qMax(x0 + 1, int(qint64(x + 1) * photo.width / side)), y0 = int(qint64(y) * photo.height / side), y1 = qMax(y0 + 1, int(qint64(y + 1) * photo.height / side));
            float sum[3] = {};
            for (int v = y0; v < y1; ++v)
                for (int u = x0; u < x1; ++u)
                    for (int c = 0; c < 3; ++c) sum[c] += p[(qsizetype(v) * photo.width + u) * 4 + c];
            for (int c = 0; c < 3; ++c) a[(qsizetype(y) * side + x) * 3 + c] = sum[c] / float((x1 - x0) * (y1 - y0));
        }
    for (int pass = 0; pass < 2; ++pass) {   // moyenne sur 3 points, en ligne puis en colonne
        for (int y = 0; y < side; ++y)
            for (int x = 0; x < side; ++x)
                for (int c = 0; c < 3; ++c) {
                    const auto at = [&](int k) { return pass ? a[(qsizetype(qBound(0, y + k, side - 1)) * side + x) * 3 + c] : a[(qsizetype(y) * side + qBound(0, x + k, side - 1)) * 3 + c]; };
                    b[(qsizetype(y) * side + x) * 3 + c] = (at(-1) + at(0) + at(1)) / 3;
                }
        std::swap(a, b);
    }
    return a;
}

} // namespace

const Parcel* FieldMap::at(double x, double y) const {
    if (!side || x < 0 || y < 0 || x >= 1 || y >= 1) return nullptr;
    const int k = index[qsizetype(y * side) * side + qsizetype(x * side)];
    return k ? &parcels[k - 1] : nullptr;
}

/**
 * @details Les parcelles déclarées sont dessinées d'abord. Le reste est découpé par croissance de régions : un point rejoint la parcelle voisine si sa
 * couleur reste proche de la moyenne de celle-ci et de celle du point d'où l'on vient. Une limite de champ est un saut de couleur, un dégradé ne l'est pas.
 * Sans indication de la carte, un point n'est retenu que s'il est vert ; une grande tache unie d'une autre couleur végétale est aussi un champ.
 */
FieldMap findFields(const QList<quint8>& use, int side, const QByteArray& built, const QList<DeclaredField>& declared, const AerialImage& photo, double meters, double lat, double lon, quint32 seed) {
    FieldMap out;
    const qsizetype cells = qsizetype(side) * side;
    if (side < 16 || use.size() != cells || built.size() != cells) return out;
    const bool color = photo.width >= side / 4 && photo.height >= side / 4 && photo.rgba.size() == qsizetype(photo.width) * photo.height * 4;
    const QList<float> soft = color ? softPhoto(photo, side) : QList<float>();
    const double step = meters / side, cellArea = step * step;
    constexpr int kMost = 60000;
    out.index = QList<quint16>(cells, 0);
    const auto allowed = [&](qsizetype i) { return use[i] != quint8(GroundUse::Blocked); };

    // Couleur moyenne d'une parcelle, sans les points les plus sombres : ombres et haies.
    struct Sum { double c[3] = {}, n = 0; };
    const auto finish = [&](Parcel& p, const Sum& s, const Moments& shape, double draw_, bool farmland) {
        const FieldTone tone = s.n > 0 ? fieldTone(s.c[0] / s.n, s.c[1] / s.n, s.c[2] / s.n) : FieldTone::Unknown;
        if (!p.declared && p.crop == Crop::None) p.crop = estimateCrop(lat, lon, tone == FieldTone::Unknown ? FieldTone::FreshGreen : tone, draw_, farmland);
        p.look = qint16(cropLook(p.crop, tone));
        if (p.look >= 0) {
            const Species& e = species(p.look);
            p.height = e.low + (e.high - e.low) * float(chance(seed ^ quint32(shape.x)));
        }
    };

    // 1. Parcelles déclarées.
    for (const DeclaredField& f : declared) {
        if (f.crop == Crop::None || f.rings.isEmpty() || out.parcels.size() >= kMost) continue;
        Parcel p;
        p.crop = f.crop;
        p.declared = true;
        p.angle = float(longestSide(f.rings.first()));
        Sum sum;
        Moments shape;
        const quint16 number = quint16(out.parcels.size() + 1);
        fillRings(f.rings, side, side, [&](qsizetype from, qsizetype to) {
            for (qsizetype i = from; i < to; ++i) {
                if (!allowed(i)) continue;
                out.index[i] = number;
                shape.add(double(i % side), double(i / side));
                if (color) { for (int c = 0; c < 3; ++c) sum.c[c] += double(soft[i * 3 + c]); ++sum.n; }
            }
        });
        if (!shape.n) continue;
        finish(p, sum, shape, 0, true);
        out.parcels.append(p);
    }

    // 2. Le reste, de proche en proche.
    QList<quint8> seen(cells, 0);
    QList<int> stack, patch;
    const auto eligible = [&](qsizetype i) {
        if (seen[i] || out.index[i] || !allowed(i)) return false;
        if (use[i] != quint8(GroundUse::Unknown)) return true;
        if (!color) return false;
        const float* c = &soft[i * 3];
        const FieldTone t = fieldTone(double(c[0]), double(c[1]), double(c[2]));
        return t != FieldTone::Mineral && t != FieldTone::Unknown;
    };
    for (qsizetype start = 0; start < cells && out.parcels.size() < kMost; ++start) {
        if (!eligible(start)) continue;
        patch.clear();
        stack.append(int(start));
        seen[start] = 1;
        Sum sum;
        Moments shape;
        double town = 0;
        const quint8 kind = use[start];
        while (!stack.isEmpty()) {
            const int i = stack.takeLast(), x = i % side, y = i / side;
            patch.append(i);
            shape.add(x, y);
            town += uchar(built.constData()[i]);
            if (color) { for (int c = 0; c < 3; ++c) sum.c[c] += double(soft[qsizetype(i) * 3 + c]); ++sum.n; }
            for (int k = 0; k < 4; ++k) {
                const int u = x + (k == 0) - (k == 1), v = y + (k == 2) - (k == 3);
                if (u < 0 || v < 0 || u >= side || v >= side) continue;
                const qsizetype j = qsizetype(v) * side + u;
                if (use[j] != kind || !eligible(j)) continue;
                if (color && kind != quint8(GroundUse::Park)) {
                    double far = 0, jump = 0;
                    for (int c = 0; c < 3; ++c) {
                        const double q = double(soft[j * 3 + c]);
                        far += qAbs(q - sum.c[c] / sum.n);
                        jump += qAbs(q - double(soft[qsizetype(i) * 3 + c]));
                    }
                    if (far > (sum.n < 60 ? 60 : 42) || jump > 20) continue;
                }
                seen[j] = 1;
                stack.append(int(j));
            }
        }
        const double area = double(patch.size()) * cellArea;
        if (area < (kind == quint8(GroundUse::Unknown) ? 60 : 25)) continue;   // talus, bord de route, reflet
        Parcel p;
        const FieldTone tone = sum.n > 0 ? fieldTone(sum.c[0] / sum.n, sum.c[1] / sum.n, sum.c[2] / sum.n) : FieldTone::Unknown;
        const bool green = tone == FieldTone::FreshGreen || tone == FieldTone::DeepGreen;
        const double nearby = town / double(patch.size()) / 255;
        if (kind == quint8(GroundUse::Unknown)) {
            if (!green && area < 8000) continue;   // cour, chantier, sable
            if (green && area < 8000) p.crop = nearby > 0.04 ? Crop::Lawn : Crop::Meadow;
            if (nearby > 0.12) p.crop = Crop::Lawn;
            if (p.crop == Crop::Lawn && !green) continue;
        } else if (kind == quint8(GroundUse::Park)) p.crop = Crop::Lawn;
        else if (kind == quint8(GroundUse::Grass) || area < 1500) p.crop = nearby > 0.10 ? Crop::Lawn : Crop::Meadow;
        p.angle = float(shape.angle());
        finish(p, sum, shape, chance(seed ^ quint32(start) * 2654435761u), kind == quint8(GroundUse::Farmland));
        if (p.crop == Crop::None) continue;
        out.parcels.append(p);
        for (int i : std::as_const(patch)) out.index[i] = quint16(out.parcels.size());
    }
    if (out.parcels.isEmpty()) return FieldMap{};
    out.side = side;
    if (color) {
        out.color.resize(cells * 3);
        for (qsizetype i = 0; i < cells * 3; ++i) out.color.data()[i] = char(qBound(0, qRound(double(soft[i])), 255));
    }
    return out;
}

/**
 * @details Les carrés suivent une grille attachée à la tuile et tournée comme les rangs de la parcelle : ceux d'un même champ s'alignent donc d'un bout à
 * l'autre. La teinte vient de la photo, plus ou moins selon la plante : les fleurs du colza sont dessinées à part, leur jaune ne doit pas teindre les tiges.
 */
QList<Tuft> sowTufts(const FieldMap& map, double x0, double y0, double size, double meters) {
    QList<Tuft> out;
    if (!map.side) return out;
    // Parcelles présentes dans le carré.
    QList<int> here;
    const int a0 = qBound(0, int(x0 * map.side), map.side - 1), a1 = qBound(0, int((x0 + size) * map.side), map.side - 1), b0 = qBound(0, int(y0 * map.side), map.side - 1), b1 = qBound(0, int((y0 + size) * map.side), map.side - 1);
    for (int y = b0; y <= b1; ++y)
        for (int x = a0, last = 0; x <= a1; ++x) {
            const int k = map.index[qsizetype(y) * map.side + x];
            if (k && k != last && !here.contains(k)) here.append(k);
            last = k;
        }
    for (int number : std::as_const(here)) {
        const Parcel& p = map.parcels[number - 1];
        if (p.look < 0) continue;
        const Species& e = species(p.look);
        const bool rows = e.form == TreeForm::Furrows || p.look == CerealPlant || p.look == YoungCereal || p.look == StubbleField;   // semés en ligne : le bord du champ est droit
        const bool lawn = p.look == LawnGrass;
        const double c = qCos(double(p.angle)), s = qSin(double(p.angle)), cx = (x0 + size / 2) * meters, cy = (y0 + size / 2) * meters, reach = size * meters * 0.7072;
        const double u0 = cx * c + cy * s, v0 = cy * c - cx * s;
        for (int j = int(std::floor((v0 - reach) / kTuftStep)); j <= int(std::ceil((v0 + reach) / kTuftStep)); ++j)
            for (int i = int(std::floor((u0 - reach) / kTuftStep)); i <= int(std::ceil((u0 + reach) / kTuftStep)); ++i) {
                const quint32 seed = scramble(quint32(number) * 7919u ^ quint32(i + 100000) * 83492791u) ^ quint32(j + 100000) * 2654435761u;
                const double loose = rows ? 0.0 : 0.15, u = (i + 0.5 + (chance(seed) - 0.5) * loose) * kTuftStep, v = (j + 0.5 + (chance(seed + 1) - 0.5) * loose) * kTuftStep;
                const double x = (u * c - v * s) / meters, y = (u * s + v * c) / meters;
                if (x < x0 || y < y0 || x >= x0 + size || y >= y0 + size || x >= 1 || y >= 1) continue;
                const qsizetype at = qsizetype(y * map.side) * map.side + qsizetype(x * map.side);
                if (map.index[at] != number) continue;
                Tuft t = {};
                t.x = float(x);
                t.y = float(y);
                t.height = p.height * float(0.90 + 0.20 * chance(seed + 2));
                t.width = float(kTuftStep * (rows ? 1.06 : 1.30));   // un carré tourné au hasard doit déborder sur ses voisins, sinon le sol se voit aux coins
                t.turn = float(rows ? -double(p.angle) : chance(seed + 3) * 2 * kPi);   // y va vers le sud dans la tuile, vers le nord au sol
                t.species = quint8(p.look);
                t.variant = quint8(scramble(seed + 4) & 1u);
                t.random = quint8(scramble(seed + 5));
                t.sparse = (i & 1) == 0 && (j & 1) == 0;
                const bool bloom = e.leaf == LeafKind::Blossom || e.leaf == LeafKind::Sunflower || e.leaf == LeafKind::Spikes || e.leaf == LeafKind::Bolls;
                // Une tondeuse couche l'herbe dans un sens, puis dans l'autre : bandes claires et sombres de deux passages.
                const double mown = lawn ? ((int(std::floor(v / (2 * kTuftStep))) & 1) ? 1.07 : 0.93) : 1;
                // L'herbe n'est jamais uniforme : grandes taches plus ou moins grasses, et quelques zones un peu sèches.
                const bool grass = lawn || p.look == MeadowGrass;
                const double wave = qSin(u * 0.31 + 1.7 * qSin(v * 0.13 + number)) * qSin(v * 0.27 + 1.3 * qSin(u * 0.17)), patch = grass ? 1 + 0.07 * wave : 1, dry = grass ? 0.16 * qMax(0.0, qSin(u * 0.11 + 2.1) * qSin(v * 0.09 + number) - 0.25) : 0;
                const double share = map.color.isEmpty() ? 0 : bloom ? 0.2 : 0.85, speck = 0.93 + 0.14 * chance(seed + 6);
                for (int k = 0; k < 3; ++k) {
                    double tint = double(e.leafColor[k]);
                    if (share > 0) {
                        const double q = uchar(map.color.constData()[at * 3 + k]) / 255.0, linear = q <= 0.04045 ? q / 12.92 : qPow((q + 0.055) / 1.055, 2.4);
                        tint = tint * (1 - share) + linear * 1.30 * share;   // l'herbe se fait de l'ombre à elle-même : sans ce gain, elle serait plus sombre que la photo
                    }
                    t.tint[k] = packTint(tint * speck * mown * patch * (k == 2 ? 1 : 1 + dry * (k == 0 ? 1.0 : 0.35)));
                }
                out.append(t);
            }
    }
    return out;
}

} // namespace gf
