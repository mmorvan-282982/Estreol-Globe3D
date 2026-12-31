/**
 * @file
 * @brief Estimation des bâtiments d'après des photos de rue, sur une rue inventée dont la vérité est connue.
 *
 * Les photos sont calculées par lancer de rayons, avec les défauts des vraies : position et boussole fausses, bruit, angle ordinaire ou 360°.
 */
#include "Check.h"
#include "VectorTileWriter.h"
#include "data/StreetPhoto.h"
#include <QCoreApplication>
#include <cmath>
using namespace gf;

namespace {
const TileId kHome{15, 16597, 11272};   ///< Paris

/** @brief Bâtiment de la rue : emprise en mètres depuis le centre de la tuile, vraie hauteur, faîte, hauteur connue de la carte. */
struct House { double x0, y0, x1, y1, top, ridge; double known; bool measured; int tint; };

quint32 g_random = 7;
/** @brief Nombre pseudo-aléatoire entre -1 et 1, toujours le même d'un lancement à l'autre. */
double noise() { g_random = g_random * 1664525u + 1013904223u; return double(g_random >> 8) / 8388608.0 - 1.0; }

/** @brief Tuile vectorielle de la rue. */
QByteArray tileOf(const QList<House>& street) {
    const double unit = metersPerPixel(kHome.z, tileLat(kHome.y + 0.5, kHome.z), 4096);
    VectorTileWriter w;
    for (const House& h : street) {
        const auto p = [&](double e, double n) { return RingPoint{double(qRound(2048 + e / unit)), double(qRound(2048 - n / unit))}; };
        const QList<RingPoint> ring = {p(h.x0, h.y1), p(h.x1, h.y1), p(h.x1, h.y0), p(h.x0, h.y0)};
        QList<VectorTileWriter::Tag> tags;
        if (h.measured) tags.append({"render_height", h.known});
        w.polygon({ring}, tags);
    }
    return w.tile("building");
}

/** @brief Couleur d'un mur : fenêtres sombres tous les 3 m, et une bande colorée à gauche du mur vu de face. */
void paint(const House& h, double u, double length, double z, double out[3]) {
    const double base[3] = {190.0 - 25 * h.tint, 165, 130.0 + 10 * h.tint};
    const bool window = std::fmod(u * length + 0.8, 3.0) < 1.3 && std::fmod(z, 3.0) > 1.0 && std::fmod(z, 3.0) < 2.4;
    for (int k = 0; k < 3; ++k) out[k] = window ? 45 : base[k];
    if (u < 0.12) { out[0] = 200; out[1] = 40; out[2] = 40; }
}

/** @brief Photo de la rue, vue depuis une position et un azimut exacts. */
void shoot(StreetPhoto& p, const QList<House>& street) {
    p.rgb = QByteArray(qsizetype(p.width) * p.height * 3, '\0');
    for (int y = 0; y < p.height; ++y)
        for (int x = 0; x < p.width; ++x) {
            double heading = 0, elevation = 0;
            p.look(x + 0.5, y + 0.5, heading, elevation);
            const double dx = qSin(heading), dy = qCos(heading), t0 = qTan(elevation);
            double c[3] = {120 + 60 * elevation, 160 + 40 * elevation, 225};   // ciel
            double nearest = elevation < 0 ? p.cameraHeight / -t0 : 1e9;
            if (nearest < 1e8) c[0] = c[1] = c[2] = 95;   // chaussée
            for (const House& h : street) {
                const struct { double ax, ay, bx, by; bool gable; } sides[4] = {{h.x1, h.y0, h.x0, h.y0, true}, {h.x0, h.y0, h.x0, h.y1, false}, {h.x0, h.y1, h.x1, h.y1, true}, {h.x1, h.y1, h.x1, h.y0, false}};
                for (const auto& s : sides) {
                    const double wx = s.bx - s.ax, wy = s.by - s.ay, det = wx * dy - wy * dx;
                    if (qFabs(det) < 1e-9) continue;
                    const double rx = s.ax - p.east, ry = s.ay - p.north, t = (wx * ry - wy * rx) / det, u = (dx * ry - dy * rx) / det;
                    if (t <= 0.1 || t >= nearest || u < 0 || u > 1) continue;
                    const double z = p.cameraHeight + t * t0, roof = h.top + (s.gable ? h.ridge * (1 - qFabs(2 * u - 1)) : 0);
                    if (z < 0 || z > roof) continue;
                    nearest = t;
                    paint(h, u, qHypot(wx, wy), z, c);
                }
            }
            for (int k = 0; k < 3; ++k) p.rgb[(qsizetype(y) * p.width + x) * 3 + k] = char(qRound(qBound(0.0, c[k] + 5 * noise(), 255.0)));
        }
}
}

/** @brief Point d'entrée ; rend 0 si tout passe. */
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    // Rue est-ouest. La carte se trompe : hauteurs inconnues, ou mesurées à un mètre près.
    const QList<House> street = {{-30, 8, -20, 20, 7, 3.2, 0, false, 0}, {-17, 8, 0, 20, 15, 0, 0, false, 1}, {0, 8, 14, 20, 9.5, 0, 9, true, 2}, {18, 8, 30, 20, 21, 0, 0, false, 3},
                                 {-30, -24, 30, -12, 12, 0, 12, true, 1}};
    BuildingMesh mesh;
    CHECK(decodeBuildings(tileOf(street), kHome, BuildingSchema(), mesh));
    CHECK(mesh.outlines.size() == 5 && mesh.feet.size() == 5);
    CHECK(mesh.outlines[1].top == 5 && mesh.outlines[1].uncertainty > 5 && mesh.outlines[2].uncertainty == 1);

    // Projection et direction sont réciproques, avec inclinaison et roulis.
    for (bool panorama : {false, true}) {
        StreetPhoto p;
        p.width = 800; p.height = panorama ? 400 : 600; p.panorama = panorama;
        p.azimuth = 0.7; p.pitch = panorama ? 0 : 0.2; p.roll = panorama ? 0 : 0.1;
        double heading = 0, elevation = 0, x = 0, y = 0;
        p.look(300, 200, heading, elevation);
        CHECK(p.project(p.east + 50 * qSin(heading), p.north + 50 * qCos(heading), p.cameraHeight + 50 * qTan(elevation), x, y));
        CHECK(qFabs(x - 300) < 1e-6 && qFabs(y - 200) < 1e-6);
    }

    // Huit séries de photos, chacune avec ses propres erreurs de position (1,5 m) et de boussole (6°).
    double error[5] = {}, before[5] = {};
    int found[5] = {}, gables = 0, wrongGables = 0, texture = 0, shifted = 0;
    constexpr int kRuns = 8;
    for (int run = 0; run < kRuns; ++run) {
        QList<StreetPhoto> photos;
        for (int k = 0; k < 7; ++k) {
            StreetPhoto p;
            p.panorama = k % 2 == 0;
            p.width = p.panorama ? 2048 : 1200;
            p.height = p.panorama ? 1024 : 900;
            p.fieldOfView = 75 * kDeg;
            p.east = -27 + 9 * k + noise();
            p.north = -2 + 1.5 * noise();
            p.azimuth = p.panorama ? noise() * 3 : 12 * kDeg * noise();
            p.pitch = p.panorama ? 0 : 8 * kDeg;
            shoot(p, street);
            p.accuracy = 1.5;
            p.east += 1.5 * noise();
            p.north += 1.5 * noise();
            p.azimuth += 6 * kDeg * noise();
            photos.append(p);
        }
        const StreetResult r = analyseStreet(mesh, photos);
        for (const StreetResult::Estimate& e : r.estimates) {
            ++found[e.building];
            error[e.building] += qFabs(e.after - street[e.building].top);
            before[e.building] += qFabs(e.before - street[e.building].top);
        }
        for (const BuildingFix& f : r.fixes) {
            if (f.gable >= 0) ++(f.building == 0 ? gables : wrongGables);
            for (const BuildingFix::Photo& p : f.photos) {   // la bande rouge est à gauche du mur, dans le sens du contour
                const QByteArray& img = r.facades[p.image];
                double left = 0, right = 0;
                for (int row = kFacadeSide / 2; row < kFacadeSide * 7 / 8; ++row)
                    for (int c : {0, 1, 2}) {
                        const auto red = [&](int col) { const uchar* q = reinterpret_cast<const uchar*>(img.constData()) + (row * kFacadeSide + col) * 4; return double(q[0]) - q[1]; };
                        left += red(kFacadeSide / 32 + c);
                        right += red(kFacadeSide - kFacadeSide / 32 - 1 - c);
                    }
                ++texture;
                shifted += left < right;
            }
        }
        if (run) continue;
        // Volumes refaits : même numérotation, bâtiments non vus inchangés, sommets finis.
        BuildingMesh again;
        rebuildBuildings(mesh, r.fixes, r.facades, again);
        CHECK(again.outlines.size() == mesh.outlines.size() && again.first.last() == int(again.vertices.size()));
        float highest[5] = {};
        for (const BuildingVertex& v : again.vertices) {
            CHECK(std::isfinite(v.pos[0]) && std::isfinite(v.height) && v.wall[2] >= 0 && v.wall[2] <= float(r.facades.size()));
            highest[int(v.index)] = qMax(highest[int(v.index)], v.height);
        }
        for (const BuildingFix& f : r.fixes) CHECK(qFabs(double(highest[f.building]) - f.top - f.ridge) < 0.01);
    }
    for (int b = 0; b < 5; ++b)
        say(QStringLiteral("Bâtiment %1 : vraie hauteur %2 m, vu %3 fois sur %4, erreur moyenne %5 m avant, %6 m après")
                .arg(b).arg(street[b].top).arg(found[b]).arg(kRuns).arg(before[b] / qMax(1, found[b]), 0, 'f', 2).arg(error[b] / qMax(1, found[b]), 0, 'f', 2));
    say(QStringLiteral("Pignon reconnu %1 fois sur %2, à tort %3 fois ; %4 façades redressées, %5 décalées de plus de 40 cm").arg(gables).arg(kRuns).arg(wrongGables).arg(texture).arg(shifted));
    for (int b : {0, 1, 3}) CHECK(found[b] >= kRuns * 3 / 4 && error[b] < 0.45 * before[b]);
    for (int b : {2, 4}) CHECK(found[b] == 0 || error[b] / found[b] < 1.0);   // une hauteur déjà mesurée n'est pas dégradée
    CHECK(gables >= kRuns * 2 / 3 && wrongGables <= 1);
    CHECK(texture > 0 && shifted * 10 <= texture);

    // Photos ordinaires d'une place : inclinaison inconnue, azimut faux de 15°, position fausse de 4 m. Elles ne donnent que des façades.
    const QList<House> square = {{-22, 30, -6, 44, 17, 0, 17, true, 0}, {-6, 30, 12, 44, 24, 0, 24, true, 2}, {12, 30, 34, 46, 14, 0, 14, true, 1}, {-50, 26, -30, 44, 11, 0, 11, true, 2}};
    BuildingMesh plaza;
    CHECK(decodeBuildings(tileOf(square), kHome, BuildingSchema(), plaza));
    int views = 0, wrongSide = 0, low = 0;
    for (int run = 0; run < 6; ++run) {
        StreetPhoto p;
        p.width = 1200;
        p.height = 900;
        p.fieldOfView = 68 * kDeg;
        p.cameraHeight = 1.6;
        p.east = 8 * noise();
        p.north = -14 + 5 * noise();
        p.azimuth = 8 * kDeg * noise();
        p.pitch = (12 + 5 * noise()) * kDeg;
        shoot(p, square);
        p.rough = true;
        p.accuracy = 4;
        p.headingError = 25 * kDeg;
        p.pitch = 0;
        p.azimuth += 15 * kDeg * noise();
        p.east += 3 * noise();
        p.north += 3 * noise();
        const StreetResult r = analyseStreet(plaza, {p});
        CHECK(r.estimates.isEmpty());
        for (const BuildingFix& f : r.fixes) {
            CHECK(f.top == plaza.outlines[f.building].top);
            for (const BuildingFix::Photo& q : f.photos) {
                const uchar* c = reinterpret_cast<const uchar*>(r.facades[q.image].constData());
                const auto red = [&](int col) { double s = 0; for (int row = kFacadeSide / 4; row < kFacadeSide * 3 / 4; ++row) { const uchar* e = c + (row * kFacadeSide + col) * 4; s += double(e[0]) - e[1]; } return s; };
                ++views;
                wrongSide += red(kFacadeSide / 16) < red(kFacadeSide * 15 / 16) + 1000;
                low += c[((kFacadeSide - 4) * kFacadeSide + kFacadeSide / 2) * 4 + 3] != 0;   // bas du mur : jamais repris
            }
        }
    }
    say(QStringLiteral("Photos ordinaires : %1 façades redressées sur 6 photos, %2 mal placées").arg(views).arg(wrongSide));
    CHECK(views >= 6 && wrongSide * 8 <= views && low == 0);

    // Sans ciel, sans image ou sans bâtiment : rien n'est inventé.
    StreetPhoto dark;
    dark.width = dark.height = 100;
    CHECK(analyseStreet(mesh, {dark}).fixes.isEmpty());
    dark.rgb = QByteArray(30000, '\0');
    CHECK(analyseStreet(mesh, {dark}).fixes.isEmpty() && analyseStreet(BuildingMesh(), {dark}).fixes.isEmpty());
    return report();
}
