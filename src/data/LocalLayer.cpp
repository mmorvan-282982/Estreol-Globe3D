/**
 * @file
 * @brief Rendu des fichiers locaux : recalage, mosaïque et fondu des bords.
 */
#include "LocalLayer.h"
#include <QCoreApplication>
#include <algorithm>

namespace gf {
namespace {
constexpr int kApron = 32;               ///< Marge lue autour d'une tuile pour le fondu
constexpr double kMaxRatio = 8;          ///< Réduction maximale faite à la volée
constexpr double kQuickMaxPixels = 6e8;  ///< Au-delà, il faut des aperçus dans le fichier
}

/**
 * @brief Indique si un pixel contient une donnée.
 *
 * @details Refuse un pixel d'alpha nul, une valeur non finie, ou un pixel dont toutes les couleurs valent « pas de
 * donnée ». Pour un relief, écarte aussi les altitudes impossibles, qui trahissent souvent une valeur « pas de
 * donnée » non déclarée.
 *
 * @param it fichier d'origine
 * @param px valeurs du pixel
 * @return faux pour un pixel vide, transparent ou aberrant
 */
bool LocalLayer::valid(const Item& it, const float* px) {
    const RasterFile& f = *it.file;
    if (f.alpha && px[f.colors] <= 0) return false;
    bool all = f.hasNodata;
    for (int c = 0; c < f.colors; ++c) {
        if (!qIsFinite(px[c])) return false;
        if (f.hasNodata && px[c] != float(f.nodata)) all = false;
    }
    if (all) return false;
    // Garde-fou : aucune altitude terrestre n'atteint ces valeurs, souvent un nodata non déclaré.
    return !f.looksLikeElevation() || (px[0] > -12000.f && px[0] < 1.0e5f);
}

/**
 * @brief Ajoute un fichier à la couche.
 *
 * @details Ouvre le fichier, puis projette 17 points par bord pour trouver son emprise, car une projection courbe
 * les bords. Mesure la taille réelle d'un pixel au centre et en déduit les niveaux de zoom utiles. Une image de
 * plus de 8 bits reçoit un étirement de contraste entre les centiles 2 et 98, estimés sur sa vignette. Le fichier
 * rejoint enfin la mosaïque de même résolution, à 2 % près, ou en crée une à sa place dans l'ordre.
 *
 * @param path chemin du fichier
 * @param o informations complémentaires
 * @param feather largeur du fondu des bords, en pixels du fichier
 * @param offset valeur ajoutée aux altitudes (m)
 * @param[out] error raison de l'échec
 * @return faux si le fichier est inutilisable
 */
bool LocalLayer::add(const QString& path, const RasterOptions& o, float feather, float offset, QString& error) {
    Item it;
    it.file = openRaster(path, o, error);
    if (!it.file) return false;
    it.feather = feather;
    it.offset = offset;
    it.quick = QSharedPointer<Quicklook>::create();
    const RasterFile& f = *it.file;
    const int w = f.levels[0].w, h = f.levels[0].h;

    // Emprise : le contour est échantillonné, une projection courbe ses bords.
    it.cover.x0 = it.cover.y0 = 2;
    it.cover.x1 = it.cover.y1 = -1;
    auto lonLat = [&](double px, double py, double& lon, double& lat) {
        return f.unproject(f.geo[0] + px * f.geo[1] + py * f.geo[2], f.geo[3] + px * f.geo[4] + py * f.geo[5], lon, lat) &&
               qIsFinite(lon) && qIsFinite(lat) && qFabs(lon) < 4 && qFabs(lat) < 1.6;
    };
    for (int i = 0; i <= 16; ++i)
        for (int s = 0; s < 4; ++s) {
            const double t = i / 16.0;
            double lon, lat;
            if (!lonLat(s == 0 ? 0 : s == 1 ? w : t * w, s == 2 ? 0 : s == 3 ? h : t * h, lon, lat)) {
                error = QCoreApplication::translate("Engine", "%1 : emprise incohérente avec le système de coordonnées").arg(path);
                return false;
            }
            const double x = lonToTile(lon, 0), y = latToTile(lat, 0);
            it.cover.x0 = qMin(it.cover.x0, x); it.cover.x1 = qMax(it.cover.x1, x);
            it.cover.y0 = qMin(it.cover.y0, y); it.cover.y1 = qMax(it.cover.y1, y);
        }
    double a, b, c, d, e, g;
    if (!lonLat(w * 0.5, h * 0.5, a, b) || !lonLat(w * 0.5 + 1, h * 0.5, c, d) || !lonLat(w * 0.5, h * 0.5 + 1, e, g)) {
        error = QCoreApplication::translate("Engine", "%1 : géoréférencement invalide").arg(path);
        return false;
    }
    auto dist = [&](double lo, double la) { return kWgsA * qHypot((lo - a) * qCos(b), la - b); };
    it.resolution = qSqrt(dist(c, d) * dist(e, g));
    if (!(it.resolution > 1e-3) || !qIsFinite(it.resolution)) { error = QCoreApplication::translate("Engine", "%1 : taille de pixel invalide").arg(path); return false; }

    const double native = std::log2(2 * kPi * kWgsA * qCos(b) / (256 * it.resolution));
    it.cover.maxLevel = qBound(0, qCeil(native - 0.2), kMaxLevel);
    // Un petit fichier vu de très loin ne vaut pas une lecture.
    int minLevel = int(native - std::log2(double(qMax(w, h))) + 4);
    const RasterFile::Level last = f.levels.last();
    if (double(last.w) * last.h > kQuickMaxPixels) minLevel = qMax(minLevel, qCeil(native - std::log2(double(w) / last.w * kMaxRatio)));
    it.cover.minLevel = qBound(0, minLevel, it.cover.maxLevel);

    if (!f.is8bit && !f.looksLikeElevation()) {
        // Image 16 bits ou flottante : étirement entre les centiles 2 et 98.
        buildQuicklook(it);
        QList<float> v;
        if (it.quick->ok) {
            const float* px = it.quick->data.constData();
            const qsizetype nc = f.channels(), n = it.quick->data.size() / nc, step = qMax<qsizetype>(1, n / 200000);
            for (qsizetype i = 0; i < n; i += step)
                if (valid(it, px + i * nc)) for (int c = 0; c < f.colors; ++c) v.append(px[i * nc + c]);
        }
        if (v.size() > 50) {
            std::nth_element(v.begin(), v.begin() + v.size() / 50, v.end());
            it.lo = v[v.size() / 50];
            std::nth_element(v.begin(), v.begin() + v.size() * 49 / 50, v.end());
            it.hi = qMax(v[v.size() * 49 / 50], it.lo + 1e-6f);
        } else { it.lo = 0; it.hi = 65535; }
    }

    for (Group& gr : m_groups)
        if (qFabs(gr.resolution / it.resolution - 1) < 0.02) { gr.items.push_back(std::move(it)); return true; }
    Group gr;
    gr.resolution = it.resolution;
    gr.items.push_back(std::move(it));
    m_groups.insert(std::upper_bound(m_groups.begin(), m_groups.end(), gr.resolution, [](double r, const Group& x) { return r > x.resolution; }), std::move(gr));
    return true;
}

/**
 * @brief Emprises des fichiers.
 *
 * @details Parcourt les mosaïques et recopie l'emprise de chaque fichier.
 *
 * @return une emprise par fichier
 */
QList<Coverage> LocalLayer::coverage() const {
    QList<Coverage> r;
    for (const Group& g : m_groups) for (const Item& i : g.items) r.push_back(i.cover);
    return r;
}

/**
 * @brief Indique si un fichier couvre une tuile, à un niveau utile.
 *
 * @details Teste chaque fichier et s'arrête au premier qui recouvre la tuile et dont le niveau minimal est
 * atteint.
 *
 * @param id tuile
 * @return vrai si au moins un fichier est concerné
 */
bool LocalLayer::intersects(const TileId& id) const {
    for (const Group& g : m_groups) for (const Item& i : g.items) if (id.z >= i.cover.minLevel && i.cover.intersects(id)) return true;
    return false;
}

/**
 * @brief Emprise totale, pour cadrer la vue.
 *
 * @details Réunit les emprises de tous les fichiers en un seul rectangle, puis en convertit le centre et la plus
 * grande dimension.
 *
 * @param[out] lat latitude du centre (rad)
 * @param[out] lon longitude du centre (rad)
 * @param[out] sizeMeters plus grande dimension (m)
 */
void LocalLayer::extent(double& lat, double& lon, double& sizeMeters) const {
    Coverage u;
    u.x0 = u.y0 = 2; u.x1 = u.y1 = -1;
    for (const Coverage& c : coverage()) {
        u.x0 = qMin(u.x0, c.x0); u.y0 = qMin(u.y0, c.y0); u.x1 = qMax(u.x1, c.x1); u.y1 = qMax(u.y1, c.y1);
    }
    lat = tileLat((u.y0 + u.y1) / 2, 0);
    lon = tileLon((u.x0 + u.x1) / 2, 0);
    sizeMeters = qMax(u.x1 - u.x0, u.y1 - u.y0) * 2 * kPi * kWgsA * qCos(lat);
}

/**
 * @brief Meilleure résolution disponible.
 *
 * @details Les mosaïques sont triées : la dernière est la plus fine.
 *
 * @return la taille du plus petit pixel (m), ou 0 si la couche est vide
 */
double LocalLayer::finestResolution() const { return m_groups.isEmpty() ? 0 : m_groups.last().resolution; }

/**
 * @brief Résumé des fichiers, pour l'affichage.
 *
 * @details Compose un texte par mosaïque, puis les réunit avec un point-virgule. Les niveaux affichés sont ceux du
 * premier fichier de chaque mosaïque.
 *
 * @return le nombre de fichiers, la résolution et les niveaux de chaque mosaïque
 */
QString LocalLayer::describe() const {
    QStringList s;
    for (const Group& g : m_groups)
        s << QCoreApplication::translate("Engine", "%1 fichier(s) à %2 m, niveaux %3 à %4").arg(g.items.size()).arg(g.resolution, 0, 'g', 3)
                 .arg(g.items[0].cover.minLevel).arg(g.items[0].cover.maxLevel);
    return s.join(QStringLiteral(" ; "));
}

/**
 * @brief Construit la vignette si ce n'est pas déjà fait.
 *
 * @details Sous verrou, et une seule fois, lit le dernier aperçu du fichier par bandes et moyenne les pixels
 * valides par carrés, pour obtenir une image d'environ 1500 pixels au plus. Évite de relire tout un fichier sans
 * aperçus à chaque tuile lointaine. Un fichier trop grand est ignoré.
 *
 * @param it fichier concerné
 */
void LocalLayer::buildQuicklook(const Item& it) {
    Quicklook& q = *it.quick;
    const QMutexLocker guard(&q.lock);
    if (q.done) return;
    q.done = true;
    {
        RasterFile& f = *it.file;
        const RasterFile::Level l = f.levels.last();
        if (double(l.w) * l.h > kQuickMaxPixels) return;
        while (qMax(l.w, l.h) / q.factor > 1536) q.factor *= 2;
        const int k = q.factor, nc = f.channels();
        q.level = {(l.w + k - 1) / k, (l.h + k - 1) / k};
        q.data.fill(float(qQNaN()), qsizetype(q.level.w) * q.level.h * nc);
        float* small = q.data.data();
        QList<float> row(qsizetype(l.w) * qsizetype(k) * qsizetype(nc)), sum(nc);
        float *rowPx = row.data(), *acc = sum.data();
        for (int y = 0; y < q.level.h; ++y) {
            const int rows = qMin(k, l.h - y * k);
            if (!f.read(int(f.levels.size()) - 1, 0, y * k, l.w, rows, row.data())) return;
            for (int x = 0; x < q.level.w; ++x) {
                sum.fill(0.f);
                int n = 0;
                for (int j = 0; j < rows; ++j)
                    for (int i = x * k; i < qMin(l.w, (x + 1) * k); ++i) {
                        const float* p = &rowPx[(qsizetype(j) * qsizetype(l.w) + qsizetype(i)) * qsizetype(nc)];
                        if (!valid(it, p)) continue;
                        for (int c = 0; c < nc; ++c) acc[c] += p[c];
                        ++n;
                    }
                if (n) for (int c = 0; c < nc; ++c) small[(qsizetype(y) * q.level.w + x) * nc + c] = acc[c] / float(n);
            }
        }
        q.ok = true;
    }
}

/**
 * @brief Échantillonne une mosaïque sur une tuile et sa marge.
 *
 * @details Pour chaque fichier concerné : projette une grille de points espacés de 16 pixels, interpole entre eux,
 * choisit le niveau de résolution le plus grossier encore assez fin et lit la fenêtre utile en une fois. Chaque
 * pixel est ensuite interpolé entre ses quatre voisins, en ignorant les pixels vides ; plusieurs lectures sont
 * moyennées quand le fichier est plus fin que la tuile. Un pixel déjà rempli par une dalle voisine n'est pas
 * recalculé.
 *
 * @param g mosaïque
 * @param id tuile
 * @param n pixels par côté de tuile
 * @param apron marge ajoutée de chaque côté (pixels)
 * @param channels 1 pour un relief, 3 pour une image
 * @param[out] values valeurs des (n + 2·apron)² pixels
 * @param[out] mask 1 pour chaque pixel couvert, 0 sinon
 * @return faux si aucun pixel n'est couvert
 */
bool LocalLayer::sample(const Group& g, const TileId& id, int n, int apron, int channels, QList<float>& values, QList<quint8>& mask) const {
    const int m = n + 2 * apron;
    values.fill(0.f, qsizetype(m) * m * channels);
    mask.fill(0, qsizetype(m) * m);
    float* outPx = values.data();
    quint8* outMask = mask.data();
    bool any = false;
    for (const Item& it : g.items) {
        const double s = 1.0 / double(1ll << id.z), pad = double(apron) / n;
        const Coverage& cv = it.cover;
        if (id.z < cv.minLevel || (id.x - pad) * s >= cv.x1 || (id.x + 1 + pad) * s <= cv.x0 || (id.y - pad) * s >= cv.y1 || (id.y + 1 + pad) * s <= cv.y0) continue;
        RasterFile& f = *it.file;
        const RasterFile::Level full = f.levels[0];

        // Projection exacte sur une grille lâche, interpolée entre les noeuds.
        constexpr int kStep = 16;
        const int gn = (m + kStep - 1) / kStep + 1;
        QList<double> gridX(gn * gn), gridY(gn * gn);
        double *gx = gridX.data(), *gy = gridY.data();   // accès direct dans les boucles
        const double det = f.geo[1] * f.geo[5] - f.geo[2] * f.geo[4];
        bool ok = det != 0;
        for (int j = 0; ok && j < gn; ++j)
            for (int i = 0; ok && i < gn; ++i) {
                double X, Y;
                ok = f.project(tileLon(id.x + (i * kStep - apron + 0.5) / n, id.z), tileLat(id.y + (j * kStep - apron + 0.5) / n, id.z), X, Y);
                X -= f.geo[0]; Y -= f.geo[3];
                gx[qsizetype(j * gn + i)] = (X * f.geo[5] - Y * f.geo[2]) / det;
                gy[qsizetype(j * gn + i)] = (Y * f.geo[1] - X * f.geo[4]) / det;
                ok = ok && qIsFinite(gx[qsizetype(j * gn + i)]) && qIsFinite(gy[qsizetype(j * gn + i)]);
            }
        if (!ok) continue;

        // Niveau le plus grossier encore assez fin ; à défaut, celui du dessus.
        const qsizetype mid = qsizetype((gn / 2) * gn + gn / 2);
        const double ratio = qMax(1e-6, qSqrt(qFabs((gx[mid + 1] - gx[mid]) * (gy[mid + qsizetype(gn)] - gy[mid]) -
                                                               (gx[mid + qsizetype(gn)] - gx[mid]) * (gy[mid + 1] - gy[mid]))) / kStep);
        int level = 0;
        const int count = int(f.levels.size());
        while (level + 1 < count && double(full.w) / f.levels[qsizetype(level + 1)].w <= ratio * 1.05) ++level;
        if (ratio * f.levels[level].w / full.w > kMaxRatio) ++level;
        const bool quick = level >= count;
        if (quick) { buildQuicklook(it); if (!it.quick->ok) continue; }
        const RasterFile::Level lv = quick ? it.quick->level : f.levels[level];
        double sx = double(lv.w) / full.w, sy = double(lv.h) / full.h;
        if (quick) { const RasterFile::Level b = f.levels.last(); sx = double(b.w) / full.w / it.quick->factor; sy = double(b.h) / full.h / it.quick->factor; }

        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
        for (int k = 0; k < gn * gn; ++k) { x0 = qMin(x0, gx[k]); x1 = qMax(x1, gx[k]); y0 = qMin(y0, gy[k]); y1 = qMax(y1, gy[k]); }
        const double margin = 2 + ratio * sx;
        const int wx0 = int(qBound(0.0, std::floor(x0 * sx - margin), double(lv.w))), wx1 = int(qBound(0.0, std::ceil(x1 * sx + margin), double(lv.w)));
        const int wy0 = int(qBound(0.0, std::floor(y0 * sy - margin), double(lv.h))), wy1 = int(qBound(0.0, std::ceil(y1 * sy + margin), double(lv.h)));
        const int ww = wx1 - wx0, wh = wy1 - wy0, nc = f.channels();
        if (ww < 1 || wh < 1) continue;
        QList<float> win;
        const float* data;
        qsizetype stride;
        if (quick) {
            data = it.quick->data.constData() + (qsizetype(wy0) * qsizetype(lv.w) + qsizetype(wx0)) * qsizetype(nc);
            stride = qsizetype(lv.w) * qsizetype(nc);
        } else {
            if (double(ww) * wh > 5e7) continue;
            win.resize(qsizetype(ww) * qsizetype(wh) * qsizetype(nc));
            if (!f.read(level, wx0, wy0, ww, wh, win.data())) continue;
            data = win.constData();
            stride = qsizetype(ww) * qsizetype(nc);
        }

        const double r = ratio * sx;   // pixels source par pixel de tuile
        const int taps = qBound(1, int(std::ceil(r - 0.05)), int(kMaxRatio));
        float acc[4];
        for (int y = 0; y < m; ++y)
            for (int x = 0; x < m; ++x) {
                const qsizetype o = qsizetype(y) * qsizetype(m) + qsizetype(x);
                if (outMask[o]) continue;   // déjà couvert par une dalle voisine
                const int i = x / kStep, j = y / kStep;
                const double u = double(x - i * kStep) / kStep, v = double(y - j * kStep) / kStep;
                const qsizetype k = qsizetype(j * gn + i), kr = i + 1 < gn ? k + 1 : k, kd = j + 1 < gn ? k + qsizetype(gn) : k, kk = kd + (kr - k);
                const double px = (gx[k] * (1 - u) + gx[kr] * u) * (1 - v) + (gx[kd] * (1 - u) + gx[kk] * u) * v;
                const double py = (gy[k] * (1 - u) + gy[kr] * u) * (1 - v) + (gy[kd] * (1 - u) + gy[kk] * u) * v;
                if (px < 0 || py < 0 || px > full.w || py > full.h) continue;
                std::fill(acc, acc + 4, 0.f);
                float sum = 0, seen = 0;
                for (int b = 0; b < taps; ++b)
                    for (int a = 0; a < taps; ++a) {
                        const double fx = px * sx - 0.5 + ((a + 0.5) / taps - 0.5) * r, fy = py * sy - 0.5 + ((b + 0.5) / taps - 0.5) * r;
                        const double bx = std::floor(fx), by = std::floor(fy);
                        const float tx = float(fx - bx), ty = float(fy - by);
                        for (int q = 0; q < 4; ++q) {
                            const float w = ((q & 1) ? tx : 1 - tx) * ((q >> 1) ? ty : 1 - ty);
                            // Au bord du fichier, le dernier pixel est prolongé.
                            const int cx = qBound(0, qBound(0, int(bx) + (q & 1), lv.w - 1) - wx0, ww - 1);
                            const int cy = qBound(0, qBound(0, int(by) + (q >> 1), lv.h - 1) - wy0, wh - 1);
                            const float* p = data + qsizetype(cy) * stride + qsizetype(cx) * qsizetype(nc);
                            seen += w;
                            if (w <= 0 || !valid(it, p)) continue;
                            for (int c = 0; c < f.colors; ++c) acc[c] += p[c] * w;
                            sum += w;
                        }
                    }
                if (sum < 0.5f * seen || sum <= 0) continue;
                float* dst = outPx + o * channels;
                if (channels == 1) dst[0] = acc[0] / sum + it.offset;
                else for (int c = 0; c < 3; ++c) {
                    const float val = acc[f.colors == 3 ? c : 0] / sum;
                    dst[c] = qBound(0.f, (val - it.lo) / (it.hi - it.lo), 1.f) * 255.f;
                }
                outMask[o] = 1;
                any = true;
            }
    }
    return any;
}

/**
 * @brief Poids du fondu, d'après la distance au bord des données.
 *
 * @details Calcule la distance de chaque pixel au vide le plus proche par deux balayages du tableau, l'un dans
 * chaque sens (méthode du chanfrein 3-4). Cette distance, rapportée à la largeur du fondu, passe par une courbe
 * douce. La marge lue autour de la tuile garantit la continuité entre tuiles voisines.
 *
 * @param mask pixels couverts, marge comprise
 * @param n pixels par côté de tuile
 * @param apron marge (pixels)
 * @param width largeur du fondu (pixels)
 * @return n × n poids de 0 à 1
 */
QList<float> LocalLayer::featherWeights(const QList<quint8>& mask, int n, int apron, double width) {
    const int m = n + 2 * apron;
    // Distance au premier pixel vide (chanfrein 3-4), en unités de tuile.
    QList<int> distances(mask.size());
    int* d = distances.data();
    for (qsizetype i = 0; i < mask.size(); ++i) d[i] = mask[i] ? 1 << 20 : 0;
    auto at = [&](int x, int y) -> int& { return d[qsizetype(y) * qsizetype(m) + qsizetype(x)]; };
    for (int y = 0; y < m; ++y) for (int x = 0; x < m; ++x) {
        int& v = at(x, y);
        if (x) v = qMin(v, at(x - 1, y) + 3);
        if (y) { v = qMin(v, at(x, y - 1) + 3); if (x) v = qMin(v, at(x - 1, y - 1) + 4); if (x + 1 < m) v = qMin(v, at(x + 1, y - 1) + 4); }
    }
    for (int y = m; y-- > 0;) for (int x = m; x-- > 0;) {
        int& v = at(x, y);
        if (x + 1 < m) v = qMin(v, at(x + 1, y) + 3);
        if (y + 1 < m) { v = qMin(v, at(x, y + 1) + 3); if (x + 1 < m) v = qMin(v, at(x + 1, y + 1) + 4); if (x) v = qMin(v, at(x - 1, y + 1) + 4); }
    }
    QList<float> weights(qsizetype(n) * n);
    float* w = weights.data();
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
        const int v = at(x + apron, y + apron);
        const double t = v == 0 ? 0 : width < 1 ? 1 : qMin(1.0, (v / 3.0 - 0.5) / width);
        w[qsizetype(y) * qsizetype(n) + qsizetype(x)] = float(t * t * (3 - 2 * t));
    }
    return weights;
}

namespace {
/**
 * @brief Largeur du fondu dans une tuile.
 *
 * @details Convertit la largeur en mètres, puis en pixels de la tuile. Le résultat est limité à la marge, au-delà
 * de laquelle le bord des données n'est pas connu.
 *
 * @param nativePixels largeur en pixels du fichier
 * @param resolution résolution du fichier (m)
 * @param id tuile
 * @param n pixels par côté de tuile
 * @return la largeur en pixels de tuile, limitée à la marge lue
 */
double featherPixels(double nativePixels, double resolution, const TileId& id, int n) {
    const double mpp = metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), n);
    return qMin(double(kApron), nativePixels * resolution / mpp);
}
}

/**
 * @brief Rend une tuile d'imagerie.
 *
 * @details Superpose les mosaïques de la plus grossière à la plus fine. Chacune est échantillonnée, pondérée par
 * son fondu et combinée au résultat selon la formule classique de composition avec transparence. Le tableau final
 * est converti en octets.
 *
 * @param id tuile
 * @param n pixels par côté
 * @return les pixels RGBA, transparents hors des fichiers ; vide si rien n'est à afficher
 */
QByteArray LocalLayer::imagery(const TileId& id, int n) const {
    const qsizetype count = qsizetype(n) * n;
    QList<float> colors(count * 3, 0.f), alphas(count, 0.f), values;
    float *color = colors.data(), *alpha = alphas.data();
    QList<quint8> mask;
    bool any = false;
    const int m = n + 2 * kApron;
    for (const Group& g : m_groups) {
        if (!sample(g, id, n, kApron, 3, values, mask)) continue;
        any = true;
        const QList<float> w = featherWeights(mask, n, kApron, featherPixels(double(g.items[0].feather), g.resolution, id, n));
        const float* src = values.constData();
        for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
            const qsizetype i = qsizetype(y) * n + x;
            if (w[i] <= 0) continue;
            const float* p = src + (qsizetype(y + kApron) * m + x + kApron) * 3;
            const float a = w[i] + alpha[i] * (1 - w[i]);
            for (int c = 0; c < 3; ++c) color[i * 3 + c] = (p[c] * w[i] + color[i * 3 + c] * alpha[i] * (1 - w[i])) / a;
            alpha[i] = a;
        }
    }
    if (!any) return {};
    QByteArray out(count * 4, '\0');
    uchar* o = reinterpret_cast<uchar*>(out.data());
    for (qsizetype i = 0; i < count; ++i) {
        for (int c = 0; c < 3; ++c) o[i * 4 + c] = uchar(color[i * 3 + c] + 0.5f);
        o[i * 4 + 3] = uchar(alpha[i] * 255.f + 0.5f);
    }
    return out;
}

/**
 * @brief Ajoute les reliefs locaux d'une tuile à une pile.
 *
 * @details Échantillonne chaque mosaïque, retire la marge et ajoute les altitudes et leurs poids à la pile. La
 * fusion elle-même est faite plus tard, en C ou en CUDA. Si les résolutions sont trop nombreuses, seules les plus
 * fines sont gardées.
 *
 * @param id tuile
 * @param[in,out] stack pile à compléter
 * @return vrai si au moins un relief a été ajouté
 */
bool LocalLayer::heights(const TileId& id, HeightStack& stack) const {
    const int n = stack.size, m = n + 2 * kApron;
    bool any = false;
    QList<float> values, crop(qsizetype(n) * qsizetype(n));
    QList<quint8> mask;
    // Les plus fines d'abord si la limite est dépassée.
    for (qsizetype k = qMax<qsizetype>(0, m_groups.size() - kMaxOverlays); k < m_groups.size(); ++k) {
        const Group& g = m_groups[k];
        if (!sample(g, id, n, kApron, 1, values, mask)) continue;
        for (int y = 0; y < n; ++y) std::copy_n(values.constData() + qsizetype(y + kApron) * m + kApron, n, crop.data() + qsizetype(y) * n);
        stack.push(crop, featherWeights(mask, n, kApron, featherPixels(double(g.items[0].feather), g.resolution, id, n)));
        any = true;
    }
    return any;
}

/**
 * @brief Agrandit la partie d'une tuile ancêtre qui correspond à une tuile.
 *
 * @details Calcule la position de la tuile dans son ancêtre, puis interpole chaque pixel entre ses quatre voisins.
 * Les positions visent le centre des pixels et sont bornées au bord de l'ancêtre. Rend une copie si les deux
 * tuiles sont identiques.
 *
 * @param src altitudes de l'ancêtre, n × n
 * @param n pixels par côté
 * @param a tuile d'origine
 * @param id tuile voulue
 * @return les altitudes interpolées, n × n
 */
QList<float> upsampleFromAncestor(const QList<float>& src, int n, const TileId& a, const TileId& id) {
    if (a == id) return src;
    const double s = qPow(2.0, a.z - id.z), ox = (id.x * s - a.x) * n, oy = (id.y * s - a.y) * n;
    QList<float> result(src.size());
    float* out = result.data();
    for (int y = 0; y < n; ++y) {
        const double v = qBound(0.0, oy + (y + 0.5) * s - 0.5, n - 1.0);
        const int y0 = int(v), y1 = qMin(y0 + 1, n - 1);
        const float b = float(v - y0);
        for (int x = 0; x < n; ++x) {
            const double u = qBound(0.0, ox + (x + 0.5) * s - 0.5, n - 1.0);
            const int x0 = int(u), x1 = qMin(x0 + 1, n - 1);
            const float c = float(u - x0);
            auto h = [&](int i, int j) { return src[qsizetype(j) * qsizetype(n) + qsizetype(i)]; };
            out[qsizetype(y) * qsizetype(n) + qsizetype(x)] = (h(x0, y0) * (1 - c) + h(x1, y0) * c) * (1 - b) + (h(x0, y1) * (1 - c) + h(x1, y1) * c) * b;
        }
    }
    return result;
}

} // namespace gf
