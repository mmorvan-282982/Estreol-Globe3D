/**
 * @file
 * @brief Implémentation du catalogue de couches.
 */
#include "LayerCatalog.h"
#include <QCoreApplication>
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
        else if (type == gf::LayerType::Elevation && index < 0) index = i;
    }
    if (type == gf::LayerType::Imagery && imagery >= gf::GlobeRenderer::kMaxImagery) {
        warnings << QCoreApplication::translate("LayerCatalog", "Au plus %1 couches d'imagerie").arg(gf::GlobeRenderer::kMaxImagery);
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
        s.desc.photo = type == gf::LayerType::Imagery;   // une orthophoto locale compte dans le choix de la meilleure résolution
        // Avant les lumières nocturnes ou après, peu importe : elles n'utilisent pas l'albédo.
        sources.push_back(s);
        index = int(sources.size()) - 1;
    }
    // Le relief local complète tous les reliefs mondiaux : il reste présent quand on en change.
    for (int i = 0; i < int(sources.size()); ++i) {
        if (i != index && (type != gf::LayerType::Elevation || sources.at(i).desc.type != type)) continue;
        sources[i].local = local;
        sources[i].desc.local = local->coverage();
    }
    return index;
}

namespace {
/**
 * @brief Couche d'eau.
 *
 * @details Reprend le nom, l'opacité et l'affichage demandés. La couche ne télécharge rien : son étendue vient du relief,
 * partout où il est négatif.
 *
 * @param desc description lue dans le catalogue, éventuellement vide
 * @return la source à ajouter
 */
LayerSource waterSource(gf::LayerDesc desc) {
    LayerSource s;
    s.desc = std::move(desc);
    if (s.desc.name.isEmpty()) s.desc.name = QStringLiteral("Mers et océans");
    s.desc.type = gf::LayerType::Water;
    s.desc.minLevel = s.desc.maxLevel = 0;
    return s;
}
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
 * @brief Rattache les reliefs fins cochés à chaque relief mondial.
 *
 * @details Un relief fin n'est pas affiché seul : le chargeur le fond dans la tuile du relief mondial. Celui-ci annonce donc ses
 * emprises, comme pour des fichiers locaux, afin que le terrain soit subdivisé là où l'altitude fine existe. L'ordre du
 * catalogue est conservé : le dernier passe au-dessus.
 *
 * @param[in,out] sources couches du catalogue
 */
void linkDetails(QList<LayerSource>& sources) {
    QList<ReliefDetail> details;
    // Un relief de surface contient des arbres et des bâtiments que le moteur dessine mieux : ils en seront ôtés si leurs couches sont affichées.
    bool buildings = false;
    for (const LayerSource& s : std::as_const(sources)) buildings |= s.desc.visible && s.desc.type == gf::LayerType::Buildings;
    const auto plantsFor = [&](const gf::Coverage& a) {   // végétation mesurée au LiDAR qui couvre le milieu du relief
        const double x = (a.x0 + a.x1) / 2, y = (a.y0 + a.y1) / 2;
        for (int i = 0; i < int(sources.size()); ++i) {
            const LayerSource& s = sources.at(i);
            const gf::Coverage& b = s.desc.area;
            if (s.desc.visible && s.desc.type == gf::LayerType::Vegetation && !s.canopyUrl.isEmpty() && x >= b.x0 && x <= b.x1 && y >= b.y0 && y <= b.y1) return i;
        }
        return -1;
    };
    for (int i = 0; i < int(sources.size()); ++i) {
        const LayerSource& s = sources.at(i);
        if (s.desc.type != gf::LayerType::Detail || !s.desc.visible) continue;
        ReliefDetail d;
        d.layer = i;
        d.url = s.url;
        d.area = s.desc.area;
        d.area.minLevel = s.desc.minLevel;
        d.area.maxLevel = s.desc.maxLevel;
        d.surface = s.surface;
        d.format = s.heightFormat;
        const int plants = s.surface ? plantsFor(s.desc.area) : -1;
        if (plants >= 0) { d.groundUrl = s.groundUrl; d.plants = plants; d.remove = gf::VegetationMesh::Trees | (buildings ? int(gf::VegetationMesh::Roofs) : 0); }
        details.append(d);
    }
    for (LayerSource& s : sources) {
        if (s.desc.type != gf::LayerType::Elevation) continue;
        s.desc.local = s.local ? s.local->coverage() : QList<gf::Coverage>();
        s.details = details;
        for (const ReliefDetail& d : std::as_const(s.details)) s.desc.local.append(d.area);
    }
}

/**
 * @brief Lit un catalogue JSON.
 *
 * @details Analyse le JSON et contrôle chaque couche : type, niveaux, opacité, mode de fusion et codage. Les
 * couches locales sont mises de côté et ajoutées à la fin, pour que le relief local trouve la source mondiale sur
 * laquelle se fondre. Seul un JSON illisible interrompt la lecture : une couche refusée ne donne qu'un
 * avertissement, sans priver des autres.
 *
 * @param path chemin du catalogue
 * @param[out] error raison de l'échec
 * @param[in,out] warnings reçoit les couches et fichiers ignorés
 * @return les couches, ou une liste vide en cas d'échec
 */
QList<LayerSource> loadCatalog(const QString& path, QString& error, QStringList& warnings) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = QCoreApplication::translate("LayerCatalog", "Lecture impossible : %1").arg(path);
        return {};
    }
    QJsonParseError parse;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parse);
    if (parse.error != QJsonParseError::NoError) {
        error = QCoreApplication::translate("LayerCatalog", "%1 : %2 (position %3)").arg(path, parse.errorString()).arg(parse.offset);
        return {};
    }
    QList<LayerSource> out;
    int imagery = 0, elevation = 0;
    bool hasWater = false;
    const QJsonArray layers = doc.object().value(QStringLiteral("layers")).toArray();
    const QDir base = QFileInfo(path).absoluteDir();
    QList<QJsonObject> locals;
    for (const QJsonValue& value : layers) {
        const QJsonObject o = value.toObject();
        LayerSource s;
        // Un catalogue plus récent que le programme : le dire clairement, au lieu de prendre la couche pour une image sans adresse.
        static const QStringList kTypes = {QString(), QStringLiteral("imagery"), QStringLiteral("elevation"), QStringLiteral("detail"), QStringLiteral("buildings"), QStringLiteral("vegetation"), QStringLiteral("rivers"), QStringLiteral("roads"), QStringLiteral("water")};
        if (!kTypes.contains(o.value(QStringLiteral("type")).toString())) {
            warnings << QCoreApplication::translate("LayerCatalog", "« %1 » : type « %2 » inconnu de cette version. Le programme est plus ancien que son catalogue : recompilez tout.").arg(o.value(QStringLiteral("name")).toString(), o.value(QStringLiteral("type")).toString());
            continue;
        }
        const bool water = o.value(QStringLiteral("type")).toString() == QLatin1String("water");
        s.url = o.value(QStringLiteral("url")).toString();
        s.attribution = o.value(QStringLiteral("attribution")).toString();
        s.desc.name = o.value(QStringLiteral("name")).toString();
        const bool relief = o.value(QStringLiteral("type")).toString() == QLatin1String("elevation");
        const bool detail = o.value(QStringLiteral("type")).toString() == QLatin1String("detail");
        const bool buildings = o.value(QStringLiteral("type")).toString() == QLatin1String("buildings");
        const bool plants = o.value(QStringLiteral("type")).toString() == QLatin1String("vegetation");
        const bool roads = o.value(QStringLiteral("type")).toString() == QLatin1String("roads");
        const bool rivers = roads || o.value(QStringLiteral("type")).toString() == QLatin1String("rivers");   // même source, dessinée ici
        s.desc.type = roads ? gf::LayerType::Roads : rivers ? gf::LayerType::Rivers : plants ? gf::LayerType::Vegetation : relief ? gf::LayerType::Elevation : detail ? gf::LayerType::Detail
                    : buildings ? gf::LayerType::Buildings : gf::LayerType::Imagery;
        s.surface = o.value(QStringLiteral("surface")).toBool(false);
        s.groundUrl = o.value(QStringLiteral("groundUrl")).toString();
        s.lidarUrl = o.value(QStringLiteral("lidarUrl")).toString();
        s.lidarSurface = o.value(QStringLiteral("lidarSurface")).toBool(false);
        const QString heights = o.value(QStringLiteral("heightFormat")).toString();
        s.heightFormat = heights == QLatin1String("tiff") ? gf::HeightFormat::Tiff : heights == QLatin1String("gsi-png") ? gf::HeightFormat::GsiPng : gf::HeightFormat::Raw32;
        s.desc.minLevel = qBound(0, o.value(QStringLiteral("minLevel")).toInt(0), 19);
        s.desc.maxLevel = qBound(s.desc.minLevel, o.value(QStringLiteral("maxLevel")).toInt(8), 19);
        s.desc.opacity = float(qBound(0.0, o.value(QStringLiteral("opacity")).toDouble(1.0), 1.0));
        s.desc.heightMin = float(o.value(QStringLiteral("heightMin")).toDouble(-20000));
        s.desc.heightMax = float(o.value(QStringLiteral("heightMax")).toDouble(20000));
        s.desc.visible = o.value(QStringLiteral("visible")).toBool(true);
        s.desc.photo = o.value(QStringLiteral("photo")).toBool(false);
        s.desc.resolution = float(qBound(0.0, o.value(QStringLiteral("resolution")).toDouble(0), 100000.0));
        s.blackIsTransparent = o.value(QStringLiteral("blackIsTransparent")).toBool(false);
        s.whiteIsTransparent = o.value(QStringLiteral("whiteIsTransparent")).toBool(false);
        if (rivers) s.tileJson = o.value(QStringLiteral("tileJson")).toString();
        if (plants) {
            const auto name = [&o](const QString& key) { return o.value(key).toString().toUtf8(); };
            s.tileJson = o.value(QStringLiteral("tileJson")).toString();
            s.desc.tileLevel = qBound(gf::kBuildingCell - 2, o.value(QStringLiteral("tileLevel")).toInt(gf::kBuildingCell), gf::kBuildingCell);
            s.plants.layer = name(QStringLiteral("vectorLayer"));
            s.plants.nature = name(QStringLiteral("natureField"));
            s.plants.detail = name(QStringLiteral("detailField"));
            s.plants.buildings = name(QStringLiteral("buildingLayer"));
            s.plants.water = name(QStringLiteral("waterLayer"));
            s.canopyUrl = o.value(QStringLiteral("canopyUrl")).toString();
            s.infraredUrl = o.value(QStringLiteral("infraredUrl")).toString();
            s.colorUrl = o.value(QStringLiteral("colorUrl")).toString();
            s.standsUrl = o.value(QStringLiteral("standsUrl")).toString();
            s.canopyGroundUrl = o.value(QStringLiteral("canopyGroundUrl")).toString();
            s.cropsUrl = o.value(QStringLiteral("cropsUrl")).toString();
            s.colorZoom = qBound(0, o.value(QStringLiteral("colorZoom")).toInt(0), 3);
        }
        if (buildings) {
            const auto name = [&o](const QString& key) { return o.value(key).toString().toUtf8(); };
            s.tileJson = o.value(QStringLiteral("tileJson")).toString();
            s.desc.tileLevel = qBound(gf::kBuildingCell - 2, o.value(QStringLiteral("tileLevel")).toInt(gf::kBuildingCell), gf::kBuildingCell);
            s.schema.layer = name(QStringLiteral("vectorLayer"));
            s.schema.height = name(QStringLiteral("heightField"));
            s.schema.minHeight = name(QStringLiteral("minHeightField"));
            s.schema.floors = name(QStringLiteral("floorsField"));
            s.schema.hidden = name(QStringLiteral("hiddenField"));
            s.schema.usage = name(QStringLiteral("usageField"));
            s.schema.nature = name(QStringLiteral("natureField"));
            s.schema.walls = name(QStringLiteral("wallField"));
            s.schema.roofs = name(QStringLiteral("roofField"));
            s.schema.year = name(QStringLiteral("yearField"));
            s.schema.color = name(QStringLiteral("colorField"));
            s.landmarkSearch = o.value(QStringLiteral("landmarkSearch")).toBool(false);
        }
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
        if (o.value(QStringLiteral("encoding")).toString() == QLatin1String("bil16")) s.encoding = gf::HeightEncoding::bil16();
        if (s.url.isEmpty() && o.contains(QStringLiteral("files"))) {
            locals.push_back(o);   // traitées après les sources en ligne
            continue;
        }
        if (water) {   // calculée par les shaders : ni adresse ni fichier
            if (!hasWater) out.push_back(waterSource(s.desc));
            hasWater = true;
            continue;
        }
        if (s.url.isEmpty() && s.tileJson.isEmpty()) {
            warnings << QCoreApplication::translate("LayerCatalog", "« %1 » : ni « url » ni « files »").arg(s.desc.name);
            continue;
        }
        if (detail || buildings || plants || rivers) {
            out.push_back(s);
            continue;
        }
        int& count = relief ? elevation : imagery;
        const int limit = relief ? 20 : gf::GlobeRenderer::kMaxImagery;
        if (++count > limit) {
            warnings << QCoreApplication::translate("LayerCatalog", "« %1 » : au plus %2 couches de ce type").arg(s.desc.name).arg(limit);
            continue;
        }
        out.push_back(s);
    }
    if (!hasWater) out.push_back(waterSource({}));   // proposée avec tous les catalogues, au-dessus des images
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
    if (out.isEmpty()) error = QCoreApplication::translate("LayerCatalog", "%1 : aucune couche").arg(path);
    return out;
}
