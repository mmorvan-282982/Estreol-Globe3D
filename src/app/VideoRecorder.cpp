/**
 * @file
 * @brief Implémentation de l'enregistreur et de ses formats de sortie.
 */
#include "VideoRecorder.h"
#include "capture/AviWriter.h"
#include <QBuffer>
#include <QByteArray>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QPainter>
#include <QProcess>
#include <QScopedPointer>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QStringList>
#include <cstring>

// --- Formats de sortie --------------------------------------------------------------

/** @brief Destination d'une vidéo ; utilisée uniquement dans le thread d'écriture. */
class VideoRecorder::Sink {
public:
    /**
     * @brief Destructeur virtuel : la classe sert de base aux formats.
     *
     * @details N'a rien à libérer lui-même, mais garantit la destruction du format concret.
     */
    virtual ~Sink() = default;
    /**
     * @brief Écrit une image.
     *
     * @details Méthode abstraite, définie par chaque format.
     *
     * @param image image à la taille de la vidéo
     * @param repeat nombre d'images de la vidéo qu'elle occupe
     * @return faux en cas d'échec ; error est alors renseigné
     */
    virtual bool write(const QImage& image, int repeat) = 0;
    /**
     * @brief Termine le fichier.
     *
     * @details Méthode abstraite, définie par chaque format.
     *
     * @return faux en cas d'échec ; error est alors renseigné
     */
    virtual bool close() = 0;
    /** @brief Chemin du premier fichier, et message d'erreur. */
    QString path, error;
};

/** @brief Motion-JPEG : toujours disponible, fichiers volumineux, relu partout. */
class VideoRecorder::AviSink final : public Sink {
public:
    /**
     * @brief Crée le premier fichier.
     *
     * @details Mémorise les réglages et ouvre le premier fichier avec next().
     *
     * @param base chemin sans extension
     * @param fps images par seconde
     * @param size dimensions (pixels)
     */
    AviSink(const QString& base, int fps, QSize size) : m_base(base), m_fps(fps), m_size(size) { next(); }
    /**
     * @brief Encode l'image en JPEG et l'ajoute au fichier.
     *
     * @details L'encodage n'est fait qu'une fois, même si l'image est répétée. Quand le fichier approche de sa
     * taille limite, il est fermé et un autre est ouvert.
     *
     * @param image image à la taille de la vidéo
     * @param repeat nombre d'images de la vidéo qu'elle occupe
     * @return faux en cas d'échec ; error est alors renseigné
     */
    bool write(const QImage& image, int repeat) override {
        if (!error.isEmpty()) return false;
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        buffer.open(QIODevice::WriteOnly);
        if (!image.save(&buffer, "JPG", 90)) return fail(VideoRecorder::tr("Encodage JPEG impossible"));
        for (int i = 0; i < repeat; ++i) {
            if (m_avi.bytes() + jpeg.size() > gf::AviWriter::kMaxBytes && (!m_avi.close() || !next())) return false;
            if (!m_avi.addFrame(jpeg))
                return fail(VideoRecorder::tr("Écriture impossible (disque plein ?)"));
        }
        return true;
    }
    /**
     * @brief Termine le fichier AVI.
     *
     * @details Écrit l'index et l'en-tête définitif par AviWriter::close().
     *
     * @return faux en cas d'échec ; error est alors renseigné
     */
    bool close() override { return m_avi.close() || fail(VideoRecorder::tr("Finalisation du fichier impossible")); }

private:
    /**
     * @brief Note la première erreur.
     *
     * @details Ne garde que le premier message, le plus proche de la cause. Rendre faux permet de l'écrire
     * directement dans un return.
     *
     * @param e message
     * @return toujours faux
     */
    bool fail(const QString& e) { if (error.isEmpty()) error = e; return false; }
    /**
     * @brief Ouvre le fichier suivant, environ tous les 1,9 Go.
     *
     * @details Numérote les fichiers à partir du deuxième et retient le chemin du premier, seul affiché à
     * l'utilisateur.
     *
     * @return faux si la création échoue
     */
    bool next() {   // un nouveau fichier environ tous les 1,9 Go
        const QString file = m_part++ ? QStringLiteral("%1_%2.avi").arg(m_base).arg(m_part) : m_base + QStringLiteral(".avi");
        if (path.isEmpty()) path = file;
        return m_avi.open(file, m_size.width(), m_size.height(), m_fps) || fail(VideoRecorder::tr("Création impossible : %1").arg(file));
    }
    gf::AviWriter m_avi;
    QString m_base;
    int m_fps, m_part = 0;
    QSize m_size;
};

/** @brief H.264 : les images brutes sont envoyées à ffmpeg, installé à part par l'utilisateur. */
class VideoRecorder::FfmpegSink final : public Sink {
public:
    /**
     * @brief Démarre ffmpeg.
     *
     * @details Lance ffmpeg avec des arguments séparés, sans passer par un interpréteur de commandes, pour lire
     * des images brutes sur son entrée standard. Attend ensuite 5 secondes au plus que le programme démarre.
     *
     * @param base chemin sans extension
     * @param format encodage sur le CPU ou la carte NVIDIA
     * @param fps images par seconde
     * @param size dimensions (pixels)
     */
    FfmpegSink(const QString& base, Format format, int fps, QSize size) {
        path = base + QStringLiteral(".mp4");
        QStringList args{QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-f"), QStringLiteral("rawvideo"),
                         QStringLiteral("-pix_fmt"), QStringLiteral("rgba"), QStringLiteral("-s"),
                         QStringLiteral("%1x%2").arg(size.width()).arg(size.height()), QStringLiteral("-r"), QString::number(fps),
                         QStringLiteral("-i"), QStringLiteral("-"), QStringLiteral("-an")};
        if (format == Mp4Nvidia)
            args << QStringLiteral("-c:v") << QStringLiteral("h264_nvenc") << QStringLiteral("-preset") << QStringLiteral("p5")
                 << QStringLiteral("-cq") << QStringLiteral("20") << QStringLiteral("-b:v") << QStringLiteral("0");
        else
            args << QStringLiteral("-c:v") << QStringLiteral("libx264") << QStringLiteral("-preset") << QStringLiteral("veryfast")
                 << QStringLiteral("-crf") << QStringLiteral("19");
        args << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p") << QStringLiteral("-movflags") << QStringLiteral("+faststart") << path;
        m_process.start(VideoRecorder::ffmpegPath(), args);
        if (!m_process.waitForStarted(5000)) error = VideoRecorder::tr("ffmpeg ne démarre pas : %1").arg(m_process.errorString());
    }
    /**
     * @brief Envoie les pixels bruts à ffmpeg.
     *
     * @details Attend que chaque image soit transmise avant de continuer : la mémoire ne se remplit donc pas si
     * ffmpeg est plus lent. Dix secondes sans progrès sont traitées comme un échec.
     *
     * @param image image à la taille de la vidéo
     * @param repeat nombre d'images de la vidéo qu'elle occupe
     * @return faux en cas d'échec ; error est alors renseigné
     */
    bool write(const QImage& image, int repeat) override {
        if (!error.isEmpty()) return false;
        for (int i = 0; i < repeat; ++i) {
            m_process.write(reinterpret_cast<const char*>(image.constBits()), image.sizeInBytes());
            while (m_process.bytesToWrite() > 0)
                if (!m_process.waitForBytesWritten(10000)) return fail();
        }
        return true;
    }
    /**
     * @brief Ferme l'entrée de ffmpeg et attend qu'il termine le fichier.
     *
     * @details La fin de l'entrée signale la fin de la vidéo. Au-delà d'une minute, ffmpeg est arrêté de force.
     * Son code de sortie indique si le fichier est valable.
     *
     * @return faux en cas d'échec ; error est alors renseigné
     */
    bool close() override {
        if (m_process.state() == QProcess::NotRunning) return error.isEmpty() ? fail() : false;
        m_process.closeWriteChannel();
        if (!m_process.waitForFinished(60000)) { m_process.kill(); m_process.waitForFinished(2000); return fail(); }
        return (m_process.exitStatus() == QProcess::NormalExit && m_process.exitCode() == 0) || fail();
    }

private:
    /**
     * @brief Note la première erreur, avec le message de ffmpeg.
     *
     * @details Lit ce que ffmpeg a écrit sur sa sortie d'erreur, limité à 400 caractères, ou à défaut l'erreur du
     * système.
     *
     * @return toujours faux
     */
    bool fail() {
        if (error.isEmpty()) {
            const QString detail = QString::fromUtf8(m_process.readAllStandardError()).trimmed().left(400);
            error = QStringLiteral("ffmpeg : %1").arg(detail.isEmpty() ? m_process.errorString() : detail);
        }
        return false;
    }
    QProcess m_process;
};

// --- Enregistreur ---------------------------------------------------------------------

/**
 * @brief Cherche ffmpeg dans le PATH.
 *
 * @details Demande à Qt de chercher l'exécutable dans les dossiers du PATH.
 *
 * @return son chemin, ou une chaîne vide s'il est introuvable
 */
QString VideoRecorder::ffmpegPath() { return QStandardPaths::findExecutable(QStringLiteral("ffmpeg")); }
/**
 * @brief Dossier de vidéos de l'utilisateur.
 *
 * @details Demande à Qt l'emplacement standard du système.
 *
 * @return son chemin
 */
QString VideoRecorder::defaultDirectory() { return QStandardPaths::writableLocation(QStandardPaths::MoviesLocation); }

/**
 * @brief Termine l'enregistrement en cours et attend la fin de l'écriture.
 *
 * @details Demande l'arrêt, puis attend que la file soit vidée et le fichier finalisé.
 */
VideoRecorder::~VideoRecorder() {
    stop();
    join();
}

/**
 * @brief Attend la fin du thread d'écriture et le détruit.
 *
 * @details Attend le thread s'il existe, le détruit et remet le pointeur à zéro, ce qui autorise un nouvel
 * enregistrement.
 */
void VideoRecorder::join() {
    if (!m_thread) return;
    m_thread->wait();
    delete m_thread;
    m_thread = nullptr;
}

/**
 * @brief Commence un enregistrement.
 *
 * @details Crée le dossier au besoin et y écrit un fichier d'essai, seul test fiable des droits sous Windows.
 * Choisit un nom daté, réinitialise la file, puis lance le thread d'écriture.
 *
 * @param directory dossier de destination, créé au besoin
 * @param format format de sortie
 * @param fps images par seconde
 * @param width largeur (pixels), ramenée à une valeur paire
 * @param height hauteur (pixels), ramenée à une valeur paire
 * @param[out] error raison de l'échec
 * @return faux si le dossier ou le format n'est pas utilisable
 */
bool VideoRecorder::start(const QString& directory, Format format, int fps, int width, int height, QString& error) {
    if (isBusy()) { error = VideoRecorder::tr("L'enregistrement précédent se termine, réessaie dans un instant."); return false; }
    if (directory.isEmpty() || !QDir().mkpath(directory)) { error = VideoRecorder::tr("Dossier inutilisable : %1").arg(directory); return false; }
    const QString base = QDir(directory).absoluteFilePath(
        QStringLiteral("EstreolGlobe3D_") + QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss")));
    // Un essai d'écriture est le seul test fiable des droits sous Windows.
    QFile probe(base + QStringLiteral(".tmp"));
    if (!probe.open(QIODevice::WriteOnly)) { error = VideoRecorder::tr("Écriture refusée dans %1").arg(directory); return false; }
    probe.close();
    probe.remove();
    if (format != AviMjpeg && ffmpegPath().isEmpty()) { error = VideoRecorder::tr("ffmpeg est introuvable dans le PATH."); return false; }

    m_queue.clear();
    m_stop = false;
    m_carry = 0;
    m_fps = fps;
    const QSize size(width & ~1, height & ~1);   // le H.264 exige des dimensions paires
    m_thread = QThread::create([this, base, format, fps, size] { run(base, format, fps, size); });
    m_thread->start();
    m_recording = true;
    return true;
}

/**
 * @brief Ajoute une image à la file d'encodage.
 *
 * @details Si la file est pleine, reporte la durée de l'image sur la suivante. Sinon, copie les pixels en
 * inversant l'ordre des lignes, car la copie commence par le bas, ajoute l'image à la file et réveille le thread
 * d'écriture.
 *
 * @param rgba pixels RGBA, première ligne en bas
 * @param width largeur (pixels)
 * @param height hauteur (pixels)
 * @param repeat durée, en images de la vidéo
 */
void VideoRecorder::push(const quint8* rgba, int width, int height, int repeat) {
    if (!m_recording) return;
    {
        QMutexLocker g(&m_lock);
        if (m_queue.size() >= kMaxQueue) {   // encodeur en retard : l'image suivante durera plus longtemps
            m_carry += repeat;
            return;
        }
    }
    QImage image(width, height, QImage::Format_RGBX8888);
    const qsizetype row = qsizetype(width) * 4;
    for (int y = 0; y < height; ++y) std::memcpy(image.scanLine(height - 1 - y), rgba + y * row, size_t(row));
    {
        QMutexLocker g(&m_lock);
        m_queue.enqueue({image, repeat + m_carry});
    }
    m_carry = 0;
    m_wake.wakeOne();
}

/**
 * @brief Demande l'arrêt et rend la main aussitôt ; finished() suit.
 *
 * @details Lève l'indicateur d'arrêt sous verrou et réveille le thread, qui écrira encore les images en attente.
 */
void VideoRecorder::stop() {
    if (!m_recording) return;
    m_recording = false;
    { QMutexLocker g(&m_lock); m_stop = true; }
    m_wake.wakeOne();
}

/**
 * @brief Corps du thread d'écriture.
 *
 * @details Crée le format de sortie, puis attend les images et les écrit une à une. Une image d'une autre taille
 * est recadrée, ou réduite avec des bandes noires. L'espace disque est contrôlé toutes les 60 images. Après une
 * erreur, la file est vidée sans écrire. À la fin, le fichier est fermé et finished() est émis depuis le thread de
 * l'interface.
 *
 * @param base chemin du fichier, sans extension
 * @param format format de sortie
 * @param fps images par seconde
 * @param size dimensions de la vidéo (pixels)
 */
void VideoRecorder::run(QString base, Format format, int fps, QSize size) {
    QScopedPointer<Sink> sink(format == AviMjpeg ? static_cast<Sink*>(new AviSink(base, fps, size)) : new FfmpegSink(base, format, fps, size));
    const QStorageInfo disk(QFileInfo(base).absolutePath());
    bool ok = sink->error.isEmpty();
    int count = 0;
    for (;;) {
        Frame f;
        {
            const QMutexLocker g(&m_lock);
            while (!m_stop && m_queue.isEmpty()) m_wake.wait(&m_lock);
            if (m_queue.isEmpty()) break;
            f = m_queue.dequeue();
        }
        if (!ok) continue;   // après une erreur, on vide la file sans écrire
        if (f.image.width() != size.width() || f.image.height() != size.height()) {
            // La taille d'une vidéo est fixe : si la fenêtre change, on ajoute des bandes noires.
            const bool crop = f.image.width() - size.width() <= 1 && f.image.height() - size.height() <= 1 &&
                              f.image.width() >= size.width() && f.image.height() >= size.height();
            if (crop) f.image = f.image.copy(0, 0, size.width(), size.height());
            else {
                QImage canvas(size, QImage::Format_RGBX8888);
                canvas.fill(Qt::black);
                const QImage scaled = f.image.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                QPainter p(&canvas);
                p.drawImage((size.width() - scaled.width()) / 2, (size.height() - scaled.height()) / 2, scaled);
                p.end();
                f.image = canvas;
            }
        }
        ok = sink->write(f.image, f.repeat);
        if (ok && ++count % 60 == 0) {
            QStorageInfo now(disk);
            now.refresh();
            if (now.isValid() && now.bytesAvailable() < (qint64(500) << 20)) {
                sink->error = VideoRecorder::tr("Moins de 500 Mo libres : enregistrement interrompu.");
                ok = false;
            }
        }
        if (!ok) QMetaObject::invokeMethod(this, [this] { stop(); }, Qt::QueuedConnection);
    }
    sink->close();
    const QString path = sink->path, error = sink->error;
    sink.reset();
    QMetaObject::invokeMethod(this, [this, path, error] {
        join();
        emit finished(path, error);
    }, Qt::QueuedConnection);
}
