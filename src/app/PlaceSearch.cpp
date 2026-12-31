/**
 * @file
 * @brief Implémentation de la recherche de lieux.
 */
#include "PlaceSearch.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>
#include <QtMath>

/**
 * @brief Crée la recherche.
 *
 * @details Ne contacte aucun serveur avant le premier appel à search().
 *
 * @param parent objet parent
 */
PlaceSearch::PlaceSearch(QObject* parent) : QObject(parent) {}

/**
 * @brief Lance une recherche.
 *
 * @details Rend aussitôt un résultat déjà connu. Sinon, attend si besoin qu'une seconde se soit écoulée depuis la requête
 * précédente, comme l'exige le serveur, puis envoie la requête. Une recherche plus récente annule les précédentes.
 *
 * @param text nom ou adresse
 */
void PlaceSearch::search(const QString& text) {
    const int ticket = ++m_ticket;
    const QString key = text.trimmed().toLower();
    if (key.isEmpty()) return;
    if (m_known.contains(key)) { emit found(m_known.value(key)); return; }
    const int wait = m_last.isValid() ? qMax(0, 1100 - int(m_last.elapsed())) : 0;
    QTimer::singleShot(wait, this, [this, ticket, key] {
        if (ticket != m_ticket) return;
        m_last.start();
        QNetworkRequest request{QUrl(QStringLiteral("https://nominatim.openstreetmap.org/search?format=jsonv2&limit=8&accept-language=fr&q=")
                                     + QString::fromLatin1(QUrl::toPercentEncoding(key)))};
        request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("EstreolGlobe3D/0.7 (open source, Qt)"));
        request.setTransferTimeout(15000);
        QNetworkReply* reply = m_net.get(request);
        connect(reply, &QNetworkReply::finished, this, [this, reply, ticket, key] {
            reply->deleteLater();
            if (ticket != m_ticket) return;
            if (reply->error() != QNetworkReply::NoError) { emit failed(reply->errorString()); return; }
            const QList<Place> places = decode(reply->readAll());
            m_known.insert(key, places);
            emit found(places);
        });
    });
}

/**
 * @brief Lit la réponse du serveur.
 *
 * @details La réponse est un tableau de lieux dont les nombres sont écrits comme des textes. L'emprise de chaque lieu donne
 * la distance de la caméra : un pays est vu de loin, un monument de près. Un lieu sans position valide est ignoré.
 *
 * @param json réponse
 * @return les lieux, du plus au moins pertinent ; vide si la réponse est illisible
 */
QList<Place> PlaceSearch::decode(const QByteArray& json) {
    QJsonParseError parse;
    const QJsonArray items = QJsonDocument::fromJson(json, &parse).array();
    QList<Place> out;
    for (const QJsonValue& item : items) {
        const QJsonObject o = item.toObject();
        Place p;
        bool okLat = false, okLon = false;
        p.name = o.value(QStringLiteral("display_name")).toString();
        p.lat = o.value(QStringLiteral("lat")).toString().toDouble(&okLat);
        p.lon = o.value(QStringLiteral("lon")).toString().toDouble(&okLon);
        if (!okLat || !okLon || qAbs(p.lat) > 90 || qAbs(p.lon) > 180) continue;
        const QJsonArray box = o.value(QStringLiteral("boundingbox")).toArray();   // sud, nord, ouest, est
        if (box.size() == 4) {
            const double height = box.at(1).toString().toDouble() - box.at(0).toString().toDouble();
            const double width = (box.at(3).toString().toDouble() - box.at(2).toString().toDouble()) * qCos(qDegreesToRadians(p.lat));
            p.range = qBound(800.0, qMax(height, width) * 111320.0 * 1.6, 1.5e7);
        }
        out.append(p);
    }
    return out;
}
