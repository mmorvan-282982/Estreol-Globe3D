/**
 * @file
 * @brief Implémentation des réglages présentés à l'interface.
 */
#include "Controls.h"
#include "AppConfig.h"
#include "GlobeView.h"
#include <QDesktopServices>
#include <QDir>
#include <QSettings>
#include <QStorageInfo>
#include <QTimeZone>
#include <QTimer>

// --- Lumière ---------------------------------------------------------------------------

/**
 * @details En mode Soleil réel, c'est la vue qui calcule la position et la signale ; les valeurs affichées la suivent sans la modifier.
 */
LightControl::LightControl(GlobeView* globe, QObject* parent)
    : QObject(parent), m_globe(globe), m_azimuth(globe->light().azimuth), m_elevation(globe->light().elevation), m_when(QDateTime::currentDateTimeUtc()) {
    connect(globe, &GlobeView::lightMoved, this, [this](double azimuth, double elevation) {
        m_azimuth = azimuth;
        m_elevation = elevation;
        emit moved();
    });
}

bool LightControl::followCamera() const { return m_globe->light().followCamera; }
bool LightControl::realSun() const { return m_globe->light().realSun; }
QString LightControl::date() const { return m_when.date().toString(QStringLiteral("dd/MM/yyyy")); }
int LightControl::minutes() const { return m_when.time().hour() * 60 + m_when.time().minute(); }

void LightControl::setFollowCamera(bool on) {
    m_globe->light().followCamera = on;
    m_globe->update();
    emit modeChanged();
}

void LightControl::setRealSun(bool on) {
    m_globe->light().realSun = on;
    m_globe->update();
    emit modeChanged();
}

void LightControl::setDate(const QString& text) {
    const QDate day = QDate::fromString(text.trimmed(), QStringLiteral("dd/MM/yyyy"));
    if (day.isValid()) setTime(QDateTime(day, m_when.time(), QTimeZone(QTimeZone::UTC)));
    else emit timeChanged();   // remet la date valable dans le champ
}

void LightControl::setMinutes(int minutes) {
    const int m = qBound(0, minutes, 1439);
    setTime(QDateTime(m_when.date(), QTime(m / 60, m % 60), QTimeZone(QTimeZone::UTC)));
}

void LightControl::addDays(int days) { setTime(m_when.addDays(days)); }

void LightControl::setTime(const QDateTime& when) {
    m_when = when;
    m_globe->setSunTime(when);
    emit timeChanged();
}

void LightControl::place(double azimuth, double elevation) {
    LightSettings& light = m_globe->light();
    light.azimuth = m_azimuth = azimuth;
    light.elevation = m_elevation = elevation;
    emit moved();
    if (light.realSun) setRealSun(false);   // toucher la lumière quitte le Soleil réel
    m_globe->update();
}

// --- Capture vidéo ---------------------------------------------------------------------

/**
 * @details La durée affichée est relue deux fois par seconde, seulement pendant un enregistrement ou sa finalisation.
 */
CaptureControl::CaptureControl(GlobeView* globe, QObject* parent) : QObject(parent), m_globe(globe), m_ffmpeg(!VideoRecorder::ffmpegPath().isEmpty()) {
    const QSettings file(configPath(), QSettings::IniFormat);
    m_directory = QDir::toNativeSeparators(file.value(QStringLiteral("capture/dossier"), VideoRecorder::defaultDirectory()).toString());
    m_format = m_ffmpeg ? qBound(0, file.value(QStringLiteral("capture/format"), 1).toInt(), 2) : 0;
    m_fps = file.value(QStringLiteral("capture/ips"), 30).toInt() == 60 ? 60 : 30;
    connect(&globe->recorder(), &VideoRecorder::finished, this, [this](const QString& path, const QString& error) {
        m_result = error.isEmpty() ? tr("Enregistré : %1").arg(QDir::toNativeSeparators(path)) : tr("Échec : %1").arg(error);
        emit stateChanged();
    });
    auto* tick = new QTimer(this);
    connect(tick, &QTimer::timeout, this, [this] { if (busy()) emit stateChanged(); });
    tick->start(500);
}

bool CaptureControl::recording() const { return m_globe->recorder().isRecording(); }
bool CaptureControl::busy() const { return m_globe->recorder().isBusy(); }
int CaptureControl::seconds() const { return int(m_globe->recordedSeconds()); }

void CaptureControl::setDirectory(const QString& path) {
    m_directory = QDir::toNativeSeparators(path);
    QSettings(configPath(), QSettings::IniFormat).setValue(QStringLiteral("capture/dossier"), m_directory);
    emit choicesChanged();
}

void CaptureControl::chooseDirectory(const QUrl& folder) { if (folder.isLocalFile()) setDirectory(folder.toLocalFile()); }

void CaptureControl::setFormat(int format) {
    m_format = m_ffmpeg ? qBound(0, format, 2) : 0;
    emit choicesChanged();
}

void CaptureControl::setFps(int fps) {
    m_fps = fps == 60 ? 60 : 30;
    emit choicesChanged();
}

void CaptureControl::openDirectory() { QDesktopServices::openUrl(QUrl::fromLocalFile(m_directory)); }

/**
 * @details Les choix sont mémorisés seulement si l'enregistrement démarre ; sinon, la raison de l'échec est affichée.
 */
void CaptureControl::toggle() {
    if (recording()) m_globe->stopRecording();
    else if (!busy()) {
        m_result.clear();
        if (m_globe->startRecording(m_directory, VideoRecorder::Format(m_format), m_fps, m_result)) {
            QSettings file(configPath(), QSettings::IniFormat);
            file.setValue(QStringLiteral("capture/format"), m_format);
            file.setValue(QStringLiteral("capture/ips"), m_fps);
        }
    }
    emit stateChanged();
}

// --- Caches ----------------------------------------------------------------------------

/** @brief Taille en gigaoctets, avec une décimale. */
static QString gigabytes(qint64 bytes) { return CacheControl::tr("%1 Go").arg(double(bytes) / double(qint64(1) << 30), 0, 'f', 1); }

CacheControl::CacheControl(GlobeView* globe, QObject* parent) : QObject(parent), m_globe(globe) {}

int CacheControl::disk() const { return m_globe->diskCache(); }
int CacheControl::images() const { return m_globe->settings().imageCache; }
QString CacheControl::folder() const { return QDir::toNativeSeparators(m_globe->fetcher().diskCachePath()); }

void CacheControl::setImages(int megabytes) {
    m_globe->settings().imageCache = qBound(512, megabytes, 8192);
    m_globe->update();
    emit changed();
}

double CacheControl::diskFill() const { return qBound(0.0, double(m_globe->fetcher().diskCacheUsed()) / double(qint64(qMax(1, disk())) << 30), 1.0); }

double CacheControl::imageFill() const {
    const gf::ImageCacheUse u = m_globe->imageCache();
    return u.limit > 0 ? qBound(0.0, double(u.used) / double(u.limit), 1.0) : 0.0;
}

QString CacheControl::diskUse() const {
    const qint64 free = QStorageInfo(m_globe->fetcher().diskCachePath()).bytesAvailable(), used = m_globe->fetcher().diskCacheUsed();
    QString text = tr("Utilisé : %1 sur %2 Go").arg(gigabytes(used)).arg(disk());
    if (free >= 0) {
        text += tr("\nLibre sur le disque : %1").arg(gigabytes(free));
        if (used + free < qint64(disk()) << 30) text += tr("\nAttention : le disque sera plein avant la limite.");
    }
    return text;
}

QString CacheControl::imageUse() const {
    const gf::ImageCacheUse u = m_globe->imageCache();
    QString text = tr("Utilisé : %1 sur %2").arg(gigabytes(u.used), gigabytes(u.limit));
    if (u.card > 0) text += tr("\nCarte graphique : %1").arg(gigabytes(u.card));
    if (u.limit < qint64(images()) << 20) text += tr("\nRéduit : la carte n'a pas assez de mémoire.");
    return text;
}

QString CacheControl::diskQuestion(int size) const {
    const qint64 used = m_globe->fetcher().diskCacheUsed();
    if (used <= qint64(size) << 30) return {};
    return tr("Le cache occupe %1. Le réduire à %2 Go effacera les données les plus anciennes. Continuer ?").arg(gigabytes(used)).arg(size);
}

void CacheControl::setDisk(int size) {
    m_globe->setDiskCache(qBound(1, size, 1000));
    emit changed();
}

void CacheControl::clearDisk() {
    m_globe->fetcher().clearDiskCache();
    emit changed();
}
