/**
 * @file
 * @brief Implémentation de la fenêtre principale.
 */
#include "MainWindow.h"
#include "Controls.h"
#include "DataPanel.h"
#include "ToolPanel.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QProgressBar>
#include <QScrollArea>
#include <QSslSocket>
#include <QStatusBar>
#include <QTimer>
#include <QVBoxLayout>
#include <functional>

/**
 * @brief Construit la fenêtre et charge un catalogue.
 *
 * @details Crée la vue au centre, le volet des réglages à droite et les attributions en bas. Ajoute ensuite les
 * menus, relie les signaux de la vue à la barre d'état et aux messages d'erreur, pose le panneau d'outils sur la
 * vue, puis charge le catalogue.
 *
 * @param catalogPath chemin du catalogue
 * @param config réglages de départ
 * @param procedural vrai pour cocher la planète procédurale au lieu des données en ligne
 */
MainWindow::MainWindow(const QString& catalogPath, const gf::WorldWindConfig& config, bool procedural) {
    setWindowTitle(QStringLiteral("GlobeFusion %1").arg(QCoreApplication::applicationVersion()));
    resize(1500, 900);
    m_globe = new GlobeWidget(this);
    setCentralWidget(m_globe);
    m_globe->applyConfig(config);   // avant les panneaux, qui lisent les réglages

    auto* panel = new QWidget;
    auto* column = new QVBoxLayout(panel);
    column->addWidget(buildSettingsPanel());
    column->addStretch(1);
    auto* scroll = new QScrollArea;
    scroll->setWidget(panel);
    scroll->setWidgetResizable(true);
    auto* dock = new QDockWidget(tr("Réglages"), this);
    dock->setWidget(scroll);
    dock->setMinimumWidth(300);
    addDockWidget(Qt::RightDockWidgetArea, dock);

    // Les licences des données imposent d'afficher les attributions.
    m_attribution = new QLabel;
    m_attribution->setWordWrap(true);
    m_attribution->setMargin(4);
    auto* credits = new QDockWidget(tr("Sources des données"), this);
    credits->setFeatures(QDockWidget::NoDockWidgetFeatures);
    credits->setWidget(m_attribution);
    addDockWidget(Qt::BottomDockWidgetArea, credits);

    QMenu* file = menuBar()->addMenu(tr("&Fichier"));
    file->addAction(tr("Afficher les données en ligne"), this, [this, catalogPath] { openCatalog(catalogPath); });
    file->addAction(tr("Afficher la planète procédurale (sans réseau)"), this, [this, catalogPath] { openCatalog(catalogPath, true); });
    file->addAction(tr("Ouvrir un catalogue de couches..."), this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Catalogue"), QCoreApplication::applicationDirPath() + QStringLiteral("/data"), tr("JSON (*.json)"));
        if (!path.isEmpty()) openCatalog(path);
    });
    file->addAction(tr("Ajouter une imagerie locale..."), this, [this] { addLocal(gf::LayerType::Imagery); });
    file->addAction(tr("Ajouter un relief local..."), this, [this] { addLocal(gf::LayerType::Elevation); });
    file->addAction(tr("Quitter"), this, &QWidget::close);
    QMenu* view = menuBar()->addMenu(tr("&Affichage"));
    QAction* reload = view->addAction(tr("Recharger les shaders"), m_globe, &GlobeWidget::reloadShaders);
    reload->setShortcut(QKeySequence(Qt::Key_F5));
    QMenu* go = menuBar()->addMenu(tr("A&ller à"));
    const struct { const char* name; double lat, lon, range; } places[] = {
        {"Mont Blanc", 45.8326, 6.8652, 2.5e4}, {"Everest", 27.9881, 86.9250, 4.0e4},
        {"Grand Canyon", 36.1000, -112.1000, 4.0e4}, {"Piton de la Fournaise", -21.2440, 55.7080, 2.0e4},
        {"Vue globale", 30.0, 5.0, 1.7e7}};
    for (const auto& p : places)
        go->addAction(QString::fromUtf8(p.name), this, [this, p] { m_globe->flyTo(p.lat, p.lon, p.range); });

    connect(m_globe, &GlobeWidget::statusChanged, this, [this](const QString& t) { statusBar()->showMessage(t); });
    connect(m_globe, &GlobeWidget::initialized, this, [this](const QString& d) { setWindowTitle(QStringLiteral("GlobeFusion %1 - %2").arg(QCoreApplication::applicationVersion(), d)); });
    connect(m_globe, &GlobeWidget::errorOccurred, this, [this](const QString& m) { QMessageBox::warning(this, tr("Rendu"), m); });
    m_data = new DataPanel(m_globe);
    auto* tools = new ToolPanel(m_globe, m_data);
    QAction* fold = view->addAction(tr("Panneau d'outils"), this, [tools] { tools->setExpanded(!tools->isExpanded()); });
    fold->setShortcut(QKeySequence(Qt::Key_P));
    QAction* record = view->addAction(tr("Démarrer ou arrêter la capture vidéo"), tools, &ToolPanel::toggleRecording);
    record->setShortcut(QKeySequence(Qt::Key_F9));
    connect(m_data, &DataPanel::addRequested, this, &MainWindow::addLocal);
    connect(m_data, &DataPanel::visibilityChanged, this, &MainWindow::updateCredits);
    QAction* data = view->addAction(tr("Panneau des données"), this, [this] { m_data->setExpanded(!m_data->isExpanded()); });
    data->setShortcut(QKeySequence(Qt::Key_D));
    tools->setExpanded(false);   // laisse toute la hauteur aux couches ; touche P pour l'ouvrir
    buildDownloads();
    openCatalog(catalogPath, procedural);
    if (!QSslSocket::supportsSsl())
        QMessageBox::warning(this, tr("Téléchargement impossible"),
            tr("Qt ne trouve pas son module de connexion sécurisée (HTTPS) : aucune donnée en ligne ne peut être chargée.\n"
               "Copie le dossier « plugins/tls » de Qt dans un dossier « tls » à côté de l'exécutable, ou lance windeployqt."));
}

/**
 * @brief Ajoute l'avancement des téléchargements au bas de la fenêtre.
 *
 * @details Place une barre et un texte à droite de la barre d'état, où les messages passagers ne les recouvrent pas. Ils
 * sont relus deux fois par seconde : le chargement des tuiles n'a pas à prévenir l'interface à chaque réponse.
 */
void MainWindow::buildDownloads() {
    m_downloads = new QLabel;
    m_progress = new QProgressBar;
    m_progress->setRange(0, 100);
    m_progress->setFixedWidth(160);
    statusBar()->addPermanentWidget(m_downloads);
    statusBar()->addPermanentWidget(m_progress);
    auto* tick = new QTimer(this);
    connect(tick, &QTimer::timeout, this, &MainWindow::updateDownloads);
    tick->start(500);
    updateDownloads();
}

/**
 * @brief Met à jour l'avancement des téléchargements.
 *
 * @details Le débit est lissé sur quelques secondes pour rester lisible. Quand tout est chargé, le texte donne le volume
 * reçu depuis le lancement ; le cache disque n'est pas compté. Les pannes sont détaillées dans l'infobulle et dans la
 * liste des couches.
 */
void MainWindow::updateDownloads() {
    const TileFetcher::Progress p = m_globe->downloads();
    m_rate = 0.7 * m_rate + 0.3 * double(p.received - m_lastReceived) * 2.0;
    m_lastReceived = p.received;
    const double megabytes = double(p.received) / 1048576.0;
    QString text = p.active + p.waiting > 0
        ? tr("Téléchargement : %1 en cours, %2 en attente, %3 Mo/s").arg(p.active).arg(p.waiting).arg(m_rate / 1048576.0, 0, 'f', 1)
        : tr("Données chargées, %1 Mo reçus").arg(megabytes, 0, 'f', 1);
    QStringList causes;
    const QList<LayerSource>& sources = m_globe->sources();
    for (int i = 0; i < int(sources.size()); ++i) {
        const QString cause = m_globe->lastError(i);
        if (!cause.isEmpty()) causes << sources.at(i).desc.name + QStringLiteral(" : ") + cause;
    }
    if (p.down > 0) text += tr("  ⚠ %1 source(s) injoignable(s)").arg(p.down);
    m_downloads->setText(text);
    m_downloads->setToolTip(causes.join(QStringLiteral("\n")));
    m_progress->setValue(p.percent);
}

/**
 * @brief Charge un catalogue et affiche les erreurs éventuelles.
 *
 * @details Lit le catalogue, affiche les fichiers ignorés, puis reconstruit la liste des couches et transmet les
 * sources à la vue. En cas d'échec, le catalogue précédent reste affiché ; au
 * démarrage, le catalogue intégré à l'exécutable prend le relais, pour que la liste ne soit jamais vide.
 *
 * @param path chemin du catalogue
 * @param procedural vrai pour cocher la planète procédurale au lieu des données en ligne
 */
void MainWindow::openCatalog(const QString& path, bool procedural) {
    QString error;
    QStringList warnings;
    QList<LayerSource> sources = loadCatalog(path, error, warnings);
    if (!warnings.isEmpty()) QMessageBox::warning(this, tr("Données ignorées"), warnings.mid(0, 10).join(QStringLiteral("\n")));
    if (sources.isEmpty()) {
        QMessageBox::warning(this, tr("Catalogue"), error);
        const QString builtIn = QStringLiteral(":/data/worldwind.json");
        if (m_globe->sources().isEmpty() && path != builtIn) openCatalog(builtIn, procedural);
        return;
    }
    if (procedural) showProcedural(sources);
    m_globe->setSources(sources);
    m_data->rebuild();
    updateCredits();
}

/**
 * @brief Demande des fichiers à l'utilisateur, les ajoute et cadre la vue dessus.
 *
 * @details Ouvre un sélecteur de fichiers, puis tente d'ouvrir le premier. S'il lui manque un système de
 * coordonnées, demande un code EPSG, appliqué à tous. Ajoute ensuite les fichiers, met à jour la liste et la vue,
 * et centre la caméra sur leur emprise.
 *
 * @param type relief ou imagerie
 */
void MainWindow::addLocal(gf::LayerType type) {
    const bool relief = type == gf::LayerType::Elevation;
#ifdef GF_WITH_GDAL
    const QString filter = tr("Rasters (*.tif *.tiff *.asc *.jp2 *.vrt *.hgt *.img *.dem);;Tous (*)");
#else
    const QString filter = tr("GeoTIFF et ASC (*.tif *.tiff *.asc)");
#endif
    const QStringList files = QFileDialog::getOpenFileNames(this, relief ? tr("Relief local") : tr("Imagerie locale"), QString(), filter);
    if (files.isEmpty()) return;
    gf::RasterOptions options;
    // Les grilles ASC ne portent pas leur projection, et certains TIFF non plus.
    QString probe;
    const bool readable = !gf::openRaster(files.first(), options, probe).isNull();
    if (!readable && probe.contains(QStringLiteral("coordonnées absent"))) {
        bool ok = false;
        options.epsg = QInputDialog::getInt(this, tr("Projection"), tr("Code EPSG des fichiers (2154 = Lambert-93, 4326 = lat/lon) :"), 2154, 1, 999999, 1, &ok);
        if (!ok) return;
    }
    QList<LayerSource> sources = m_globe->sources();
    QStringList warnings;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const int index = addLocalFiles(sources, type, files, QFileInfo(files.first()).completeBaseName(), options, relief ? 32.f : 8.f, 0.f, warnings);
    QApplication::restoreOverrideCursor();
    if (!warnings.isEmpty()) QMessageBox::warning(this, tr("Fichiers locaux ignorés"), warnings.mid(0, 10).join(QStringLiteral("\n")));
    if (index < 0) return;
    QList<int> order = m_globe->order();   // l'ordre choisi est conservé, la nouvelle image passe au-dessus
    if (!relief) order.append(index);
    m_globe->setSources(sources);
    m_globe->setOrder(order);
    m_data->rebuild();
    updateCredits();
    double lat = 0, lon = 0, size = 0;
    sources.at(index).local->extent(lat, lon, size);
    m_globe->flyTo(lat / gf::kDeg, lon / gf::kDeg, qBound(200.0, size * 1.4, 1.7e7));
}

/**
 * @brief Affiche les mentions des sources visibles.
 *
 * @details Demande la liste au panneau des données et la réunit dans le bandeau du bas. Appelée à chaque changement de
 * visibilité, car les licences l'imposent pour toute donnée affichée.
 */
void MainWindow::updateCredits() { m_attribution->setText(m_data->credits().join(QStringLiteral("  |  "))); }

/**
 * @brief Construit les réglages du relief et de la fusion.
 *
 * @details Relie chaque contrôle à un champ des réglages du moteur grâce à deux petites fonctions locales, l'une
 * pour les curseurs, l'autre pour les cases. Chaque changement est écrit directement dans la structure et demande
 * un affichage.
 *
 * @return le panneau créé
 */
QWidget* MainWindow::buildSettingsPanel() {
    auto* box = new QWidget;
    auto* column = new QVBoxLayout(box);
    column->setContentsMargins(0, 0, 0, 0);
    gf::RenderSettings& s = m_globe->settings();
    auto bind = [this](float& target) { return [this, &target](float v) { target = v; m_globe->update(); }; };
    auto check = [this](const QString& text, bool& target) {
        auto* c = new QCheckBox(text);
        c->setChecked(target);
        connect(c, &QCheckBox::toggled, this, [this, &target](bool on) { target = on; m_globe->update(); });
        return c;
    };

    auto* relief = new QGroupBox(tr("Relief"));
    auto* f1 = new QFormLayout(relief);
    f1->addRow(tr("Exagération (1 à 5)"), realSlider(1, 5, double(s.exaggeration), bind(s.exaggeration)));
    auto* cuda = new QCheckBox(tr("Calcul CUDA"));
    cuda->setEnabled(m_globe->relief().hasCuda());
    cuda->setChecked(m_globe->relief().hasCuda());
    connect(cuda, &QCheckBox::toggled, this, [this](bool on) { m_globe->relief().setUseCuda(on); });
    f1->addRow(cuda);
    column->addWidget(relief);

    auto* fusion = new QGroupBox(tr("Fusion relief / imagerie"));
    auto* f2 = new QFormLayout(fusion);
    f2->addRow(tr("Teintes d'altitude"), realSlider(0, 1, double(s.hypsometry), bind(s.hypsometry)));
    f2->addRow(tr("Carte des pentes"), realSlider(0, 1, double(s.slopeOverlay), bind(s.slopeOverlay)));
    f2->addRow(tr("Courbes de niveau"), realSlider(0, 1, double(s.contours), bind(s.contours)));
    f2->addRow(check(tr("Fil de fer"), s.wireframe));
    f2->addRow(tr("Équidistance (10 à 500 m)"), realSlider(10, 500, double(s.contourInterval), bind(s.contourInterval)));
    column->addWidget(fusion);

    return box;
}
