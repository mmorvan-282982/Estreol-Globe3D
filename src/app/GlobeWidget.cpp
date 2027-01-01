/**
 * @file
 * @brief Implémentation de la vue 3D.
 */
#include "GlobeWidget.h"
#include <QCoreApplication>
#include <QExposeEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QNetworkProxy>
#include <QPlatformSurfaceEvent>
#include <QSet>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <utility>

/**
 * @brief Fenêtre native où Vulkan dessine.
 *
 * Elle ne contient aucune logique : les évènements sont remis à la vue.
 */
class VulkanView : public QWindow {
public:
    /**
     * @brief Crée la fenêtre.
     *
     * @param owner vue qui dessine et reçoit les gestes
     */
    explicit VulkanView(GlobeWidget* owner) : m_owner(owner) { setSurfaceType(QSurface::VulkanSurface); }

protected:
    /**
     * @brief Répartit les évènements.
     *
     * @details La chaîne d'images doit disparaître avant la surface : Qt prévient juste avant de la détruire, par exemple quand la fenêtre
     * change d'écran.
     *
     * @param e évènement
     * @return vrai si l'évènement est traité
     */
    bool event(QEvent* e) override {
        switch (e->type()) {
            case QEvent::UpdateRequest: m_owner->paint(); return true;
            case QEvent::Expose: if (isExposed()) requestUpdate(); return true;
            case QEvent::PlatformSurface:
                if (static_cast<QPlatformSurfaceEvent*>(e)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) m_owner->m_screen.reset();
                break;
            case QEvent::MouseButtonPress: m_owner->press(static_cast<QMouseEvent*>(e)); break;   // laisse Qt donner le clavier à la vue
            case QEvent::MouseMove: m_owner->drag(static_cast<QMouseEvent*>(e)); return true;
            case QEvent::Wheel: m_owner->wheel(static_cast<QWheelEvent*>(e)); return true;
            case QEvent::KeyPress: if (m_owner->key(static_cast<QKeyEvent*>(e))) return true; break;
            default: break;
        }
        return QWindow::event(e);
    }

private:
    GlobeWidget* m_owner;   ///< Vue
};

/**
 * @brief Construit la vue.
 *
 * @details Crée la fenêtre Vulkan et l'insère dans le widget, initialise le Soleil à la date du jour, puis crée les chargeurs, qui remettent
 * leur travail au moteur. Chaque tuile reçue demande un nouvel affichage.
 *
 * @param parent widget parent
 */
GlobeWidget::GlobeWidget(QWidget* parent) : QWidget(parent) {
    m_view = new VulkanView(this);
    m_container = QWidget::createWindowContainer(m_view, this);
    m_container->setFocusPolicy(Qt::StrongFocus);
    setFocusProxy(m_container);
    auto* fill = new QVBoxLayout(this);
    fill->setContentsMargins(0, 0, 0, 0);
    fill->addWidget(m_container);
    setMinimumSize(480, 320);
    m_sun = gf::sunDirection(double(QDateTime::currentSecsSinceEpoch()));
    m_street.reset(new StreetPhotos([this](gf::TilePayload&& p) { m_renderer.submit(std::move(p)); }));
    m_fetcher.reset(new TileFetcher(m_relief, [this](gf::TilePayload&& p) {   // appelé depuis les threads de décodage
        const gf::TileKey key = p.key;
        const QSharedPointer<gf::BuildingMesh> mesh = p.ok ? p.buildings : nullptr;
        const bool useful = mesh && !mesh->outlines.isEmpty();
        m_renderer.submit(std::move(p));   // d'abord la tuile, puis ses améliorations éventuelles
        if (useful) QMetaObject::invokeMethod(m_street.get(), [this, key, mesh] { m_street->addTile(key, mesh); }, Qt::QueuedConnection);
    }));
    connect(m_fetcher.get(), &TileFetcher::sourceStatus, this, &GlobeWidget::watchSource);
    connect(m_fetcher.get(), &TileFetcher::tileReady, this, [this] { update(); });
    connect(m_street.get(), &StreetPhotos::refined, this, [this] { update(); });
    connect(m_street.get(), &StreetPhotos::creditsChanged, this, &GlobeWidget::creditsChanged);
    m_clock.start();
    m_statusClock.start();
}

/**
 * @brief Termine l'enregistrement et les téléchargements, puis libère la carte graphique.
 *
 * @details Respecte un ordre précis : arrêt de l'enregistrement, destruction des chargeurs, qui attendent leurs threads, puis moteur, chaîne
 * d'images, DLSS, fenêtre et sa surface, et enfin l'instance Vulkan.
 */
GlobeWidget::~GlobeWidget() {
    if (m_recorder.isRecording()) stopRecording();
    m_fetcher.reset();
    m_street.reset();
    m_renderer.shutdown();
    m_screen.reset();
    m_upscaler.stop();
    delete m_container;   // détruit aussi la fenêtre et sa surface
    m_view = nullptr;
    m_instance.destroy();
    m_vk.destroy();
}

/**
 * @brief Ouvre Vulkan et initialise le moteur.
 *
 * @details Streamline doit démarrer avant tout appel à Vulkan ; sans lui, la bibliothèque du système est utilisée. Qt adopte ensuite notre
 * instance pour créer la surface de la fenêtre. Une erreur est signalée plus tard par un évènement, car ouvrir une boîte de dialogue pendant
 * l'affichage serait risqué.
 */
void GlobeWidget::initialize() {
    const QString home = QCoreApplication::applicationDirPath();
    QList<QByteArray> extensions = {QByteArrayLiteral("VK_KHR_surface")};
#ifdef Q_OS_WIN
    extensions << QByteArrayLiteral("VK_KHR_win32_surface");
#else
    const bool wayland = QGuiApplication::platformName().startsWith(QLatin1String("wayland"));
    extensions << (wayland ? QByteArrayLiteral("VK_KHR_wayland_surface") : QByteArrayLiteral("VK_KHR_xcb_surface"));
#endif
    QString error;
    QStringList libraries;
    const QString streamline = m_upscaler.start(home + QStringLiteral("/streamline"));
    if (!streamline.isEmpty()) libraries << streamline;
    bool ok = m_vk.createInstance(libraries, extensions, qEnvironmentVariableIsSet("GF_VULKAN_CONTROLE"), error);
    if (ok) {
        m_instance.setVkInstance(m_vk.instance);
        ok = m_instance.create();
        if (!ok) error = tr("Qt n'a pas pu utiliser Vulkan (code %1)").arg(int(m_instance.errorCode()));
    }
    if (ok) {
        m_view->setVulkanInstance(&m_instance);
        const VkSurfaceKHR surface = QVulkanInstance::surfaceForWindow(m_view);
        ok = surface != VK_NULL_HANDLE;
        if (!ok) error = tr("La fenêtre n'accepte pas Vulkan");
        else ok = m_vk.createDevice(surface, error);
    }
    if (ok) {
        m_upscaler.probe(m_vk);
        ok = m_renderer.init(m_vk, home + QStringLiteral("/shaders"), &m_upscaler, error);
    }
    if (!ok) {
        m_failed = true;
        QMetaObject::invokeMethod(this, [this, error] { emit errorOccurred(error); }, Qt::QueuedConnection);
        return;
    }
    m_ready = true;
    applySources();
    emit initialized(m_vk.describe());
}

/**
 * @brief Remplace les sources de données.
 *
 * @details Mémorise les sources. Si Vulkan n'est pas encore prêt, initialize() les appliquera ; sinon, elles le sont
 * aussitôt.
 *
 * @param sources couches à afficher
 */
void GlobeWidget::setSources(const QList<LayerSource>& sources) {
    m_sources = sources;
    linkDetails(m_sources);
    m_order.clear();
    m_down.clear();
    for (int i = 0; i < int(sources.size()); ++i)
        if (gf::isDrape(sources.at(i).desc.type)) m_order.append(i);
    if (!m_ready) return;   // initialize() s'en chargera
    applySources();
    update();
}

/**
 * @brief Transmet les sources au réseau et au moteur.
 *
 * @details Transmet d'abord les sources au chargeur, qui attend la fin des décodages en cours, puis les
 * descriptions au moteur, qui vide ses caches. Cet ordre évite qu'une tuile de l'ancien catalogue arrive dans le
 * nouveau.
 */
void GlobeWidget::applySources() {
    QList<gf::LayerDesc> layers;
    for (const LayerSource& s : std::as_const(m_sources)) layers.push_back(s.desc);
    m_fetcher->setSources(m_sources);
    m_street->clear();
    m_renderer.setLayers(std::move(layers));
    m_renderer.setOrder(m_order);
}

/**
 * @brief Change l'opacité d'une couche.
 *
 * @details Modifie la valeur dans la liste locale et dans celle du moteur, sans recharger de tuile, puis demande
 * un affichage.
 *
 * @param layer indice de la couche
 * @param opacity opacité, de 0 à 1
 */
void GlobeWidget::setOpacity(int layer, float opacity) {
    if (layer < 0 || layer >= m_sources.size()) return;
    m_sources[layer].desc.opacity = opacity;
    if (layer < int(m_renderer.layers().size())) m_renderer.layers()[layer].opacity = opacity;
    update();
}

/**
 * @brief Affiche ou masque une couche.
 *
 * @details Modifie la valeur dans la liste locale et dans celle du moteur. Les tuiles déjà chargées restent en cache :
 * une couche masquée puis réaffichée réapparaît aussitôt.
 *
 * @param layer indice de la couche
 * @param visible vrai pour l'afficher
 */
void GlobeWidget::setLayerVisible(int layer, bool visible) {
    if (layer < 0 || layer >= m_sources.size()) return;
    m_sources[layer].desc.visible = visible;
    if (layer < int(m_renderer.layers().size())) m_renderer.layers()[layer].visible = visible;
    const gf::LayerType type = m_sources.at(layer).desc.type;
    bool relink = type == gf::LayerType::Detail;
    if (type == gf::LayerType::Vegetation || type == gf::LayerType::Buildings)   // le relief de surface doit reprendre ou perdre ses arbres et ses toits
        for (const LayerSource& s : std::as_const(m_sources)) relink |= s.desc.type == gf::LayerType::Detail && s.surface && s.desc.visible;
    if (relink) relinkRelief();
    update();
}

/**
 * @brief Recharge le relief quand un relief fin est coché ou décoché.
 *
 * @details Le relief fin est fondu dans les tuiles du relief mondial : seules celles-ci sont refaites. Les images restent
 * affichées. Le chargeur repart de zéro, donc les pannes signalées sont oubliées.
 */
void GlobeWidget::relinkRelief() {
    linkDetails(m_sources);
    if (!m_ready) return;
    QList<gf::LayerDesc> layers;
    for (const LayerSource& s : std::as_const(m_sources)) layers.push_back(s.desc);
    m_fetcher->setSources(m_sources);
    m_renderer.resetRelief(layers);
    const QSet<int> down = m_down;
    m_down.clear();
    for (int layer : down) emit sourceStatus(layer, true);
}

/**
 * @brief Choisit le relief affiché.
 *
 * @details Rend visible la couche demandée et masque les autres reliefs, car deux terrains ne peuvent pas se superposer.
 * Les tuiles déjà chargées de chaque relief restent en cache.
 *
 * @param layer indice d'une couche de relief, ou -1 pour un globe lisse
 */
void GlobeWidget::setRelief(int layer) {
    for (int i = 0; i < int(m_sources.size()); ++i)
        if (m_sources.at(i).desc.type == gf::LayerType::Elevation) setLayerVisible(i, i == layer);
    emit reliefChanged();
}

/**
 * @brief Réagit à la panne ou au retour d'une source.
 *
 * @details Transmet l'information au panneau. Si la source en panne est le relief affiché, passe au premier autre relief
 * qui n'est pas lui-même en panne, pour ne pas laisser un globe lisse. Le relief d'origine n'est pas rétabli de lui-même
 * s'il revient : l'utilisateur garde le choix.
 *
 * @param layer indice de la couche
 * @param available vrai si la source répond
 */
void GlobeWidget::watchSource(int layer, bool available) {
    if (available) m_down.remove(layer);
    else m_down.insert(layer);
    emit sourceStatus(layer, available);
    if (available || layer >= m_sources.size()) return;
    const gf::LayerDesc& lost = m_sources.at(layer).desc;
    if (lost.type != gf::LayerType::Elevation || !lost.visible) return;
    for (int i = 0; i < int(m_sources.size()); ++i)
        if (m_sources.at(i).desc.type == gf::LayerType::Elevation && !m_down.contains(i)) { setRelief(i); return; }
}

/**
 * @brief Applique les réglages d'un fichier worldwind.xml.
 *
 * @details Place la caméra à la verticale du point de départ, à l'altitude indiquée. Si le fichier ne fixe pas la
 * longitude, elle est déduite du fuseau horaire, à raison de 15° par heure : le globe s'ouvre du côté de l'utilisateur.
 * Règle ensuite l'exagération, le délai du réseau, le mode hors ligne et le serveur mandataire.
 *
 * @param config réglages lus
 */
void GlobeWidget::applyConfig(const gf::WorldWindConfig& config) {
    const double zone = double(QDateTime::currentDateTime().offsetFromUtc()) / 3600.0 * 15.0;
    flyTo(qBound(-89.0, config.latitude, 89.0), config.hasLongitude ? config.longitude : qBound(-180.0, zone, 180.0), config.altitude);
    m_renderer.settings.exaggeration = float(config.exaggeration);
    m_fetcher->setNetwork(qMax(45000, config.readTimeout), config.offline);   // les serveurs d'images sont parfois lents
    m_street->setOffline(config.offline);
    if (!config.proxyHost.isEmpty() && config.proxyPort > 0)
        QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy, config.proxyHost, quint16(config.proxyPort)));
}

/**
 * @brief Change l'ordre de dessin des couches d'imagerie.
 *
 * @details Mémorise l'ordre, pour le réappliquer si le moteur est réinitialisé, et le transmet aussitôt. Aucune tuile
 * n'est rechargée.
 *
 * @param order indices des couches, de celle du dessous à celle du dessus
 */
void GlobeWidget::setOrder(const QList<int>& order) {
    m_order = order;
    m_renderer.setOrder(order);
    update();
}

/**
 * @brief Fixe la date du Soleil réel.
 *
 * @details Convertit la date en secondes et calcule la direction du Soleil. L'effet n'est visible qu'en mode
 * Soleil réel.
 *
 * @param utc date et heure UTC
 */
void GlobeWidget::setSunTime(const QDateTime& utc) {
    m_sun = gf::sunDirection(double(utc.toMSecsSinceEpoch()) / 1000.0);
    update();
}

/**
 * @brief Direction de la lumière pour l'image en cours.
 *
 * @details En mode Soleil réel, rend la direction calculée pour la date choisie. Sinon, place la lumière dans le
 * ciel du point visé ; si elle suit la caméra, le cap est ajouté à l'azimut.
 *
 * @return un vecteur unitaire, en repère terrestre
 */
gf::Vec3d GlobeWidget::currentLight() const {
    if (m_light.realSun) return m_sun;
    const double azimuth = m_light.azimuth * gf::kDeg + (m_light.followCamera ? m_camera.heading : 0.0);
    return gf::lightDirection(m_camera.lat, m_camera.lon, azimuth, m_light.elevation * gf::kDeg);
}

/**
 * @brief Commence à enregistrer l'image 3D seule, sans le panneau ni les menus.
 *
 * @details Vérifie que le rendu est prêt, démarre l'enregistreur à la taille réelle de la vue en pixels, puis
 * lance l'horloge et un premier affichage.
 *
 * @param directory dossier de destination, créé au besoin
 * @param format format de sortie
 * @param fps images par seconde
 * @param[out] error raison de l'échec
 * @return faux si l'enregistrement ne peut pas démarrer
 */
bool GlobeWidget::startRecording(const QString& directory, VideoRecorder::Format format, int fps, QString& error) {
    if (!m_ready) { error = QStringLiteral("Le rendu 3D n'est pas prêt."); return false; }
    const qreal ratio = devicePixelRatioF();
    if (!m_recorder.start(directory, format, fps, qRound(width() * ratio), qRound(height() * ratio), error)) return false;
    m_framesDue = 0;
    m_recordClock.start();
    update();
    return true;
}

/**
 * @brief Arrête l'enregistrement après avoir récupéré les dernières images du GPU.
 *
 * @details Attend les copies d'image encore en route sur le GPU, les ajoute à la file, puis demande l'arrêt.
 * L'écriture se termine en arrière-plan.
 */
void GlobeWidget::stopRecording() {
    // Récupère les dernières copies encore en route sur le GPU.
    m_renderer.pollCaptures([this](const quint8* p, int w, int h, int n) { m_recorder.push(p, w, h, n); }, true);
    m_recorder.stop();
    update();
}

/**
 * @brief Copie l'image affichée quand la vidéo en attend une.
 *
 * @details Remet d'abord à l'enregistreur les copies terminées. Compare ensuite le nombre d'images que la vidéo
 * devrait avoir à cet instant au nombre déjà demandé : s'il en manque, demande une copie qui comptera pour cette
 * différence. La vidéo garde ainsi la bonne durée, quelle que soit la vitesse d'affichage.
 */
void GlobeWidget::captureFrame() {
    m_renderer.pollCaptures([this](const quint8* p, int w, int h, int n) { m_recorder.push(p, w, h, n); }, false);
    if (!m_recorder.isRecording()) return;
    // La vidéo suit l'horloge, pas la cadence d'affichage : une image lente dure plus longtemps.
    const int due = int(double(m_recordClock.elapsed()) / 1000.0 * m_recorder.fps()) + 1;
    if (due > m_framesDue && m_renderer.capture(due - m_framesDue)) m_framesDue = due;
}

/**
 * @brief Cadre la vue sur un point.
 *
 * @details Place directement la caméra, sans animation. Le cap et l'inclinaison sont conservés.
 *
 * @param latDeg latitude (degrés)
 * @param lonDeg longitude (degrés)
 * @param range distance de la caméra (m)
 */
void GlobeWidget::flyTo(double latDeg, double lonDeg, double range) {
    m_camera.lat = latDeg * gf::kDeg;
    m_camera.lon = lonDeg * gf::kDeg;
    m_camera.range = range;
    m_camera.look = 0;
    update();
}

/**
 * @brief Recompile les shaders et signale une éventuelle erreur.
 *
 * @details Demande au moteur de recompiler. En cas d'erreur, les anciens shaders
 * restent actifs et le message est transmis à la fenêtre.
 */
void GlobeWidget::reloadShaders() {
    if (!m_ready) return;
    QString error;
    const bool ok = m_renderer.reloadShaders(error);
    if (!ok) emit errorOccurred(error);
    update();
}

/**
 * @brief Dessine une image, puis demande les tuiles manquantes.
 *
 * @details Aligne le point visé sur le terrain, puis relève la caméra si elle passe sous le relief. Lance le
 * rendu, transmet au chargeur les tuiles manquantes, puis traite la capture et la barre d'état. Un nouvel
 * affichage n'est demandé que s'il reste quelque chose à montrer : vagues, arbres au vent, tuiles en attente, enregistrement ou cumul d'images.
 */
void GlobeWidget::paint() {
    if (m_failed || !m_view->isExposed()) return;
    if (!m_ready) initialize();
    if (!m_ready) return;
    if (!m_screen) {   // première image, ou surface recréée par Qt
        const VkSurfaceKHR surface = QVulkanInstance::surfaceForWindow(m_view);
        if (surface == VK_NULL_HANDLE) return;
        m_screen.reset(new gf::vk::Swapchain(m_vk, surface));
    }
    const qreal ratio = m_view->devicePixelRatio();
    const int w = qRound(m_view->width() * ratio), h = qRound(m_view->height() * ratio);

    // Le point visé suit le terrain, et la caméra reste au-dessus du sol.
    const double exag = m_renderer.settings.exaggeration;
    m_camera.targetHeight = qMax(0.0, m_renderer.groundHeight(m_camera.lat, m_camera.lon)) * exag;
    const gf::Geodetic eye = gf::toGeodetic(m_camera.frame(1.0).position);
    const double floor = qMax(0.0, m_renderer.groundHeight(eye.lat, eye.lon)) * exag + 3.0;
    if (eye.h < floor) m_camera.targetHeight += floor - eye.h;

    m_renderer.render(w, h, m_camera, currentLight(), double(m_clock.elapsed()) / 1000.0, m_screen.get());
    if (m_renderer.lost()) {
        m_failed = true;
        emit errorOccurred(tr("La carte graphique ne répond plus. Relance Estreol Globe 3D ; si l'erreur revient, mets à jour son pilote."));
        return;
    }
    m_fetcher->update(m_renderer.wanted(), m_camera);
    m_street->update(m_camera);
    captureFrame();
    ++m_frames;
    updateStatus();

    // Rendu continu seulement si quelque chose bouge : batterie et bruit du portable.
    bool waves = false;
    for (const gf::LayerDesc& l : std::as_const(m_renderer.layers())) waves |= l.type == gf::LayerType::Water && l.active();
    waves |= m_renderer.stats.rivers;
    waves &= m_renderer.settings.wavesAtAnyZoom || m_camera.range < 2.0e5;   // de loin, les vraies vagues sont invisibles
    if (m_recorder.isRecording() || waves || m_renderer.animated() || m_renderer.uploadsPending() || !m_renderer.wanted().empty() || m_renderer.converging()) update();
}

/**
 * @brief Calcule et émet le texte de la barre d'état.
 *
 * @details Ne fait rien si la dernière mise à jour date de moins de 250 ms. Calcule sinon la cadence, lance un
 * rayon depuis le curseur vers l'ellipsoïde pour trouver sa position, et compose le texte. En mode Soleil réel,
 * émet aussi la position du Soleil.
 */
void GlobeWidget::updateStatus() {
    const qint64 ms = m_statusClock.elapsed();
    if (ms < 250) return;
    m_fps = m_frames * 1000.0 / double(ms);
    m_frames = 0;
    m_statusClock.restart();

    const gf::CameraFrame f = m_camera.frame(double(width()) / qMax(1, height()));
    const double nx = 2.0 * m_cursor.x() / width() - 1.0, ny = 1.0 - 2.0 * m_cursor.y() / height();
    const gf::Vec3d ray = gf::normalize(f.forward + f.right * (nx * f.tanHalfFov * f.aspect) + f.up * (ny * f.tanHalfFov));
    QString where = QStringLiteral("hors du globe");
    double t = 0;
    if (gf::intersectEllipsoid(f.position, ray, t)) {
        const gf::Geodetic g = gf::toGeodetic(f.position + ray * t);
        where = QStringLiteral("%1°, %2°, sol %3 m")
                    .arg(g.lat / gf::kDeg, 0, 'f', 4).arg(g.lon / gf::kDeg, 0, 'f', 4)
                    .arg(m_renderer.groundHeight(g.lat, g.lon), 0, 'f', 0);
    }
    if (m_light.realSun) {
        double azimuth = 0, elevation = 0;
        gf::lightAngles(m_sun, m_camera.lat, m_camera.lon, azimuth, elevation);
        emit lightMoved(azimuth < 0 ? azimuth / gf::kDeg + 360.0 : azimuth / gf::kDeg, elevation / gf::kDeg);
    }
    const gf::RenderStats& s = m_renderer.stats;
    const QString photo = baseLayerText();
    QString tree;   // essence de l'arbre le plus proche du centre de l'image
    if (s.trees > 0 && s.nearestSpecies >= 0) {
        const gf::Species& e = gf::species(s.nearestSpecies);
        tree = QStringLiteral("  |  arbre visé : %1 (%2)").arg(QString::fromUtf8(e.name), QString::fromUtf8(e.latin));
    }
    if (s.crop != gf::Crop::None)
        tree += QStringLiteral("  |  parcelle visée : %1 (%2)").arg(QString::fromUtf8(gf::cropName(s.crop)), s.cropDeclared ? QStringLiteral("déclarée") : QStringLiteral("estimée"));
    emit statusChanged(QStringLiteral("%1  |  distance %2 km  |  %3 img/s  |  %4 tuiles (niveau %5), %6 en attente  |  relief : %7%8")
        .arg(where).arg(m_camera.range / 1000.0, 0, 'f', 1).arg(m_fps, 0, 'f', 0)
        .arg(s.tiles).arg(s.deepestLevel).arg(s.wanted)
        .arg(m_relief.backendName(), photo.isEmpty() ? QString() : QStringLiteral("  |  ") + photo) + tree);
}

/**
 * @brief Altitude du sol telle qu'elle est affichée.
 *
 * @details Applique au relief en cache la même exagération et le même plancher, l'altitude 0, que les shaders.
 *
 * @return une fonction de la latitude et de la longitude (rad)
 */
gf::Camera::Ground GlobeWidget::ground() const {
    return [this](double lat, double lon) {
        return qMax(0.0, m_renderer.groundHeight(lat, lon)) * double(m_renderer.settings.exaggeration);
    };
}

/**
 * @brief Mémorise le début d'un geste.
 *
 * @details Mémorise la position, qui servira de référence au premier déplacement.
 *
 * @param e évènement de souris
 */
void GlobeWidget::press(QMouseEvent* e) { m_lastMouse = e->position(); }

/**
 * @brief Déplace la vue (gauche), oriente la caméra (droit) ou tourne autour du point visé (central).
 *
 * @details Calcule l'écart depuis la dernière position, puis le transmet à la caméra selon le bouton enfoncé. Un
 * glissement sur toute la hauteur de la vue tourne la caméra de 2,5 fois son champ. La
 * position sert aussi à afficher les coordonnées sous le curseur.
 *
 * @param e évènement de souris
 */
void GlobeWidget::drag(QMouseEvent* e) {
    const QPointF d = e->position() - m_lastMouse;
    m_lastMouse = m_cursor = e->position();
    if (e->buttons() & Qt::LeftButton) m_camera.pan(d.x(), d.y(), height());
    else if (e->buttons() & Qt::RightButton) {
        const double k = 2.5 * m_camera.fovY / qMax(1, height());
        m_camera.turn(d.x() * k, -d.y() * k, ground());
    } else if (e->buttons() & Qt::MiddleButton) m_camera.rotate(d.x() * 0.005, -d.y() * 0.005);
    update();
}

/**
 * @brief Zoome.
 *
 * @details Convertit la rotation de la molette en crans, un cran valant 120 unités, et les transmet à la caméra, qui
 * avance dans la direction du regard.
 *
 * @param e évènement de molette
 */
void GlobeWidget::wheel(QWheelEvent* e) {
    m_camera.zoom(e->angleDelta().y() / 120.0, ground());
    update();
}

/**
 * @brief Gère N, Espace, + et -.
 *
 * @details Applique l'action associée à la touche, puis demande un affichage. Une touche inconnue est laissée au
 * traitement standard de Qt.
 *
 * @param e évènement clavier
 */
bool GlobeWidget::key(QKeyEvent* e) {
    switch (e->key()) {
        case Qt::Key_N: m_camera.heading = 0; break;
        case Qt::Key_Space: m_camera.heading = 0; m_camera.tilt = 0; m_camera.look = 0; break;
        case Qt::Key_Plus: m_camera.zoom(1, ground()); break;
        case Qt::Key_Minus: m_camera.zoom(-1, ground()); break;
        default: return false;
    }
    update();
    return true;
}

/**
 * @brief Photo du sol montrée au point visé, et sa finesse.
 *
 * @details Le moteur donne le numéro de la couche et la taille d'un pixel. Celle-ci diminue pendant que les tuiles fines arrivent.
 */
QString GlobeWidget::baseLayerText() const {
    const gf::RenderStats& s = m_renderer.stats;
    if (s.baseLayer < 0 || s.baseLayer >= m_sources.size()) return {};
    const double m = s.baseResolution;
    const QString size = m < 1 ? tr("%1 cm").arg(m * 100, 0, 'f', 0) : tr("%1 m").arg(m, 0, 'f', m < 10 ? 1 : 0);
    return tr("%1, %2 par pixel").arg(m_sources.at(s.baseLayer).desc.name, size);
}

/**
 * @details Compare la photo montrée à celles que le catalogue propose ici, de la plus fine à la plus grossière, et donne la cause de la première qui manque :
 * couche décochée, erreur du serveur, ou téléchargement en cours.
 */
QString GlobeWidget::photoAdvice() const {
    const gf::RenderStats& s = m_renderer.stats;
    const double shown = s.baseLayer >= 0 ? s.baseResolution : 1e9;
    const double pixel = 2 * m_camera.range * qTan(m_camera.fovY * 0.5) / qMax(1, height());   // taille d'un pixel de l'écran au sol (m)
    if (shown <= 2.5 * pixel) return {};
    if (m_fetcher->isOffline()) return tr("absente du cache, et le mode hors ligne interdit de la télécharger");
    const int kDeep = qBound(0, s.deepestLevel, 19);   // de loin, seules les photos mondiales comptent
    const gf::TileId here{kDeep, int(gf::lonToTile(m_camera.lon, kDeep)), int(gf::latToTile(m_camera.lat, kDeep))};
    int finest = -1;
    for (int i = 0; i < int(m_sources.size()); ++i) {
        const gf::LayerDesc& d = m_sources.at(i).desc;
        if (d.type != gf::LayerType::Imagery || !d.photo || d.servedLevel(here) < 0 || d.groundResolution(here) > 0.7 * shown) continue;
        if (finest < 0 || d.groundResolution(here) < m_sources.at(finest).desc.groundResolution(here)) finest = i;
    }
    if (finest < 0) return tr("aucune photo plus fine dans le catalogue pour ce lieu");
    const LayerSource& best = m_sources.at(finest);
    const QString cause = lastError(finest);
    if (!best.desc.active()) return tr("« %1 » est décochée").arg(best.desc.name);
    return cause.isEmpty() ? tr("« %1 » en cours de chargement").arg(best.desc.name) : tr("« %1 » ne répond pas : %2").arg(best.desc.name, cause);
}

/**
 * @brief Autorise ou interdit la recherche de photos de rue.
 *
 * @details Les façades déjà posées sont aussi masquées ou rétablies par le moteur ; les hauteurs corrigées restent.
 */
void GlobeWidget::setStreetPhotos(bool on) {
    m_renderer.settings.facadePhotos = on;
    m_street->setEnabled(on);
    update();
}

bool GlobeWidget::elevationRangeInView(double& minimum, double& maximum) const {
    return m_renderer.elevationRangeInView(m_camera, double(width()) / qMax(1, height()), minimum, maximum);
}
