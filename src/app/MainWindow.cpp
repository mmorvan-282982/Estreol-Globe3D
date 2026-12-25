/**
 * @file
 * @brief Implémentation de la fenêtre principale.
 */
#include "MainWindow.h"
#include "Controls.h"
#include "AppConfig.h"
#include "Coordinates.h"
#include "DataPanel.h"
#include "GraphicsBackend.h"
#include "PlaceSearch.h"
#include "ToolPanel.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QProgressBar>
#include <QScrollArea>
#include <QSettings>
#include <QSslSocket>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QUrl>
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
 * @param explicitCatalog vrai si le catalogue est imposé au lancement ; l'état enregistré des couches est alors ignoré
 */
MainWindow::MainWindow(const QString& catalogPath, const gf::WorldWindConfig& config, bool procedural, bool explicitCatalog) {
    m_defaultCatalog = catalogPath;
    setWindowTitle(QStringLiteral("GlobeFusion %1").arg(QCoreApplication::applicationVersion()));
    resize(1500, 900);
    m_globe = new GlobeWidget(this);
    setCentralWidget(m_globe);
    m_globe->applyConfig(config);   // avant les panneaux, qui lisent les réglages
    restoreSettings();   // la dernière session l'emporte sur worldwind.xml

    auto* panel = new QWidget;
    auto* column = new QVBoxLayout(panel);
    column->addWidget(buildSettingsPanel());
    column->addStretch(1);
    auto* scroll = new QScrollArea;
    scroll->setWidget(panel);
    scroll->setWidgetResizable(true);
    auto* dock = new QDockWidget(tr("Réglages"), this);
    dock->setWidget(scroll);
    dock->setObjectName(QStringLiteral("reglages"));   // noms utilisés pour retrouver la disposition
    dock->setMinimumWidth(300);
    addDockWidget(Qt::RightDockWidgetArea, dock);

    // Les licences des données imposent d'afficher les attributions.
    m_attribution = new QLabel;
    m_attribution->setWordWrap(true);
    m_attribution->setMargin(4);
    auto* credits = new QDockWidget(tr("Sources des données"), this);
    credits->setFeatures(QDockWidget::NoDockWidgetFeatures);
    credits->setObjectName(QStringLiteral("sources"));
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
    connect(m_globe, &GlobeWidget::errorOccurred, this, [this](const QString& m) {
        if (preparedBackend() == GraphicsBackend::Vulkan && !m_drawing) leaveVulkan(m);
        else QMessageBox::warning(this, tr("Rendu"), m);
    });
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
    m_tools = tools;
    watchGraphics();
    tools->setExpanded(false);   // laisse toute la hauteur aux couches ; touche P pour l'ouvrir
    buildSearch();
    buildDownloads();
    openCatalog(catalogPath, procedural);
    if (!procedural && !explicitCatalog) restoreLayers();
    if (!QSslSocket::supportsSsl())
        QMessageBox::warning(this, tr("Téléchargement impossible"),
            tr("Qt ne trouve pas son module de connexion sécurisée (HTTPS) : aucune donnée en ligne ne peut être chargée.\n"
               "Copie le dossier « plugins/tls » de Qt dans un dossier « tls » à côté de l'exécutable, ou lance windeployqt."));
}

/**
 * @brief Relit les réglages du rendu, la lumière et la vue ; à appeler avant de créer les panneaux.
 *
 * @details Les contrôles prennent leur valeur dans les réglages à leur création : les lire avant évite d'avoir à les
 * mettre à jour. Une valeur absente ou hors limites laisse le réglage d'origine.
 */
void MainWindow::restoreSettings() {
    QSettings file(configPath(), QSettings::IniFormat);
    const auto read = [&file](const QString& key, double& value, double lo, double hi) {
        bool ok = false;
        const double v = file.value(key).toDouble(&ok);
        if (ok && v >= lo && v <= hi) value = v;
        return ok && v >= lo && v <= hi;
    };
    eachSetting(m_globe->settings(),
        [&](const char* key, float& value, float lo, float hi) {
            double v = double(value);
            if (read(QStringLiteral("rendu/") + QLatin1String(key), v, double(lo), double(hi))) value = float(v);
        },
        [&](const char* key, bool& value) { value = file.value(QStringLiteral("rendu/") + QLatin1String(key), value).toBool(); });
    LightSettings& light = m_globe->light();
    read(QStringLiteral("lumiere/azimut"), light.azimuth, 0, 360);
    read(QStringLiteral("lumiere/hauteur"), light.elevation, -15, 90);
    light.followCamera = file.value(QStringLiteral("lumiere/suit_camera"), light.followCamera).toBool();
    light.realSun = file.value(QStringLiteral("lumiere/soleil_reel"), light.realSun).toBool();
    gf::Camera view = m_globe->camera();
    double lat = 0, lon = 0;
    if (read(QStringLiteral("vue/latitude"), lat, -89, 89) && read(QStringLiteral("vue/longitude"), lon, -180, 180)
        && read(QStringLiteral("vue/distance"), view.range, 1, gf::Camera::kMaxRange)) {
        view.lat = lat * gf::kDeg;
        view.lon = lon * gf::kDeg;
        read(QStringLiteral("vue/cap"), view.heading, -7, 7);
        read(QStringLiteral("vue/inclinaison"), view.tilt, 0, 85 * gf::kDeg);
        read(QStringLiteral("vue/regard"), view.look, 0, 175 * gf::kDeg);
        m_globe->setCamera(view);
    }
}

/**
 * @brief Relit les couches, les fichiers locaux et la fenêtre ; à appeler quand tout est créé.
 *
 * @details Rouvre le dernier catalogue s'il existe encore, rajoute les fichiers locaux, puis rend à chaque couche sa case,
 * sa transparence et son rang. Un fichier local déplacé est signalé sans bloquer les autres. Rétablit enfin la taille de la
 * fenêtre et l'état des panneaux.
 */
void MainWindow::restoreLayers() {
    QSettings file(configPath(), QSettings::IniFormat);
    const QString catalog = file.value(QStringLiteral("couches/catalogue")).toString();
    if (!catalog.isEmpty() && catalog != m_catalog && QFileInfo::exists(catalog)) openCatalog(catalog);

    QList<LayerSource> sources = m_globe->sources();
    QStringList warnings;
    const int locals = file.beginReadArray(QStringLiteral("fichiers_locaux"));
    for (int i = 0; i < locals; ++i) {
        file.setArrayIndex(i);
        LocalFiles l;
        l.type = file.value(QStringLiteral("relief")).toBool() ? gf::LayerType::Elevation : gf::LayerType::Imagery;
        l.files = file.value(QStringLiteral("chemins")).toStringList();
        l.epsg = file.value(QStringLiteral("epsg"), 0).toInt();
        if (l.files.isEmpty()) continue;
        gf::RasterOptions options;
        options.epsg = l.epsg;
        const bool relief = l.type == gf::LayerType::Elevation;
        if (addLocalFiles(sources, l.type, l.files, QFileInfo(l.files.first()).completeBaseName(), options, relief ? 32.f : 8.f, 0.f, warnings) >= 0)
            m_locals.append(l);
    }
    file.endArray();

    QList<LayerState> states;
    const int count = file.beginReadArray(QStringLiteral("couches"));
    for (int i = 0; i < count; ++i) {
        file.setArrayIndex(i);
        states.append(LayerState{file.value(QStringLiteral("nom")).toString(), file.value(QStringLiteral("visible"), true).toBool(),
                                 file.value(QStringLiteral("opacite"), 1.0).toFloat()});
    }
    file.endArray();
    if (!states.isEmpty() || !m_locals.isEmpty()) {
        const QList<int> order = applyLayerStates(sources, states);
        m_globe->setSources(sources);
        m_globe->setOrder(order);
        m_data->rebuild();
        updateCredits();
    }
    restoreGeometry(file.value(QStringLiteral("fenetre/taille")).toByteArray());
    restoreState(file.value(QStringLiteral("fenetre/disposition")).toByteArray());
    m_data->setExpanded(file.value(QStringLiteral("fenetre/donnees_deplie"), true).toBool());
    m_tools->setExpanded(file.value(QStringLiteral("fenetre/outils_deplie"), false).toBool());
    if (!warnings.isEmpty()) QMessageBox::warning(this, tr("Données ignorées"), warnings.mid(0, 10).join(QStringLiteral("\n")));
}

/**
 * @brief Écrit toute la configuration.
 *
 * @details Enregistre les réglages, la lumière, la vue, le catalogue, les fichiers locaux, puis la case, la transparence et
 * le rang de chaque couche, et enfin la fenêtre. Les anciennes listes sont effacées d'abord, car la nouvelle peut être plus
 * courte. Un échec d'écriture est signalé.
 */
void MainWindow::saveConfig() {
    QSettings file(configPath(), QSettings::IniFormat);
    eachSetting(m_globe->settings(),
        [&](const char* key, float& value, float, float) { file.setValue(QStringLiteral("rendu/") + QLatin1String(key), double(value)); },
        [&](const char* key, bool& value) { file.setValue(QStringLiteral("rendu/") + QLatin1String(key), value); });
    const LightSettings& light = m_globe->light();
    file.setValue(QStringLiteral("lumiere/azimut"), light.azimuth);
    file.setValue(QStringLiteral("lumiere/hauteur"), light.elevation);
    file.setValue(QStringLiteral("lumiere/suit_camera"), light.followCamera);
    file.setValue(QStringLiteral("lumiere/soleil_reel"), light.realSun);
    const gf::Camera& view = m_globe->camera();
    file.setValue(QStringLiteral("vue/latitude"), view.lat / gf::kDeg);
    file.setValue(QStringLiteral("vue/longitude"), view.lon / gf::kDeg);
    file.setValue(QStringLiteral("vue/distance"), view.range);
    file.setValue(QStringLiteral("vue/cap"), view.heading);
    file.setValue(QStringLiteral("vue/inclinaison"), view.tilt);
    file.setValue(QStringLiteral("vue/regard"), view.look);

    file.remove(QStringLiteral("fichiers_locaux"));
    file.beginWriteArray(QStringLiteral("fichiers_locaux"), int(m_locals.size()));
    for (int i = 0; i < int(m_locals.size()); ++i) {
        file.setArrayIndex(i);
        file.setValue(QStringLiteral("relief"), m_locals.at(i).type == gf::LayerType::Elevation);
        file.setValue(QStringLiteral("chemins"), m_locals.at(i).files);
        file.setValue(QStringLiteral("epsg"), m_locals.at(i).epsg);
    }
    file.endArray();
    file.remove(QStringLiteral("couches"));
    const QList<LayerState> states = layerStates(m_globe->sources(), m_globe->order());
    file.beginWriteArray(QStringLiteral("couches"), int(states.size()));
    for (int i = 0; i < int(states.size()); ++i) {
        file.setArrayIndex(i);
        file.setValue(QStringLiteral("nom"), states.at(i).name);
        file.setValue(QStringLiteral("visible"), states.at(i).visible);
        file.setValue(QStringLiteral("opacite"), double(states.at(i).opacity));
    }
    file.endArray();
    // Vide pour le catalogue par défaut : le dossier de l'application peut ainsi être déplacé.
    const bool standard = m_catalog == m_defaultCatalog || m_catalog.startsWith(QLatin1String(":/"));
    file.setValue(QStringLiteral("couches/catalogue"), standard ? QString() : m_catalog);

    file.setValue(QStringLiteral("fenetre/taille"), saveGeometry());
    file.setValue(QStringLiteral("fenetre/disposition"), saveState());
    file.setValue(QStringLiteral("fenetre/donnees_deplie"), m_data->isExpanded());
    file.setValue(QStringLiteral("fenetre/outils_deplie"), m_tools->isExpanded());
    file.sync();
    if (file.status() != QSettings::NoError)
        QMessageBox::warning(this, tr("Configuration"), tr("Impossible d'enregistrer la configuration dans %1").arg(QDir::toNativeSeparators(configPath())));
}

/**
 * @brief Enregistre la configuration à la fermeture.
 *
 * @details Appelée par Qt pour la croix, le menu Quitter et l'arrêt de la session Windows, avant la destruction de la vue.
 *
 * @param e évènement de fermeture
 */
void MainWindow::closeEvent(QCloseEvent* e) {
    saveConfig();
    if (m_drawing) confirmGraphics();   // fermeture normale : ce n'était pas une panne du pilote
    QMainWindow::closeEvent(e);
}

/**
 * @brief Surveille le démarrage du moteur graphique et revient à OpenGL si Vulkan échoue.
 *
 * @details Affiche le moteur réellement actif. Vulkan est confirmé après cinq secondes d'affichage ; s'il n'a toujours pas
 * démarré au bout de dix, le programme revient à OpenGL.
 */
void MainWindow::watchGraphics() {
    connect(m_tools, &ToolPanel::restartRequested, this, [this] { m_restart = true; close(); });
    connect(m_globe, &GlobeWidget::initialized, this, [this](const QString& device) {
        m_drawing = true;
        m_tools->showDevice(device);
        QTimer::singleShot(5000, this, [] { confirmGraphics(); });
    });
    if (preparedBackend() != GraphicsBackend::Vulkan) return;
    QTimer::singleShot(10000, this, [this] {
        if (!m_drawing && !m_restart) leaveVulkan(tr("Le pilote n'a pas créé de contexte de rendu."));
    });
}

/**
 * @brief Revient à OpenGL après un échec de Vulkan, et relance le programme.
 *
 * @details Enregistre OpenGL avant tout message, pour que le prochain lancement fonctionne même si celui-ci est interrompu.
 *
 * @param cause raison de l'échec
 */
void MainWindow::leaveVulkan(const QString& cause) {
    if (m_restart) return;
    m_restart = true;
    saveBackend(GraphicsBackend::OpenGL);
    QMessageBox::warning(this, tr("Moteur graphique"), tr("Vulkan n'a pas pu démarrer. GlobeFusion va être relancé avec OpenGL.\n\n%1").arg(cause));
    close();
}

/**
 * @brief Ajoute la barre de recherche en haut de la fenêtre.
 *
 * @details La recherche ne part qu'à la touche Entrée ou au bouton, jamais pendant la frappe, comme l'exige le serveur. Le
 * bouton Google Maps ouvre le navigateur : on y copie les coordonnées, que le champ sait lire. Ctrl+F place le curseur dans
 * le champ.
 */
void MainWindow::buildSearch() {
    m_search = new PlaceSearch(this);
    connect(m_search, &PlaceSearch::found, this, &MainWindow::showPlaces);
    connect(m_search, &PlaceSearch::failed, this, [this](const QString& reason) {
        QMessageBox::warning(this, tr("Recherche"), tr("Le service de recherche ne répond pas : %1").arg(reason));
    });
    auto* bar = new QToolBar(tr("Recherche"), this);
    bar->setObjectName(QStringLiteral("recherche"));
    bar->setMovable(false);
    addToolBar(bar);
    m_place = new QLineEdit;
    m_place->setPlaceholderText(tr("Rechercher un lieu, une adresse ou des coordonnées GPS (48.8584, 2.2945)"));
    m_place->setClearButtonEnabled(true);
    m_place->setToolTip(tr("Le texte est envoyé à nominatim.openstreetmap.org ; des coordonnées sont lues sans réseau"));
    connect(m_place, &QLineEdit::returnPressed, this, &MainWindow::startSearch);
    bar->addWidget(m_place);
    bar->addAction(tr("Rechercher"), this, &MainWindow::startSearch);
    QAction* google = bar->addAction(tr("Google Maps"), this, [this] {
        const QString text = m_place->text().trimmed();
        if (text.isEmpty()) return;
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://www.google.com/maps/search/?api=1&query=") + QString::fromLatin1(QUrl::toPercentEncoding(text))));
    });
    google->setToolTip(tr("Ouvre la recherche dans Google Maps. Clic droit sur le lieu, clic sur les coordonnées pour les copier, puis colle-les ici."));
    auto* focus = new QAction(tr("Rechercher un lieu"), this);
    focus->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_F));
    connect(focus, &QAction::triggered, this, [this] { m_place->setFocus(); m_place->selectAll(); });
    addAction(focus);
}

/**
 * @brief Va aux coordonnées saisies, ou lance la recherche du lieu.
 *
 * @details Des coordonnées, ou un lien Google Maps qui en contient, sont lues sur place, sans requête. Un autre texte est
 * envoyé au service de recherche.
 */
void MainWindow::startSearch() {
    const QString text = m_place->text();
    double lat = 0, lon = 0;
    if (parseCoordinates(text, lat, lon)) {
        m_globe->flyTo(qBound(-89.0, lat, 89.0), lon, 3000);
        m_globe->setFocus();
    } else if (!text.trimmed().isEmpty()) {
        statusBar()->showMessage(tr("Recherche de « %1 »...").arg(text.trimmed()));
        m_search->search(text);
    }
}

/**
 * @brief Va au lieu trouvé, ou propose les lieux si plusieurs conviennent.
 *
 * @details Un résultat unique est affiché directement. Sinon, un menu s'ouvre sous le champ, du plus au moins pertinent. La
 * mention d'OpenStreetMap, obligatoire, est ajoutée aux sources de données.
 *
 * @param places lieux trouvés
 */
void MainWindow::showPlaces(const QList<Place>& places) {
    m_searched = true;
    updateCredits();
    const auto go = [this](const Place& p) {
        m_globe->flyTo(qBound(-89.0, p.lat, 89.0), p.lon, p.range);
        m_globe->setFocus();
    };
    if (places.isEmpty()) QMessageBox::information(this, tr("Recherche"), tr("Aucun lieu trouvé. Essaie une autre orthographe, ou le bouton Google Maps."));
    else if (places.size() == 1) go(places.at(0));
    else {
        auto* menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        for (const Place& p : places) {
            QString label = p.name;
            menu->addAction(label.replace(QStringLiteral("&"), QStringLiteral("&&")), this, [go, p] { go(p); });
        }
        menu->popup(m_place->mapToGlobal(QPoint(0, m_place->height())));
    }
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
    m_catalog = path;
    m_locals.clear();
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
    m_locals.append(LocalFiles{type, files, options.epsg});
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
void MainWindow::updateCredits() {
    QStringList credits = m_data->credits();
    if (m_searched) credits << tr("Recherche de lieux : Nominatim, © les contributeurs d'OpenStreetMap");
    m_attribution->setText(credits.join(QStringLiteral("  |  ")));
}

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
