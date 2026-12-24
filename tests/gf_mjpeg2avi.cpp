/**
 * @file
 * @brief Assemble des JPEG en AVI avec l'enregistreur.
 *
 * Usage : gf_mjpeg2avi sortie.avi largeur hauteur ips a.jpg b.jpg ...
 */
#include "Check.h"
#include "capture/AviWriter.h"
#include <QCoreApplication>
#include <QFile>

/**
 * @brief Point d'entrée.
 *
 * @details Ouvre le fichier de sortie, y ajoute chaque JPEG tel quel, puis le ferme et affiche son contenu.
 *
 * @param argc nombre d'arguments
 * @param argv arguments
 * @return 0 en cas de succès
 */
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    if (args.size() < 6) return 2;
    gf::AviWriter avi;
    if (!avi.open(args[1], args[2].toInt(), args[3].toInt(), args[4].toInt())) return 1;
    for (const QString& name : args.mid(5)) {
        QFile jpeg(name);
        if (!jpeg.open(QIODevice::ReadOnly) || !avi.addFrame(jpeg.readAll())) return 1;
    }
    say(QStringLiteral("%1 images, %2 octets").arg(avi.frames()).arg(avi.bytes()));
    return avi.close() ? 0 : 1;
}
