/**
 * @file
 * @brief Vue 3D du globe et liaison entre le moteur, le réseau et la capture.
 */
#pragma once
#include "StreetPhotos.h"
#include "TileFetcher.h"
#include "VideoRecorder.h"
#include "data/WorldWindConfig.h"
#include <QDateTime>
#include <QElapsedTimer>
#include <QScopedPointer>
#include <QVulkanInstance>
#include <QWindow>
#include <utility>

/** @brief Source de lumière : direction libre au-dessus du point visé, ou Soleil réel. */
struct LightSettings {
    double azimuth = 315, elevation = 40;   ///< Degrés ; 0 = nord, sens horaire
    bool followCamera = false;              ///< Azimut compté depuis le haut de l'écran
    /** @brief Suit le Soleil à la date choisie ; les angles sont alors ignorés. */
    bool realSun = false;
};

/**
 * @brief Vue 3D du globe : une fenêtre native où Vulkan dessine.
 *
 * La fenêtre QML en est le parent et lui donne sa place. QML ne peut pas dessiner par-dessus : l'interface y est posée dans de petites fenêtres translucides.
 */
class GlobeView : public QWindow {
    Q_OBJECT
public:
    /**
     * @brief Construit la vue.
     *
     * @param parent fenêtre parente, qui peut être donnée plus tard
     */
    explicit GlobeView(QWindow* parent = nullptr);
    /** @brief Termine l'enregistrement et les téléchargements, puis libère le GPU. */
    ~GlobeView() override;
    /**
     * @brief Demande une nouvelle image.
     *
     * Plusieurs demandes rapprochées n'en font qu'une.
     */
    void update() { if (isExposed()) requestUpdate(); }
    /**
     * @brief État de DLSS.
     * @return un texte à afficher
     */
    QString upscalerStatus() const { return m_upscaler.status(); }
    /**
     * @brief Dit si le rendu neuronal de DLSS 5 est utilisable.
     * @return vrai s'il est disponible
     */
    bool hasNeural() const { return m_upscaler.hasNeural(); }
    /** @brief Lancer de rayons possible sur cette carte. */
    bool canTraceRays() const { return m_renderer.canTraceRays(); }
    /**
     * @brief Photo du sol montrée au point visé, et sa finesse.
     * @return un texte vide si aucune image n'est chargée
     */
    QString baseLayerText() const;
    /**
     * @brief Mentions des photos de rue utilisées.
     * @return une ligne par auteur et licence
     */
    QStringList streetCredits() const { return m_street->credits(); }
    /**
     * @brief Autorise ou interdit la recherche de photos de rue.
     * @param on vrai pour l'autoriser
     */
    void setStreetPhotos(bool on);
    /**
     * @brief Cherche les altitudes déjà chargées dans la vue affichée.
     *
     * @param[out] minimum altitude minimale (m)
     * @param[out] maximum altitude maximale (m)
     * @return vrai si des données de relief couvrent des points de la vue
     */
    bool elevationRangeInView(double& minimum, double& maximum) const;

    /**
     * @brief Remplace les sources de données.
     *
     * @param sources couches à afficher
     */
    void setSources(const QList<LayerSource>& sources);
    /**
     * @brief Change l'opacité d'une couche.
     *
     * @param layer indice de la couche
     * @param opacity opacité, de 0 à 1
     */
    void setOpacity(int layer, float opacity);
    /**
     * @brief Affiche ou masque une couche.
     *
     * @param layer indice de la couche
     * @param visible vrai pour l'afficher
     */
    void setLayerVisible(int layer, bool visible);
    /**
     * @brief Caméra courante.
     *
     * @details Rend l'objet utilisé pour l'affichage, sans copie.
     *
     * @return la caméra
     */
    const gf::Camera& camera() const { return m_camera; }
    /**
     * @brief Remplace la caméra.
     *
     * @details Utilisée pour retrouver la vue de la session précédente ; demande un affichage.
     *
     * @param camera nouvelle caméra
     */
    void setCamera(const gf::Camera& camera) { m_camera = camera; update(); }
    /**
     * @brief Avancement des téléchargements.
     *
     * @details Interroge le chargeur de tuiles.
     *
     * @return un instantané des compteurs
     */
    TileFetcher::Progress downloads() { return m_fetcher->progress(); }
    /**
     * @brief Dernière erreur d'une source.
     *
     * @details Interroge le chargeur de tuiles.
     *
     * @param layer indice de la couche
     * @return la cause, ou un texte vide
     */
    QString lastError(int layer) const { return m_fetcher->lastError(layer); }
    /**
     * @brief Explique pourquoi une photo plus fine n'est pas affichée au point visé.
     * @return la raison, ou un texte vide si la photo montrée suffit à cette distance
     */
    QString photoAdvice() const;
    /**
     * @brief Choisit le relief affiché.
     *
     * @param layer indice d'une couche de relief, ou -1 pour un globe lisse
     */
    void setRelief(int layer);
    /**
     * @brief Applique les réglages d'un fichier worldwind.xml.
     *
     * @param config réglages lus
     */
    void applyConfig(const gf::WorldWindConfig& config);
    /**
     * @brief Change l'ordre de dessin des couches d'imagerie.
     *
     * @param order indices des couches, de celle du dessous à celle du dessus
     */
    void setOrder(const QList<int>& order);
    /**
     * @brief Ordre de dessin courant.
     *
     * @details Rend la liste conservée par setOrder(), sans copie.
     *
     * @return les indices des couches d'imagerie, de celle du dessous à celle du dessus
     */
    const QList<int>& order() const { return m_order; }
    /**
     * @brief Fixe la date du Soleil réel.
     *
     * @param utc date et heure UTC
     */
    void setSunTime(const QDateTime& utc);
    /**
     * @brief Sources actives.
     *
     * @details Rend la liste conservée par setSources(), sans copie.
     *
     * @return la liste des couches
     */
    const QList<LayerSource>& sources() const { return m_sources; }
    /**
     * @brief Cadre la vue sur un point.
     *
     * @param latDeg latitude (degrés)
     * @param lonDeg longitude (degrés)
     * @param range distance de la caméra (m)
     */
    void flyTo(double latDeg, double lonDeg, double range);
    /**
     * @brief Réglages du rendu.
     *
     * @details Rend la structure lue par le moteur à chaque image.
     *
     * @return une référence modifiable ; appeler update() ensuite
     */
    gf::RenderSettings& settings() { return m_renderer.settings; }
    /** @brief Chargeur de tuiles, pour régler son cache disque. */
    TileFetcher& fetcher() { return *m_fetcher; }
    /** @brief Occupation du cache des images, en mémoire graphique. */
    gf::ImageCacheUse imageCache() const { return m_renderer.imageCache(); }
    /** @brief Taille choisie pour le cache disque (Go). */
    int diskCache() const { return m_diskCache; }
    /**
     * @brief Change la taille du cache disque.
     * @param gigabytes taille maximale (Go)
     */
    void setDiskCache(int gigabytes) { m_diskCache = gigabytes; m_fetcher->setDiskCache(qint64(gigabytes) << 30); }
    /**
     * @brief Moteur de calcul du relief.
     *
     * @details Rend l'objet partagé avec le chargeur de tuiles.
     *
     * @return une référence modifiable
     */
    gf::ReliefProcessor& relief() { return m_relief; }
    /**
     * @brief Réglages de la lumière.
     *
     * @details Rend la structure lue par currentLight() à chaque image.
     *
     * @return une référence modifiable ; appeler update() ensuite
     */
    LightSettings& light() { return m_light; }
    /**
     * @brief Enregistreur vidéo.
     *
     * @details Rend l'objet membre ; il vit aussi longtemps que la vue.
     *
     * @return une référence, pour connaître son état et ses signaux
     */
    VideoRecorder& recorder() { return m_recorder; }
    /**
     * @brief Commence à enregistrer l'image 3D seule, sans le panneau ni les menus.
     *
     * @param directory dossier de destination, créé au besoin
     * @param format format de sortie
     * @param fps images par seconde
     * @param[out] error raison de l'échec
     * @return faux si l'enregistrement ne peut pas démarrer
     */
    bool startRecording(const QString& directory, VideoRecorder::Format format, int fps, QString& error);
    /** @brief Arrête l'enregistrement après avoir récupéré les dernières images du GPU. */
    void stopRecording();
    /**
     * @brief Durée de l'enregistrement en cours.
     *
     * @details Convertit en secondes l'horloge lancée par startRecording().
     *
     * @return la durée (s), ou 0 si rien n'est enregistré
     */
    double recordedSeconds() const { return m_recorder.isRecording() ? double(m_recordClock.elapsed()) / 1000.0 : 0.0; }

public slots:
    /** @brief Recompile les shaders et signale une éventuelle erreur. */
    void reloadShaders();

signals:
    /**
     * @brief Texte de la barre d'état, émis environ quatre fois par seconde.
     *
     * @param text texte à afficher
     */
    void statusChanged(const QString& text);
    /**
     * @brief Position du Soleil dans le ciel du point visé, en mode Soleil réel.
     *
     * @param azimuth azimut (degrés)
     * @param elevation hauteur (degrés)
     */
    void lightMoved(double azimuth, double elevation);   ///< En mode Soleil réel
    /**
     * @brief Émis quand le moteur est prêt.
     *
     * @param device carte graphique et version de Vulkan
     */
    void initialized(const QString& device);
    /**
     * @brief Émis quand une source devient injoignable ou répond de nouveau.
     *
     * @param layer indice de la couche
     * @param available vrai si la source répond
     */
    void sourceStatus(int layer, bool available);
    /** @brief Émis quand le relief affiché change, y compris par remplacement automatique. */
    void reliefChanged();
    /**
     * @brief Émis en cas d'erreur de rendu.
     *
     * @param message texte à afficher
     */
    void errorOccurred(const QString& message);
    /** @brief Émis quand la liste des auteurs de photos de rue change. */
    void creditsChanged();

protected:
    /**
     * @brief Répartit les évènements de la fenêtre.
     *
     * @param e évènement
     * @return vrai si l'évènement est traité
     */
    bool event(QEvent* e) override;

private:
    /** @brief Ouvre Vulkan et initialise le moteur, à la première apparition de la fenêtre. */
    void initialize();
    /** @brief Dessine une image, puis demande les tuiles manquantes. */
    void paint();
    /**
     * @brief Mémorise le début d'un geste.
     *
     * @param e évènement de souris
     */
    void press(QMouseEvent* e);
    /**
     * @brief Déplace la vue (bouton gauche) ou l'oriente (bouton droit ou central).
     *
     * @param e évènement de souris
     */
    void drag(QMouseEvent* e);
    /**
     * @brief Zoome.
     *
     * @param e évènement de molette
     */
    void wheel(QWheelEvent* e);
    /**
     * @brief Gère N, Espace, + et -.
     *
     * @param e évènement clavier
     * @return faux si la touche n'est pas utilisée ici
     */
    bool key(QKeyEvent* e);
    /** @brief Recharge le relief quand un relief fin est coché ou décoché. */
    void relinkRelief();
    /** @brief Transmet les sources au réseau et au moteur. */
    void applySources();
    /**
     * @brief Réagit à la panne ou au retour d'une source.
     *
     * @param layer indice de la couche
     * @param available vrai si la source répond
     */
    void watchSource(int layer, bool available);
    /**
     * @brief Direction de la lumière pour l'image en cours.
     *
     * @return un vecteur unitaire, en repère terrestre
     */
    gf::Vec3d currentLight() const;
    /**
     * @brief Copie l'image affichée quand la vidéo en attend une.
     */
    void captureFrame();
    /** @brief Calcule et émet le texte de la barre d'état. */
    void updateStatus();

    // L'ordre compte : ce qui suit est détruit avant ce qui précède.
    gf::Upscaler m_upscaler;   ///< Accès à DLSS
    gf::vk::Context m_vk;   ///< Carte graphique
    QVulkanInstance m_instance;   ///< Même instance Vulkan, vue par Qt pour créer la surface de la fenêtre
    QScopedPointer<gf::vk::Swapchain> m_screen;   ///< Images présentées à l'écran
    gf::GlobeRenderer m_renderer;   ///< Moteur de rendu
    gf::ReliefProcessor m_relief;   ///< Calcul du relief
    QScopedPointer<TileFetcher> m_fetcher;   ///< Détruit avant le moteur
    int m_diskCache = 10;   ///< Taille du cache disque (Go)
    QScopedPointer<StreetPhotos> m_street;   ///< Photos de rue publiques, détruit avant le moteur
    /**
     * @brief Altitude du sol telle qu'elle est affichée.
     *
     * @return une fonction de la latitude et de la longitude (rad)
     */
    gf::Camera::Ground ground() const;

    gf::Camera m_camera;   ///< Caméra
    QSet<int> m_down;   ///< Sources injoignables
    QList<int> m_order;   ///< Ordre de dessin des couches d'imagerie
    QList<LayerSource> m_sources;   ///< Sources actives
    gf::Vec3d m_sun;   ///< Direction du Soleil réel
    LightSettings m_light;   ///< Réglages de la lumière
    VideoRecorder m_recorder;   ///< Enregistreur vidéo
    QElapsedTimer m_recordClock;   ///< Horloge de l'enregistrement
    /** @brief Nombre d'images de la vidéo déjà demandées. */
    int m_framesDue = 0;
    QPointF m_lastMouse, m_cursor;   ///< Dernier geste et position du curseur
    QElapsedTimer m_clock, m_statusClock;   ///< Horloges du rendu et de la barre d'état
    int m_frames = 0;   ///< Images dessinées depuis la dernière mesure
    double m_fps = 0;   ///< Images par seconde
    bool m_ready = false;   ///< Vrai si le moteur est initialisé
    bool m_failed = false;   ///< Vrai si Vulkan n'a pas pu démarrer
};
