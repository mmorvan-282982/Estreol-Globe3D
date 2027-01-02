/**
 * @file
 * @brief Lien entre le moteur et l'interface QML.
 */
#pragma once
#include "GlobeView.h"
#include "PlaceSearch.h"
#include <QList>
#include <QObject>
#include <QQmlPropertyMap>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <functional>

class CacheControl;
class CaptureControl;
class LayerModel;
class LightControl;

/**
 * @brief Objet donné à l'interface QML sous le nom @c app.
 *
 * Il possède la vue 3D, les listes de couches et les réglages, relit et enregistre la configuration. L'interface ne contient que la présentation : elle lit les
 * propriétés ci-dessous et appelle les méthodes marquées Q_INVOKABLE.
 */
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject* settings READ settings CONSTANT)   ///< Réglages du rendu, sous les clés de eachSetting(), plus @c taille et @c palette_altitude
    Q_PROPERTY(QObject* imagery READ imagery CONSTANT)   ///< LayerModel des images et de l'eau
    Q_PROPERTY(QObject* relief READ relief CONSTANT)   ///< LayerModel des reliefs mondiaux
    Q_PROPERTY(QObject* structures READ structures CONSTANT)   ///< LayerModel des bâtiments, de la végétation et des reliefs fins
    Q_PROPERTY(QObject* light READ light CONSTANT)   ///< LightControl
    Q_PROPERTY(QObject* capture READ capture CONSTANT)   ///< CaptureControl
    Q_PROPERTY(QObject* cache READ cache CONSTANT)   ///< CacheControl
    Q_PROPERTY(QString version READ version CONSTANT)   ///< Version du programme
    Q_PROPERTY(QString device READ device NOTIFY deviceChanged)   ///< Carte graphique, vide avant le démarrage du rendu
    Q_PROPERTY(QString upscaler READ upscaler NOTIFY deviceChanged)   ///< État de DLSS
    Q_PROPERTY(bool neural READ neural NOTIFY deviceChanged)   ///< Rendu neuronal utilisable
    Q_PROPERTY(bool rays READ rays NOTIFY deviceChanged)   ///< Lancer de rayons possible sur cette carte
    Q_PROPERTY(bool hasCuda READ hasCuda CONSTANT)   ///< Carte compatible CUDA
    Q_PROPERTY(bool cuda READ cuda WRITE setCuda NOTIFY cudaChanged)   ///< Relief calculé par CUDA
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)   ///< Position, distance et cadence
    Q_PROPERTY(QString downloadText READ downloadText NOTIFY downloadsChanged)   ///< Résumé des téléchargements
    Q_PROPERTY(QString downloadDetails READ downloadDetails NOTIFY downloadsChanged)   ///< Compteurs et erreurs des sources
    Q_PROPERTY(int downloadPercent READ downloadPercent NOTIFY downloadsChanged)   ///< Avancement, de 0 à 100
    Q_PROPERTY(QString credits READ credits NOTIFY creditsChanged)   ///< Mentions imposées par les licences des données visibles
    Q_PROPERTY(QStringList places READ places NOTIFY placesChanged)   ///< Noms des lieux trouvés
    Q_PROPERTY(QString searchNote READ searchNote NOTIFY placesChanged)   ///< État de la recherche
    Q_PROPERTY(QString messageTitle READ messageTitle NOTIFY messageChanged)   ///< Titre du message à montrer
    Q_PROPERTY(QString messageText READ messageText NOTIFY messageChanged)   ///< Texte du message à montrer, vide s'il n'y en a pas
    Q_PROPERTY(bool crsNeeded READ crsNeeded NOTIFY crsNeededChanged)   ///< Les fichiers choisis attendent un code EPSG
    Q_PROPERTY(QVariantList languages READ languageList CONSTANT)   ///< Langues proposées : @c code et @c name
    Q_PROPERTY(QString language READ language NOTIFY languageChanged)   ///< Code de la langue affichée
    Q_PROPERTY(double glass READ glass WRITE setGlass NOTIFY glassChanged)   ///< Opacité du fond de l'interface, de 0,4 à 1
    Q_PROPERTY(bool floating READ floating WRITE setFloating NOTIFY floatingChanged)   ///< Panneaux translucides posés sur la vue, ou rangés à côté
    Q_PROPERTY(QStringList rasterFilters READ rasterFilters NOTIFY languageChanged)   ///< Filtres du choix de fichiers locaux
    Q_PROPERTY(QUrl catalogFolder READ catalogFolder CONSTANT)   ///< Dossier des catalogues
    Q_PROPERTY(QVariantMap window READ window CONSTANT)   ///< Fenêtre enregistrée : @c x, @c y, @c width, @c height, @c maximized, @c panel
public:
    /**
     * @brief Crée la vue, relit la configuration et charge le catalogue.
     *
     * @param catalogPath chemin du catalogue
     * @param config réglages de départ
     * @param explicitCatalog vrai si le catalogue est imposé au lancement ; l'état enregistré des couches est alors ignoré
     */
    Backend(const QString& catalogPath, const gf::WorldWindConfig& config, bool explicitCatalog);
    /** @brief Détruit la vue si close() ne l'a pas fait. */
    ~Backend() override;
    /**
     * @brief Place la vue 3D dans la fenêtre de l'interface.
     *
     * @param window fenêtre QML
     */
    void attach(QWindow* window);
    /**
     * @brief Détruit la vue 3D ; à appeler avant de détruire la fenêtre qui la contient.
     */
    void close();
    /**
     * @brief Donne le moyen de retraduire les textes QML.
     *
     * @param retranslate fonction qui réévalue les textes affichés
     */
    void setRetranslator(std::function<void()> retranslate) { m_retranslate = std::move(retranslate); }

    QObject* settings() { return &m_settings; }   ///< @return les réglages du rendu
    QObject* imagery() const;   ///< @return les images et l'eau
    QObject* relief() const;   ///< @return les reliefs mondiaux
    QObject* structures() const;   ///< @return les bâtiments, la végétation et les reliefs fins
    QObject* light() const;   ///< @return la lumière
    QObject* capture() const;   ///< @return la capture vidéo
    QObject* cache() const;   ///< @return les caches
    QString version() const;   ///< @return la version
    QString device() const { return m_device; }   ///< @return la carte graphique
    QString upscaler() const { return m_globe ? m_globe->upscalerStatus() : QString(); }   ///< @return l'état de DLSS
    bool rays() const { return m_globe && m_globe->canTraceRays(); }   ///< @return vrai si la carte sait lancer des rayons
    bool neural() const { return m_globe && m_globe->hasNeural(); }   ///< @return vrai si le rendu neuronal est utilisable
    bool hasCuda() const { return m_globe && m_globe->relief().hasCuda(); }   ///< @return vrai si CUDA est utilisable
    bool cuda() const { return m_cuda; }   ///< @return vrai si CUDA est utilisé
    void setCuda(bool on);   ///< @param on vrai pour calculer le relief par CUDA
    QString status() const { return m_status; }   ///< @return le texte d'état
    QString downloadText() const { return m_downloadText; }   ///< @return le résumé
    QString downloadDetails() const { return m_downloadDetails; }   ///< @return les détails
    int downloadPercent() const { return m_downloadPercent; }   ///< @return l'avancement
    QString credits() const;   ///< @return les mentions, sans doublon
    QStringList places() const;   ///< @return les noms des lieux trouvés, du plus au moins pertinent
    QString searchNote() const { return m_searchNote; }   ///< @return l'état de la recherche
    QString messageTitle() const { return m_messages.isEmpty() ? QString() : m_messages.first().first; }   ///< @return le titre
    QString messageText() const { return m_messages.isEmpty() ? QString() : m_messages.first().second; }   ///< @return le texte
    bool crsNeeded() const { return !m_pendingFiles.isEmpty(); }   ///< @return vrai si un code EPSG est attendu
    QVariantList languageList() const;   ///< @return les langues
    QString language() const;   ///< @return le code de la langue
    double glass() const { return m_glass; }   ///< @return l'opacité du fond de l'interface
    void setGlass(double opacity);   ///< @param opacity opacité, enregistrée à la fermeture
    bool floating() const { return m_floating; }   ///< @return vrai si les panneaux sont posés sur la vue
    void setFloating(bool on);   ///< @param on vrai pour les poser sur la vue ; enregistré aussitôt
    QStringList rasterFilters() const;   ///< @return les filtres
    QUrl catalogFolder() const;   ///< @return le dossier des catalogues
    QVariantMap window() const;   ///< @return l'état de la fenêtre

    /**
     * @brief Donne à la vue 3D sa place dans la fenêtre.
     *
     * @param x bord gauche (pixels logiques)
     * @param y bord haut (pixels logiques)
     * @param width largeur
     * @param height hauteur
     */
    Q_INVOKABLE void placeView(double x, double y, double width, double height);
    /**
     * @brief Écrit toute la configuration.
     *
     * @param window état de la fenêtre, avec les clés de la propriété window
     */
    Q_INVOKABLE void save(const QVariantMap& window);
    /**
     * @brief Va aux coordonnées saisies, ou lance la recherche du lieu.
     *
     * @param text nom, adresse, coordonnées ou lien Google Maps
     * @return vrai si le texte contenait des coordonnées
     */
    Q_INVOKABLE bool search(const QString& text);
    /**
     * @brief Va à un des lieux trouvés.
     *
     * @param index rang dans places
     */
    Q_INVOKABLE void goToPlace(int index);
    /**
     * @brief Cadre la vue sur un point.
     *
     * @param latitude latitude (degrés)
     * @param longitude longitude (degrés)
     * @param range distance de la caméra (m)
     */
    Q_INVOKABLE void flyTo(double latitude, double longitude, double range);
    /**
     * @brief Ouvre la recherche dans Google Maps, avec le navigateur.
     *
     * @param text texte cherché
     */
    Q_INVOKABLE void openMaps(const QString& text);
    /**
     * @brief Charge un catalogue choisi par l'utilisateur.
     *
     * @param file adresse du fichier
     */
    Q_INVOKABLE void openCatalogFile(const QUrl& file);
    /** @brief Revient au catalogue du lancement. */
    Q_INVOKABLE void restoreCatalog();
    /**
     * @brief Ajoute des fichiers locaux et cadre la vue dessus.
     *
     * @param relief vrai pour un relief, faux pour une image
     * @param files adresses des fichiers
     */
    Q_INVOKABLE void addLocal(bool relief, const QList<QUrl>& files);
    /**
     * @brief Donne la projection attendue par addLocal().
     *
     * @param epsg code EPSG, ou 0 pour abandonner
     */
    Q_INVOKABLE void answerCrs(int epsg);
    /**
     * @brief Cale l'échelle des altitudes sur les données visibles.
     *
     * @return le résultat, à afficher
     */
    Q_INVOKABLE QString fitElevation();
    /**
     * @brief Nomme l'état de la mer.
     *
     * @param metres hauteur des vagues (m)
     * @return un terme de l'échelle de Douglas
     */
    Q_INVOKABLE QString seaState(double metres) const;
    /** @brief Recompile les shaders. */
    Q_INVOKABLE void reloadShaders();
    /** @brief Retire le message affiché ; le suivant prend sa place. */
    Q_INVOKABLE void dismissMessage();
    /**
     * @brief Change la langue aussitôt et l'enregistre.
     *
     * @param code code ISO 639-1
     */
    Q_INVOKABLE void chooseLanguage(const QString& code);

signals:
    void deviceChanged();   ///< @brief Le moteur graphique a démarré.
    void cudaChanged();   ///< @brief Le calcul du relief a changé de moteur.
    void statusChanged();   ///< @brief Le texte d'état a changé.
    void downloadsChanged();   ///< @brief Les téléchargements ont avancé.
    void creditsChanged();   ///< @brief Les couches visibles ou leurs auteurs ont changé.
    void placesChanged();   ///< @brief La recherche a avancé.
    void messageChanged();   ///< @brief Le message à montrer a changé.
    void crsNeededChanged();   ///< @brief Un code EPSG est attendu, ou ne l'est plus.
    void floatingChanged();   ///< @brief Les panneaux ont changé de place.
    void glassChanged();   ///< @brief L'opacité de l'interface a changé.
    void languageChanged();   ///< @brief La langue a changé.

private:
    /** @brief Fichiers locaux ajoutés par l'utilisateur. */
    struct LocalFiles {
        gf::LayerType type;   ///< Relief ou imagerie
        QStringList files;   ///< Chemins
        int epsg;   ///< Projection imposée, 0 sinon
    };
    /** @brief Relit les réglages du rendu, la lumière et la vue ; à appeler avant loadSettings(). */
    void restoreSettings();
    /** @brief Copie les réglages du moteur dans la table lue par QML. */
    void loadSettings();
    /**
     * @brief Applique un réglage modifié dans l'interface.
     *
     * @param key clé du réglage
     * @param value nouvelle valeur, ramenée dans ses bornes
     */
    void applySetting(const QString& key, const QVariant& value);
    /** @brief Relit les couches et les fichiers locaux ; à appeler quand tout est créé. */
    void restoreLayers();
    /**
     * @brief Charge un catalogue et signale les erreurs éventuelles.
     *
     * @param path chemin du catalogue
     */
    void openCatalog(const QString& path);
    /**
     * @brief Ajoute des fichiers dont la projection est connue.
     *
     * @param type relief ou imagerie
     * @param files chemins
     * @param epsg projection imposée, 0 sinon
     */
    void addFiles(gf::LayerType type, const QStringList& files, int epsg);
    /**
     * @brief Transmet des couches à la vue et aux listes.
     *
     * @param sources couches
     * @param order ordre de dessin, ou une liste vide pour celui du catalogue
     */
    void showLayers(const QList<LayerSource>& sources, const QList<int>& order = {});
    /**
     * @brief Ajoute un message à montrer.
     *
     * @param title titre
     * @param text texte
     */
    void notify(const QString& title, const QString& text);
    /** @brief Met à jour l'avancement des téléchargements. */
    void updateDownloads();

    QScopedPointer<GlobeView> m_globe;   ///< Vue 3D
    QQmlPropertyMap m_settings;   ///< Réglages lus et modifiés par QML
    LayerModel *m_imagery = nullptr, *m_relief = nullptr, *m_structures = nullptr;   ///< Listes de couches
    LightControl* m_light = nullptr;   ///< Lumière
    CaptureControl* m_capture = nullptr;   ///< Capture vidéo
    CacheControl* m_cache = nullptr;   ///< Caches
    PlaceSearch* m_search = nullptr;   ///< Recherche de lieux
    std::function<void()> m_retranslate;   ///< Réévalue les textes QML
    QString m_defaultCatalog, m_catalog;   ///< Catalogue par défaut ; catalogue affiché
    QList<LocalFiles> m_locals;   ///< Fichiers ajoutés depuis l'ouverture du catalogue
    QStringList m_pendingFiles;   ///< Fichiers qui attendent un code EPSG
    bool m_pendingRelief = false;   ///< Type de ces fichiers
    QList<Place> m_places;   ///< Lieux trouvés
    QString m_searchNote;   ///< État de la recherche
    bool m_searched = false;   ///< Vrai après une recherche : la mention d'OpenStreetMap est alors affichée
    QList<QPair<QString, QString>> m_messages;   ///< Messages à montrer, titre et texte
    QString m_device, m_status;   ///< Carte graphique ; texte d'état
    QString m_downloadText, m_downloadDetails;   ///< Téléchargements
    int m_downloadPercent = 100;   ///< Avancement
    double m_glass = 0.78;   ///< Opacité du fond de l'interface
    bool m_floating = true;   ///< Panneaux posés sur la vue
    bool m_cuda = false;   ///< Relief calculé par CUDA
    qint64 m_lastReceived = 0;   ///< Volume reçu à la dernière mise à jour (octets)
    double m_rate = 0;   ///< Débit lissé (octets par seconde)
};
