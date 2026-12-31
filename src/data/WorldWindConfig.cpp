/**
 * @file
 * @brief Implémentation de la lecture de worldwind.xml.
 */
#include "WorldWindConfig.h"
#include <QFile>
#include <QXmlStreamReader>
#include <QtGlobal>

namespace gf {

/**
 * @brief Lit un fichier worldwind.xml.
 *
 * @details Parcourt les éléments un à un. L'élément LayerList donne le lien vers les couches ; chaque élément Property
 * est un couple nom et valeur, dont seule la fin du nom compte, après le dernier point. Un nombre illisible ou hors
 * limites est ignoré : une faute dans le fichier n'empêche pas le logiciel de démarrer. Les réglages ne sont copiés
 * qu'à la fin, si tout le document est valide.
 *
 * @param path chemin du fichier
 * @param[out] error raison de l'échec
 * @return faux si le fichier est illisible ; les valeurs par défaut sont alors conservées
 */
bool WorldWindConfig::load(const QString& path, QString& error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = QStringLiteral("Lecture impossible : %1").arg(path);
        return false;
    }
    WorldWindConfig c;
    QXmlStreamReader xml(&file);
    bool recognised = false;
    while (!xml.atEnd()) {
        if (xml.readNext() != QXmlStreamReader::StartElement) continue;
        const QString element = xml.name().toString();
        if (element == QLatin1String("WorldWindConfiguration")) recognised = true;
        if (element == QLatin1String("LayerList")) c.layerList = xml.attributes().value(QLatin1String("href")).toString();
        if (element != QLatin1String("Property")) continue;
        const QString full = xml.attributes().value(QLatin1String("name")).toString();
        const QString text = xml.attributes().value(QLatin1String("value")).toString().trimmed();
        const QString name = full.mid(full.lastIndexOf(QLatin1Char('.')) + 1);
        bool ok = false;
        const double v = text.toDouble(&ok);
        auto within = [&](double lo, double hi) { return ok && v >= lo && v <= hi; };
        if (name == QLatin1String("InitialLatitude") && within(-90, 90)) c.latitude = v;
        else if (name == QLatin1String("InitialLongitude") && within(-180, 180)) { c.longitude = v; c.hasLongitude = true; }
        else if (name == QLatin1String("InitialAltitude") && within(100, 6e7)) c.altitude = v;
        else if (name == QLatin1String("VerticalExaggeration") && within(0.1, 100)) c.exaggeration = v;
        else if (name == QLatin1String("URLReadTimeout") && within(100, 600000)) c.readTimeout = int(v);
        else if (name == QLatin1String("OfflineMode")) c.offline = text.toLower() == QLatin1String("true");
        else if (name == QLatin1String("UrlProxyHost")) c.proxyHost = text;
        else if (name == QLatin1String("UrlProxyPort") && within(1, 65535)) c.proxyPort = int(v);
        else if (name == QLatin1String("EarthElevationModelConfigFile")) c.elevationModel = text;
    }
    if (xml.hasError()) {
        error = QStringLiteral("%1 : %2").arg(path, xml.errorString());
        return false;
    }
    if (!recognised) {
        error = QStringLiteral("%1 : ce n'est pas un fichier de configuration WorldWind").arg(path);
        return false;
    }
    *this = c;
    return true;
}

} // namespace gf
