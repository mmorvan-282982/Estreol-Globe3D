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
    /** @brief Destructeur virtuel : la classe sert de base aux formats. */
    virtual ~Sink() = default;
    /**
     * @brief Écrit une image.
     *
     * @param image image à la taille de la vidéo
     * @param repeat nombre d'images de la vidéo qu'elle occupe
     * @return faux en cas d'échec ; error est alors renseigné
     */
    virtual bool write(const QImage& image, int repeat) = 0;
    /**
     * @brief Termine le fichier.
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
     * @param base chemin sans extension
     * @param fps images par seconde
     * @param size dimensions (pixels)
     */
    AviSink(const QString& base, int fps, QSize size) : m_base(base), m_fps(fps), m_size(size) { next(); }
    bool write(const QImage& image, int repeat) override {
        if (!error.isEmpty()) return false;
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        buffer.open(QIODevice::WriteOnly);
        if (!image.save(&buffer, "JPG", 90)) return fail(QStringLiteral("Encodage JPEG impossible"));
        for (int i = 0; i < repeat; ++i) {
            if (m_avi.bytes() + jpeg.size() > gf::AviWriter::kMaxBytes && (!m_avi.close() || !next())) return false;
            if (!m_avi.addFrame(jpeg))
                return fail(QStringLiteral("Écriture impossible (disque plein ?)"));
        }
        return true;
    }
    bool close() override { return m_avi.close() || fail(QStringLiteral("Finalisation du fichier impossible")); }

private:
    /**
     * @brief Note la première erreur.
     *
     * @param e message
     * @return toujours faux
     */
    bool fail(const QString& e) { if (error.isEmpty()) error = e; return false; }
    /**
     * @brief Ouvre le fichier suivant, environ tous les 1,9 Go.
     *
     * @return faux si la création échoue
     */
    bool next() {   // un nouveau fichier environ tous les 1,9 Go
        const QString file = m_part++ ? QStringLiteral("%1_%2.avi").arg(m_base).arg(m_part) : m_base + QStringLiteral(".avi");
        if (path.isEmpty()) path = file;
        return m_avi.open(file, m_size.width(), m_size.height(), m_fps) || fail(QStringLiteral("Création impossible : %1").arg(file));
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
        if (!m_process.waitForStarted(5000)) error = QStringLiteral("ffmpeg ne démarre pas : %1").arg(m_process.errorString());
    }
    bool write(const QImage& image, int repeat) override {
        if (!error.isEmpty()) return false;
        for (int i = 0; i < repeat; ++i) {
            m_process.write(reinterpret_cast<const char*>(image.constBits()), image.sizeInBytes());
            while (m_process.bytesToWrite() > 0)
                if (!m_process.waitForBytesWritten(10000)) return fail();
        }
        return true;
    }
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

QString VideoRecorder::ffmpegPath() { return QStandardPaths::findExecutable(QStringLiteral("ffmpeg")); }
QString VideoRecorder::defaultDirectory() { return QStandardPaths::writableLocation(QStandardPaths::MoviesLocation); }

VideoRecorder::~VideoRecorder() {
    stop();
    join();
}

void VideoRecorder::join() {
    if (!m_thread) return;
    m_thread->wait();
    delete m_thread;
    m_thread = nullptr;
}

bool VideoRecorder::start(const QString& directory, Format format, int fps, int width, int height, QString& error) {
    if (isBusy()) { error = QStringLiteral("L'enregistrement précédent se termine, réessaie dans un instant."); return false; }
    if (directory.isEmpty() || !QDir().mkpath(directory)) { error = QStringLiteral("Dossier inutilisable : %1").arg(directory); return false; }
    const QString base = QDir(directory).absoluteFilePath(
        QStringLiteral("GlobeFusion_") + QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss")));
    // Un essai d'écriture est le seul test fiable des droits sous Windows.
    QFile probe(base + QStringLiteral(".tmp"));
    if (!probe.open(QIODevice::WriteOnly)) { error = QStringLiteral("Écriture refusée dans %1").arg(directory); return false; }
    probe.close();
    probe.remove();
    if (format != AviMjpeg && ffmpegPath().isEmpty()) { error = QStringLiteral("ffmpeg est introuvable dans le PATH."); return false; }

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

void VideoRecorder::stop() {
    if (!m_recording) return;
    m_recording = false;
    { QMutexLocker g(&m_lock); m_stop = true; }
    m_wake.wakeOne();
}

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
                sink->error = QStringLiteral("Moins de 500 Mo libres : enregistrement interrompu.");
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
