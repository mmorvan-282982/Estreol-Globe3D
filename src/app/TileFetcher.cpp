/**
 * @file
 * @brief Implémentation du chargeur de tuiles.
 */
#include "TileFetcher.h"
#include "data/LidarRoof.h"
#include "data/Rivers.h"
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkDiskCache>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>

/**
 * @brief Construit le chargeur.
 *
 * @details Installe un cache disque pour les téléchargements, dont setDiskCache() fixe la taille, et fixe celle du pool de threads, en
 * laissant deux cœurs au rendu et à l'interface.
 *
 * @param relief moteur de calcul du relief ; doit survivre à cet objet
 * @param sink fonction recevant les tuiles, depuis un thread quelconque
 * @param parent objet parent
 */
TileFetcher::TileFetcher(gf::ReliefProcessor& relief, std::function<void(gf::TilePayload&&)> sink, QObject* parent)
    : QObject(parent), m_relief(relief), m_sink(std::move(sink)) {
    m_disk = new QNetworkDiskCache(&m_net);
    m_disk->setCacheDirectory(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/tiles"));
    m_net.setCache(m_disk);
    m_pool.setMaxThreadCount(qMax(2, QThread::idealThreadCount() - 2));
}

void TileFetcher::setDiskCache(qint64 bytes) {
    if (bytes != m_disk->maximumCacheSize()) m_disk->setMaximumCacheSize(bytes);
}
qint64 TileFetcher::diskCacheUsed() const { return qMax(qint64(0), m_disk->cacheSize()); }
QString TileFetcher::diskCachePath() const { return m_disk->cacheDirectory(); }
void TileFetcher::clearDiskCache() { m_disk->clear(); }

/**
 * @brief Attend la fin des threads de décodage.
 *
 * @details Coupe les signaux des requêtes en cours, vide la file du pool, puis attend les tâches commencées. Aucun
 * thread ne peut donc utiliser l'objet après sa destruction.
 */
TileFetcher::~TileFetcher() {
    // Aucun thread ne doit survivre à l'objet ni au moteur.
    const auto replies = m_net.findChildren<QNetworkReply*>();
    for (QNetworkReply* r : replies) r->disconnect(this);
    m_pool.clear();
    m_pool.waitForDone();
}

/**
 * @brief Remplace les sources ; les réponses en route sont ignorées.
 *
 * @details Incrémente un numéro de génération, qui rend caduques les réponses en route, puis attend la fin des
 * décodages avant de changer la liste.
 *
 * @param sources nouvelles couches
 */
void TileFetcher::setSources(const QList<LayerSource>& sources) {
    ++m_generation;
    m_pool.clear();
    m_pool.waitForDone();
    m_queue.clear();
    m_errors.clear();
    m_details.clear();
    m_cells.clear();
    m_waiting = 0;
    for (QNetworkReply* reply : m_net.findChildren<QNetworkReply*>()) reply->abort();   // libère les connexions
    m_sources = sources;
    m_hosts.clear();
    for (const LayerSource& s : sources) {
        const bool online = !s.url.isEmpty();
        m_hosts.append(online ? QUrl(s.url).host() : QUrl(s.tileJson).host());
    }
    for (int i = 0; i < int(sources.size()); ++i)
        if (sources.at(i).url.isEmpty() && !sources.at(i).tileJson.isEmpty() && sources.at(i).desc.visible) resolve(i);
}

/**
 * @brief Lance les premières tuiles de la liste, dans la limite des téléchargements simultanés.
 *
 * @details Parcourt les demandes dans l'ordre et lance celles que la file accepte : un serveur lent ou en panne n'occupe
 * que ses propres places.
 * Rappelée à chaque image, elle n'a pas besoin de file d'attente : une tuile devenue inutile n'est simplement plus
 * demandée.
 *
 * @param wanted tuiles manquantes, par ordre de priorité
 */
void TileFetcher::update(const QList<gf::TileKey>& wanted, const gf::Camera& camera) {
    m_camera = camera;
    for (const gf::TileKey& key : wanted) {
        if (m_queue.full()) break;
        if (key.source < 0 || key.source >= m_sources.size()) continue;
        const LayerSource& source = m_sources.at(key.source);
        if (source.url.isEmpty() && !source.tileJson.isEmpty()) { resolve(key.source); continue; }   // adresse pas encore connue
        if (m_queue.admit(key, m_hosts.at(key.source))) start(key);
    }
    m_waiting = 0;
    for (const gf::TileKey& key : wanted) m_waiting += !m_queue.contains(key);
}

/**
 * @brief Lance la production d'une tuile : réseau ou fichiers locaux.
 *
 * @details Une source locale part directement dans le pool de threads. Une source en ligne donne
 * lieu à une requête, dont l'adresse est formée à partir du modèle, avec le cache disque en priorité. À la
 * réponse, le décodage est confié au pool. Une tuile absente du serveur est tout de même produite si des fichiers
 * locaux la couvrent.
 *
 * @param key tuile
 */
void TileFetcher::start(const gf::TileKey& key) {
    const LayerSource source = m_sources.at(key.source);
    const int generation = m_generation;
    const bool local = source.local && source.local->intersects(key.id);
    // Au-delà du dernier niveau de la source mondiale, son ancêtre sert de fond.
    const gf::TileId base = key.id.ancestor(qMin(key.id.z, source.desc.maxLevel));

    if (!source.details.isEmpty()) {
        QList<ReliefDetail> details;
        for (const ReliefDetail& d : source.details)
            if (key.id.z >= d.area.minLevel && d.area.intersects(key.id)) details.append(d);
        if (!details.isEmpty()) { startDetailed(key, details); return; }
    }

    if (source.desc.type == gf::LayerType::Buildings) { startBuildings(key); return; }
    if (source.desc.type == gf::LayerType::Vegetation) {
        withPlants(key, [this, key, generation](const QSharedPointer<gf::VegetationMesh>& mesh, bool absent) {
            m_queue.release(key);
            if (!mesh) { fail(key, absent); return; }
            gf::TilePayload p;
            p.key = key;
            p.ok = true;
            p.plants = mesh;
            deliver(std::move(p), generation);
        });
        return;
    }

    if (source.url.isEmpty()) {
        m_pool.start([this, key, source, base, generation] {
            gf::TilePayload p;
            p.key = key;
            assemble(source, m_relief, base, QByteArray(), 256, 256, p);
            deliver(std::move(p), generation);
        });
        return;
    }

    QNetworkReply* reply = get(tileUrl(source.url, base));
    connect(reply, &QNetworkReply::finished, this, [this, reply, key, source, base, local, generation] {
        reply->deleteLater();
        if (generation != m_generation) return;
        m_queue.release(key);
        QByteArray bytes;
        if (reply->error() == QNetworkReply::NoError) {
            bytes = reply->readAll();
            if (!reply->attribute(QNetworkRequest::SourceIsFromCacheAttribute).toBool()) m_received += bytes.size();
        } else {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            // 404 à un niveau fin : la tuile n'existe pas. Partout ailleurs, c'est une panne ou un refus du serveur, qu'il
            // faut signaler : adresse erronée, accès interdit, ou service WMS, qui n'a pas de tuiles manquantes.
            const bool wms = source.url.contains(QStringLiteral("{bbox}"));
            const bool permanent = !wms && status == 404 && base.z > 3;
            if (!permanent) m_errors[key.source] = status ? QStringLiteral("%1 : erreur HTTP %2").arg(m_hosts.at(key.source)).arg(status) : QStringLiteral("%1 : %2").arg(m_hosts.at(key.source), reply->errorString());
            if (!permanent || !local) { fail(key, permanent); return; }
        }
        m_pool.start([this, key, bytes, source, base, generation] {
            gf::TilePayload p;
            p.key = key;
            if (source.encoding.raw16 && source.desc.type == gf::LayerType::Elevation) {
                // Altitudes brutes ; une réponse d'une autre taille est un message d'erreur du serveur.
                const int side = gf::HeightEncoding::rawSide(bytes.size());
                if (side || bytes.isEmpty()) assemble(source, m_relief, base, QByteArray(side ? bytes : QByteArray()), side, side, p);
                deliver(std::move(p), generation);
                return;
            }
            if (source.desc.type == gf::LayerType::Rivers) {   // tuile vectorielle, dessinée ici
                gf::RiverImage water;
                p.ok = gf::paintRivers(bytes, key.id, {}, water);
                p.width = p.height = water.side;
                p.rgba = std::move(water.rgba);
                deliver(std::move(p), generation);
                return;
            }
            if (source.desc.type == gf::LayerType::Roads) {
                gf::RoadImage roads;
                p.ok = gf::paintRoads(bytes, key.id, "transportation", roads);
                p.width = p.height = roads.side;
                p.rgba = std::move(roads.rgba);
                deliver(std::move(p), generation);
                return;
            }
            const QImage image = QImage::fromData(bytes).convertToFormat(QImage::Format_RGBA8888);
            QByteArray rgba;
            if (!image.isNull()) rgba = QByteArray(reinterpret_cast<const char*>(image.constBits()), image.sizeInBytes());
            assemble(source, m_relief, base, std::move(rgba), image.width(), image.height(), p);
            deliver(std::move(p), generation);
        });
    });
}

/**
 * @brief Adresse d'une tuile.
 *
 * @details Remplace le niveau, la colonne et la ligne dans le modèle, ou l'emprise de la tuile pour un service WMS.
 *
 * @param pattern modèle avec {z} {x} {y}, {bbox}, ou {west} {south} {east} {north}
 * @param id tuile
 * @return l'adresse complète
 */
QString TileFetcher::tileUrl(const QString& pattern, const gf::TileId& id) {
    QString url = pattern;
    url.replace(QLatin1String("{z}"), QString::number(id.z));
    url.replace(QLatin1String("{x}"), QString::number(id.x));
    url.replace(QLatin1String("{y}"), QString::number(id.y));
    if (url.contains(QStringLiteral("{bbox}")) || url.contains(QStringLiteral("{west}"))) {
        // WMS ou WCS : emprise de la tuile en mètres Web Mercator, soit ouest, sud, est, nord.
        const double half = gf::kPi * gf::kWgsA, size = 2 * half / double(1ll << id.z);
        const double west = id.x * size - half, north = half - id.y * size;
        url.replace(QLatin1String("{west}"), QString::number(west, 'f', 6));
        url.replace(QLatin1String("{south}"), QString::number(north - size, 'f', 6));
        url.replace(QLatin1String("{east}"), QString::number(west + size, 'f', 6));
        url.replace(QLatin1String("{north}"), QString::number(north, 'f', 6));
        url.replace(QLatin1String("{bbox}"), QStringLiteral("%1,%2,%3,%4").arg(west, 0, 'f', 6).arg(north - size, 0, 'f', 6)
                                                  .arg(west + size, 0, 'f', 6).arg(north, 0, 'f', 6));
    }
    return url;
}

/**
 * @brief Envoie une requête, avec le cache disque en priorité.
 *
 * @details Hors ligne, seul le cache répond.
 *
 * @param url adresse complète
 * @param fresh vrai pour préférer le réseau au cache
 * @return la réponse à venir
 */
QNetworkReply* TileFetcher::get(const QString& url, bool fresh) {
    QNetworkRequest request{QUrl(url)};
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("EstreolGlobe3D/0.17 (open source, Qt)"));
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                         m_offline ? QNetworkRequest::AlwaysCache : fresh ? QNetworkRequest::PreferNetwork : QNetworkRequest::PreferCache);
    request.setTransferTimeout(m_timeout);
    return m_net.get(request);
}

/**
 * @brief Demande l'adresse des tuiles d'une source qui la publie dans un document TileJSON.
 *
 * @details L'adresse contient souvent la date de l'édition : l'écrire dans le catalogue la rendrait vite périmée. Une seule
 * demande à la fois. En cas d'échec, la source est signalée et un nouvel essai a lieu 30 secondes plus tard.
 *
 * @param index indice de la couche
 */
void TileFetcher::resolve(int index) {
    DetailHealth& health = m_details[index];
    if (health.probe.isValid()) return;   // déjà demandée
    health.probe.start();
    const int generation = m_generation;
    QNetworkReply* reply = get(m_sources.at(index).tileJson, true);
    connect(reply, &QNetworkReply::finished, this, [this, reply, index, generation] {
        reply->deleteLater();
        if (generation != m_generation) return;
        const QByteArray bytes = reply->error() == QNetworkReply::NoError ? reply->readAll() : QByteArray();
        const QString url = QJsonDocument::fromJson(bytes).object().value(QStringLiteral("tiles")).toArray().at(0).toString();
        // Le document vient du réseau : on n'accepte qu'une adresse chiffrée et complète.
        if (url.startsWith(QLatin1String("https://")) && url.contains(QStringLiteral("{z}"))) {
            m_sources[index].url = url;
            m_errors.remove(index);
            m_details.remove(index);
            emit sourceStatus(index, true);
            emit tileReady();
            return;
        }
        m_errors[index] = QStringLiteral("%1 : %2").arg(m_hosts.at(index), bytes.isEmpty() ? reply->errorString() : QStringLiteral("adresse des tuiles illisible"));
        emit sourceStatus(index, false);
        QTimer::singleShot(30000, this, [this, index, generation] {
            if (generation != m_generation) return;
            m_details.remove(index);
            emit tileReady();
        });
    });
}

/**
 * @brief Ramène une réponse de hauteurs au format Raw32 ; vide si elle est illisible.
 */
static QByteArray readHeights(const QByteArray& bytes, gf::HeightFormat format) {
    QByteArray raw;
    if (bytes.isEmpty() || format == gf::HeightFormat::Raw32) return bytes;
    if (format == gf::HeightFormat::Tiff) return gf::tiffHeights(bytes, raw) ? raw : QByteArray();
    const QImage image = QImage::fromData(bytes).convertToFormat(QImage::Format_RGBA8888);
    if (image.isNull() || image.width() != image.height()) return {};
    return gf::gsiHeights(QByteArray(reinterpret_cast<const char*>(image.constBits()), image.sizeInBytes()), image.width(), raw) ? raw : QByteArray();
}

/**
 * @brief Vrai si une réponse a l'allure d'une grille de hauteurs, et non d'un message d'erreur.
 *
 * @param bytes réponse
 * @param format format attendu
 * @param side côté de la grille, pour un format sans en-tête
 */
static bool looksLikeHeights(const QByteArray& bytes, gf::HeightFormat format, int side) {
    if (format == gf::HeightFormat::Raw32) return bytes.size() == qsizetype(side) * side * 4;
    if (format == gf::HeightFormat::Tiff) return bytes.startsWith("II") || bytes.startsWith("MM");
    return bytes.startsWith("\x89PNG");
}

/** @brief Relief en cours d'assemblage : fond mondial et reliefs fins attendus. */
struct TileFetcher::ReliefJob {
    gf::TileKey key;   ///< Tuile demandée
    gf::TileId base;   ///< Tuile du fond, éventuellement un ancêtre
    QList<ReliefDetail> details;   ///< Reliefs fins, du dessous au dessus
    QByteArray background;   ///< Réponse du serveur mondial
    QList<QByteArray> parts;   ///< Réponse de chaque relief fin, vide si elle manque
    bool backgroundFailed = false;   ///< Vrai si le fond manque
    bool incomplete = false;   ///< Vrai si un relief fin est en panne
    int left = 0;   ///< Réponses attendues
    int generation = 0;   ///< Catalogue pour lequel la tuile a été lancée
    int remove = 0;   ///< Ce qu'il faut ôter d'un relief de surface
    QByteArray ground;   ///< Altitudes du sol nu, pour cela
    QSharedPointer<gf::VegetationMesh> plants;   ///< Où sont arbres et bâtiments
};

/**
 * @brief Indique si un relief fin peut être demandé.
 *
 * @details Après quatre échecs de suite, une seule tuile toutes les 30 secondes sonde le serveur : le relief mondial n'attend pas
 * un serveur en panne.
 *
 * @param layer indice de la couche
 * @return faux si le serveur est en panne et qu'un essai vient d'avoir lieu
 */
bool TileFetcher::detailUsable(int layer, int part) {
    DetailHealth& health = m_details[layer + part * 65536];
    if (health.failures < FetchQueue::kDownAfter) return true;
    if (health.probe.isValid() && health.probe.elapsed() < 30000) return false;
    health.probe.start();
    return true;
}

/**
 * @brief Note la réponse d'un relief fin et signale un changement d'état.
 *
 * @details Les échecs sont comptés à part : une panne du relief fin ne doit pas faire passer le relief mondial pour injoignable.
 *
 * @param layer indice de la couche
 * @param ok vrai si le serveur a bien répondu
 */
void TileFetcher::noteDetail(int layer, bool ok, int part) {
    int& failures = m_details[layer + part * 65536].failures;
    const bool before = failures >= FetchQueue::kDownAfter;
    failures = ok ? 0 : failures + 1;
    const bool after = failures >= FetchQueue::kDownAfter;
    if (ok) m_errors.remove(layer);
    if (before != after) emit sourceStatus(layer, !after);
}

/**
 * @brief Télécharge le fond et les reliefs fins d'une tuile, puis les fond.
 *
 * @details Lance toutes les requêtes ensemble et compte les réponses ; la dernière déclenche l'assemblage. Une réponse 404 d'un
 * relief fin signifie qu'il n'a rien ici, toute autre erreur est une panne.
 *
 * @param key tuile
 * @param details reliefs fins qui la couvrent
 */
void TileFetcher::startDetailed(const gf::TileKey& key, const QList<ReliefDetail>& details) {
    const LayerSource source = m_sources.at(key.source);
    const auto job = QSharedPointer<ReliefJob>::create();
    job->key = key;
    job->base = key.id.ancestor(qMin(key.id.z, source.desc.maxLevel));
    job->details = details;
    job->parts = QList<QByteArray>(details.size());
    job->generation = m_generation;
    const auto wait = [this, job](QNetworkReply* reply, int part) {
        ++job->left;
        connect(reply, &QNetworkReply::finished, this, [this, reply, job, part] {
            reply->deleteLater();
            if (job->generation != m_generation) return;
            const bool ok = reply->error() == QNetworkReply::NoError;
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray bytes = ok ? reply->readAll() : QByteArray();
            if (ok && !reply->attribute(QNetworkRequest::SourceIsFromCacheAttribute).toBool()) m_received += bytes.size();
            const int layer = part < 0 ? job->key.source : job->details.at(part).layer;
            QString cause;
            if (!ok) cause = status ? QStringLiteral("erreur HTTP %1").arg(status) : reply->errorString();
            if (part < 0) {
                job->background = bytes;
                job->backgroundFailed = !ok;
            } else {
                // Une réponse d'une autre taille est un message d'erreur du serveur.
                const bool readable = ok && looksLikeHeights(bytes, job->details.at(part).format, 256);
                if (ok && !readable) cause = QStringLiteral("réponse illisible");
                if (readable) job->parts[part] = bytes;
                const bool absent = status == 404;
                job->incomplete |= !readable && !absent;
                if (absent) cause.clear();
                noteDetail(layer, readable || absent);
            }
            if (!cause.isEmpty()) m_errors[layer] = QStringLiteral("%1 : %2").arg(m_hosts.at(layer), cause);
            if (--job->left == 0) finishDetailed(job);
        });
    };
    wait(get(tileUrl(source.url, job->base)), -1);
    for (int i = 0; i < int(details.size()); ++i) {
        const ReliefDetail& d = details.at(i);
        if (!detailUsable(d.layer)) { job->incomplete = true; continue; }
        wait(get(tileUrl(d.url, key.id)), i);
        if (d.plants < 0 || d.groundUrl.isEmpty() || key.id.z < gf::kBuildingCell || job->remove) continue;
        // Relief de surface : il faut aussi le sol nu, et savoir où sont les arbres et les bâtiments à ôter.
        job->remove = d.remove;
        job->left += 2;
        gather({tileUrl(d.groundUrl, key.id)}, d.layer, {d.format == gf::HeightFormat::Raw32 ? 256 : 0}, [this, job, format = d.format](const Answers& a) {
            job->ground = readHeights(a.parts.at(0), format);
            if (--job->left == 0) finishDetailed(job);
        });
        withPlants({d.plants, key.id.ancestor(m_sources.at(d.plants).desc.tileLevel)}, [this, job](const QSharedPointer<gf::VegetationMesh>& mesh, bool) {
            job->plants = mesh;
            if (--job->left == 0) finishDetailed(job);
        });
    }
}

/**
 * @brief Termine un relief dont toutes les réponses sont arrivées.
 *
 * @details Sans fond, la tuile échoue comme une tuile ordinaire. Sinon, décode et fond les reliefs dans le pool de threads. Si un
 * relief fin est en panne et que rien de fin n'a été reçu, une tuile au-delà du dernier niveau mondial n'apporterait rien : elle
 * sera redemandée, sans compter comme une panne du relief mondial.
 *
 * @param job relief assemblé
 */
void TileFetcher::finishDetailed(const QSharedPointer<ReliefJob>& job) {
    m_queue.release(job->key);
    if (job->backgroundFailed) { fail(job->key, false); return; }
    const LayerSource source = m_sources.at(job->key.source);
    m_pool.start([this, job, source] {
        gf::TilePayload p;
        p.key = job->key;
        QByteArray rgba;
        int width = 0, height = 0;
        if (source.encoding.raw16) {
            width = height = gf::HeightEncoding::rawSide(job->background.size());
            if (width) rgba = job->background;
        } else {
            const QImage image = QImage::fromData(job->background).convertToFormat(QImage::Format_RGBA8888);
            if (!image.isNull()) rgba = QByteArray(reinterpret_cast<const char*>(image.constBits()), image.sizeInBytes());
            width = image.width();
            height = image.height();
        }
        QList<std::pair<QList<float>, QList<float>>> fine;
        for (int i = 0; i < int(job->parts.size()) && width == 256 && height == 256; ++i) {
            QList<float> heights, weights;
            bool any = false;
            if (job->parts.at(i).isEmpty() || !gf::decodeRaw32(readHeights(job->parts.at(i), job->details.at(i).format), 256, heights, weights, any) || !any) continue;
            if (job->details.at(i).surface) {
                p.baked = gf::VegetationMesh::Trees | gf::VegetationMesh::Roofs;
                QList<float> ground, known;
                bool bare = false;
                if (job->remove && job->plants && !job->plants->baked.isEmpty() && gf::decodeRaw32(job->ground, 256, ground, known, bare) && bare) {
                    gf::clearSurface(heights, ground, known, job->key.id, *job->plants, job->remove);
                    p.baked &= ~job->remove;
                }
            }
            fine.append(std::make_pair(std::move(heights), std::move(weights)));
        }
        const bool readable = !rgba.isEmpty();
        if (readable) assemble(source, m_relief, job->base, std::move(rgba), width, height, p, fine);
        if (readable && !p.ok && job->incomplete) {
            p.permanentFailure = false;
            const gf::TileKey key = p.key;
            m_sink(std::move(p));
            QMetaObject::invokeMethod(this, [this, key, job] {
                if (job->generation != m_generation) return;
                finish(key, FetchQueue::Outcome::Absent);
                emit tileReady();
                QTimer::singleShot(16000, this, &TileFetcher::tileReady);
            }, Qt::QueuedConnection);
            return;
        }
        // Rien de fin ici : l'ancêtre déjà affiché suffit, inutile de redemander.
        if (readable && !p.ok) p.permanentFailure = true;
        deliver(std::move(p), job->generation);
    });
}

/**
 * @brief Lit les contours d'un objet GeoJSON.
 *
 * @details Les coordonnées, en mètres Web Mercator, deviennent des fractions de la tuile.
 *
 * @param feature objet
 * @param id tuile
 * @return les contours, extérieurs et trous ensemble
 */
static QList<QList<gf::RingPoint>> readShape(const QJsonObject& feature, const gf::TileId& id) {
    QList<QList<gf::RingPoint>> rings;
    const double half = gf::kPi * gf::kWgsA, size = 2 * half / double(1ll << id.z);
    const QJsonObject shape = feature.value(QStringLiteral("geometry")).toObject();
    const QJsonArray coordinates = shape.value(QStringLiteral("coordinates")).toArray();
    const auto polygon = [&](const QJsonArray& list) {
        for (const QJsonValue& r : list) {
            QList<gf::RingPoint> ring;
            for (const QJsonValue& p : r.toArray()) {
                const QJsonArray xy = p.toArray();
                ring.append(gf::RingPoint{(xy.at(0).toDouble() + half) / size - id.x, (half - xy.at(1).toDouble()) / size - id.y});
            }
            if (ring.size() >= 3) rings.append(ring);
        }
    };
    if (shape.value(QStringLiteral("type")).toString() == QLatin1String("MultiPolygon"))
        for (const QJsonValue& p : coordinates) polygon(p.toArray());
    else polygon(coordinates);
    return rings;
}

/**
 * @brief Lit les peuplements forestiers d'une réponse GeoJSON.
 *
 * @details L'essence vient de l'attribut « essence » ; s'il est trop vague, le libellé complet du type de formation est essayé.
 *
 * @param bytes réponse
 * @param id tuile
 * @return les peuplements dont l'essence, ou au moins la famille, est connue
 */
static QList<gf::ForestStand> readStands(const QByteArray& bytes, const gf::TileId& id) {
    QList<gf::ForestStand> out;
    const QJsonArray features = QJsonDocument::fromJson(bytes).object().value(QStringLiteral("features")).toArray();
    for (const QJsonValue& f : features) {
        const QJsonObject properties = f.toObject().value(QStringLiteral("properties")).toObject();
        int essence = 0, form = 0;
        for (auto it = properties.begin(); it != properties.end(); ++it) {
            const QString name = it.key().toLower();   // la casse dépend du serveur
            if (name == QLatin1String("essence")) essence = gf::essenceCode(it.value().toString().toUtf8());
            if (name == QLatin1String("tfv")) form = gf::essenceCode(it.value().toString().toUtf8());
        }
        gf::ForestStand stand;
        stand.essence = essence >= 4 ? essence : qMax(essence, form);   // les codes vont du plus vague (1 à 3) au plus précis
        if (!stand.essence) continue;
        stand.rings = readShape(f.toObject(), id);
        if (!stand.rings.isEmpty()) out.append(stand);
    }
    return out;
}

/**
 * @brief Lit les parcelles agricoles déclarées d'une réponse GeoJSON : registre français ou néerlandais.
 *
 * @param bytes réponse
 * @param id tuile
 * @return les parcelles dont la culture est reconnue
 */
static QList<gf::DeclaredField> readCrops(const QByteArray& bytes, const gf::TileId& id) {
    QList<gf::DeclaredField> out;
    const QJsonArray features = QJsonDocument::fromJson(bytes).object().value(QStringLiteral("features")).toArray();
    for (const QJsonValue& f : features) {
        const QJsonObject properties = f.toObject().value(QStringLiteral("properties")).toObject();
        QByteArray code, group;
        for (auto it = properties.begin(); it != properties.end(); ++it) {
            const QString name = it.key().toLower();
            if (name == QLatin1String("code_cultu") || name == QLatin1String("gewas")) code = it.value().toString().toUtf8();
            if (name == QLatin1String("code_group")) group = it.value().toVariant().toString().toUtf8();   // texte ou nombre
        }
        gf::DeclaredField field;
        field.crop = gf::declaredCrop(code, group);
        if (field.crop == gf::Crop::None) continue;
        field.rings = readShape(f.toObject(), id);
        if (!field.rings.isEmpty()) out.append(field);
    }
    return out;
}

/**
 * @brief Assemble les tuiles d'une photo en une seule image ; une tuile manquante laisse un trou noir, que la détection ignore.
 *
 * @param parts réponses, rangée par rangée
 * @param from première tuile
 * @param side tuiles par côté
 * @return l'image, vide si aucune tuile n'est lisible
 */
static gf::AerialImage readMosaic(const QList<QByteArray>& parts, int from, int side) {
    constexpr int kTile = 256;
    gf::AerialImage out;
    for (int k = 0; k < side * side; ++k) {
        const QByteArray& bytes = parts.at(from + k);
        const QImage image = bytes.isEmpty() ? QImage() : QImage::fromData(bytes).convertToFormat(QImage::Format_RGBA8888);
        if (image.width() != kTile || image.height() != kTile) continue;
        if (!out.width) {
            out.width = out.height = kTile * side;
            out.rgba = QByteArray(qsizetype(out.width) * out.height * 4, '\0');
        }
        for (int y = 0; y < kTile; ++y)
            std::copy_n(reinterpret_cast<const char*>(image.constScanLine(y)), kTile * 4, out.rgba.data() + (qsizetype(k / side * kTile + y) * out.width + k % side * kTile) * 4);
    }
    return out;
}

/**
 * @brief Décode une photo aérienne ; vide si la réponse n'est pas une image.
 */
static gf::AerialImage readPhoto(const QByteArray& bytes) {
    gf::AerialImage out;
    const QImage image = bytes.isEmpty() ? QImage() : QImage::fromData(bytes).convertToFormat(QImage::Format_RGBA8888);
    if (image.isNull()) return out;
    out.width = image.width();
    out.height = image.height();
    out.rgba = QByteArray(reinterpret_cast<const char*>(image.constBits()), image.sizeInBytes());
    return out;
}

/**
 * @brief Envoie plusieurs requêtes et attend toutes les réponses.
 *
 * @details Les compléments ne bloquent jamais : en panne, ils sont laissés de côté puis essayés de nouveau de temps en temps. Une page d'erreur
 * envoyée comme une réponse normale se reconnaît à sa taille ou à son début.
 */
void TileFetcher::gather(const QStringList& urls, int layer, const QList<int>& raw, const std::function<void(const Answers&)>& done) {
    const auto answers = QSharedPointer<Answers>::create();
    const auto left = QSharedPointer<int>::create(0);
    answers->parts = QList<QByteArray>(urls.size());
    const int generation = m_generation;
    QList<int> asked;
    for (int i = 0; i < int(urls.size()); ++i)
        if (i == 0 || (!urls.at(i).isEmpty() && detailUsable(layer, qMin(i, kLastPart)))) asked.append(i);
    *left = int(asked.size());
    for (int part : std::as_const(asked)) {
        QNetworkReply* reply = get(urls.at(part));
        const int side = raw.value(part);
        connect(reply, &QNetworkReply::finished, this, [this, reply, answers, left, part, side, layer, generation, done] {
            reply->deleteLater();
            if (generation != m_generation) return;
            const bool ok = reply->error() == QNetworkReply::NoError;
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            QByteArray bytes = ok ? reply->readAll() : QByteArray();
            if (ok && !reply->attribute(QNetworkRequest::SourceIsFromCacheAttribute).toBool()) m_received += bytes.size();
            const bool readable = ok && (side == 0 ? part == 0 || !bytes.trimmed().startsWith("<") : bytes.size() == qsizetype(side) * side * 4);
            const bool absent = status == 404;
            if (part == 0 && !ok) { answers->failed = true; answers->absent = absent; }
            if (part > 0) noteDetail(layer, readable || absent, qMin(part, kLastPart));
            if (!readable && !absent)
                m_errors[layer] = QStringLiteral("%1 : %2").arg(m_hosts.at(layer), ok ? QStringLiteral("réponse illisible") : status ? QStringLiteral("erreur HTTP %1").arg(status) : reply->errorString());
            if (readable) answers->parts[part] = std::move(bytes);
            if (--*left == 0) done(*answers);
        });
    }
}

/**
 * @brief Télécharge les bâtiments d'une tuile avec les mesures LiDAR de leurs toits.
 *
 * @details Sans mesures, les bâtiments gardent leur volume simple.
 */
void TileFetcher::startBuildings(const gf::TileKey& key) {
    const LayerSource source = m_sources.at(key.source);
    const auto url = [&key](const QString& pattern) { return pattern.isEmpty() ? QString() : tileUrl(pattern, key.id); };
    const bool raw = source.heightFormat == gf::HeightFormat::Raw32;
    QString landmarkQuery;
    const int zoom = key.id.z;
    if (source.landmarkSearch && !m_offline && m_camera.range <= 12000.0 &&
        key.id.x == int(gf::lonToTile(m_camera.lon, zoom)) && key.id.y == int(gf::latToTile(m_camera.lat, zoom))) {
        const double west = gf::tileLon(key.id.x, zoom) / gf::kDeg;
        const double east = gf::tileLon(key.id.x + 1, zoom) / gf::kDeg;
        const double north = gf::tileLat(key.id.y, zoom) / gf::kDeg;
        const double south = gf::tileLat(key.id.y + 1, zoom) / gf::kDeg;
        const QString bbox = QStringLiteral("(%1,%2,%3,%4)").arg(south, 0, 'f', 7).arg(west, 0, 'f', 7).arg(north, 0, 'f', 7).arg(east, 0, 'f', 7);
        const QString query = QStringLiteral("[out:json][timeout:12];("
            "way[\"building:part\"]%1;"
            "nwr[\"name\"][\"building\"~\"^(cathedral|basilica|church|temple|mosque|synagogue|castle|palace|pagoda|shrine|amphitheatre|pyramid|ruins)$\"]%1;"
            "nwr[\"name\"][\"historic\"~\"^(monument|castle|cathedral|fort|city_gate|palace|manor|ruins|archaeological_site)$\"]%1;"
            "nwr[\"name\"][\"tourism\"~\"^(museum|attraction)$\"]%1;"
            "nwr[\"name\"][\"amenity\"=\"place_of_worship\"]%1;"
            ");out geom;").arg(bbox);
        QUrl endpoint(QStringLiteral("https://overpass-api.de/api/interpreter"));
        QUrlQuery parameters;
        parameters.addQueryItem(QStringLiteral("data"), query);
        endpoint.setQuery(parameters);
        landmarkQuery = endpoint.toString(QUrl::FullyEncoded);
    }
    gather({url(source.url), url(source.lidarUrl), url(source.groundUrl), landmarkQuery}, key.source,
           {0, raw ? 1024 : 0, raw ? 256 : 0, 0}, [this, key, source, generation = m_generation](const Answers& a) {
        m_queue.release(key);
        if (a.failed) {
            // Tuile absente : souvent la mer, sous un pont. Il est dessiné quand même.
            const auto bridge = QSharedPointer<gf::BuildingMesh>::create();
            if (a.absent && gf::decodeBuildings({}, key.id, source.schema, *bridge) && bridge->onlyModels) {
                gf::TilePayload p;
                p.key = key;
                p.ok = true;
                p.buildings = bridge;
                deliver(std::move(p), generation);
            } else fail(key, a.absent);
            return;
        }
        m_pool.start([this, key, source, a, generation] {
            gf::TilePayload p;
            p.key = key;
            const auto mesh = QSharedPointer<gf::BuildingMesh>::create();
            p.ok = gf::decodeBuildings(a.parts.at(0), key.id, source.schema, *mesh);
            gf::RoofSurvey survey;
            bool any = false;
            const QByteArray ground = readHeights(a.parts.at(2), source.heightFormat);
            QByteArray heights = readHeights(a.parts.at(1), source.heightFormat);
            if (source.lidarSurface) heights = gf::aboveGround(heights, ground);
            if (p.ok && gf::decodeCanopy(heights, survey.heights) && survey.heights.size) {
                const int side = int(qSqrt(double(ground.size() / 4)) + 0.5);
                if (gf::decodeRaw32(ground, side, survey.ground.heights, survey.ground.known, any) && any) survey.ground.size = side;
                gf::raiseRoofs(*mesh, survey);
            }
            if (p.ok && !a.parts.at(3).isEmpty()) {
                gf::BuildingMesh detailed;
                if (gf::decodeOsmLandmarkParts(a.parts.at(3), key.id, detailed) && !(detailed.outlines.isEmpty() && detailed.zones.isEmpty())) {
                    gf::BuildingMesh merged;
                    gf::mergeLandmarkBuildings(*mesh, detailed, merged);
                    *mesh = std::move(merged);
                }
            }
            if (p.ok) p.buildings = mesh;
            deliver(std::move(p), generation);
        });
    });
}

/**
 * @brief Fournit la plantation d'une tuile, calculée une seule fois pour tous ceux qui la demandent.
 *
 * @details Zones de la carte, hauteurs LiDAR, peuplements, parcelles déclarées, photo infrarouge et photo en couleurs partent ensemble. Seules les zones sont
 * indispensables, et encore : si la carte n'a rien ici, les hauteurs suffisent à trouver les arbres. Le calcul se fait dans le pool de threads,
 * les appels en retour dans le thread de l'interface.
 */
void TileFetcher::withPlants(const gf::TileKey& key, const PlantsReady& ready) {
    PlantCell& cell = m_cells[key];
    cell.use = ++m_cellUse;
    if (cell.done) { const QSharedPointer<gf::VegetationMesh> mesh = cell.mesh; ready(mesh, false); return; }
    cell.waiting.append(ready);
    if (cell.waiting.size() > 1) return;   // déjà en route
    const LayerSource source = m_sources.at(key.source);
    const int generation = m_generation;
    const auto url = [&key](const QString& pattern) { return pattern.isEmpty() ? QString() : tileUrl(pattern, key.id); };
    const auto finishCell = [this, key, generation](const QSharedPointer<gf::VegetationMesh>& mesh, bool absent) {
        if (generation != m_generation) return;
        const QList<PlantsReady> waiting = m_cells.value(key).waiting;
        if (mesh) {
            PlantCell& done = m_cells[key];
            done.mesh = mesh;
            done.done = true;
            done.waiting.clear();
            while (m_cells.size() > kPlantCells) {   // oublie la plus ancienne ; celles en cours restent
                auto oldest = m_cells.end();
                for (auto it = m_cells.begin(); it != m_cells.end(); ++it)
                    if (it->done && !(it.key() == key) && (oldest == m_cells.end() || it->use < oldest->use)) oldest = it;
                if (oldest == m_cells.end()) break;
                m_cells.erase(oldest);
            }
        } else m_cells.remove(key);
        for (const PlantsReady& f : waiting) f(mesh, absent);
    };
    if (source.url.isEmpty()) {   // adresse des tuiles pas encore connue
        if (!source.tileJson.isEmpty()) resolve(key.source);
        finishCell({}, false);
        return;
    }
    QStringList urls = {url(source.url), url(source.canopyUrl), url(source.standsUrl), url(source.infraredUrl), url(source.cropsUrl), url(source.canopyGroundUrl)};
    const int mosaic = 1 << source.colorZoom;
    for (int k = 0; k < mosaic * mosaic; ++k)
        urls.append(source.colorUrl.isEmpty() ? QString() : tileUrl(source.colorUrl, {key.id.z + source.colorZoom, key.id.x * mosaic + k % mosaic, key.id.y * mosaic + k / mosaic}));
    gather(urls, key.source, {0, source.heightFormat == gf::HeightFormat::Raw32 ? 1024 : 0},
           [this, key, source, mosaic, generation, finishCell](const Answers& a) {
        if (a.failed && !(a.absent && !a.parts.at(1).isEmpty())) { finishCell({}, a.absent); return; }
        m_pool.start([this, key, source, mosaic, a, generation, finishCell] {
            gf::CanopyGrid canopy;
            QByteArray heights = readHeights(a.parts.at(1), source.heightFormat);
            if (!source.canopyGroundUrl.isEmpty()) heights = gf::aboveGround(heights, readHeights(a.parts.at(5), source.heightFormat));
            gf::decodeCanopy(heights, canopy);
            gf::AerialView view;
            view.infrared = readPhoto(a.parts.at(3));
            view.color = mosaic > 1 ? readMosaic(a.parts, kLastPart, mosaic) : readPhoto(a.parts.at(kLastPart));
            auto mesh = QSharedPointer<gf::VegetationMesh>::create();
            if (!gf::plantTile(a.parts.at(0), key.id, source.plants, readStands(a.parts.at(2), key.id), canopy, view, *mesh, readCrops(a.parts.at(4), key.id))) mesh.reset();
            QMetaObject::invokeMethod(this, [this, finishCell, mesh, generation] { if (generation == m_generation) finishCell(mesh, false); }, Qt::QueuedConnection);
        });
    });
}

/**
 * @brief Rend transparent le remplissage blanc d'une image, à partir de ses bords.
 *
 * @details Les orthophotos nationales sont complétées en blanc hors du pays, ce qui cacherait la couche du dessous. Seul le blanc
 * pur relié au bord de la tuile est effacé : un toit clair ou une route au milieu de l'image reste intact.
 *
 * @param[in,out] rgba pixels
 * @param width largeur
 * @param height hauteur
 */
static void clearWhite(QByteArray& rgba, int width, int height) {
    if (rgba.size() != qsizetype(width) * height * 4) return;
    uchar* p = reinterpret_cast<uchar*>(rgba.data());
    QList<int> todo;
    const auto visit = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= width || y >= height) return;
        uchar* c = p + (qsizetype(y) * width + x) * 4;
        if (c[3] == 0 || c[0] < 254 || c[1] < 254 || c[2] < 254) return;
        c[3] = 0;
        todo.append(y * width + x);
    };
    for (int x = 0; x < width; ++x) { visit(x, 0); visit(x, height - 1); }
    for (int y = 0; y < height; ++y) { visit(0, y); visit(width - 1, y); }
    while (!todo.isEmpty()) {
        const int at = todo.takeLast(), x = at % width, y = at / width;
        visit(x - 1, y); visit(x + 1, y); visit(x, y - 1); visit(x, y + 1);
    }
}

/**
 * @brief Assemble une tuile à partir du fond et des fichiers locaux ; exécutée dans le pool de threads.
 *
 * @details Pour l'imagerie, rend les pixels du fond ou ceux des fichiers locaux. Pour le relief, décode les
 * altitudes du fond, les agrandit s'il s'agit d'un ancêtre, empile les reliefs locaux et lance la fusion. S'il n'y
 * a rien de plus fin que l'ancêtre déjà affiché, la tuile est déclarée absente pour ne pas être redemandée.
 *
 * @param source couche concernée
 * @param relief moteur de calcul du relief
 * @param base tuile dont provient le fond, éventuellement un ancêtre
 * @param rgba pixels du fond, vides s'il est absent
 * @param width largeur du fond (pixels)
 * @param height hauteur du fond (pixels)
 * @param[in,out] out tuile à compléter ; sa clé est déjà renseignée
 * @param fine reliefs fins à fondre par-dessus : altitudes et poids, un élément par source
 */
void TileFetcher::assemble(const LayerSource& source, gf::ReliefProcessor& relief, const gf::TileId& base,
                           QByteArray&& rgba, int width, int height, gf::TilePayload& out,
                           const QList<std::pair<QList<float>, QList<float>>>& fine) {
    const gf::TileId id = out.key.id;
    if (source.desc.type == gf::LayerType::Imagery) {
        if (source.local) {
            rgba = source.local->imagery(id);
            width = height = 256;
            // Emprise rectangulaire, mais rien à afficher ici : inutile de redemander.
            out.permanentFailure = rgba.isEmpty();
        }
        if (source.blackIsTransparent) {
            uchar* p = reinterpret_cast<uchar*>(rgba.data());
            for (qsizetype i = 0; i + 3 < rgba.size(); i += 4)
                if (p[i] + p[i + 1] + p[i + 2] < 12) p[i + 3] = 0;
        }
        if (source.whiteIsTransparent) clearWhite(rgba, width, height);
        out.ok = !rgba.isEmpty();
        out.width = width;
        out.height = height;
        out.rgba = std::move(rgba);
        return;
    }
    if (!rgba.isEmpty() && width != height) return;
    const int n = rgba.isEmpty() ? 256 : width;
    const qsizetype count = qsizetype(n) * n;
    gf::HeightStack stack(n);
    if (rgba.isEmpty()) stack.push(QList<float>(count, 0.f), QList<float>(count, 1.f));
    else stack.push(gf::upsampleFromAncestor(source.encoding.decode(rgba), n, base, id), QList<float>(count, 1.f));
    for (const auto& grid : fine) stack.push(grid.first, grid.second);
    const bool local = source.local && source.local->heights(id, stack);
    const bool detailed = local || !fine.isEmpty();
    if (!detailed && (rgba.isEmpty() || !(base == id))) {
        out.permanentFailure = !source.local.isNull();   // l'ancêtre déjà affiché suffit
        return;
    }
    out.ok = relief.process(stack, id, out);
}

/**
 * @brief Remet une tuile au moteur, depuis un thread de travail.
 *
 * @details Remet la tuile au moteur, puis poste un évènement au thread de l'interface pour la retirer des tuiles
 * en cours et demander un affichage.
 *
 * @param payload tuile produite
 * @param generation catalogue pour lequel elle a été lancée
 */
void TileFetcher::deliver(gf::TilePayload&& payload, int generation) {
    // setSources() attend la fin des threads avant de changer de catalogue :
    // une tuile remise ici appartient donc toujours au catalogue courant.
    const gf::TileKey key = payload.key;
    const bool ok = payload.ok, failed = !payload.ok && !payload.permanentFailure;
    m_sink(std::move(payload));
    QMetaObject::invokeMethod(this, [this, key, generation, ok, failed] {
        if (generation == m_generation) {
            if (failed) {
                m_errors[key.source] = QStringLiteral("%1 : réponse illisible").arg(m_hosts.at(key.source));
                forget(key);
            }
            finish(key, ok ? FetchQueue::Outcome::Received : failed ? FetchQueue::Outcome::Failed : FetchQueue::Outcome::Absent);
        }
        emit tileReady();
    }, Qt::QueuedConnection);
}

/**
 * @details Le cache disque est lu avant le réseau. Une réponse abîmée, par exemple écrite au moment d'un arrêt brutal, y serait relue à chaque essai et à chaque
 * lancement : la tuile ne reviendrait jamais.
 */
void TileFetcher::forget(const gf::TileKey& key) {
    if (m_offline || key.source < 0 || key.source >= m_sources.size()) return;
    const LayerSource& s = m_sources.at(key.source);
    if (!s.url.isEmpty()) m_disk->remove(QUrl(tileUrl(s.url, key.id.ancestor(qMin(key.id.z, s.desc.maxLevel)))));
}

/**
 * @brief Signale l'échec d'une tuile.
 *
 * @details Remet au moteur une tuile vide marquée en échec. Si l'échec est temporaire, programme un affichage 16
 * secondes plus tard, quand le moteur acceptera un nouvel essai.
 *
 * @param key tuile
 * @param permanent vrai s'il est inutile de réessayer
 */
void TileFetcher::fail(const gf::TileKey& key, bool permanent) {
    gf::TilePayload p;
    p.key = key;
    p.permanentFailure = permanent;
    m_sink(std::move(p));
    finish(key, permanent ? FetchQueue::Outcome::Absent : FetchQueue::Outcome::Failed);
    emit tileReady();
    // Réveille l'affichage quand le moteur acceptera un nouvel essai.
    if (!permanent) QTimer::singleShot(16000, this, &TileFetcher::tileReady);
}

/**
 * @brief Termine une tuile et signale un changement d'état de sa source.
 *
 * @details La file compte les échecs consécutifs. Le signal n'est émis que si la source devient injoignable ou répond de
 * nouveau ; un incident isolé ne déclenche rien.
 *
 * @param key tuile
 * @param outcome résultat
 */
void TileFetcher::finish(const gf::TileKey& key, FetchQueue::Outcome outcome) {
    const int change = m_queue.finish(key, outcome);
    if (outcome == FetchQueue::Outcome::Received) m_errors.remove(key.source);
    if (change) emit sourceStatus(key.source, change > 0);
}

/**
 * @brief Avancement des téléchargements.
 *
 * @details Rassemble les compteurs de la file, le volume reçu du réseau et le nombre de sources en panne.
 *
 * @return un instantané des compteurs
 */
TileFetcher::Progress TileFetcher::progress() {
    Progress p;
    p.active = m_queue.active();
    p.waiting = m_waiting;
    p.percent = m_queue.percent(m_waiting);
    p.received = m_received;
    for (int i = 0; i < int(m_sources.size()); ++i) p.down += m_queue.isDown(i);
    return p;
}
