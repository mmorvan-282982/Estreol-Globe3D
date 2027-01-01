/**
 * @file
 * @brief Implémentation du panneau des paramètres.
 */
#include "SettingsPanel.h"
#include "GlobeWidget.h"
#include "Language.h"
#include <QComboBox>
#include <QDir>
#include <QFormLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QStorageInfo>
#include <QTimer>

// Les questions appartiennent à la fenêtre principale : une boîte rattachée au panneau prendrait son style transparent, illisible.

/** @brief Taille en gigaoctets, avec une décimale. */
static QString gigabytes(qint64 bytes) { return SettingsPanel::tr("%1 Go").arg(double(bytes) / double(qint64(1) << 30), 0, 'f', 1); }

/** @brief Liste de tailles ; une valeur écrite à la main dans la configuration y est ajoutée. */
static QComboBox* sizeList(const QList<int>& values, int current, int perGigabyte) {
    auto* box = new QComboBox;
    for (int v : values) box->addItem(SettingsPanel::tr("%1 Go").arg(v / perGigabyte), v);
    if (box->findData(current) < 0) box->addItem(SettingsPanel::tr("%1 Go").arg(double(current) / perGigabyte), current);
    box->setCurrentIndex(box->findData(current));
    return box;
}

SettingsPanel::SettingsPanel(GlobeWidget* globe, OverlayPanel* above)
    : OverlayPanel(globe, above, tr("Paramètres"), QStringLiteral("parametres/opacite")) {
    auto* box = new QWidget;
    auto* form = new QFormLayout(box);
    form->setContentsMargins(0, 0, 0, 0);
    auto* interfaceTitle = new QLabel(tr("Interface"));
    interfaceTitle->setObjectName(QStringLiteral("titre"));
    form->addRow(interfaceTitle);
    m_language = new QComboBox;
    for (const Language& l : languages()) m_language->addItem(l.name, l.code);
    m_language->setCurrentIndex(m_language->findData(savedLanguage()));
    connect(m_language, QOverload<int>::of(&QComboBox::activated), this, [this](int) { chooseLanguage(m_language->currentData().toString()); });
    form->addRow(tr("Langue"), m_language);

    auto* title = new QLabel(tr("Cache"));
    title->setObjectName(QStringLiteral("titre"));
    form->addRow(title);

    m_disk = sizeList({1, 2, 5, 10, 20, 50, 100}, globe->diskCache(), 1);
    m_disk->setToolTip(tr("Images et relief déjà téléchargés, gardés d'un lancement à l'autre.\nDossier : %1").arg(QDir::toNativeSeparators(globe->fetcher().diskCachePath())));
    connect(m_disk, QOverload<int>::of(&QComboBox::activated), this, [this](int) { chooseDisk(m_disk->currentData().toInt()); });
    form->addRow(tr("Disque"), m_disk);
    m_diskUse = new QLabel;
    m_diskUse->setWordWrap(true);
    form->addRow(m_diskUse);
    auto* clear = new QPushButton(tr("Vider le cache disque"));
    connect(clear, &QPushButton::clicked, this, [this] {
        const QString text = tr("Effacer toutes les images et tout le relief déjà téléchargés ? Ils devront être téléchargés de nouveau.");
        if (QMessageBox::question(m_globe->window(), tr("Cache disque"), text) != QMessageBox::Yes) return;
        m_globe->fetcher().clearDiskCache();
        refresh();
    });
    form->addRow(clear);

    auto* images = sizeList({1024, 2048, 3072, 4096, 5120}, globe->settings().imageCache, 1024);
    images->setToolTip(tr("Images prêtes à l'affichage. Plus grand : moins d'images floues à l'horizon et moins de rechargements.\nLimité à 60 % de la mémoire de la carte ; le relief et les bâtiments s'y ajoutent."));
    connect(images, QOverload<int>::of(&QComboBox::activated), this, [this, images](int) {
        m_globe->settings().imageCache = images->currentData().toInt();
        m_globe->update();
        refresh();
    });
    form->addRow(tr("Mémoire graphique"), images);
    m_imageUse = new QLabel;
    m_imageUse->setWordWrap(true);
    form->addRow(m_imageUse);
    setSections({box});
    setExpanded(false);

    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, [this] { if (isExpanded() && isVisible()) refresh(); });
    timer->start(1000);
}

void SettingsPanel::refresh() {
    const qint64 free = QStorageInfo(m_globe->fetcher().diskCachePath()).bytesAvailable(), used = m_globe->fetcher().diskCacheUsed();
    QString disk = tr("Utilisé : %1 sur %2 Go").arg(gigabytes(used)).arg(m_globe->diskCache());
    if (free >= 0) {
        disk += tr("\nLibre sur le disque : %1").arg(gigabytes(free));
        if (used + free < qint64(m_globe->diskCache()) << 30) disk += tr("\nAttention : le disque sera plein avant la limite.");
    }
    m_diskUse->setText(disk);
    const gf::ImageCacheUse u = m_globe->imageCache();
    QString images = tr("Utilisé : %1 sur %2").arg(gigabytes(u.used), gigabytes(u.limit));
    if (u.card > 0) images += tr("\nCarte graphique : %1").arg(gigabytes(u.card));
    if (u.limit < qint64(m_globe->settings().imageCache) << 20) images += tr("\nRéduit : la carte n'a pas assez de mémoire.");
    m_imageUse->setText(images);
}

void SettingsPanel::chooseLanguage(const QString& code) {
    if (code == savedLanguage()) return;
    saveLanguage(code);
    const QString text = tr("La langue changera au prochain lancement. Redémarrer maintenant ?");
    if (QMessageBox::question(m_globe->window(), tr("Langue"), text) != QMessageBox::Yes) return;
    QWidget* window = m_globe->window();
    // Après ce clic : fermer la fenêtre enregistre la configuration, et détruirait ce panneau pendant qu'il répond encore.
    QTimer::singleShot(0, window, [window] { if (window->close()) restartApplication(); });
}

void SettingsPanel::chooseDisk(int gigabytes_) {
    const qint64 limit = qint64(gigabytes_) << 30, used = m_globe->fetcher().diskCacheUsed();
    if (used > limit) {
        const QString text = tr("Le cache occupe %1. Le réduire à %2 Go effacera les données les plus anciennes. Continuer ?").arg(gigabytes(used)).arg(gigabytes_);
        if (QMessageBox::question(m_globe->window(), tr("Cache disque"), text) != QMessageBox::Yes) {
            m_disk->setCurrentIndex(m_disk->findData(m_globe->diskCache()));
            return;
        }
    }
    m_globe->setDiskCache(gigabytes_);
    refresh();
}
