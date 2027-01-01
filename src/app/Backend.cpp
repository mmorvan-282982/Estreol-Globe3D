/**
 * @file
 * @brief Implémentation du lien entre le moteur et l'interface.
 */
#include "Backend.h"
#include "AppConfig.h"
#include "Controls.h"
#include "Coordinates.h"
#include "Language.h"
#include "LayerModel.h"
#include <QCoreApplication>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QGuiApplication>
#include <QRect>
#include <QSettings>
#include <QSslSocket>
#include <QTimer>
#include <QWindow>

/** @brief Rend le clavier à l'interface quand on clique dessus. */
class FocusReturn : public QObject {
public:
    /**
     * @brief Crée le filtre.
     *
     * @param window fenêtre de l'interface
     * @param view vue 3D
     * @param parent objet parent
     */
    FocusReturn(QWindow* window, QWindow* view, QObject* parent) : QObject(parent), m_window(window), m_view(view) {}
    /**
     * @brief Surveille les clics de la fenêtre.
     *
     * @param watched fenêtre
     * @param e évènement
     * @return faux : l'évènement suit son cours
     */
    bool eventFilter(QObject* watched, QEvent* e) override {
        if (e->type() == QEvent::MouseButtonPress && QGuiApplication::focusWindow() == m_view) m_window->requestActivate();
        return QObject::eventFilter(watched, e);
    }

private:
    QWindow* m_window;   ///< Fenêtre de l'interface
    QWindow* m_view;   ///< Vue 3D, seulement comparée
};

/**
 * @details Les réglages sont relus avant la création des objets lus par QML, qui prennent alors leur valeur définitive. Les erreurs sont gardées jusqu'à
 * l'ouverture de l'interface, qui les montre une par une. Les compteurs de téléchargement sont relus deux fois par seconde : le chargement des tuiles n'a pas
 * à prévenir l'interface à chaque réponse.
 */
Backend::Backend(const QString& catalogPath, const gf::WorldWindConfig& config, bool explicitCatalog) : m_globe(new GlobeView), m_defaultCatalog(catalogPath) {
    GlobeView* globe = m_globe.get();
    globe->applyConfig(config);
    restoreSettings();   // la dernière session l'emporte sur worldwind.xml
    loadSettings();
    connect(&m_settings, &QQmlPropertyMap::valueChanged, this, &Backend::applySetting);
    m_cuda = hasCuda();

    m_imagery = new LayerModel(globe, LayerModel::Kind::Drape, this);
    m_relief = new LayerModel(globe, LayerModel::Kind::Relief, this);
    m_structures = new LayerModel(globe, LayerModel::Kind::Structure, this);
    m_light = new LightControl(globe, this);
    m_capture = new CaptureControl(globe, this);
    m_cache = new CacheControl(globe, this);
    for (LayerModel* list : {m_imagery, m_relief, m_structures}) {
        connect(globe, &GlobeView::sourceStatus, list, &LayerModel::setStatus);
        connect(list, &LayerModel::visibilityChanged, this, &Backend::creditsChanged);
    }
    connect(globe, &GlobeView::reliefChanged, this, [this] {   // aussi après un remplacement automatique
        m_relief->refresh();
        emit creditsChanged();
    });
    connect(globe, &GlobeView::creditsChanged, this, &Backend::creditsChanged);
    connect(globe, &GlobeView::statusChanged, this, [this](const QString& text) { m_status = text; emit statusChanged(); });
    connect(globe, &GlobeView::initialized, this, [this](const QString& device) { m_device = device; emit deviceChanged(); });
    connect(globe, &GlobeView::errorOccurred, this, [this](const QString& text) { notify(tr("Rendu"), text); });

    m_search = new PlaceSearch(this);
    connect(m_search, &PlaceSearch::found, this, [this](const QList<Place>& places) {
        m_places = places;
        m_searched = true;
        m_searchNote = places.isEmpty() ? tr("Aucun lieu trouvé. Essaie une autre orthographe, ou le bouton Google Maps.") : QString();
        emit placesChanged();
        emit creditsChanged();
        if (places.size() == 1) goToPlace(0);
    });
    connect(m_search, &PlaceSearch::failed, this, [this](const QString& reason) {
        m_searchNote = tr("Le service de recherche ne répond pas : %1").arg(reason);
        emit placesChanged();
    });

    openCatalog(catalogPath);
    if (!explicitCatalog) restoreLayers();
    auto* tick = new QTimer(this);
    connect(tick, &QTimer::timeout, this, &Backend::updateDownloads);
    tick->start(500);
    updateDownloads();
    if (!QSslSocket::supportsSsl())
        notify(tr("Téléchargement impossible"),
            tr("Qt ne trouve pas son module de connexion sécurisée (HTTPS) : aucune donnée en ligne ne peut être chargée.\n"
               "Copie le dossier « plugins/tls » de Qt dans un dossier « tls » à côté de l'exécutable, ou lance windeployqt."));
}

Backend::~Backend() { close(); }

QObject* Backend::imagery() const { return m_imagery; }
QObject* Backend::relief() const { return m_relief; }
QObject* Backend::structures() const { return m_structures; }
QObject* Backend::light() const { return m_light; }
QObject* Backend::capture() const { return m_capture; }
QObject* Backend::cache() const { return m_cache; }
QString Backend::version() const { return QCoreApplication::applicationVersion(); }

/**
 * @details La vue devient une fenêtre fille : le système la dessine au-dessus du fond QML et la déplace avec lui. Cliquer ailleurs que sur la vue doit rendre
 * le clavier à l'interface, ce que le système ne fait pas entre deux fenêtres d'un même programme ; un filtre s'en charge.
 */
void Backend::attach(QWindow* window) {
    m_globe->setParent(window);
    m_globe->show();
    window->installEventFilter(new FocusReturn(window, m_globe.get(), this));
}

/**
 * @details Les objets lus par QML restent en place, mais ne doivent plus être appelés : la fenêtre est fermée et la boucle d'évènements terminée.
 */
void Backend::close() {
    if (!m_globe) return;
    for (QTimer* timer : findChildren<QTimer*>()) timer->stop();
    m_globe->disconnect(this);
    m_globe.reset();
}

void Backend::placeView(double x, double y, double width, double height) {
    if (m_globe && width >= 1 && height >= 1) m_globe->setGeometry(qRound(x), qRound(y), qRound(width), qRound(height));
}

void Backend::setCuda(bool on) {
    m_cuda = on && hasCuda();
    m_globe->relief().setUseCuda(m_cuda);
    emit cudaChanged();
}

// --- Réglages --------------------------------------------------------------------------

/**
 * @brief Relit les réglages du rendu, la lumière et la vue.
 *
 * @details Une valeur absente ou hors limites laisse le réglage d'origine.
 */
void Backend::restoreSettings() {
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
    if (m_globe->settings().elevationMin >= m_globe->settings().elevationMax) {
        m_globe->settings().elevationMin = -6000.f;
        m_globe->settings().elevationMax = 5200.f;
    }
    double palette = double(m_globe->settings().elevationPalette);
    if (read(QStringLiteral("rendu/palette_altitude"), palette, 0, 3)) m_globe->settings().elevationPalette = int(palette);
    double mode = double(int(m_globe->settings().upscale));
    if (read(QStringLiteral("rendu/taille"), mode, 0, 5)) m_globe->settings().upscale = gf::Upscale(int(mode));
    double images = double(m_globe->settings().imageCache), disk = double(m_globe->diskCache());
    if (read(QStringLiteral("cache/images_mo"), images, 512, 8192)) m_globe->settings().imageCache = int(images);
    read(QStringLiteral("cache/disque_go"), disk, 1, 1000);
    m_globe->setDiskCache(int(disk));   // toujours appelé : c'est lui qui fixe la taille au lancement
    m_globe->setStreetPhotos(m_globe->settings().facadePhotos);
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

void Backend::loadSettings() {
    eachSetting(m_globe->settings(),
        [this](const char* key, float& value, float, float) { m_settings.insert(QLatin1String(key), double(value)); },
        [this](const char* key, bool& value) { m_settings.insert(QLatin1String(key), value); });
    m_settings.insert(QStringLiteral("taille"), int(m_globe->settings().upscale));
    m_settings.insert(QStringLiteral("palette_altitude"), m_globe->settings().elevationPalette);
}

/**
 * @details Le signal de la table ne vient que de QML : aucun risque de boucle. Les mêmes bornes servent ici et à la relecture du fichier.
 */
void Backend::applySetting(const QString& key, const QVariant& value) {
    gf::RenderSettings& s = m_globe->settings();
    if (key == QLatin1String("taille")) s.upscale = gf::Upscale(qBound(0, value.toInt(), 5));
    else if (key == QLatin1String("palette_altitude")) s.elevationPalette = qBound(0, value.toInt(), 3);
    else eachSetting(s,
        [&](const char* name, float& target, float lo, float hi) { if (key == QLatin1String(name)) target = qBound(lo, float(value.toDouble()), hi); },
        [&](const char* name, bool& target) { if (key == QLatin1String(name)) target = value.toBool(); });
    if (key == QLatin1String("photo_facades")) m_globe->setStreetPhotos(s.facadePhotos);
    m_globe->update();
}

QString Backend::fitElevation() {
    double lo = 0, hi = 0;
    if (!m_globe->elevationRangeInView(lo, hi)) return tr("Aucune donnée de relief chargée dans la vue.");
    if (hi - lo < 1) { lo -= 1; hi += 1; }
    gf::RenderSettings& s = m_globe->settings();
    s.elevationMin = float(qRound(lo));
    s.elevationMax = float(qRound(hi));
    m_settings.insert(QStringLiteral("altitude_min"), double(s.elevationMin));
    m_settings.insert(QStringLiteral("altitude_max"), double(s.elevationMax));
    m_globe->update();
    return tr("Contraste ajusté aux altitudes chargées sous la vue.");
}

QString Backend::seaState(double metres) const {
    static const struct { double limit; const char* name; } kSea[] = {
        {0.05, QT_TR_NOOP("calme")}, {0.1, QT_TR_NOOP("ridée")}, {0.5, QT_TR_NOOP("belle")}, {1.25, QT_TR_NOOP("peu agitée")}, {2.5, QT_TR_NOOP("agitée")},
        {4, QT_TR_NOOP("forte")}, {6, QT_TR_NOOP("très forte")}, {9, QT_TR_NOOP("grosse")}, {14, QT_TR_NOOP("très grosse")}};
    for (const auto& level : kSea)
        if (metres <= level.limit) return tr(level.name);
    return tr("très grosse");
}

void Backend::reloadShaders() { m_globe->reloadShaders(); }

// --- Configuration ---------------------------------------------------------------------

/**
 * @brief Relit les couches et les fichiers locaux.
 *
 * @details Rouvre le dernier catalogue s'il existe encore, rajoute les fichiers locaux, puis rend à chaque couche sa case, sa transparence et son rang. Un
 * fichier local déplacé est signalé sans bloquer les autres.
 */
void Backend::restoreLayers() {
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
        showLayers(sources, order);
    }
    if (!warnings.isEmpty()) notify(tr("Données ignorées"), warnings.mid(0, 10).join(QStringLiteral("\n")));
}

/**
 * @details Les versions antérieures enregistraient le panneau ouvert sous une autre clé, suivie de « /opacite » ; elle est reprise à la première ouverture.
 */
QVariantMap Backend::window() const {
    const QSettings file(configPath(), QSettings::IniFormat);
    QString panel = file.value(QStringLiteral("fenetre/panneau")).toString();
    if (!file.contains(QStringLiteral("fenetre/panneau"))) {
        panel = file.value(QStringLiteral("fenetre/panneau_ouvert"), QStringLiteral("donnees/opacite")).toString().section(QLatin1Char('/'), 0, 0);
        if (panel == QLatin1String("panneau")) panel = QStringLiteral("lumiere");
    }
    const QRect r = file.value(QStringLiteral("fenetre/rectangle")).toRect();
    return {{QStringLiteral("x"), r.x()}, {QStringLiteral("y"), r.y()}, {QStringLiteral("width"), r.isValid() ? r.width() : 0},
            {QStringLiteral("height"), r.isValid() ? r.height() : 0}, {QStringLiteral("maximized"), file.value(QStringLiteral("fenetre/agrandie"), false).toBool()},
            {QStringLiteral("panel"), panel}};
}

/**
 * @details Enregistre les réglages, la lumière, la vue, le catalogue, les fichiers locaux, puis la case, la transparence et le rang de chaque couche, et enfin
 * la fenêtre. Les anciennes listes sont effacées d'abord, car la nouvelle peut être plus courte. L'interface se ferme : un échec d'écriture va dans le journal.
 */
void Backend::save(const QVariantMap& window) {
    if (!m_globe) return;
    QSettings file(configPath(), QSettings::IniFormat);
    eachSetting(m_globe->settings(),
        [&](const char* key, float& value, float, float) { file.setValue(QStringLiteral("rendu/") + QLatin1String(key), double(value)); },
        [&](const char* key, bool& value) { file.setValue(QStringLiteral("rendu/") + QLatin1String(key), value); });
    file.setValue(QStringLiteral("rendu/palette_altitude"), m_globe->settings().elevationPalette);
    file.setValue(QStringLiteral("rendu/taille"), int(m_globe->settings().upscale));
    file.setValue(QStringLiteral("cache/images_mo"), m_globe->settings().imageCache);
    file.setValue(QStringLiteral("cache/disque_go"), m_globe->diskCache());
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

    file.setValue(QStringLiteral("fenetre/rectangle"), QRect(window.value(QStringLiteral("x")).toInt(), window.value(QStringLiteral("y")).toInt(),
                                                            window.value(QStringLiteral("width")).toInt(), window.value(QStringLiteral("height")).toInt()));
    file.setValue(QStringLiteral("fenetre/agrandie"), window.value(QStringLiteral("maximized")).toBool());
    file.setValue(QStringLiteral("fenetre/panneau"), window.value(QStringLiteral("panel")).toString());
    file.sync();
    if (file.status() != QSettings::NoError)
        qWarning().noquote() << tr("Impossible d'enregistrer la configuration dans %1").arg(QDir::toNativeSeparators(configPath()));
}

// --- Lieux -----------------------------------------------------------------------------

/**
 * @details Des coordonnées, ou un lien Google Maps qui en contient, sont lues sur place, sans requête. Un autre texte est envoyé au service de recherche.
 */
bool Backend::search(const QString& text) {
    double lat = 0, lon = 0;
    if (parseCoordinates(text, lat, lon)) {
        flyTo(lat, lon, 3000);
        return true;
    }
    if (text.trimmed().isEmpty()) return false;
    m_places.clear();
    m_searchNote = tr("Recherche de « %1 »...").arg(text.trimmed());
    emit placesChanged();
    m_search->search(text);
    return false;
}

QStringList Backend::places() const {
    QStringList names;
    for (const Place& p : m_places) names << p.name;
    return names;
}

void Backend::goToPlace(int index) {
    if (index < 0 || index >= m_places.size()) return;
    const Place& p = m_places.at(index);
    flyTo(p.lat, p.lon, p.range);
}

void Backend::flyTo(double latitude, double longitude, double range) {
    m_globe->flyTo(qBound(-89.0, latitude, 89.0), longitude, range);
    m_globe->requestActivate();
}

/**
 * @details On copie les coordonnées dans la page ouverte ; le champ de recherche sait les lire.
 */
void Backend::openMaps(const QString& text) {
    if (text.trimmed().isEmpty()) return;
    QDesktopServices::openUrl(QUrl(QStringLiteral("https://www.google.com/maps/search/?api=1&query=") + QString::fromLatin1(QUrl::toPercentEncoding(text.trimmed()))));
}

// --- Couches ---------------------------------------------------------------------------

QUrl Backend::catalogFolder() const { return QUrl::fromLocalFile(QCoreApplication::applicationDirPath() + QStringLiteral("/data")); }
void Backend::openCatalogFile(const QUrl& file) { if (file.isLocalFile()) openCatalog(file.toLocalFile()); }
void Backend::restoreCatalog() { openCatalog(m_defaultCatalog); }

void Backend::showLayers(const QList<LayerSource>& sources, const QList<int>& order) {
    m_globe->setSources(sources);
    if (!order.isEmpty()) m_globe->setOrder(order);
    for (LayerModel* list : {m_imagery, m_relief, m_structures}) list->rebuild();
    emit creditsChanged();
}

/**
 * @details En cas d'échec, le catalogue précédent reste affiché ; au démarrage, le catalogue intégré à l'exécutable prend le relais, pour que la liste ne soit
 * jamais vide.
 */
void Backend::openCatalog(const QString& path) {
    QString error;
    QStringList warnings;
    const QList<LayerSource> sources = loadCatalog(path, error, warnings);
    if (!warnings.isEmpty()) notify(tr("Données ignorées"), warnings.mid(0, 10).join(QStringLiteral("\n")));
    if (sources.isEmpty()) {
        notify(tr("Catalogue"), error);
        const QString builtIn = QStringLiteral(":/data/worldwind.json");
        if (m_globe->sources().isEmpty() && path != builtIn) openCatalog(builtIn);
        return;
    }
    m_catalog = path;
    m_locals.clear();
    showLayers(sources);
}

QStringList Backend::rasterFilters() const {
#ifdef GF_WITH_GDAL
    return tr("Rasters (*.tif *.tiff *.asc *.jp2 *.vrt *.hgt *.img *.dem);;Tous (*)").split(QStringLiteral(";;"));
#else
    return {tr("GeoTIFF et ASC (*.tif *.tiff *.asc)")};
#endif
}

/**
 * @details Tente d'ouvrir le premier fichier. S'il lui manque un système de coordonnées, comme les grilles ASC et certains TIFF, garde la liste et demande un
 * code EPSG, qui sera appliqué à tous.
 */
void Backend::addLocal(bool relief, const QList<QUrl>& urls) {
    QStringList files;
    for (const QUrl& url : urls)
        if (url.isLocalFile()) files << url.toLocalFile();
    if (files.isEmpty()) return;
    const gf::RasterOptions options;
    QString probe;
    const bool readable = !gf::openRaster(files.first(), options, probe).isNull();
    if (!readable && probe.contains(QCoreApplication::translate("Engine", "système de coordonnées absent du fichier"))) {
        m_pendingFiles = files;
        m_pendingRelief = relief;
        emit crsNeededChanged();
        return;
    }
    addFiles(relief ? gf::LayerType::Elevation : gf::LayerType::Imagery, files, 0);
}

void Backend::answerCrs(int epsg) {
    const QStringList files = m_pendingFiles;
    m_pendingFiles.clear();
    emit crsNeededChanged();
    if (epsg > 0 && !files.isEmpty()) addFiles(m_pendingRelief ? gf::LayerType::Elevation : gf::LayerType::Imagery, files, epsg);
}

/**
 * @details L'ordre choisi est conservé, et une nouvelle image passe au-dessus. La caméra est centrée sur l'emprise des fichiers.
 */
void Backend::addFiles(gf::LayerType type, const QStringList& files, int epsg) {
    const bool relief = type == gf::LayerType::Elevation;
    gf::RasterOptions options;
    options.epsg = epsg;
    QList<LayerSource> sources = m_globe->sources();
    QStringList warnings;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const int index = addLocalFiles(sources, type, files, QFileInfo(files.first()).completeBaseName(), options, relief ? 32.f : 8.f, 0.f, warnings);
    QGuiApplication::restoreOverrideCursor();
    if (!warnings.isEmpty()) notify(tr("Fichiers locaux ignorés"), warnings.mid(0, 10).join(QStringLiteral("\n")));
    if (index < 0) return;
    m_locals.append(LocalFiles{type, files, epsg});
    QList<int> order = m_globe->order();
    if (!relief) order.append(index);
    showLayers(sources, order);
    double lat = 0, lon = 0, size = 0;
    sources.at(index).local->extent(lat, lon, size);
    flyTo(lat / gf::kDeg, lon / gf::kDeg, qBound(200.0, size * 1.4, 1.7e7));
}

// --- Textes et messages ----------------------------------------------------------------

void Backend::notify(const QString& title, const QString& text) {
    m_messages.append({title, text});
    if (m_messages.size() == 1) emit messageChanged();
}

void Backend::dismissMessage() {
    if (m_messages.isEmpty()) return;
    m_messages.removeFirst();
    emit messageChanged();
}

/**
 * @brief Met à jour l'avancement des téléchargements.
 *
 * @details Le débit est lissé sur quelques secondes pour rester lisible. Quand tout est chargé, le résumé donne le volume reçu depuis le lancement ; le cache
 * disque n'est pas compté. Le journal déplié énumère les erreurs des sources.
 */
void Backend::updateDownloads() {
    const TileFetcher::Progress p = m_globe->downloads();
    m_rate = 0.7 * m_rate + 0.3 * double(p.received - m_lastReceived) * 2.0;
    m_lastReceived = p.received;
    const double megabytes = double(p.received) / 1048576.0;
    QString text = p.active + p.waiting > 0
        ? tr("Téléchargement : %1 actif(s), %2 en attente, %3 Mo/s").arg(p.active).arg(p.waiting).arg(m_rate / 1048576.0, 0, 'f', 1)
        : tr("Téléchargement terminé, %1 Mo reçus").arg(megabytes, 0, 'f', 1);
    const QString advice = m_globe->photoAdvice();
    if (!advice.isEmpty()) text = tr("Photo : %1").arg(advice) + QStringLiteral("  |  ") + text;
    QStringList causes;
    const QList<LayerSource>& sources = m_globe->sources();
    for (int i = 0; i < int(sources.size()); ++i) {
        const QString cause = m_globe->lastError(i);
        if (!cause.isEmpty()) causes << layerText(sources.at(i).desc.name) + QStringLiteral(" : ") + cause;
    }
    QStringList details = {
        tr("%1 actif(s), %2 en attente").arg(p.active).arg(p.waiting),
        tr("%1 Mo reçus depuis le lancement").arg(megabytes, 0, 'f', 1),
        tr("%1 source(s) injoignable(s)").arg(p.down)};
    if (p.received == 0 && causes.size() >= 3) details.prepend(tr("Aucune donnée reçue depuis le lancement : vérifie la connexion, le pare-feu et le serveur mandataire de ce programme."));
    if (causes.isEmpty()) details << (p.down == 0 ? tr("Aucune erreur de téléchargement signalée.") : tr("Détail des erreurs indisponible pour le moment."));
    else {
        details << tr("Sources en erreur :");
        details.append(causes);
    }
    m_downloadText = text;
    m_downloadPercent = p.percent;
    m_downloadDetails = details.join(QStringLiteral("\n"));
    emit downloadsChanged();
}

/**
 * @details Ignore les couches masquées et les mentions identiques, fréquentes quand un fournisseur sert plusieurs couches. Les licences imposent ces mentions
 * pour toute donnée affichée.
 */
QString Backend::credits() const {
    QStringList out;
    if (!m_globe) return {};
    for (const LayerSource& s : m_globe->sources())
        if (s.desc.visible && !s.attribution.isEmpty() && !out.contains(layerText(s.attribution))) out << layerText(s.attribution);
    out << m_globe->streetCredits();
    if (m_searched) out << tr("Recherche de lieux : Nominatim, © les contributeurs d'OpenStreetMap");
    return out.join(QStringLiteral("  |  "));
}

QString Backend::language() const { return savedLanguage(); }

QVariantList Backend::languageList() const {
    QVariantList list;
    for (const Language& l : languages()) list.append(QVariantMap{{QStringLiteral("code"), l.code}, {QStringLiteral("name"), l.name}});
    return list;
}

/**
 * @details Les textes QML sont réévalués par le moteur QML ; ceux composés ici le sont à la demande, il suffit donc de signaler leur changement. Un message déjà
 * affiché garde sa langue.
 */
void Backend::chooseLanguage(const QString& code) {
    if (code == savedLanguage()) return;
    saveLanguage(code);
    installLanguage(code);
    if (m_retranslate) m_retranslate();
    m_searchNote.clear();
    for (LayerModel* list : {m_imagery, m_relief, m_structures}) list->refresh();
    m_cache->refresh();
    updateDownloads();
    emit languageChanged();
    emit placesChanged();
    emit creditsChanged();
    emit deviceChanged();
    m_globe->update();
}
