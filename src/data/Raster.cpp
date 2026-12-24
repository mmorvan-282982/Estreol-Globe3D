/**
 * @file
 * @brief Ouverture des fichiers raster et lecteur de grilles ASC.
 */
#include "Raster.h"
#include <QFile>
#include <QFileInfo>
#include <algorithm>

namespace gf {

bool RasterFile::unproject(double x, double y, double& lon, double& lat) const {
    // Newton sur la projection directe : une seule formule à maintenir par système.
    lon = m_proj.seedLon();
    lat = m_proj.seedLat();
    for (int i = 0; i < 40; ++i) {
        double x0, y0, xa, ya, xb, yb;
        const double e = 1e-6;
        project(lon, lat, x0, y0);
        project(lon + e, lat, xa, ya);
        project(lon, lat + e, xb, yb);
        const double a = (xa - x0) / e, b = (xb - x0) / e, c = (ya - y0) / e, d = (yb - y0) / e, det = a * d - b * c;
        if (!(qFabs(det) > 0)) return false;
        const double dx = x - x0, dy = y - y0;
        const double dl = qBound(-0.5, (dx * d - dy * b) / det, 0.5), dp = qBound(-0.3, (dy * a - dx * c) / det, 0.3);
        lon += dl;
        lat = qBound(-1.565, lat + dp, 1.565);
        if (qFabs(dl) + qFabs(dp) < 1e-12) return true;
    }
    return false;
}

namespace {

/** @brief Grille ASCII ESRI (.asc), format des MNT de l'IGN, chargée en mémoire. */
class AscFile final : public RasterFile {
public:
    /**
     * @brief Lit l'en-tête et toutes les valeurs.
     *
     * @param o informations complémentaires ; le code EPSG est obligatoire
     * @param[out] error raison de l'échec
     * @return faux si la grille est invalide
     */
    bool open(const RasterOptions& o, QString& error) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) { error = QStringLiteral("fichier illisible"); return false; }
        const QByteArray text = file.readAll();
        const char *p = text.constData(), *const last = p + text.size();
        // Mot suivant, sans copie ; vide à la fin du texte.
        auto word = [&] {
            while (p < last && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
            const char* start = p;
            while (p < last && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') ++p;
            return QByteArray::fromRawData(start, p - start);
        };
        double cols = 0, rows = 0, x = 0, y = 0, cell = 0;
        bool center = false;
        for (;;) {
            const char* before = p;
            const QByteArray key = word().toLower();
            if (key.isEmpty() || key[0] < 'a' || key[0] > 'z') { p = before; break; }   // début des valeurs
            bool ok = false;
            const double v = word().toDouble(&ok);
            if (!ok) { error = QStringLiteral("en-tête ASC invalide"); return false; }
            if (key == "ncols") cols = v;
            else if (key == "nrows") rows = v;
            else if (key == "cellsize") cell = v;
            else if (key == "xllcorner" || key == "xllcenter") { x = v; center = center || key == "xllcenter"; }
            else if (key == "yllcorner" || key == "yllcenter") y = v;
            else if (key == "nodata_value") { nodata = v; hasNodata = true; }
        }
        if (cols < 1 || rows < 1 || cols > 100000 || rows > 100000 || cols * rows > 2.5e8 || cell <= 0 || cols * rows > double(text.size())) {
            error = QStringLiteral("en-tête ASC invalide");
            return false;
        }
        m_data.resize(qsizetype(cols) * qsizetype(rows));
        for (float& v : m_data) {
            bool ok = false;
            v = word().toFloat(&ok);
            if (!ok) { error = QStringLiteral("grille ASC tronquée"); return false; }
        }
        if (center) { x -= cell / 2; y -= cell / 2; }
        const double g[6] = {x, cell, 0, y + rows * cell, 0, -cell};
        std::copy(g, g + 6, geo);
        levels.push_back({int(cols), int(rows)});
        format = QStringLiteral("ASC");
        if (o.hasNodata) { hasNodata = true; nodata = o.nodata; }
        epsg = o.epsg;
        if (!epsg) { error = QStringLiteral("système de coordonnées absent du fichier"); return false; }
        if (!Projection::fromEpsg(epsg, m_proj)) { error = QStringLiteral("EPSG:%1 non géré par le lecteur intégré").arg(epsg); return false; }
        return true;
    }
    /** @copydoc RasterFile::read */
    bool read(int level, int x, int y, int w, int h, float* out) override {
        const Level l = levels[0];
        if (level || x < 0 || y < 0 || w < 1 || h < 1 || x > l.w - w || y > l.h - h) return false;
        for (int j = 0; j < h; ++j) std::copy_n(m_data.constData() + qsizetype(y + j) * l.w + x, w, out + qsizetype(j) * qsizetype(w));
        return true;
    }

private:
    /** @brief Altitudes, ligne par ligne depuis le nord. */
    QList<float> m_data;
};

} // namespace

QSharedPointer<RasterFile> openAsc(const QString& path, const RasterOptions& o, QString& error) {
    auto f = QSharedPointer<AscFile>::create();
    f->path = path;
    if (!f->open(o, error)) return nullptr;
    return f;
}

QSharedPointer<RasterFile> openRaster(const QString& path, const RasterOptions& o, QString& error) {
    const QString ext = QFileInfo(path).suffix().toLower();
    QString why;
    QSharedPointer<RasterFile> f;
    if (ext == QLatin1String("tif") || ext == QLatin1String("tiff")) f = openTiff(path, o, why);
    else if (ext == QLatin1String("asc")) f = openAsc(path, o, why);
    else why = QStringLiteral("format .%1 non géré par le lecteur intégré").arg(ext);
#ifdef GF_WITH_GDAL
    if (!f) { QString g; f = openGdal(path, o, g); if (!f) why += QStringLiteral(" ; GDAL : ") + g; }
#endif
    if (!f) error = QStringLiteral("%1 : %2").arg(path, why);
    return f;
}

} // namespace gf
