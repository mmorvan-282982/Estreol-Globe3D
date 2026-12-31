/**
 * @file
 * @brief Implémentation du client de photos de rue.
 *
 * Services : catalogue fédéré de Panoramax, https://api.panoramax.xyz, interrogé selon la norme STAC ; Wikimedia Commons, https://commons.wikimedia.org,
 * par l'interface de MediaWiki. Aucune clé n'est nécessaire.
 */
#include "StreetPhotos.h"
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkDiskCache>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrlQuery>
#include <algorithm>
#include <utility>

StreetPhotos::StreetPhotos(std::function<void(gf::TilePayload&&)> sink, QObject* parent) : QObject(parent), m_sink(std::move(sink)) {
    auto* cache = new QNetworkDiskCache(&m_net);
    cache->setCacheDirectory(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/panoramax"));
    cache->setMaximumCacheSize(qint64(512) << 20);
    m_net.setCache(cache);
    m_pool.setMaxThreadCount(1);
}

StreetPhotos::~StreetPhotos() {
    const auto replies = m_net.findChildren<QNetworkReply*>();
    for (QNetworkReply* r : replies) r->disconnect(this);
    m_pool.clear();
    m_pool.waitForDone();
}

void StreetPhotos::clear() {
    ++m_generation;
    m_tiles.clear();
    m_asked.clear();
    m_busy = false;
    if (!m_credits.isEmpty()) { m_credits.clear(); emit creditsChanged(); }
}

/**
 * @brief Enregistre les bâtiments d'une tuile qui vient d'être décodée.
 *
 * @details Une tuile rechargée après avoir quitté le cache du moteur retrouve aussitôt ses améliorations, sans nouvelle recherche.
 */
void StreetPhotos::addTile(const gf::TileKey& key, const QSharedPointer<gf::BuildingMesh>& mesh) {
    for (Tile& t : m_tiles) {
        if (!(t.key == key)) continue;
        if (!t.fixes.isEmpty()) deliver(t);
        return;
    }
    if (m_tiles.size() >= kTiles) {
        const gf::TileId gone = m_tiles.first().key.id;
        m_tiles.removeFirst();
        const QSet<gf::TileId> asked = m_asked;   // ses carrés pourront être cherchés de nouveau
        for (const gf::TileId& c : asked)
            if (c.ancestor(gone.z) == gone) m_asked.remove(c);
    }
    Tile t;
    t.key = key;
    t.mesh = mesh;
    m_tiles.append(t);
}

int StreetPhotos::tileFor(const gf::TileId& cell) const {
    int best = -1;
    for (int i = 0; i < int(m_tiles.size()); ++i) {
        const Tile& t = m_tiles.at(i);
        // Si deux sources couvrent l'endroit, le moteur montre la première du catalogue.
        if (cell.ancestor(t.key.id.z) == t.key.id && (best < 0 || t.key.source < m_tiles.at(best).key.source)) best = i;
    }
    return best;
}

/**
 * @brief Cherche des photos autour du point visé s'il est assez proche.
 *
 * @details Un seul carré à la fois : celui du point visé d'abord, puis ses voisins. Rien n'est demandé deux fois.
 */
void StreetPhotos::update(const gf::Camera& camera) {
    if (!m_enabled || m_busy || m_tiles.isEmpty() || camera.range > kRange) return;
    const gf::TileId here{kCell, int(gf::lonToTile(camera.lon, kCell)), int(gf::latToTile(camera.lat, kCell))};
    for (const int k : {4, 1, 3, 5, 7, 0, 2, 6, 8}) {
        const gf::TileId cell{kCell, here.x + k % 3 - 1, here.y + k / 3 - 1};
        if (m_asked.contains(cell) || tileFor(cell) < 0) continue;
        search(cell);
        return;
    }
}

QNetworkReply* StreetPhotos::get(const QUrl& url) {
    QNetworkRequest request{url};
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("EstreolGlobe3D/0.17 (open source, Qt)"));
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, m_offline ? QNetworkRequest::AlwaysCache : QNetworkRequest::PreferCache);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(20000);
    return m_net.get(request);
}

void StreetPhotos::search(const gf::TileId& cell) {
    m_asked.insert(cell);
    m_busy = true;
    const auto job = QSharedPointer<Job>::create();
    job->cell = cell;
    job->generation = m_generation;
    const double margin = 0.15;   // une photo prise juste à côté voit aussi les façades du carré
    const auto degrees = [](double rad) { return QString::number(rad / gf::kDeg, 'f', 6); };
    QUrl url(QStringLiteral("https://api.panoramax.xyz/api/search"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("bbox"), QStringList{degrees(gf::tileLon(cell.x - margin, cell.z)), degrees(gf::tileLat(cell.y + 1 + margin, cell.z)),
                                                           degrees(gf::tileLon(cell.x + 1 + margin, cell.z)), degrees(gf::tileLat(cell.y - margin, cell.z))}.join(QStringLiteral(",")));
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("100"));
    url.setQuery(query);
    QNetworkReply* reply = get(url);
    connect(reply, &QNetworkReply::finished, this, [this, reply, job] {
        reply->deleteLater();
        if (job->generation != m_generation) return;
        const int at = tileFor(job->cell);
        if (reply->error() == QNetworkReply::NoError && at >= 0) job->photos = parse(reply->readAll(), *m_tiles.at(at).mesh) + job->photos;
        searched(job);
    });
    job->left = 2;
    searchCommons(job);
}

void StreetPhotos::searched(const QSharedPointer<Job>& job) {
    if (--job->left > 0) return;
    if (job->photos.isEmpty()) { m_busy = false; return; }   // pas de photo ici, ou services absents : la carte reste telle quelle
    download(job);
}

/**
 * @details Deux requêtes : les photos prises autour du carré, avec leur licence et leur focale, puis leurs données structurées, seules à donner l'azimut quand
 * l'appareil ne l'a pas écrit dans le fichier.
 */
void StreetPhotos::searchCommons(const QSharedPointer<Job>& job) {
    const gf::TileId c = job->cell;
    const double lat = gf::tileLat(c.y + 0.5, c.z), lon = gf::tileLon(c.x + 0.5, c.z);
    QUrl url(QStringLiteral("https://commons.wikimedia.org/w/api.php"));
    QUrlQuery q;
    const auto add = [](QUrlQuery& query, const char* key, const QString& value) { query.addQueryItem(QString::fromLatin1(key), value); };
    add(q, "action", QStringLiteral("query"));
    add(q, "format", QStringLiteral("json"));
    add(q, "generator", QStringLiteral("geosearch"));
    add(q, "ggsnamespace", QStringLiteral("6"));   // fichiers ; la position principale d'un fichier est celle de l'appareil
    add(q, "ggsradius", QStringLiteral("500"));
    add(q, "ggscoord", QStringLiteral("%1|%2").arg(lat / gf::kDeg, 0, 'f', 6).arg(lon / gf::kDeg, 0, 'f', 6));
    add(q, "ggslimit", QStringLiteral("50"));
    add(q, "prop", QStringLiteral("coordinates|imageinfo"));
    add(q, "colimit", QStringLiteral("50"));
    add(q, "iiprop", QStringLiteral("url|size|mime|metadata|extmetadata"));
    add(q, "iiextmetadatafilter", QStringLiteral("LicenseShortName|Artist"));
    add(q, "iiurlwidth", QStringLiteral("1920"));
    url.setQuery(q);
    QNetworkReply* reply = get(url);
    connect(reply, &QNetworkReply::finished, this, [this, reply, job, url, add] {
        reply->deleteLater();
        if (job->generation != m_generation) return;
        if (reply->error() == QNetworkReply::NoError) job->commons = reply->readAll();
        QStringList ids;
        const QJsonObject pages = QJsonDocument::fromJson(job->commons).object().value(QStringLiteral("query")).toObject().value(QStringLiteral("pages")).toObject();
        for (const QString& id : pages.keys())
            if (id.toLongLong() > 0 && ids.size() < 50) ids.append(QStringLiteral("M") + id);
        if (ids.isEmpty()) { searched(job); return; }
        QUrl more = url;
        QUrlQuery q;
        add(q, "action", QStringLiteral("wbgetentities"));
        add(q, "format", QStringLiteral("json"));
        add(q, "ids", ids.join(QStringLiteral("|")));
        more.setQuery(q);
        QNetworkReply* facts = get(more);
        connect(facts, &QNetworkReply::finished, this, [this, facts, job] {
            facts->deleteLater();
            if (job->generation != m_generation) return;
            const int at = tileFor(job->cell);
            const QByteArray entities = facts->error() == QNetworkReply::NoError ? facts->readAll() : QByteArray();   // en leur absence, l'azimut du fichier peut suffire
            if (at >= 0) job->photos += parseCommons(job->commons, entities, *m_tiles.at(at).mesh);
            searched(job);
        });
    });
}

/**
 * @details Azimut, du plus sûr au moins sûr : celui des données structurées (P7787, qualificatif de la position P1259), celui que l'appareil a écrit dans le
 * fichier, puis la direction du lieu représenté (P9149). Une photo sans focale ou sans azimut est ignorée : l'orienter serait deviner.
 */
QList<StreetPhotos::Found> StreetPhotos::parseCommons(const QByteArray& json, const QByteArray& facts, const gf::BuildingMesh& mesh) {
    QList<Found> all, out;
    const QJsonObject pages = QJsonDocument::fromJson(json).object().value(QStringLiteral("query")).toObject().value(QStringLiteral("pages")).toObject();
    const QJsonObject entities = QJsonDocument::fromJson(facts).object().value(QStringLiteral("entities")).toObject();
    const auto rational = [](const QJsonValue& v) {   // « 225/1 », « 225.5 » ou un nombre
        const QStringList parts = v.toVariant().toString().split(QLatin1Char('/'));
        const double under = parts.size() > 1 ? parts.at(1).toDouble() : 1;
        return under != 0 ? parts.at(0).toDouble() / under : 0.0;
    };
    for (const QString& id : pages.keys()) {
        const QJsonObject page = pages.value(id).toObject();
        const QJsonArray imageInfo = page.value(QStringLiteral("imageinfo")).toArray(), coordinates = page.value(QStringLiteral("coordinates")).toArray();
        if (imageInfo.isEmpty() || coordinates.isEmpty()) continue;
        const QJsonObject info = imageInfo.first().toObject(), at = coordinates.first().toObject();
        const QJsonObject extra = info.value(QStringLiteral("extmetadata")).toObject();
        const auto field = [&](const QString& name) { return extra.value(name).toObject().value(QStringLiteral("value")).toString(); };
        const QString licence = field(QStringLiteral("LicenseShortName")), url = info.value(QStringLiteral("thumburl")).toString();
        if (info.value(QStringLiteral("mime")).toString() != QLatin1String("image/jpeg") || !url.startsWith(QLatin1String("https://")) || !isOpen(licence) ||
            !at.value(QStringLiteral("lat")).isDouble() || !at.value(QStringLiteral("lon")).isDouble()) continue;
        double focal = 0, heading = -1, error = 25;
        for (const QJsonValue& v : info.value(QStringLiteral("metadata")).toArray()) {
            const QJsonObject m = v.toObject();
            const QString name = m.value(QStringLiteral("name")).toString();
            if (name == QLatin1String("FocalLengthIn35mmFilm")) focal = rational(m.value(QStringLiteral("value")));
            if (name == QLatin1String("GPSImgDirection")) { heading = rational(m.value(QStringLiteral("value"))); error = 8; }
        }
        const QJsonObject statements = entities.value(QStringLiteral("M") + id).toObject().value(QStringLiteral("statements")).toObject();
        const auto valueOf = [](const QJsonObject& snak) { return snak.value(QStringLiteral("datavalue")).toObject().value(QStringLiteral("value")).toObject(); };
        double cameraLat = at.value(QStringLiteral("lat")).toDouble(), cameraLon = at.value(QStringLiteral("lon")).toDouble();
        bool hasViewpoint = false;
        double viewpointHeading = -1;
        for (const QJsonValue& value : statements.value(QStringLiteral("P1259")).toArray()) {
            const QJsonObject statement = value.toObject();
            const QJsonObject point = valueOf(statement.value(QStringLiteral("mainsnak")).toObject());
            if (!hasViewpoint && point.value(QStringLiteral("latitude")).isDouble() && point.value(QStringLiteral("longitude")).isDouble()) {
                cameraLat = point.value(QStringLiteral("latitude")).toDouble();
                cameraLon = point.value(QStringLiteral("longitude")).toDouble();
                hasViewpoint = true;
            }
            const QJsonArray directions = statement.value(QStringLiteral("qualifiers")).toObject().value(QStringLiteral("P7787")).toArray();
            if (viewpointHeading < 0 && !directions.isEmpty()) {
                bool ok = false;
                const double heading = valueOf(directions.first().toObject()).value(QStringLiteral("amount")).toString().toDouble(&ok);
                if (ok) viewpointHeading = heading;
            }
        }
        const bool hasViewpointHeading = viewpointHeading >= 0 && viewpointHeading <= 360;
        if (hasViewpointHeading) { heading = viewpointHeading; error = 12; }
        Found f;
        gf::localPosition(mesh, qBound(-85.0, cameraLat, 85.0) * gf::kDeg, qBound(-180.0, cameraLon, 180.0) * gf::kDeg, f.photo.east, f.photo.north);
        if (heading < 0) {
            const QJsonObject place = valueOf(statements.value(QStringLiteral("P9149")).toArray().at(0).toObject().value(QStringLiteral("mainsnak")).toObject());
            if (place.value(QStringLiteral("latitude")).isDouble()) {
                double e = 0, n = 0;
                gf::localPosition(mesh, qBound(-85.0, place.value(QStringLiteral("latitude")).toDouble(), 85.0) * gf::kDeg, qBound(-180.0, place.value(QStringLiteral("longitude")).toDouble(), 180.0) * gf::kDeg, e, n);
                e -= f.photo.east;
                n -= f.photo.north;
                if (qHypot(e, n) > 15) { heading = std::fmod(qAtan2(e, n) / gf::kDeg + 360, 360.0); error = 30; }
            }
        }
        const double width = info.value(QStringLiteral("width")).toDouble(), height = info.value(QStringLiteral("height")).toDouble();
        if (!(focal >= 12 && focal <= 120) || heading < 0 || heading > 360 || width < 1000 || height < 700 || width > 2.2 * height) continue;   // un panorama assemblé n'a pas la géométrie d'une photo
        f.photo.azimuth = heading * gf::kDeg;
        f.photo.fieldOfView = 2 * qAtan(43.27 / 2 * width / qHypot(width, height) / focal);   // la focale équivalente se rapporte à la diagonale du 24 × 36
        f.photo.cameraHeight = 1.6;
        f.photo.accuracy = hasViewpoint ? 4 : 8;
        f.photo.rough = true;
        f.photo.headingError = error * gf::kDeg;
        f.url = url;
        f.priority = 100 - error - f.photo.accuracy + (hasViewpoint ? 30 : 0) +
                     (hasViewpointHeading ? 15 : 0) + qMin(10.0, qSqrt(width * height) / 1000.0);
        QString author = field(QStringLiteral("Artist"));
        author.remove(QRegularExpression(QStringLiteral("<[^>]*>")));
        f.credit = QStringLiteral("Photo : « %1 », %2, Wikimedia Commons (%3)").arg(page.value(QStringLiteral("title")).toString().section(QLatin1Char(':'), 1).left(80),
                                                                                  author.simplified().isEmpty() ? QStringLiteral("auteur inconnu") : author.simplified().left(60), licence);
        all.append(f);
    }
    std::stable_sort(all.begin(), all.end(), [](const Found& a, const Found& b) { return a.priority > b.priority; });
    for (const Found& f : std::as_const(all)) {   // deux vues voisines dans la même direction se répètent
        bool crowded = false;
        for (const Found& k : std::as_const(out)) crowded |= qHypot(k.photo.east - f.photo.east, k.photo.north - f.photo.north) < 6 && qFabs(std::remainder(k.photo.azimuth - f.photo.azimuth, 2 * gf::kPi)) < 0.4;
        if (!crowded) out.append(f);
        if (out.size() == kViews) break;
    }
    return out;
}

bool StreetPhotos::isOpen(const QString& licence) {
    const QString l = licence.toLower().replace(QLatin1Char(' '), QLatin1Char('-'));   // « CC BY-SA 4.0 » ou « CC-BY-SA-4.0 »
    const QStringList parts = l.split(QLatin1Char('-'));
    if (parts.contains(QStringLiteral("nc")) || parts.contains(QStringLiteral("nd"))) return false;
    return l.startsWith(QStringLiteral("etalab")) || l.startsWith(QStringLiteral("cc-by")) || l.startsWith(QStringLiteral("cc0")) || l == QLatin1String("public-domain");
}

/**
 * @brief Lit la réponse du service.
 *
 * @details La réponse vient du réseau : chaque champ est contrôlé et borné, et seules les adresses chiffrées sont acceptées. Les photos sont
 * ensuite espacées : deux photos prises au même endroit n'apportent presque rien de plus qu'une seule.
 */
QList<StreetPhotos::Found> StreetPhotos::parse(const QByteArray& json, const gf::BuildingMesh& mesh) {
    QList<Found> all;
    for (const QJsonValue& value : QJsonDocument::fromJson(json).object().value(QStringLiteral("features")).toArray()) {
        const QJsonObject o = value.toObject(), p = o.value(QStringLiteral("properties")).toObject();
        const QJsonArray at = o.value(QStringLiteral("geometry")).toObject().value(QStringLiteral("coordinates")).toArray();
        const QJsonObject optics = p.value(QStringLiteral("pers:interior_orientation")).toObject();
        const QJsonObject assets = o.value(QStringLiteral("assets")).toObject();
        QString url = assets.value(QStringLiteral("sd")).toObject().value(QStringLiteral("href")).toString();   // environ 2048 pixels de large
        for (const QString& name : assets.keys())   // autre nom chez un service compatible : l'image marquée « visual »
            if (url.isEmpty() && assets.value(name).toObject().value(QStringLiteral("roles")).toArray().contains(QStringLiteral("visual")))
                url = assets.value(name).toObject().value(QStringLiteral("href")).toString();
        const QString licence = p.value(QStringLiteral("license")).toString(o.value(QStringLiteral("license")).toString());
        const double field = optics.value(QStringLiteral("field_of_view")).toDouble(0);
        if (at.size() < 2 || !url.startsWith(QLatin1String("https://")) || !isOpen(licence) || !p.value(QStringLiteral("view:azimuth")).isDouble()) continue;
        if (!(field == 360 || (field >= 20 && field <= 140))) continue;
        Found f;
        gf::localPosition(mesh, qBound(-85.0, at.at(1).toDouble(), 85.0) * gf::kDeg, qBound(-180.0, at.at(0).toDouble(), 180.0) * gf::kDeg, f.photo.east, f.photo.north);
        f.photo.azimuth = p.value(QStringLiteral("view:azimuth")).toDouble() * gf::kDeg;
        f.photo.panorama = field == 360;
        f.photo.fieldOfView = field * gf::kDeg;
        if (!f.photo.panorama) {
            f.photo.pitch = qBound(-45.0, p.value(QStringLiteral("pers:pitch")).toDouble(0), 45.0) * gf::kDeg;
            f.photo.roll = qBound(-45.0, p.value(QStringLiteral("pers:roll")).toDouble(0), 45.0) * gf::kDeg;
        }
        f.photo.accuracy = qBound(0.5, p.value(QStringLiteral("quality:horizontal_accuracy")).toDouble(4), 15.0);
        f.url = url;
        const QString author = p.value(QStringLiteral("geovisio:producer")).toString().simplified().left(60);
        f.credit = QStringLiteral("Photos de rue : Panoramax, %1 (%2)").arg(author.isEmpty() ? QStringLiteral("auteur inconnu") : author, licence);
        all.append(f);
    }
    // Les vues à 360° et les positions précises d'abord, puis un espacement d'au moins 8 m.
    std::stable_sort(all.begin(), all.end(), [](const Found& a, const Found& b) { return a.photo.panorama != b.photo.panorama ? a.photo.panorama : a.photo.accuracy < b.photo.accuracy; });
    QList<Found> out;
    for (const Found& f : std::as_const(all)) {
        bool crowded = false;
        for (const Found& k : std::as_const(out)) crowded |= qHypot(k.photo.east - f.photo.east, k.photo.north - f.photo.north) < 8;
        if (!crowded) out.append(f);
        if (out.size() == kPhotos) break;
    }
    return out;
}

void StreetPhotos::download(const QSharedPointer<Job>& job) {
    job->left = int(job->photos.size());
    for (int i = 0; i < int(job->photos.size()); ++i) {
        QNetworkReply* reply = get(QUrl(job->photos.at(i).url));
        connect(reply, &QNetworkReply::finished, this, [this, reply, job, i] {
            reply->deleteLater();
            if (job->generation != m_generation) return;
            if (reply->error() == QNetworkReply::NoError) job->photos[i].photo.rgb = reply->readAll();   // encore compressée : décodée dans l'autre thread
            if (--job->left == 0) analyse(job);
        });
    }
}

void StreetPhotos::analyse(const QSharedPointer<Job>& job) {
    const int at = tileFor(job->cell);
    if (at < 0) { m_busy = false; return; }
    const QSharedPointer<gf::BuildingMesh> mesh = m_tiles.at(at).mesh;
    m_pool.start([this, job, mesh] {
        QList<gf::StreetPhoto> photos;
        for (Found& f : job->photos) {
            gf::StreetPhoto p = f.photo;
            QImage image = QImage::fromData(p.rgb);
            f.photo.rgb = {};
            p.rgb = {};
            if (!image.isNull()) {
                if (image.width() > 2048) image = image.scaledToWidth(2048, Qt::SmoothTransformation);
                image = image.convertToFormat(QImage::Format_RGB888);
                p.width = image.width();
                p.height = image.height();
                for (int y = 0; y < p.height; ++y) p.rgb.append(reinterpret_cast<const char*>(image.constScanLine(y)), qsizetype(p.width) * 3);
            }
            photos.append(p);   // une photo illisible garde sa place : les numéros du résultat restent justes
        }
        const gf::StreetResult result = gf::analyseStreet(*mesh, photos);
        QMetaObject::invokeMethod(this, [this, job, result] {
            if (job->generation == m_generation) merge(job, result);
        }, Qt::QueuedConnection);
    });
}

/**
 * @brief Ajoute un résultat à la tuile et la remet au moteur.
 *
 * @details Un bâtiment vu depuis deux carrés garde la hauteur la plus sûre. Ses photos de murs s'ajoutent, une par mur.
 */
void StreetPhotos::merge(const QSharedPointer<Job>& job, const gf::StreetResult& result) {
    m_busy = false;
    const int at = tileFor(job->cell);
    if (at < 0 || result.fixes.isEmpty()) { emit refined(); return; }
    Tile& tile = m_tiles[at];
    QHash<int, double> sigma;
    for (const gf::StreetResult::Estimate& e : result.estimates) sigma.insert(e.building, e.sigma);
    for (gf::BuildingFix fix : result.fixes) {
        QList<gf::BuildingFix::Photo> photos;
        for (const gf::BuildingFix::Photo& p : std::as_const(fix.photos)) {
            if (tile.facades.size() >= kTileFacades) break;
            photos.append({p.wall, int(tile.facades.size())});
            tile.facades.append(result.facades.at(p.image));
        }
        const double fresh = sigma.value(fix.building, 1e9);
        if (tile.fixes.contains(fix.building)) {
            const gf::BuildingFix old = tile.fixes.value(fix.building);
            if (tile.sigma.value(fix.building, 1e9) <= fresh) { fix.top = old.top; fix.ridge = old.ridge; fix.gable = old.gable; }
            for (const gf::BuildingFix::Photo& p : old.photos) {
                bool known = false;
                for (const gf::BuildingFix::Photo& q : std::as_const(photos)) known |= q.wall == p.wall;
                if (!known) photos.append(p);
            }
        }
        tile.sigma[fix.building] = qMin(fresh, tile.sigma.value(fix.building, 1e9));
        fix.photos = photos;
        tile.fixes.insert(fix.building, fix);
    }
    const qsizetype before = m_credits.size();
    for (int k : result.used) {
        const QString& credit = job->photos.at(k).credit;
        if (!m_credits.contains(credit)) m_credits.append(credit);
    }
    if (m_credits.size() != before) emit creditsChanged();
    deliver(tile);
    emit refined();
}

/**
 * @details Les façades remplacées par une autre vue du même mur ne sont plus citées : seules celles qui servent encore sont transmises.
 */
void StreetPhotos::deliver(const Tile& tile) {
    QList<gf::BuildingFix> fixes;
    QList<QByteArray> facades;
    for (gf::BuildingFix fix : tile.fixes) {
        for (gf::BuildingFix::Photo& p : fix.photos) { facades.append(tile.facades.at(p.image)); p.image = int(facades.size()) - 1; }
        fixes.append(fix);
    }
    gf::TilePayload p;
    p.key = tile.key;
    p.ok = p.refined = true;
    p.buildings = QSharedPointer<gf::BuildingMesh>::create();
    gf::rebuildBuildings(*tile.mesh, fixes, facades, *p.buildings);
    m_sink(std::move(p));
}
