/**
 * @file
 * @brief Diagnostic d'un fichier raster local.
 *
 * Usage : gf_rasterinfo fichier [epsg] [niveau x y largeur hauteur].
 */
#include "Check.h"
#include "data/LocalLayer.h"
#include <QCoreApplication>
using namespace gf;

/**
 * @brief Point d'entrée.
 *
 * @details Ouvre le fichier avec le même lecteur que l'application. Affiche son format, ses niveaux et son
 * emprise, ou les valeurs brutes d'une fenêtre si elle est précisée.
 *
 * @param argc nombre d'arguments
 * @param argv arguments
 * @return 0 si le fichier est lisible
 */
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    if (args.size() < 2) { say(QStringLiteral("usage : gf_rasterinfo fichier [epsg] [niveau x y largeur hauteur]")); return 2; }
    RasterOptions o;
    if (args.size() > 2) o.epsg = args[2].toInt();
    QString error;
    const auto f = openRaster(args[1], o, error);
    if (!f) { say(error); return 1; }
    if (args.size() > 7) {
        const int w = args[6].toInt(), h = args[7].toInt();
        if (w < 1 || h < 1) return 2;
        QList<float> v(qsizetype(w) * h * f->channels());
        if (!f->read(args[3].toInt(), args[4].toInt(), args[5].toInt(), w, h, v.data())) { say(QStringLiteral("lecture impossible")); return 1; }
        QTextStream out(stdout);
        for (float a : v) out << QString::number(double(a), 'g', 9) << "\n";
        return 0;
    }
    say(QStringLiteral("%1, EPSG:%2, %3 canal(aux)%4, %5").arg(f->format).arg(f->epsg).arg(f->colors)
            .arg(f->alpha ? QStringLiteral(" + alpha") : QString())
            .arg(f->looksLikeElevation() ? QStringLiteral("relief probable") : QStringLiteral("imagerie probable")));
    for (const auto& l : f->levels) say(QStringLiteral("  niveau %1 x %2").arg(l.w).arg(l.h));
    LocalLayer layer;
    if (!layer.add(args[1], o, 0, 0, error)) { say(error); return 1; }
    double lat, lon, size;
    layer.extent(lat, lon, size);
    say(QStringLiteral("  centre %1, %2 ; emprise %3 m ; %4").arg(lat / kDeg, 0, 'f', 6).arg(lon / kDeg, 0, 'f', 6).arg(size, 0, 'f', 0).arg(layer.describe()));
    return 0;
}
