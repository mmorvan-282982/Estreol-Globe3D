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

TileFetcher::TileFetcher(gf::ReliefProcessor& relief, std::function<void(gf::TilePayload&&)> sink, QObject* parent)
    : QObject(parent), m_relief(relief), m_sink(std::move(sink)) {
    auto* cache = new QNetworkDiskCache(&m_net);
    cache->setCacheDirectory(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/tiles"));
    cache->setMaximumCacheSize(qint64(2) << 30);
    m_net.setCache(cache);
    m_pool.setMaxThreadCount(qMax(2, QThread::idealThreadCount() - 2));
}

TileFetcher::~TileFetcher() {
    // Aucun thread ne doit survivre à l'objet ni au moteur.
    const auto replies = m_net.findChildren<QNetworkReply*>();
    for (QNetworkReply* r : replies) r->disconnect(this);
    m_pool.clear();
    m_pool.waitForDone();
}

void TileFetcher::setSources(const QList<LayerSource>& sources) {
    ++m_generation;
    m_pool.clear();
    m_pool.waitForDone();
    m_inFlight.clear();
    m_sources = sources;
}

void TileFetcher::update(const QList<gf::TileKey>& wanted) {
    for (const gf::TileKey& key : wanted) {
        if (int(m_inFlight.size()) >= kMaxInFlight) break;
        if (key.source < 0 || key.source >= m_sources.size() || m_inFlight.contains(key)) continue;
        m_inFlight.insert(key);
        start(key);
    }
}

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
    QNetworkRequest request{QUrl(url)};
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("GlobeFusion/0.2 (open source, Qt)"));
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::PreferCache);
    request.setTransferTimeout(20000);
    QNetworkReply* reply = m_net.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, key, source, base, local, generation] {
        reply->deleteLater();
        if (generation != m_generation) return;
        QByteArray bytes;
        if (reply->error() == QNetworkReply::NoError) {
            bytes = reply->readAll();
        } else {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            // 404, 400, 403 : la tuile n'existe pas. Le reste est réessayé plus tard.
            const bool permanent = status == 404 || status == 400 || status == 403;
            if (!permanent || !local) { fail(key, permanent); return; }
        }
        m_pool.start([this, key, bytes, source, base, generation] {
            gf::TilePayload p;
            p.key = key;
            const QImage image = QImage::fromData(bytes).convertToFormat(QImage::Format_RGBA8888);
            QByteArray rgba;
            if (!image.isNull()) rgba = QByteArray(reinterpret_cast<const char*>(image.constBits()), image.sizeInBytes());
            assemble(source, m_relief, base, std::move(rgba), image.width(), image.height(), p);
            deliver(std::move(p), generation);
        });
    });
}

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

void TileFetcher::deliver(gf::TilePayload&& payload, int generation) {
    // setSources() attend la fin des threads avant de changer de catalogue :
    // une tuile remise ici appartient donc toujours au catalogue courant.
    const gf::TileKey key = payload.key;
    m_sink(std::move(payload));
    QMetaObject::invokeMethod(this, [this, key, generation] {
        if (generation == m_generation) m_inFlight.remove(key);
        emit tileReady();
    }, Qt::QueuedConnection);
}

void TileFetcher::fail(const gf::TileKey& key, bool permanent) {
    gf::TilePayload p;
    p.key = key;
    p.permanentFailure = permanent;
    m_sink(std::move(p));
    m_inFlight.remove(key);
    emit tileReady();
    // Réveille l'affichage quand le moteur acceptera un nouvel essai.
    if (!permanent) QTimer::singleShot(16000, this, &TileFetcher::tileReady);
}
