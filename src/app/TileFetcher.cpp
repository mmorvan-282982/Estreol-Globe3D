/**
 * @file
 * @brief Implémentation du chargeur de tuiles.
 */
#include "TileFetcher.h"
#include "core/Synthetic.h"
#include <QImage>
#include <QNetworkDiskCache>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <QUrl>

/**
 * @brief Construit le chargeur.
 *
 * @details Installe un cache disque de 2 Go pour les téléchargements et fixe la taille du pool de threads, en
 * laissant deux cœurs au rendu et à l'interface.
 *
 * @param relief moteur de calcul du relief ; doit survivre à cet objet
 * @param sink fonction recevant les tuiles, depuis un thread quelconque
 * @param parent objet parent
 */
TileFetcher::TileFetcher(gf::ReliefProcessor& relief, std::function<void(gf::TilePayload&&)> sink, QObject* parent)
    : QObject(parent), m_relief(relief), m_sink(std::move(sink)) {
    auto* cache = new QNetworkDiskCache(&m_net);
    cache->setCacheDirectory(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/tiles"));
    cache->setMaximumCacheSize(qint64(2) << 30);
    m_net.setCache(cache);
    m_pool.setMaxThreadCount(qMax(2, QThread::idealThreadCount() - 2));
}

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
    m_waiting = 0;
    for (QNetworkReply* reply : m_net.findChildren<QNetworkReply*>()) reply->abort();   // libère les connexions
    m_sources = sources;
    m_hosts.clear();
    for (const LayerSource& s : sources) {
        const bool online = !s.url.isEmpty() && !s.url.startsWith(QLatin1String("synthetic://"));
        m_hosts.append(online ? QUrl(s.url).host() : QString());
    }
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
void TileFetcher::update(const QList<gf::TileKey>& wanted) {
    for (const gf::TileKey& key : wanted) {
        if (m_queue.full()) break;
        if (key.source < 0 || key.source >= m_sources.size()) continue;
        if (m_queue.admit(key, m_hosts.at(key.source))) start(key);
    }
    m_waiting = 0;
    for (const gf::TileKey& key : wanted) m_waiting += !m_queue.contains(key);
}

/**
 * @brief Lance la production d'une tuile : réseau, calcul procédural ou fichiers locaux.
 *
 * @details Une source procédurale ou locale part directement dans le pool de threads. Une source en ligne donne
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

    if (source.url.isEmpty() || source.url.startsWith(QLatin1String("synthetic://"))) {
        m_pool.start([this, key, source, base, generation] {
            gf::TilePayload p;
            p.key = key;
            QByteArray rgba;
            if (!source.url.isEmpty()) {
                const auto kind = source.url.endsWith(QLatin1String("elevation")) ? gf::SyntheticKind::Elevation
                                : source.url.endsWith(QLatin1String("night"))     ? gf::SyntheticKind::Night
                                                                                  : gf::SyntheticKind::Imagery;
                rgba = gf::syntheticTile(kind, base);
            }
            assemble(source, m_relief, base, std::move(rgba), 256, 256, p);
            deliver(std::move(p), generation);
        });
        return;
    }

    QString url = source.url;
    url.replace(QLatin1String("{z}"), QString::number(base.z));
    url.replace(QLatin1String("{x}"), QString::number(base.x));
    url.replace(QLatin1String("{y}"), QString::number(base.y));
    if (url.contains(QStringLiteral("{bbox}"))) {
        // WMS : emprise de la tuile en mètres Web Mercator, soit ouest, sud, est, nord.
        const double half = gf::kPi * gf::kWgsA, size = 2 * half / double(1ll << base.z);
        const double west = base.x * size - half, north = half - base.y * size;
        url.replace(QLatin1String("{bbox}"), QStringLiteral("%1,%2,%3,%4").arg(west, 0, 'f', 6).arg(north - size, 0, 'f', 6)
                                                  .arg(west + size, 0, 'f', 6).arg(north, 0, 'f', 6));
    }
    QNetworkRequest request{QUrl(url)};
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("GlobeFusion/0.7 (open source, Qt)"));
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, m_offline ? QNetworkRequest::AlwaysCache : QNetworkRequest::PreferCache);
    request.setTransferTimeout(m_timeout);
    QNetworkReply* reply = m_net.get(request);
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
            const QImage image = QImage::fromData(bytes).convertToFormat(QImage::Format_RGBA8888);
            QByteArray rgba;
            if (!image.isNull()) rgba = QByteArray(reinterpret_cast<const char*>(image.constBits()), image.sizeInBytes());
            assemble(source, m_relief, base, std::move(rgba), image.width(), image.height(), p);
            deliver(std::move(p), generation);
        });
    });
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
 */
void TileFetcher::assemble(const LayerSource& source, gf::ReliefProcessor& relief, const gf::TileId& base,
                           QByteArray&& rgba, int width, int height, gf::TilePayload& out) {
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
    const bool detailed = source.local && source.local->heights(id, stack);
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
            if (failed) m_errors[key.source] = QStringLiteral("%1 : réponse illisible").arg(m_hosts.at(key.source));
            finish(key, ok ? FetchQueue::Outcome::Received : failed ? FetchQueue::Outcome::Failed : FetchQueue::Outcome::Absent);
        }
        emit tileReady();
    }, Qt::QueuedConnection);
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
