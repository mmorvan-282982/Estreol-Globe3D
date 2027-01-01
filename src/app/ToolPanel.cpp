/**
 * @file
 * @brief Implémentation du panneau d'outils et du cadran de lumière.
 */
#include "ToolPanel.h"
#include "AppConfig.h"
#include "Controls.h"
#include "GlobeWidget.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QStandardItemModel>
#include <QTimeZone>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QtMath>
#include <cmath>

// --- Cadran de lumière ---------------------------------------------------------------

/**
 * @brief Construit le cadran.
 *
 * @details Fixe la taille minimale, le curseur en croix et l'infobulle.
 *
 * @param parent widget parent
 */
LightDial::LightDial(QWidget* parent) : QWidget(parent) {
    setMinimumSize(150, 150);
    setCursor(Qt::CrossCursor);
    setToolTip(tr("Glisse le soleil : l'angle règle l'orientation, la distance au centre l'inclinaison"));
}

/**
 * @brief Place le soleil, sans émettre de signal.
 *
 * @details Mémorise les angles et demande un nouveau dessin. L'absence de signal évite une boucle entre le cadran
 * et les curseurs.
 *
 * @param azimuth azimut (degrés)
 * @param elevation hauteur (degrés)
 */
void LightDial::setAngles(double azimuth, double elevation) {
    m_azimuth = azimuth;
    m_elevation = elevation;
    update();
}

/**
 * @brief Convertit une position en angles et émet anglesChanged().
 *
 * @details Mesure l'écart au centre : sa direction donne l'azimut, sa longueur rapportée au rayon donne la
 * hauteur. Au-delà du cercle, la hauteur reste à 0. Tout près du centre, l'azimut précédent est conservé, car la
 * direction n'y a plus de sens.
 *
 * @param p position dans le widget
 */
void LightDial::pick(const QPointF& p) {
    const double r = qMin(width(), height()) / 2.0 - 16.0;
    const double dx = p.x() - width() / 2.0, dy = height() / 2.0 - p.y();
    const double d = qMin(1.0, qHypot(dx, dy) / r);
    // Au centre, la direction n'a plus de sens : on garde l'orientation courante.
    if (d > 0.02) m_azimuth = std::fmod(qAtan2(dx, dy) * 57.29577951308232 + 360.0, 360.0);
    m_elevation = 90.0 * (1.0 - d);
    update();
    emit anglesChanged(m_azimuth, m_elevation);
}

/**
 * @brief Place le soleil sous la souris.
 *
 * @details Transmet la position du clic à pick().
 *
 * @param e évènement de souris
 */
void LightDial::mousePressEvent(QMouseEvent* e) { pick(e->position()); }
/**
 * @brief Fait glisser le soleil.
 *
 * @details Transmet la position à pick() tant que le bouton gauche est enfoncé.
 *
 * @param e évènement de souris
 */
void LightDial::mouseMoveEvent(QMouseEvent* e) { if (e->buttons() & Qt::LeftButton) pick(e->position()); }

/**
 * @brief Dessine le cadran.
 *
 * @details Dessine le dôme, les cercles de 30° et 60° de hauteur et les points cardinaux, puis le soleil relié au
 * centre. Sous l'horizon, il est dessiné en gris sur le bord.
 */
void LightDial::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPointF c(width() / 2.0, height() / 2.0);
    const double r = qMin(width(), height()) / 2.0 - 16.0;
    p.setPen(QPen(QColor(255, 255, 255, 110), 1.2));
    p.setBrush(QColor(255, 255, 255, 18));
    p.drawEllipse(c, r, r);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(255, 255, 255, 50), 1));
    p.drawEllipse(c, r * 2 / 3, r * 2 / 3);   // 30°
    p.drawEllipse(c, r / 3, r / 3);           // 60°
    p.setPen(QColor(255, 255, 255, 190));
    const struct { const char* t; double x, y; } marks[] = {{"N", 0, -1}, {"E", 1, 0}, {"S", 0, 1}, {"O", -1, 0}};
    for (const auto& m : marks)
        p.drawText(QRectF(c.x() + m.x * (r + 8) - 8, c.y() + m.y * (r + 8) - 8, 16, 16), Qt::AlignCenter, QString::fromLatin1(m.t));
    const double a = m_azimuth / 57.29577951308232, d = qBound(0.0, 1.0 - m_elevation / 90.0, 1.0) * r;
    const QPointF s(c.x() + qSin(a) * d, c.y() - qCos(a) * d);
    const bool up = m_elevation > 0;
    p.setPen(QPen(QColor(255, 214, 120, up ? 170 : 70), 1.5));
    p.drawLine(s, c);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 205, 90, up ? 80 : 30));
    p.drawEllipse(s, 11, 11);
    p.setBrush(up ? QColor(255, 221, 130) : QColor(120, 120, 150));
    p.drawEllipse(s, 6, 6);
}

// --- Panneau ---------------------------------------------------------------------------

/**
 * @brief Construit un panneau de réglages au-dessus de la vue.
 *
 * @details Assemble les contrôles de la catégorie indiquée et ne branche que les signaux nécessaires à celle-ci.
 *
 * @param globe vue pilotée, qui devient le parent
 * @param above panneau situé juste au-dessus, ou nullptr
 * @param category catégorie des réglages affichés
 */
ToolPanel::ToolPanel(GlobeWidget* globe, OverlayPanel* above, Category category)
    : OverlayPanel(globe, above, panelTitle(category), panelKey(category)) {
    switch (category) {
        case Category::Light:
            setSections({buildLight()});
            connect(globe, &GlobeWidget::lightMoved, this, &ToolPanel::showLight);
            showLight(m_globe->light().azimuth, m_globe->light().elevation);
            break;
        case Category::Shading:
            setSections({buildShading()});
            break;
        case Category::Quality:
            setSections({buildQuality(), buildBackend()});
            connect(globe, &GlobeWidget::initialized, this, &ToolPanel::showDevice);
            break;
        case Category::Water:
            setSections({buildWater()});
            break;
        case Category::Vegetation:
            setSections({buildVegetation(), buildVegetationLod()});
            break;
        case Category::Capture: {
            setSections({buildCapture()});
            connect(&globe->recorder(), &VideoRecorder::finished, this, [this](const QString& path, const QString& error) {
                updateCapture();
                m_captureText->setText(error.isEmpty() ? tr("Enregistré : %1").arg(QDir::toNativeSeparators(path)) : tr("Échec : %1").arg(error));
            });
            auto* tick = new QTimer(this);
            connect(tick, &QTimer::timeout, this, [this] { if (m_globe->recorder().isBusy()) updateCapture(); });
            tick->start(500);
            updateCapture();
            break;
        }
    }
}

QString ToolPanel::panelTitle(Category category) {
    switch (category) {
        case Category::Light: return tr("Lumière");
        case Category::Shading: return tr("Ombrage");
        case Category::Quality: return tr("Qualité d'image");
        case Category::Water: return tr("Eau");
        case Category::Vegetation: return tr("Végétation");
        case Category::Capture: return tr("Capture vidéo");
    }
    return {};
}

QString ToolPanel::panelKey(Category category) {
    switch (category) {
        case Category::Light: return QStringLiteral("panneau/opacite");
        case Category::Shading: return QStringLiteral("ombrage/opacite");
        case Category::Quality: return QStringLiteral("qualite/opacite");
        case Category::Water: return QStringLiteral("eau/opacite");
        case Category::Vegetation: return QStringLiteral("vegetation/opacite");
        case Category::Capture: return QStringLiteral("capture/opacite");
    }
    return {};
}

/**
 * @brief Titre de section.
 *
 * @details Crée une étiquette dont le nom d'objet active le style des titres.
 *
 * @param text texte
 * @return l'étiquette créée
 */
static QLabel* title(const QString& text) {
    auto* l = new QLabel(text);
    l->setObjectName(QStringLiteral("titre"));
    return l;
}

/**
 * @brief Construit la section « Lumière ».
 *
 * @details Relie le cadran et les deux curseurs à setLight(), qui les garde synchronisés. Ajoute l'option qui fait
 * suivre la caméra, et le mode Soleil réel avec sa date et son heure UTC, visibles seulement dans ce mode.
 *
 * @return la section créée
 */
QWidget* ToolPanel::buildLight() {
    auto* box = new QWidget;
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    m_dial = new LightDial;
    connect(m_dial, &LightDial::anglesChanged, this, &ToolPanel::setLight);
    v->addWidget(m_dial, 0, Qt::AlignHCenter);

    m_azimuthText = new QLabel;
    m_azimuth = new QSlider(Qt::Horizontal);
    m_azimuth->setRange(0, 359);
    connect(m_azimuth, &QSlider::valueChanged, this, [this](int a) { setLight(a, m_elevation->value()); });
    m_elevationText = new QLabel;
    m_elevation = new QSlider(Qt::Horizontal);
    m_elevation->setRange(-15, 90);
    connect(m_elevation, &QSlider::valueChanged, this, [this](int e) { setLight(m_azimuth->value(), e); });
    v->addWidget(m_azimuthText);
    v->addWidget(m_azimuth);
    v->addWidget(m_elevationText);
    v->addWidget(m_elevation);

    auto* follow = new QCheckBox(tr("Tourne avec la caméra"));
    follow->setToolTip(tr("L'orientation est comptée depuis le haut de l'écran au lieu du nord"));
    connect(follow, &QCheckBox::toggled, this, [this](bool on) { m_globe->light().followCamera = on; m_globe->update(); });
    v->addWidget(follow);
    m_realSun = new QCheckBox(tr("Soleil réel (date et heure UTC)"));
    m_realSun->setChecked(m_globe->light().realSun);
    v->addWidget(m_realSun);

    // Le champ manipule une date sans fuseau, toujours interprétée en UTC.
    const QDateTime now = QDateTime::currentDateTimeUtc();
    auto* when = new QDateTimeEdit(QDateTime(now.date(), now.time()));
    when->setDisplayFormat(QStringLiteral("dd/MM/yyyy HH:mm"));
    connect(when, &QDateTimeEdit::dateTimeChanged, this, [this](const QDateTime& t) {
        m_globe->setSunTime(QDateTime(t.date(), t.time(), QTimeZone(QTimeZone::UTC)));
    });
    const int minutes = now.time().hour() * 60 + now.time().minute();
    m_dateRow = new QWidget;
    auto* d = new QVBoxLayout(m_dateRow);
    d->setContentsMargins(0, 0, 0, 0);
    d->addWidget(when);
    d->addWidget(realSlider(0, 1439, minutes, [when](float m) { when->setTime(QTime(int(m) / 60, int(m) % 60)); }));
    m_dateRow->setVisible(m_realSun->isChecked());
    v->addWidget(m_dateRow);
    connect(m_realSun, &QCheckBox::toggled, this, [this](bool on) {
        m_globe->light().realSun = on;
        m_dateRow->setVisible(on);
        m_globe->update();
    });
    return box;
}

/**
 * @brief Construit la section « Ombrage ».
 *
 * @details Relie chaque curseur et chaque case à un champ des réglages du moteur ; tout changement est visible à
 * l'image suivante.
 *
 * @return la section créée
 */
QWidget* ToolPanel::buildShading() {
    auto* box = new QWidget;
    auto* f = new QFormLayout(box);
    f->setContentsMargins(0, 0, 0, 0);
    gf::RenderSettings& s = m_globe->settings();
    auto bind = [this](float& target) { return [this, &target](float v) { target = v; m_globe->update(); }; };
    auto check = [this](const QString& text, bool& target) {
        auto* c = new QCheckBox(text);
        c->setChecked(target);
        connect(c, &QCheckBox::toggled, this, [this, &target](bool on) { target = on; m_globe->update(); });
        return c;
    };
    f->addRow(check(tr("Ombres portées"), s.shadows));
    f->addRow(tr("Intensité"), realSlider(0, 1, double(s.shadowStrength), bind(s.shadowStrength)));
    f->addRow(tr("Flou"), realSlider(0.5, 6, double(s.shadowSoftness), bind(s.shadowSoftness)));
    f->addRow(tr("Pentes"), realSlider(0, 4, double(s.reliefShading), bind(s.reliefShading)));
    f->addRow(tr("Creux"), realSlider(0, 1, double(s.skyOcclusion), bind(s.skyOcclusion)));
    f->addRow(tr("Exposition"), realSlider(1, 12, double(s.exposure), bind(s.exposure)));
    f->addRow(title(tr("Lumière avancée")));
    const auto effect = [&](const QString& name, const QString& tip, float& target) {
        auto* slider = realSlider(0, 1, double(target), bind(target));
        slider->setToolTip(tip);
        f->addRow(name, slider);
    };
    effect(tr("Rebonds"), tr("Lumière renvoyée par les façades, les rues et les pelouses voisines"), s.indirectLight);
    effect(tr("Brume et rayons"), tr("Air trouble près du sol, où l'ombre des arbres et des immeubles découpe des rayons"), s.haze);
    effect(tr("Reflets"), tr("Reflet des arbres et des bâtiments dans l'eau, les vitres et les flaques"), s.reflections);
    effect(tr("Éclat"), tr("Halo autour des points très clairs : Soleil sur l'eau, fenêtres la nuit"), s.glow);
    effect(tr("Sol mouillé"), tr("Rues sombres et flaques, comme après la pluie. Ne suit pas la météo réelle."), s.wetness);
    effect(tr("Grain du sol"), tr("De près, ajoute à la photo un grain d'herbe, de terre ou de bitume, déduit de sa couleur"), s.groundDetail);
    effect(tr("Fenêtres la nuit"), tr("Une partie des fenêtres s'éclaire après le coucher du Soleil"), s.nightLights);
    return box;
}

/**
 * @brief Construit la section « Qualité d'image ».
 *
 * @details Une case par effet, avec une infobulle qui dit ce qu'il fait. Le curseur de netteté n'est actif que si sa case est
 * cochée. Chaque changement est visible aussitôt.
 *
 * @return la section
 */
QWidget* ToolPanel::buildQuality() {
    auto* box = new QWidget;
    auto* f = new QFormLayout(box);
    f->setContentsMargins(0, 0, 0, 0);
    gf::RenderSettings& s = m_globe->settings();
    auto check = [this](const QString& text, const QString& tip, bool& target) {
        auto* c = new QCheckBox(text);
        c->setChecked(target);
        c->setToolTip(tip);
        connect(c, &QCheckBox::toggled, this, [this, &target](bool on) { target = on; m_globe->update(); });
        return c;
    };
    f->addRow(check(tr("Lissage des contours"), tr("Supprime l'effet d'escalier sur les toits, les murs et les crêtes"), s.smoothEdges));
    f->addRow(check(tr("Ombres de contact"), tr("Assombrit le pied des murs, les cours et les rues étroites, en vue proche"), s.contactShadows));
    f->addRow(check(tr("Photo aérienne sur les toits"), tr("Remplace la teinte arbitraire des toits par la photo affichée au sol, si elle est assez détaillée"), s.roofPhotos));
    f->addRow(check(tr("Grands monuments et ponts visibles de loin"), tr("Tour Eiffel, Taj Mahal, Golden Gate, Stonehenge... restent affichés quand les bâtiments voisins ne le sont plus"), s.farMonuments));
    auto* facades = new QCheckBox(tr("Vraies photos sur les façades"));
    facades->setChecked(s.facadePhotos);
    facades->setToolTip(tr("De près, cherche des photos libres sur Panoramax et Wikimedia Commons pour habiller les façades et corriger hauteurs et toits. Les coordonnées de la zone "
                           "affichée sont envoyées au service."));
    connect(facades, &QCheckBox::toggled, this, [this](bool on) { m_globe->setStreetPhotos(on); });
    f->addRow(facades);
    auto* walls = new QCheckBox(tr("Façades en relief selon le bâtiment et le lieu"));
    walls->setChecked(s.wallTextures);
    walls->setToolTip(tr("Matériau, fenêtres et teinte choisis d'après l'usage, la date, les matériaux et la région. C'est un aspect plausible, pas un relevé."));
    connect(walls, &QCheckBox::toggled, this, [this](bool on) { m_globe->settings().wallTextures = on; m_globe->update(); });
    f->addRow(walls);
    auto* sharpen = check(tr("Netteté"), tr("Renforce le détail déjà présent dans l'image, sans en inventer"), s.sharpen);
    auto* amount = realSlider(0, 1, double(s.sharpness), [this](float v) { m_globe->settings().sharpness = v; m_globe->update(); });
    amount->setEnabled(s.sharpen);
    connect(sharpen, &QCheckBox::toggled, amount, &QWidget::setEnabled);
    f->addRow(sharpen);
    f->addRow(tr("Force"), amount);
    return box;
}

/**
 * @brief Construit la section « Eau ».
 *
 * @details Règle la hauteur des vagues, la direction du vent, l'écume et la limpidité. L'affichage, l'ordre et la
 * transparence de l'eau se règlent dans le panneau « Données », comme pour les autres couches. Le texte de la hauteur
 * donne aussi l'état de la mer selon l'échelle de Douglas.
 *
 * @return la section créée
 */
QWidget* ToolPanel::buildWater() {
    auto* box = new QWidget;
    auto* f = new QFormLayout(box);
    f->setContentsMargins(0, 0, 0, 0);
    gf::RenderSettings& s = m_globe->settings();
    auto* state = new QLabel;
    const auto describe = [state](float metres) {
        static const struct { float limit; const char* name; } kSea[] = {
            {0.05f, QT_TR_NOOP("calme")}, {0.1f, QT_TR_NOOP("ridée")}, {0.5f, QT_TR_NOOP("belle")}, {1.25f, QT_TR_NOOP("peu agitée")},
            {2.5f, QT_TR_NOOP("agitée")}, {4.f, QT_TR_NOOP("forte")}, {6.f, QT_TR_NOOP("très forte")}, {9.f, QT_TR_NOOP("grosse")}, {14.f, QT_TR_NOOP("très grosse")}};
        const char* name = kSea[0].name;
        for (const auto& level : kSea) {
            name = level.name;
            if (metres <= level.limit) break;
        }
        state->setText(tr("Vagues : %1 m, mer %2").arg(double(metres), 0, 'f', 1).arg(tr(name)));
    };
    describe(s.waveHeight);
    f->addRow(state);
    f->addRow(tr("Vagues"), realSlider(0, 12, double(s.waveHeight), [this, describe](float v) {
        m_globe->settings().waveHeight = v;
        describe(v);
        m_globe->update();
    }));
    auto* anyZoom = new QCheckBox(tr("Même rendu à tout zoom"));
    anyZoom->setChecked(s.wavesAtAnyZoom);
    anyZoom->setToolTip(tr("Les vagues grandissent avec l'altitude pour rester visibles ; sinon, elles gardent leur taille réelle"));
    connect(anyZoom, &QCheckBox::toggled, this, [this](bool on) { m_globe->settings().wavesAtAnyZoom = on; m_globe->update(); });
    f->addRow(anyZoom);
    auto bind = [this](float& target) { return [this, &target](float v) { target = v; m_globe->update(); }; };
    auto* wind = realSlider(0, 360, double(s.windDirection), bind(s.windDirection));
    wind->setToolTip(tr("Direction d'où vient le vent, comptée depuis le nord vers l'est"));
    f->addRow(tr("Vent"), wind);
    f->addRow(tr("Écume"), realSlider(0, 2, double(s.foam), bind(s.foam)));
    f->addRow(tr("Limpidité"), realSlider(3, 60, double(s.waterClarity), bind(s.waterClarity)));
    return box;
}

/**
 * @brief Construit la section « Végétation ».
 *
 * @details Règle la force du vent et la part d'arbres dessinés. La direction du vent est celle de la section « Eau » : une seule météo pour toute la
 * scène. L'affichage se coche dans le panneau « Données ».
 *
 * @return la section créée
 */
QWidget* ToolPanel::buildVegetation() {
    auto* box = new QWidget;
    auto* f = new QFormLayout(box);
    f->setContentsMargins(0, 0, 0, 0);
    gf::RenderSettings& s = m_globe->settings();
    const auto bind = [this](float& target) { return [this, &target](float v) { target = v; m_globe->update(); }; };
    auto* force = realSlider(0, 1, double(s.windStrength), bind(s.windStrength));
    force->setToolTip(tr("Force du vent dans les arbres. À 0, ils sont immobiles et l'image n'est plus recalculée en continu."));
    f->addRow(tr("Vent"), force);
    auto* density = realSlider(0, 1, double(s.treeDensity), bind(s.treeDensity));
    density->setToolTip(tr("Part des arbres dessinés : à baisser si l'affichage ralentit"));
    f->addRow(tr("Densité"), density);
    auto* fields = realSlider(0, 600, double(s.fieldRange), bind(s.fieldRange));
    fields->setToolTip(tr("Distance jusqu'à laquelle l'herbe et les cultures sont dessinées en volume (m). À 0, seule la photo reste."));
    f->addRow(tr("Herbe et champs"), fields);
    return box;
}

/**
 * @brief Construit la section distincte de LOD végétal facultatif.
 *
 * @return la section créée
 */
QWidget* ToolPanel::buildVegetationLod() {
    auto* box = new QWidget;
    auto* f = new QFormLayout(box);
    f->setContentsMargins(0, 0, 0, 0);
    gf::RenderSettings& s = m_globe->settings();
    f->addRow(title(tr("LOD végétal avancé")));
    auto* cluster = new QCheckBox(tr("Regrouper les arbres et cultures lointains"));
    cluster->setChecked(s.clusteredVegetation);
    cluster->setToolTip(tr("Regroupe les formes végétales les plus simples dans des cellules spatiales de 24 m lorsqu'elles occupent au plus 16 pixels. "
                           "Réduit les instances au loin ; le rendu actuel reste inchangé par défaut."));
    connect(cluster, &QCheckBox::toggled, this, [this](bool on) { m_globe->settings().clusteredVegetation = on; m_globe->update(); });
    f->addRow(cluster);
    return box;
}

/**
 * @brief Construit la section du moteur graphique.
 *
 * @details Taille de rendu et rendu neuronal. Les deux changent aussitôt, sans redémarrage. La case DLSS 5 reste grisée tant que Streamline
 * n'annonce pas la fonction.
 *
 * @return la section
 */
QWidget* ToolPanel::buildBackend() {
    auto* box = new QWidget;
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    v->addWidget(title(tr("Moteur graphique")));
    auto* mode = new QComboBox;   // même ordre que gf::Upscale
    mode->addItems({tr("Automatique"), tr("Sans cumul d'images"), tr("Pleine taille (DLAA)"), tr("Qualité (67 %)"), tr("Équilibré (58 %)"), tr("Performance (50 %)")});
    mode->setToolTip(tr("Taille à laquelle la scène est calculée avant d'être agrandie par DLSS, ou par le cumul temporel d'Estreol Globe 3D si DLSS est absent"));
    mode->setCurrentIndex(int(m_globe->settings().upscale));
    connect(mode, QOverload<int>::of(&QComboBox::activated), this, [this](int i) { m_globe->settings().upscale = gf::Upscale(i); m_globe->update(); });
    v->addWidget(mode);
    m_neural = new QCheckBox(tr("Rendu neuronal DLSS 5"));
    m_neural->setChecked(m_globe->settings().neural);
    m_neural->setEnabled(false);
    m_neural->setToolTip(tr("Demande le plugin sl.dlss_nr de NVIDIA. Il invente de la lumière et de la matière : à ne pas utiliser pour analyser une image."));
    connect(m_neural, &QCheckBox::toggled, this, [this](bool on) { m_globe->settings().neural = on; m_globe->update(); });
    v->addWidget(m_neural);
    m_backendText = new QLabel(tr("Démarrage du rendu..."));
    m_backendText->setWordWrap(true);
    v->addWidget(m_backendText);
    return box;
}

/**
 * @brief Montre la carte graphique et l'état de DLSS.
 *
 * @param device description fournie par le moteur
 */
void ToolPanel::showDevice(const QString& device) {
    m_backendText->setText(device + QStringLiteral("\n") + m_globe->upscalerStatus());
    m_neural->setEnabled(m_globe->hasNeural());
}

/**
 * @brief Construit la section « Capture vidéo ».
 *
 * @details Crée le choix du dossier, du format et de la cadence, à partir des valeurs enregistrées. Les formats
 * MP4 sont désactivés si ffmpeg est introuvable.
 *
 * @return la section créée
 */
QWidget* ToolPanel::buildCapture() {
    auto* box = new QWidget;
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    QSettings settings(configPath(), QSettings::IniFormat);

    m_directory = new QLineEdit(QDir::toNativeSeparators(settings.value(QStringLiteral("capture/dossier"), VideoRecorder::defaultDirectory()).toString()));
    m_directory->setToolTip(tr("Dossier d'enregistrement"));
    connect(m_directory, &QLineEdit::editingFinished, this, [this] { QSettings(configPath(), QSettings::IniFormat).setValue(QStringLiteral("capture/dossier"), m_directory->text()); });
    m_browse = new QPushButton(tr("Choisir..."));
    connect(m_browse, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(window(), tr("Dossier d'enregistrement"), m_directory->text());
        if (d.isEmpty()) return;
        m_directory->setText(QDir::toNativeSeparators(d));
        QSettings(configPath(), QSettings::IniFormat).setValue(QStringLiteral("capture/dossier"), d);
    });
    auto* open = new QPushButton(tr("Ouvrir"));
    connect(open, &QPushButton::clicked, this, [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(m_directory->text())); });
    auto* row = new QHBoxLayout;
    row->addWidget(m_browse);
    row->addWidget(open);
    v->addWidget(m_directory);
    v->addLayout(row);

    m_format = new QComboBox;
    m_format->addItems({tr("AVI (intégré)"), tr("MP4 H.264"), tr("MP4 H.264, carte NVIDIA")});
    const bool ffmpeg = !VideoRecorder::ffmpegPath().isEmpty();
    if (!ffmpeg) {
        auto* model = qobject_cast<QStandardItemModel*>(m_format->model());
        for (int i = 1; model && i < 3; ++i) {
            model->item(i)->setEnabled(false);
            model->item(i)->setToolTip(tr("Installe ffmpeg et ajoute-le au PATH pour activer ce format"));
        }
    }
    m_format->setCurrentIndex(ffmpeg ? qBound(0, settings.value(QStringLiteral("capture/format"), 1).toInt(), 2) : 0);
    m_fps = new QComboBox;
    m_fps->addItems({QStringLiteral("30 img/s"), QStringLiteral("60 img/s")});
    m_fps->setCurrentIndex(settings.value(QStringLiteral("capture/ips"), 30).toInt() == 60 ? 1 : 0);
    v->addWidget(m_format);
    v->addWidget(m_fps);

    m_record = new QPushButton;
    m_record->setObjectName(QStringLiteral("rec"));
    m_record->setCheckable(true);
    connect(m_record, &QPushButton::clicked, this, &ToolPanel::toggleRecording);
    v->addWidget(m_record);
    m_captureText = new QLabel;
    m_captureText->setWordWrap(true);
    m_captureText->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(m_captureText);
    return box;
}

/**
 * @brief Démarre ou arrête l'enregistrement vidéo.
 *
 * @details Arrête l'enregistrement s'il est en cours. Sinon, tente de démarrer avec les choix affichés, puis les
 * mémorise en cas de succès ou affiche l'erreur.
 */
void ToolPanel::toggleRecording() {
    if (m_globe->recorder().isRecording()) {
        m_globe->stopRecording();
    } else {
        const int fps = m_fps->currentIndex() == 1 ? 60 : 30;
        QString error;
        if (m_globe->startRecording(m_directory->text(), VideoRecorder::Format(m_format->currentIndex()), fps, error)) {
            QSettings settings(configPath(), QSettings::IniFormat);
            settings.setValue(QStringLiteral("capture/format"), m_format->currentIndex());
            settings.setValue(QStringLiteral("capture/ips"), fps);
            m_captureText->clear();
        } else {
            m_captureText->setText(error);
        }
    }
    updateCapture();
}

/**
 * @brief Met à jour les boutons de capture selon l'état de l'enregistreur.
 *
 * @details Adapte le texte du bouton : enregistrer, arrêter avec la durée, ou finalisation. Les réglages sont
 * bloqués tant que le fichier n'est pas terminé.
 */
void ToolPanel::updateCapture() {
    const bool on = m_globe->recorder().isRecording(), busy = m_globe->recorder().isBusy();
    m_record->setChecked(on);
    m_record->setEnabled(on || !busy);
    const int s = int(m_globe->recordedSeconds());
    m_record->setText(on ? tr("Arrêter  %1:%2").arg(s / 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'))
                         : busy ? tr("Finalisation...") : tr("Enregistrer (F9)"));
    for (QWidget* w : {static_cast<QWidget*>(m_directory), static_cast<QWidget*>(m_browse), static_cast<QWidget*>(m_format), static_cast<QWidget*>(m_fps)})
        w->setEnabled(!busy);
}

/**
 * @brief Applique un geste de l'utilisateur, et quitte le mode Soleil réel.
 *
 * @details Écrit les angles dans la vue. Si le Soleil réel est actif, décoche cette option, puis met à jour
 * l'affichage et demande un rendu.
 *
 * @param azimuth azimut (degrés)
 * @param elevation hauteur (degrés)
 */
void ToolPanel::setLight(double azimuth, double elevation) {
    m_globe->light().azimuth = azimuth;
    m_globe->light().elevation = elevation;
    if (m_realSun->isChecked()) m_realSun->setChecked(false);   // toucher la lumière quitte le soleil réel
    showLight(azimuth, elevation);
    m_globe->update();
}

/**
 * @brief Met à jour l'affichage sans modifier la lumière.
 *
 * @details Bloque les signaux des curseurs pendant leur mise à jour, pour ne pas déclencher setLight() en retour,
 * puis actualise le cadran et les textes.
 *
 * @param azimuth azimut (degrés)
 * @param elevation hauteur (degrés)
 */
void ToolPanel::showLight(double azimuth, double elevation) {
    const QSignalBlocker a(m_azimuth), e(m_elevation);
    m_azimuth->setValue(qRound(azimuth) % 360);
    m_elevation->setValue(qRound(elevation));
    m_dial->setAngles(azimuth, elevation);
    m_azimuthText->setText(tr("Orientation : %1°").arg(qRound(azimuth) % 360));
    m_elevationText->setText(tr("Inclinaison : %1°").arg(qRound(elevation)));
}
