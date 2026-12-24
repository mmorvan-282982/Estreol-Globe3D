/**
 * @file
 * @brief Enregistrement vidéo : encodage et écriture dans un thread à part.
 */
#pragma once
#include <QImage>
#include <QObject>
#include <QString>
#include <QMutex>
#include <QQueue>
#include <QThread>
#include <QWaitCondition>

/**
 * @brief Enregistreur vidéo.
 *
 * Les méthodes publiques s'appellent depuis le thread de l'interface.
 */
class VideoRecorder : public QObject {
    Q_OBJECT
public:
    /** @brief Formats de sortie : AVI Motion-JPEG intégré, ou MP4 H.264 par ffmpeg sur le CPU ou la carte NVIDIA. */
    enum Format { AviMjpeg = 0, Mp4Cpu = 1, Mp4Nvidia = 2 };

    /**
     * @brief Construit un enregistreur inactif.
     *
     * @details Ne crée ni fichier ni thread ; start() s'en charge.
     *
     * @param parent objet parent
     */
    explicit VideoRecorder(QObject* parent = nullptr) : QObject(parent) {}
    /** @brief Termine l'enregistrement en cours et attend la fin de l'écriture. */
    ~VideoRecorder() override;

    /**
     * @brief Cherche ffmpeg dans le PATH.
     *
     * @return son chemin, ou une chaîne vide s'il est introuvable
     */
    static QString ffmpegPath();            ///< Vide si ffmpeg est introuvable
    /**
     * @brief Dossier de vidéos de l'utilisateur.
     *
     * @return son chemin
     */
    static QString defaultDirectory();

    /**
     * @brief Commence un enregistrement.
     *
     * @param directory dossier de destination, créé au besoin
     * @param format format de sortie
     * @param fps images par seconde
     * @param width largeur (pixels), ramenée à une valeur paire
     * @param height hauteur (pixels), ramenée à une valeur paire
     * @param[out] error raison de l'échec
     * @return faux si le dossier ou le format n'est pas utilisable
     */
    bool start(const QString& directory, Format format, int fps, int width, int height, QString& error);
    /**
     * @brief Ajoute une image à la file d'encodage.
     *
     * Si l'encodeur est en retard, l'image est abandonnée et la suivante dure plus longtemps.
     *
     * @param rgba pixels RGBA, première ligne en bas
     * @param width largeur (pixels)
     * @param height hauteur (pixels)
     * @param repeat durée, en images de la vidéo
     */
    void push(const quint8* rgba, int width, int height, int repeat);
    /** @brief Demande l'arrêt et rend la main aussitôt ; finished() suit. */
    void stop();                            ///< Rend la main aussitôt ; finished() suit

    /**
     * @brief Indique si un enregistrement est en cours.
     *
     * @details Rend un indicateur modifié uniquement par start() et stop(), dans le thread de l'interface.
     *
     * @return vrai entre start() et stop()
     */
    bool isRecording() const { return m_recording; }
    /**
     * @brief Indique si le thread d'écriture est actif.
     *
     * @details Le pointeur du thread n'est remis à zéro qu'après la fin de l'écriture : il sert donc d'indicateur.
     *
     * @return vrai aussi pendant la finalisation du fichier
     */
    bool isBusy() const { return m_thread != nullptr; }   // vrai aussi pendant la finalisation
    /**
     * @brief Cadence de la vidéo.
     *
     * @details Rend la valeur donnée à start().
     *
     * @return les images par seconde
     */
    int fps() const { return m_fps; }

signals:
    /**
     * @brief Émis quand le fichier est terminé.
     *
     * @param path chemin du premier fichier écrit
     * @param error message d'erreur, vide en cas de succès
     */
    void finished(const QString& path, const QString& error);

private:
    /** @brief Image à encoder et sa durée, en images de la vidéo. */
    struct Frame { QImage image; int repeat; };
    class Sink;
    class AviSink;
    class FfmpegSink;
    /** @brief Attend la fin du thread d'écriture et le détruit. */
    void join();
    /**
     * @brief Corps du thread d'écriture.
     *
     * @param base chemin du fichier, sans extension
     * @param format format de sortie
     * @param fps images par seconde
     * @param size dimensions de la vidéo (pixels)
     */
    void run(QString base, Format format, int fps, QSize size);

    QThread* m_thread = nullptr;   ///< Thread d'écriture, nul au repos
    /** @brief Protège la file et la demande d'arrêt. */
    QMutex m_lock;
    QWaitCondition m_wake;   ///< Réveille le thread d'écriture
    QQueue<Frame> m_queue;   ///< Images en attente
    bool m_stop = false, m_recording = false;   ///< Arrêt demandé ; enregistrement en cours
    /** @brief Cadence, et durée des images abandonnées à reporter. */
    int m_fps = 30, m_carry = 0;
    /** @brief Nombre maximal d'images en attente. */
    static constexpr int kMaxQueue = 10;
};
