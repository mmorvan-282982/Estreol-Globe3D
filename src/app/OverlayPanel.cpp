/**
 * @file
 * @brief Implémentation de la base des panneaux semi-transparents.
 */
#include "OverlayPanel.h"
#include "ColumnLayout.h"
#include "AppConfig.h"
#include "Controls.h"
#include "GlobeWidget.h"
#include <QEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QVBoxLayout>
#include <QWheelEvent>

/**
 * @brief Construit un panneau vide.
 *
 * @details Définit le style partagé par tous les contrôles, lit l'opacité enregistrée, crée le bouton de titre et la
 * zone défilante, puis s'insère sous le panneau précédent et surveille la taille de la vue.
 *
 * @param globe vue pilotée, qui devient le parent
 * @param above panneau situé juste au-dessus, ou nullptr pour le premier de la colonne
 * @param title titre affiché sur le bouton
 * @param key nom sous lequel l'opacité est enregistrée
 */
OverlayPanel::OverlayPanel(GlobeWidget* globe, OverlayPanel* above, const QString& title, const QString& key)
    : QWidget(globe, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint), m_globe(globe), m_above(above), m_title(title), m_key(key) {
    // La vue est une fenêtre Vulkan : rien ne peut être dessiné par-dessus depuis l'intérieur. Le panneau est donc une petite fenêtre
    // transparente, posée sur la vue et déplacée avec elle.
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setStyleSheet(QStringLiteral(
        "QWidget { color: #eef2f7; background: transparent; }"
        "QLabel#titre { font-weight: 600; font-size: 13px; }"
        "QPushButton, QLineEdit, QComboBox, QDateTimeEdit, QDoubleSpinBox { background: rgba(255,255,255,28); border: 1px solid rgba(255,255,255,50); border-radius: 4px; padding: 4px 6px; }"
        "QPushButton#panelTitle { padding: 4px 6px 8px 6px; }"
        "QPushButton:hover { background: rgba(255,255,255,48); }"
        "QPushButton:disabled, QLineEdit:disabled, QComboBox:disabled, QDoubleSpinBox:disabled { color: rgba(238,242,247,110); }"
        "QPushButton#rec:checked { background: rgba(200,40,40,200); }"
        "QComboBox QAbstractItemView { background: #202733; }"
        "QListWidget { background: rgba(255,255,255,14); border: 1px solid rgba(255,255,255,40); border-radius: 4px; }"
        "QListWidget::item { padding: 4px 2px; color: #eef2f7; }"
        "QListWidget::indicator, QCheckBox::indicator { width: 13px; height: 13px; border: 1px solid #c5cedb; border-radius: 3px; background: rgba(255,255,255,20); }"
        "QListWidget::indicator:checked, QCheckBox::indicator:checked { background: #ffdd82; border-color: #ffdd82; }"
        "QScrollBar:vertical { width: 8px; background: transparent; }"
        "QScrollBar::handle:vertical { background: rgba(255,255,255,90); border-radius: 4px; min-height: 24px; }"
        "QScrollBar::add-line, QScrollBar::sub-line, QScrollBar::add-page, QScrollBar::sub-page { background: transparent; height: 0; }"
        "QListWidget::item:selected { background: rgba(255,221,130,60); color: #ffffff; }"
        "QToolTip { background: #202733; }"
        "QSlider::groove:horizontal { height: 4px; background: rgba(255,255,255,60); border-radius: 2px; }"
        "QSlider::handle:horizontal { width: 14px; margin: -5px 0; border-radius: 7px; background: #ffdd82; }"
        "QSlider::handle:horizontal:disabled { background: rgba(255,255,255,90); }"));
    m_alpha = qBound(60, QSettings(configPath(), QSettings::IniFormat).value(m_key, 165).toInt(), 240);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(10, 8, 6, 10);
    m_fold = new QPushButton;
    m_fold->setObjectName(QStringLiteral("panelTitle"));
    m_fold->setToolTip(tr("Replier ou déplier"));
    connect(m_fold, &QPushButton::clicked, this, [this] { setExpanded(!m_expanded); });
    outer->addWidget(m_fold);
    m_scroll = new QScrollArea;
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(m_scroll);
    if (m_above) m_above->m_below = this;
    globe->installEventFilter(this);
    globe->window()->installEventFilter(this);
    setExpanded(true);
}

/**
 * @brief Place le contenu dans la zone défilante.
 *
 * @details Empile les sections, puis ajoute le réglage d'opacité, commun à tous les panneaux et enregistré à chaque
 * changement.
 *
 * @param sections sections, de haut en bas ; le panneau en devient propriétaire
 */
void OverlayPanel::setSections(const QList<QWidget*>& sections) {
    auto* content = new QWidget;
    auto* column = new QVBoxLayout(content);
    column->setContentsMargins(0, 0, 6, 0);
    column->setSpacing(12);
    for (QWidget* section : sections) column->addWidget(section);
    column->addWidget(new QLabel(tr("Opacité du panneau")));
    column->addWidget(realSlider(60, 240, m_alpha, [this](float v) {
        m_alpha = int(v);
        QSettings(configPath(), QSettings::IniFormat).setValue(m_key, m_alpha);
        update();
    }));
    column->addStretch(1);
    m_scroll->setWidget(content);
    content->installEventFilter(this);
    arrange();
}

/**
 * @brief Déplie ou replie le panneau.
 *
 * @details Montre ou cache la zone défilante, change la flèche du titre, puis réorganise toute la colonne.
 *
 * @param on vrai pour le déplier
 */
void OverlayPanel::setExpanded(bool on) {
    OverlayPanel* top = this;
    while (top->m_above) top = top->m_above;
    for (OverlayPanel* panel = top; panel; panel = panel->m_below)
        panel->setExpandedState(on && panel == this);
    arrange();
    if (on) raise();
    else if (m_below) m_below->raise();
    else if (m_above) m_above->raise();
}

void OverlayPanel::setExpandedState(bool on) {
    m_expanded = on;
    m_scroll->setVisible(on);
    m_fold->setText(QStringLiteral("%1  %2").arg(on ? QStringLiteral("▾") : QStringLiteral("▸"), m_title));
}

/**
 * @brief Hauteur nécessaire pour tout montrer sans défilement.
 *
 * @details Ajoute à la hauteur conseillée du contenu celle du bouton de titre et des marges.
 *
 * @return la hauteur (pixels), réduite au bouton de titre si le panneau est replié
 */
int OverlayPanel::wantedHeight() const {
    constexpr int kTitle = 40, kMargins = 18;
    const QWidget* content = m_scroll->widget();
    return m_expanded && content ? kTitle + kMargins + content->sizeHint().height() : kTitle;
}

/**
 * @brief Ajuste la position et la taille de tous les panneaux de la colonne.
 *
 * @details Remonte au premier panneau, relève la hauteur souhaitée par chacun et la partage avec shareHeight(). Les
 * panneaux sont ensuite placés de haut en bas, à 12 pixels du bord gauche et à 8 pixels les uns des autres. Un contenu
 * trop haut défile dans son panneau. La largeur reste la même, replié ou non, pour garder une colonne nette.
 */
void OverlayPanel::arrange() {
    constexpr int kMargin = 12, kGap = 8, kWidth = 272;
    OverlayPanel* top = this;
    while (top->m_above) top = top->m_above;
    QList<int> wanted;
    for (const OverlayPanel* p = top; p; p = p->m_below) wanted.append(p->wantedHeight());
    const QList<int> heights = shareHeight(m_globe->height() - 2 * kMargin - kGap * int(wanted.size() - 1), wanted);
    int y = kMargin, i = 0;
    for (OverlayPanel* p = top; p; p = p->m_below) {
        const int h = heights.at(i++);
        p->setFixedHeight(h);
        p->setGeometry(QRect(m_globe->mapToGlobal(QPoint(kMargin, y)), QSize(kWidth, h)));
        y += h + kGap;
    }
}

/**
 * @brief Suit les changements de taille de la vue et du contenu.
 *
 * @details Réorganise la colonne quand la vue change de taille, ou quand le contenu demande une nouvelle mise en page,
 * par exemple si une ligne apparaît. Le panneau suit aussi la fenêtre principale : il se déplace,
 * se cache et réapparaît avec elle. L'évènement n'est jamais bloqué.
 *
 * @param o objet surveillé
 * @param e évènement reçu
 * @return faux : l'évènement suit son cours
 */
bool OverlayPanel::eventFilter(QObject* o, QEvent* e) {
    const QEvent::Type t = e->type();
    if (o == m_globe || o == m_globe->window()) {
        if (t == QEvent::Show || t == QEvent::WindowStateChange) setVisible(m_globe->isVisible() && !m_globe->window()->isMinimized());
        else if (t == QEvent::Hide) hide();
        if (t == QEvent::Move || t == QEvent::Resize || t == QEvent::Show || t == QEvent::WindowStateChange) arrange();
    } else if (t == QEvent::LayoutRequest) arrange();
    return QWidget::eventFilter(o, e);
}

/**
 * @brief Dessine le fond semi-transparent.
 *
 * @details Dessine un rectangle arrondi dont l'alpha est réglable. Le contenu reste opaque, donc lisible.
 */
void OverlayPanel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(255, 255, 255, 40), 1));
    p.setBrush(QColor(16, 21, 30, m_alpha));
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);
}

/**
 * @brief Retient le clic : un geste sur le panneau ne doit pas bouger le globe.
 *
 * @details Accepte l'évènement ; un évènement ignoré remonterait à la vue, son parent.
 *
 * @param e évènement de souris
 */
void OverlayPanel::mousePressEvent(QMouseEvent* e) { e->accept(); }

/**
 * @brief Retient le déplacement de la souris.
 *
 * @details Accepte l'évènement, pour la même raison.
 *
 * @param e évènement de souris
 */
void OverlayPanel::mouseMoveEvent(QMouseEvent* e) { e->accept(); }

/**
 * @brief Retient la molette.
 *
 * @details Accepte l'évènement : faire défiler le panneau ne zoome pas le globe.
 *
 * @param e évènement de molette
 */
void OverlayPanel::wheelEvent(QWheelEvent* e) { e->accept(); }
