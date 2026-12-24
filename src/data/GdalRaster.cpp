/**
 * @file
 * @brief Autres formats (JPEG 2000, VRT, HGT, ERDAS...) et autres projections, via GDAL.
 *
 * Compilé seulement si GDAL est trouvé.
 */
#include "Raster.h"
#include <QtGlobal>
#include <gdal.h>
#include <ogr_srs_api.h>

namespace gf {
namespace {

/**
 * @brief Fichier ouvert avec GDAL.
 *
 * Un descripteur GDAL ne se partage pas entre threads : chaque lecture en emprunte un.
 */
class GdalFile final : public RasterFile {
public:
    /** @brief Ferme les descripteurs et les transformations. */
    ~GdalFile() override {
        for (GDALDatasetH d : m_idle) GDALClose(d);
        for (auto t : {m_fwd, m_inv}) if (t) OCTDestroyCoordinateTransformation(t);
    }
    /**
     * @brief Ouvre le fichier et prépare les changements de coordonnées.
     *
     * @param o informations complémentaires
     * @param[out] error raison de l'échec
     * @return faux si le fichier n'est pas utilisable
     */
    bool open(const RasterOptions& o, QString& error) {
        static const bool registered = (GDALAllRegister(), true);   // une seule fois, sûr entre threads
        Q_UNUSED(registered)
        GDALDatasetH ds = GDALOpenEx(path.toUtf8().constData(), GDAL_OF_RASTER | GDAL_OF_READONLY, nullptr, nullptr, nullptr);
        if (!ds) { error = QString::fromUtf8(CPLGetLastErrorMsg()); return false; }
        m_idle.push_back(ds);
        const int count = GDALGetRasterCount(ds);
        if (count < 1) { error = QStringLiteral("aucune bande"); return false; }
        GDALRasterBandH b = GDALGetRasterBand(ds, 1);
        format = QString::fromUtf8(GDALGetDriverShortName(GDALGetDatasetDriver(ds)));
        is8bit = GDALGetRasterDataType(b) == GDT_Byte;
        colors = count >= 3 ? 3 : 1;
        for (int i = 1; i <= colors; ++i) m_bands.push_back(i);
        if (count > colors && GDALGetRasterColorInterpretation(GDALGetRasterBand(ds, count)) == GCI_AlphaBand) { alpha = true; m_bands.push_back(count); }
        if (GDALGetRasterColorTable(b)) { error = QStringLiteral("image à palette : convertir avec gdal_translate -expand rgb"); return false; }
        levels.push_back({GDALGetRasterXSize(ds), GDALGetRasterYSize(ds)});
        for (int i = 0; i < GDALGetOverviewCount(b); ++i) {
            GDALRasterBandH v = GDALGetOverview(b, i);
            const Level l{GDALGetRasterBandXSize(v), GDALGetRasterBandYSize(v)};
            if (l.w >= levels.last().w) continue;
            levels.push_back(l);
            m_overview.push_back(i);
        }
        if (GDALGetGeoTransform(ds, geo) != CE_None) { error = QStringLiteral("pas de géoréférencement"); return false; }
        int has = 0;
        nodata = GDALGetRasterNoDataValue(b, &has);
        hasNodata = has != 0;
        if (o.hasNodata) { hasNodata = true; nodata = o.nodata; }

        OGRSpatialReferenceH wgs = OSRNewSpatialReference(nullptr), src = OSRNewSpatialReference(nullptr);
        bool ok = OSRImportFromEPSG(wgs, 4326) == OGRERR_NONE;
        if (!ok) error = QStringLiteral("base PROJ introuvable (variable PROJ_DATA)");
        else if (o.epsg) ok = OSRImportFromEPSG(src, o.epsg) == OGRERR_NONE;
        else {
            const char* wkt = GDALGetProjectionRef(ds);
            ok = wkt && *wkt && OSRSetFromUserInput(src, wkt) == OGRERR_NONE;
            if (!ok) error = QStringLiteral("système de coordonnées absent du fichier");
        }
        if (ok) {
            OSRSetAxisMappingStrategy(wgs, OAMS_TRADITIONAL_GIS_ORDER);
            OSRSetAxisMappingStrategy(src, OAMS_TRADITIONAL_GIS_ORDER);
            m_fwd = OCTNewCoordinateTransformation(wgs, src);
            m_inv = OCTNewCoordinateTransformation(src, wgs);
            ok = m_fwd && m_inv;
            if (!ok) error = QStringLiteral("transformation de coordonnées impossible");
            const char* code = OSRGetAuthorityCode(src, nullptr);
            epsg = o.epsg ? o.epsg : code ? QByteArray(code).toInt() : 0;
        }
        OSRDestroySpatialReference(wgs);
        OSRDestroySpatialReference(src);
        return ok;
    }
    /** @copydoc RasterFile::read */
    bool read(int level, int x, int y, int w, int h, float* out) override {
        if (level < 0 || level >= int(levels.size())) return false;
        GDALDatasetH ds = take();   // un descripteur GDAL ne se partage pas entre threads
        if (!ds) return false;
        bool ok = true;
        const int nc = channels();
        for (int c = 0; ok && c < nc; ++c) {
            GDALRasterBandH b = GDALGetRasterBand(ds, m_bands[c]);
            if (level) b = GDALGetOverview(b, m_overview[level - 1]);
            ok = b && GDALRasterIO(b, GF_Read, x, y, w, h, out + c, w, h, GDT_Float32, nc * int(sizeof(float)), w * nc * int(sizeof(float))) == CE_None;
        }
        QMutexLocker g(&m_lock);
        m_idle.push_back(ds);
        return ok;
    }
    /** @copydoc RasterFile::project */
    bool project(double lon, double lat, double& x, double& y) const override {
        x = lon / kDeg; y = lat / kDeg;
        QMutexLocker g(&m_transformLock);
        return OCTTransform(m_fwd, 1, &x, &y, nullptr) != 0;
    }
    /** @copydoc RasterFile::unproject */
    bool unproject(double x, double y, double& lon, double& lat) const override {
        QMutexLocker g(&m_transformLock);
        if (!OCTTransform(m_inv, 1, &x, &y, nullptr)) return false;
        lon = x * kDeg; lat = y * kDeg;
        return true;
    }

private:
    /**
     * @brief Emprunte un descripteur, en ouvrant un nouveau au besoin.
     *
     * @return le descripteur, ou nul en cas d'échec
     */
    GDALDatasetH take() {
        {
            QMutexLocker g(&m_lock);
            if (!m_idle.isEmpty()) return m_idle.takeLast();
        }
        return GDALOpenEx(path.toUtf8().constData(), GDAL_OF_RASTER | GDAL_OF_READONLY, nullptr, nullptr, nullptr);
    }
    QList<GDALDatasetH> m_idle;
    QList<int> m_bands, m_overview;
    QMutex m_lock;
    mutable QMutex m_transformLock;
    OGRCoordinateTransformationH m_fwd = nullptr, m_inv = nullptr;
};

} // namespace

QSharedPointer<RasterFile> openGdal(const QString& path, const RasterOptions& o, QString& error) {
    auto f = QSharedPointer<GdalFile>::create();
    f->path = path;
    if (!f->open(o, error)) return nullptr;
    return f;
}

} // namespace gf
