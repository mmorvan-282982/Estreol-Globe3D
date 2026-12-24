/**
 * @file
 * @brief Écriture de fichiers AVI en Motion-JPEG, sans bibliothèque vidéo.
 */
#pragma once
#include <QByteArray>
#include <QFile>
#include <QList>
#include <QString>

namespace gf {

/** @brief Fichier AVI dont chaque image est un JPEG complet. */
class AviWriter {
public:
    /** @brief Taille conseillée par fichier : au-delà, l'index AVI classique (32 bits) devient fragile. */
    static constexpr qint64 kMaxBytes = qint64(1900) << 20;

    /**
     * @brief Crée un enregistreur sans fichier ouvert.
     *
     * @details Ne touche pas au disque ; open() crée le fichier.
     */
    AviWriter() = default;
    /**
     * @brief Termine le fichier s'il est encore ouvert.
     *
     * @details Appelle close(), sans effet si le fichier est déjà fermé, pour ne jamais laisser un AVI sans index.
     */
    ~AviWriter() { close(); }
    Q_DISABLE_COPY(AviWriter)
    /**
     * @brief Crée le fichier ; termine d'abord le précédent.
     *
     * @param path chemin du fichier
     * @param width largeur des images (pixels)
     * @param height hauteur des images (pixels)
     * @param fps images par seconde
     * @return faux si le fichier ne peut pas être créé
     */
    bool open(const QString& path, int width, int height, int fps);
    /**
     * @brief Ajoute une image.
     *
     * @param jpeg image JPEG complète
     * @return faux si l'écriture échoue
     */
    bool addFrame(const QByteArray& jpeg);
    /**
     * @brief Écrit l'index et les tailles définitives, puis ferme le fichier.
     *
     * @return faux si une écriture a échoué depuis l'ouverture
     */
    bool close();                       ///< Écrit l'index et les tailles définitives
    /**
     * @brief Taille écrite jusqu'ici.
     *
     * @details Rend la position d'écriture suivie en mémoire, sans interroger le disque.
     *
     * @return la taille (octets)
     */
    qint64 bytes() const { return m_pos; }
    /**
     * @brief Nombre d'images écrites.
     *
     * @details Rend le nombre d'entrées de l'index.
     *
     * @return le nombre d'images
     */
    int frames() const { return int(m_index.size()); }

private:
    /** @brief Position et taille d'une image dans le fichier. */
    struct Entry { quint32 offset, size; };
    /** @brief Écrit l'en-tête avec les valeurs connues ; rappelée à la fermeture. */
    void header();
    /** @brief Fichier en cours. */
    QFile m_file;
    /** @brief Index des images. */
    QList<Entry> m_index;
    /** @brief Position d'écriture et début du bloc d'images (octets). */
    qint64 m_pos = 0, m_movi = 0;
    /** @brief Taille de la plus grande image (octets). */
    quint32 m_largest = 0;
    /** @brief Dimensions et cadence. */
    int m_w = 0, m_h = 0, m_fps = 30;
    /** @brief Faux dès qu'une écriture échoue. */
    bool m_ok = false;
};

} // namespace gf
