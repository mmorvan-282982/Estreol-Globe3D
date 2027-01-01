/**
 * @file
 * @brief Réglages présentés à l'interface QML : lumière, capture vidéo et caches.
 */
#pragma once
#include <QDateTime>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantList>

class GlobeView;

/** @brief Lumière : position libre, ou Soleil réel à une date donnée. */
class LightControl : public QObject {
    Q_OBJECT
    /** @brief Orientation (degrés, 0 = nord, sens horaire). */
    Q_PROPERTY(double azimuth READ azimuth NOTIFY moved)
    /** @brief Hauteur sur l'horizon (degrés). */
    Q_PROPERTY(double elevation READ elevation NOTIFY moved)
    /** @brief Orientation comptée depuis le haut de l'écran. */
    Q_PROPERTY(bool followCamera READ followCamera WRITE setFollowCamera NOTIFY modeChanged)
    /** @brief Suit le vrai Soleil à la date choisie. */
    Q_PROPERTY(bool realSun READ realSun WRITE setRealSun NOTIFY modeChanged)
    /** @brief Date UTC du Soleil réel, au format jj/mm/aaaa. */
    Q_PROPERTY(QString date READ date WRITE setDate NOTIFY timeChanged)
    /** @brief Heure UTC du Soleil réel, en minutes depuis minuit. */
    Q_PROPERTY(int minutes READ minutes WRITE setMinutes NOTIFY timeChanged)
public:
    /**
     * @brief Relie la lumière de la vue à l'interface.
     *
     * @param globe vue pilotée
     * @param parent objet parent
     */
    LightControl(GlobeView* globe, QObject* parent);
    double azimuth() const { return m_azimuth; }   ///< @return l'orientation affichée (degrés)
    double elevation() const { return m_elevation; }   ///< @return la hauteur affichée (degrés)
    bool followCamera() const;   ///< @return vrai si l'orientation suit la caméra
    bool realSun() const;   ///< @return vrai en mode Soleil réel
    QString date() const;   ///< @return la date, jj/mm/aaaa
    int minutes() const;   ///< @return l'heure, en minutes
    void setFollowCamera(bool on);   ///< @param on vrai pour suivre la caméra
    void setRealSun(bool on);   ///< @param on vrai pour suivre le vrai Soleil
    void setDate(const QString& text);   ///< @param text date, jj/mm/aaaa ; ignorée si elle est illisible
    void setMinutes(int minutes);   ///< @param minutes de 0 à 1439
    /**
     * @brief Place la lumière à la main, et quitte le mode Soleil réel.
     *
     * @param azimuth orientation (degrés)
     * @param elevation hauteur (degrés)
     */
    Q_INVOKABLE void place(double azimuth, double elevation);
    /**
     * @brief Change de jour.
     *
     * @param days nombre de jours, négatif pour reculer
     */
    Q_INVOKABLE void addDays(int days);

signals:
    void moved();   ///< @brief La position affichée a changé.
    void modeChanged();   ///< @brief Un des deux modes a changé.
    void timeChanged();   ///< @brief La date ou l'heure a changé.

private:
    /**
     * @brief Applique une date à la vue.
     *
     * @param when date et heure UTC
     */
    void setTime(const QDateTime& when);
    GlobeView* m_globe;   ///< Vue pilotée
    double m_azimuth = 315, m_elevation = 40;   ///< Position affichée (degrés)
    QDateTime m_when;   ///< Date du Soleil réel, en UTC
};

/** @brief Capture vidéo : choix, état et commandes. */
class CaptureControl : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString directory READ directory WRITE setDirectory NOTIFY choicesChanged)   ///< Dossier d'enregistrement
    Q_PROPERTY(int format READ format WRITE setFormat NOTIFY choicesChanged)   ///< Une valeur de VideoRecorder::Format
    Q_PROPERTY(int fps READ fps WRITE setFps NOTIFY choicesChanged)   ///< 30 ou 60 images par seconde
    Q_PROPERTY(bool ffmpeg READ ffmpeg CONSTANT)   ///< Vrai si ffmpeg est installé
    Q_PROPERTY(bool recording READ recording NOTIFY stateChanged)   ///< Vrai pendant l'enregistrement
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)   ///< Vrai aussi pendant la finalisation du fichier
    Q_PROPERTY(int seconds READ seconds NOTIFY stateChanged)   ///< Durée enregistrée (s)
    Q_PROPERTY(QString result READ result NOTIFY stateChanged)   ///< Dernier fichier écrit, ou dernière erreur
public:
    /**
     * @brief Relit les choix enregistrés.
     *
     * @param globe vue pilotée
     * @param parent objet parent
     */
    CaptureControl(GlobeView* globe, QObject* parent);
    QString directory() const { return m_directory; }   ///< @return le dossier, avec les séparateurs du système
    int format() const { return m_format; }   ///< @return le format
    int fps() const { return m_fps; }   ///< @return la cadence
    bool ffmpeg() const { return m_ffmpeg; }   ///< @return vrai si ffmpeg est installé
    bool recording() const;   ///< @return vrai pendant l'enregistrement
    bool busy() const;   ///< @return vrai tant que le fichier n'est pas terminé
    int seconds() const;   ///< @return la durée enregistrée (s)
    QString result() const { return m_result; }   ///< @return le dernier résultat
    void setDirectory(const QString& path);   ///< @param path dossier, enregistré aussitôt
    void setFormat(int format);   ///< @param format format, ramené à AVI sans ffmpeg
    void setFps(int fps);   ///< @param fps 30 ou 60
    /** @brief Démarre ou arrête l'enregistrement. */
    Q_INVOKABLE void toggle();
    /** @brief Ouvre le dossier dans l'explorateur de fichiers. */
    Q_INVOKABLE void openDirectory();
    /**
     * @brief Choisit le dossier à partir de l'adresse rendue par la boîte de dialogue.
     *
     * @param folder adresse du dossier
     */
    Q_INVOKABLE void chooseDirectory(const QUrl& folder);

signals:
    void choicesChanged();   ///< @brief Un choix a changé.
    void stateChanged();   ///< @brief L'enregistrement avance, commence ou se termine.

private:
    GlobeView* m_globe;   ///< Vue pilotée
    QString m_directory, m_result;   ///< Dossier ; dernier résultat
    int m_format = 0, m_fps = 30;   ///< Format et cadence
    bool m_ffmpeg = false;   ///< ffmpeg est installé
};

/** @brief Tailles et occupation du cache disque et du cache en mémoire graphique. */
class CacheControl : public QObject {
    Q_OBJECT
    Q_PROPERTY(int disk READ disk NOTIFY changed)   ///< Taille choisie pour le disque (Go)
    Q_PROPERTY(int images READ images WRITE setImages NOTIFY changed)   ///< Taille choisie pour les images (Mo)
    Q_PROPERTY(QString diskUse READ diskUse NOTIFY changed)   ///< Occupation du disque
    Q_PROPERTY(QString imageUse READ imageUse NOTIFY changed)   ///< Occupation de la mémoire graphique
    Q_PROPERTY(double diskFill READ diskFill NOTIFY changed)   ///< Remplissage du disque, de 0 à 1
    Q_PROPERTY(double imageFill READ imageFill NOTIFY changed)   ///< Remplissage de la mémoire graphique, de 0 à 1
    Q_PROPERTY(QString folder READ folder CONSTANT)   ///< Dossier du cache disque
public:
    /**
     * @brief Relie les caches à l'interface.
     *
     * @param globe vue pilotée
     * @param parent objet parent
     */
    CacheControl(GlobeView* globe, QObject* parent);
    int disk() const;   ///< @return la taille du cache disque (Go)
    int images() const;   ///< @return la taille du cache des images (Mo)
    void setImages(int megabytes);   ///< @param megabytes taille du cache des images (Mo)
    QString diskUse() const;   ///< @return un texte à afficher
    QString imageUse() const;   ///< @return un texte à afficher
    double diskFill() const;   ///< @return le remplissage, de 0 à 1
    double imageFill() const;   ///< @return le remplissage, de 0 à 1
    QString folder() const;   ///< @return le dossier, avec les séparateurs du système
    /**
     * @brief Question à poser avant de réduire le cache disque.
     *
     * @param gigabytes taille demandée (Go)
     * @return la question, ou un texte vide si aucun fichier ne serait effacé
     */
    Q_INVOKABLE QString diskQuestion(int gigabytes) const;
    /**
     * @brief Change la taille du cache disque ; les fichiers les plus anciens en trop sont effacés.
     *
     * @param gigabytes taille maximale (Go)
     */
    Q_INVOKABLE void setDisk(int gigabytes);
    /** @brief Efface tout le cache disque. */
    Q_INVOKABLE void clearDisk();
    /** @brief Relit les occupations. */
    Q_INVOKABLE void refresh() { emit changed(); }

signals:
    void changed();   ///< @brief Une taille ou une occupation a changé.

private:
    GlobeView* m_globe;   ///< Vue pilotée
};
