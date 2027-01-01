/**
 * @file
 * @brief Ouverture des fichiers raster et lecteur de grilles ASC.
 */
#include "Raster.h"
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <algorithm>

namespace gf {

/**
 * @brief Réciproque de project(), par la méthode de Newton.
 *
 * @details Part d'un point proche de la zone d'emploi, estime par différences finies la variation des coordonnées
 * projetées, et résout un système 2 × 2 pour corriger la position. Les corrections sont bornées pour ne pas
 * diverger. Le calcul s'arrête quand elles deviennent négligeables, ou échoue après 40 itérations. Chaque
 * projection n'a ainsi besoin que de sa formule directe.
 *
 * @param x abscisse dans le système du fichier
 * @param y ordonnée dans le système du fichier
 * @param[out] lon longitude (rad)
 * @param[out] lat latitude (rad)
 * @return faux si le calcul ne converge pas
 */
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
     * @details Découpe le texte en mots sans le copier. Lit d'abord les couples nom et valeur de l'en-tête, dans
     * n'importe quel ordre, jusqu'au premier mot qui commence par un chiffre ou un signe. Vérifie les dimensions,
     * puis lit les altitudes. La conversion des nombres ne dépend pas de la langue du système. Le coin sud-ouest
     * de l'en-tête est transformé en coin nord-ouest.
     *
     * @param o informations complémentaires ; le code EPSG est obligatoire
     * @param[out] error raison de l'échec
     * @return faux si la grille est invalide
     */
    bool open(const RasterOptions& o, QString& error) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) { error = QCoreApplication::translate("Engine", "fichier illisible"); return false; }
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
            if (!ok) { error = QCoreApplication::translate("Engine", "en-tête ASC invalide"); return false; }
            if (key == "ncols") cols = v;
            else if (key == "nrows") rows = v;
            else if (key == "cellsize") cell = v;
            else if (key == "xllcorner" || key == "xllcenter") { x = v; center = center || key == "xllcenter"; }
            else if (key == "yllcorner" || key == "yllcenter") y = v;
            else if (key == "nodata_value") { nodata = v; hasNodata = true; }
        }
        if (cols < 1 || rows < 1 || cols > 100000 || rows > 100000 || cols * rows > 2.5e8 || cell <= 0 || cols * rows > double(text.size())) {
            error = QCoreApplication::translate("Engine", "en-tête ASC invalide");
            return false;
        }
        m_data.resize(qsizetype(cols) * qsizetype(rows));
        for (float& v : m_data) {
            bool ok = false;
            v = word().toFloat(&ok);
            if (!ok) { error = QCoreApplication::translate("Engine", "grille ASC tronquée"); return false; }
        }
        if (center) { x -= cell / 2; y -= cell / 2; }
        const double g[6] = {x, cell, 0, y + rows * cell, 0, -cell};
        std::copy(g, g + 6, geo);
        levels.push_back({int(cols), int(rows)});
        format = QStringLiteral("ASC");
        if (o.hasNodata) { hasNodata = true; nodata = o.nodata; }
        epsg = o.epsg;
        if (!epsg) { error = QCoreApplication::translate("Engine", "système de coordonnées absent du fichier"); return false; }
        if (!Projection::fromEpsg(epsg, m_proj)) { error = QCoreApplication::translate("Engine", "EPSG:%1 non géré par le lecteur intégré").arg(epsg); return false; }
        return true;
    }
    /**
     * @brief Lit une fenêtre de la grille.
     *
     * @details Contrôle les limites, puis recopie les lignes depuis la mémoire. Une grille ASC n'a qu'un seul
     * niveau.
     *
     * @param level niveau, 0 pour la pleine résolution
     * @param x première colonne
     * @param y première ligne
     * @param w largeur (pixels)
     * @param h hauteur (pixels)
     * @param[out] out valeurs, canaux entrelacés
     * @return faux si la fenêtre dépasse du niveau ou si la lecture échoue
     */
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

/**
 * @brief Ouvre une grille ASCII ESRI, chargée entièrement en mémoire.
 *
 * @details Crée l'objet, lui donne son chemin et tente la lecture complète du fichier.
 *
 * @param path chemin du fichier
 * @param o informations complémentaires ; le code EPSG est obligatoire
 * @param[out] error raison de l'échec
 * @return le fichier ouvert, ou un pointeur nul
 */
QSharedPointer<RasterFile> openAsc(const QString& path, const RasterOptions& o, QString& error) {
    auto f = QSharedPointer<AscFile>::create();
    f->path = path;
    if (!f->open(o, error)) return nullptr;
    return f;
}

/**
 * @brief Ouvre un fichier avec le lecteur adapté.
 *
 * @details Choisit le lecteur intégré selon l'extension. S'il échoue et que GDAL est compilé, tente l'ouverture
 * avec GDAL. En cas d'échec des deux, le message réunit leurs explications.
 *
 * @param path chemin du fichier
 * @param o informations complémentaires
 * @param[out] error raison de l'échec
 * @return le fichier ouvert, ou un pointeur nul
 */
QSharedPointer<RasterFile> openRaster(const QString& path, const RasterOptions& o, QString& error) {
    const QString ext = QFileInfo(path).suffix().toLower();
    QString why;
    QSharedPointer<RasterFile> f;
    if (ext == QLatin1String("tif") || ext == QLatin1String("tiff")) f = openTiff(path, o, why);
    else if (ext == QLatin1String("asc")) f = openAsc(path, o, why);
    else why = QCoreApplication::translate("Engine", "format .%1 non géré par le lecteur intégré").arg(ext);
#ifdef GF_WITH_GDAL
    if (!f) { QString g; f = openGdal(path, o, g); if (!f) why += QStringLiteral(" ; GDAL : ") + g; }
#endif
    if (!f) error = QStringLiteral("%1 : %2").arg(path, why);
    return f;
}

} // namespace gf
