/**
 * @file
 * @brief Implémentation du catalogue de couches.
 */
#include "LayerCatalog.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <utility>

/**
 * @brief Ajoute des fichiers locaux.
 *
 * @details Cherche la couche de relief existante, ou vérifie qu'une couche d'imagerie peut être ajoutée. Travaille
 * sur une copie de l'ensemble de fichiers, car l'original peut servir au même moment aux threads de décodage.
 * Chaque fichier refusé ajoute un avertissement. La couche n'est créée ou modifiée que si au moins un fichier
 * convient.
 *
 * @param[in,out] sources couches à compléter
 * @param type relief ou imagerie
 * @param files chemins des fichiers
 * @param name nom d'une éventuelle nouvelle couche
 * @param options projection et valeur « pas de donnée » imposées
 * @param feather largeur du fondu des bords, en pixels du fichier
 * @param offset valeur ajoutée aux altitudes (m)
 * @param[in,out] warnings reçoit les fichiers ignorés
 * @return l'indice de la couche concernée, ou -1 si aucun fichier n'est utilisable
 */
int addLocalFiles(QList<LayerSource>& sources, gf::LayerType type, const QStringList& files, const QString& name,
                  const gf::RasterOptions& options, float feather, float offset, QStringList& warnings) {
    int index = -1, imagery = 0;
    for (int i = 0; i < sources.size(); ++i) {
        if (sources.at(i).desc.type == gf::LayerType::Imagery) ++imagery;
        else if (type == gf::LayerType::Elevation) index = i;
    }
    if (type == gf::LayerType::Imagery && imagery >= gf::GlobeRenderer::kMaxImagery) {
        warnings << QStringLiteral("Au plus %1 couches d'imagerie").arg(gf::GlobeRenderer::kMaxImagery);
        return -1;
    }
    // Copie : l'ancien ensemble peut encore servir aux threads de décodage.
    const QSharedPointer<gf::LocalLayer> old = index >= 0 ? sources.at(index).local : nullptr;
    auto local = old ? QSharedPointer<gf::LocalLayer>::create(*old) : QSharedPointer<gf::LocalLayer>::create();
    int added = 0;
    for (const QString& file : files) {
        QString error;
        if (local->add(file, options, feather, offset, error)) ++added;
        else warnings << error;
    }
    if (!added) return -1;
    if (index < 0) {
        LayerSource s;
        s.desc.name = name;
        s.desc.type = type;
        s.desc.world = false;
        s.desc.maxLevel = 0;
        // Avant les lumières nocturnes ou après, peu importe : elles n'utilisent pas l'albédo.
        sources.push_back(s);
        index = int(sources.size()) - 1;
    }
    sources[index].local = local;
    sources[index].desc.local = local->coverage();
    return index;
}

namespace {
/**
 * @brief Développe des fichiers, dossiers et motifs, par exemple « *.tif ».
 *
 * @details Pour chaque élément : un dossier est remplacé par ses fichiers TIFF et ASC, un motif par les fichiers
 * correspondants, triés par nom. Un élément sans résultat garde son chemin, afin que son ouverture échoue avec un
 * message clair.
 *
 * @param value texte ou tableau de textes du catalogue
 * @param base dossier auquel les chemins sont relatifs
 * @return les chemins absolus ; un chemin sans résultat est conservé pour être signalé
 */
QStringList expandFiles(const QJsonValue& value, const QDir& base) {
    QStringList out;
    const QJsonArray entries = value.isArray() ? value.toArray() : QJsonArray{value};
    for (const QJsonValue& v : entries) {
        const QString path = base.absoluteFilePath(v.toString());
        const QFileInfo info(path);
        QDir dir = info.isDir() ? QDir(path) : info.dir();
        QStringList filters;
        if (info.isDir()) filters << QStringLiteral("*.tif") << QStringLiteral("*.tiff") << QStringLiteral("*.asc");
        else filters << info.fileName();
        const QStringList names = dir.entryList(filters, QDir::Files, QDir::Name);
        if (names.isEmpty()) out << path;   // signalé ensuite comme illisible
        for (const QString& n : names) out << dir.absoluteFilePath(n);
    }
    return out;
}
}

/**
 * @brief Lit un catalogue JSON.
 *
 * @details Analyse le JSON et contrôle chaque couche : type, niveaux, opacité, mode de fusion et codage. Les
 * couches locales sont mises de côté et ajoutées à la fin, pour que le relief local trouve la source mondiale sur
 * laquelle se fondre. Une erreur de structure interrompt la lecture ; un fichier local illisible ne donne qu'un
 * avertissement.
 *
 * @param path chemin du catalogue
 * @param[out] error raison de l'échec
 * @param[in,out] warnings reçoit les fichiers locaux ignorés
 * @return les couches, ou une liste vide en cas d'échec
 */
QList<LayerSource> loadCatalog(const QString& path, QString& error, QStringList& warnings) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = QStringLiteral("Lecture impossible : %1").arg(path);
        return {};
    }
    QJsonParseError parse;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parse);
    if (parse.error != QJsonParseError::NoError) {
        error = QStringLiteral("%1 : %2 (position %3)").arg(path, parse.errorString()).arg(parse.offset);
        return {};
    }
    QList<LayerSource> out;
    int imagery = 0, elevation = 0;
    const QJsonArray layers = doc.object().value(QStringLiteral("layers")).toArray();
    const QDir base = QFileInfo(path).absoluteDir();
    QList<QJsonObject> locals;
    for (const QJsonValue& value : layers) {
        const QJsonObject o = value.toObject();
        LayerSource s;
        s.url = o.value(QStringLiteral("url")).toString();
        s.attribution = o.value(QStringLiteral("attribution")).toString();
        s.desc.name = o.value(QStringLiteral("name")).toString();
        const bool relief = o.value(QStringLiteral("type")).toString() == QLatin1String("elevation");
        s.desc.type = relief ? gf::LayerType::Elevation : gf::LayerType::Imagery;
        s.desc.minLevel = qBound(0, o.value(QStringLiteral("minLevel")).toInt(0), 19);
        s.desc.maxLevel = qBound(s.desc.minLevel, o.value(QStringLiteral("maxLevel")).toInt(8), 19);
        s.desc.opacity = float(qBound(0.0, o.value(QStringLiteral("opacity")).toDouble(1.0), 1.0));
        s.desc.heightMin = float(o.value(QStringLiteral("heightMin")).toDouble(-20000));
        s.desc.heightMax = float(o.value(QStringLiteral("heightMax")).toDouble(20000));
        s.desc.visible = o.value(QStringLiteral("visible")).toBool(true);
        s.blackIsTransparent = o.value(QStringLiteral("blackIsTransparent")).toBool(false);
        const QJsonArray bounds = o.value(QStringLiteral("bounds")).toArray();   // ouest, sud, est, nord, en degrés
        if (bounds.size() == 4) {
            s.desc.area.x0 = gf::lonToTile(bounds.at(0).toDouble() * gf::kDeg, 0);
            s.desc.area.y1 = gf::latToTile(bounds.at(1).toDouble() * gf::kDeg, 0);
            s.desc.area.x1 = gf::lonToTile(bounds.at(2).toDouble() * gf::kDeg, 0);
            s.desc.area.y0 = gf::latToTile(bounds.at(3).toDouble() * gf::kDeg, 0);
        }
        const QString blend = o.value(QStringLiteral("blend")).toString();
        if (blend == QLatin1String("multiply")) s.desc.blend = gf::BlendMode::Multiply;
        else if (blend == QLatin1String("screen")) s.desc.blend = gf::BlendMode::Screen;
        else if (blend == QLatin1String("night")) s.desc.blend = gf::BlendMode::Night;
        if (o.value(QStringLiteral("encoding")).toString() == QLatin1String("terrain-rgb"))
            s.encoding = gf::HeightEncoding::terrainRgb();
        if (s.url.isEmpty() && o.contains(QStringLiteral("files"))) {
            locals.push_back(o);   // traitées après les sources en ligne
            continue;
        }
        if (s.url.isEmpty()) {
            error = QStringLiteral("%1 : couche sans « url » ni « files »").arg(path);
            return {};
        }
        int& count = relief ? elevation : imagery;
        const int limit = relief ? 1 : gf::GlobeRenderer::kMaxImagery;
        if (++count > limit) {
            error = QStringLiteral("%1 : au plus 1 couche de relief et %2 d'imagerie").arg(path).arg(gf::GlobeRenderer::kMaxImagery);
            return {};
        }
        out.push_back(s);
    }
    for (const QJsonObject& o : std::as_const(locals)) {
        const bool relief = o.value(QStringLiteral("type")).toString() == QLatin1String("elevation");
        gf::RasterOptions options;
        options.epsg = o.value(QStringLiteral("epsg")).toInt(0);
        options.hasNodata = o.contains(QStringLiteral("nodata"));
        options.nodata = o.value(QStringLiteral("nodata")).toDouble(0);
        const int index = addLocalFiles(out, relief ? gf::LayerType::Elevation : gf::LayerType::Imagery,
            expandFiles(o.value(QStringLiteral("files")), base), o.value(QStringLiteral("name")).toString(), options,
            float(o.value(QStringLiteral("feather")).toDouble(relief ? 32 : 8)),
            float(o.value(QStringLiteral("heightOffset")).toDouble(0)), warnings);
        if (index < 0) continue;
        LayerSource& s = out[index];
        s.desc.visible = o.value(QStringLiteral("visible")).toBool(true) || relief;
        if (!relief) s.desc.opacity = float(qBound(0.0, o.value(QStringLiteral("opacity")).toDouble(1.0), 1.0));
        const QString credit = o.value(QStringLiteral("attribution")).toString();
        if (!credit.isEmpty()) s.attribution += (s.attribution.isEmpty() ? QString() : QStringLiteral("  |  ")) + credit;
    }
    if (out.isEmpty()) error = QStringLiteral("%1 : aucune couche").arg(path);
    return out;
}
