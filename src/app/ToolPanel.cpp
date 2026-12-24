/**
 * @file
 * @brief Implémentation du panneau d'outils et du cadran de lumière.
 */
#include "ToolPanel.h"
#include "Controls.h"
#include "GlobeWidget.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QStandardItemModel>
#include <QTimeZone>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QtMath>
#include <cmath>

// --- Cadran de lumière ---------------------------------------------------------------

LightDial::LightDial(QWidget* parent) : QWidget(parent) {
    setMinimumSize(150, 150);
    setCursor(Qt::CrossCursor);
    setToolTip(tr("Glisse le soleil : l'angle règle l'orientation, la distance au centre l'inclinaison"));
}

void LightDial::setAngles(double azimuth, double elevation) {
    m_azimuth = azimuth;
    m_elevation = elevation;
    update();
}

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

void LightDial::mousePressEvent(QMouseEvent* e) { pick(e->position()); }
void LightDial::mouseMoveEvent(QMouseEvent* e) { if (e->buttons() & Qt::LeftButton) pick(e->position()); }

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

ToolPanel::ToolPanel(GlobeWidget* globe) : QWidget(globe), m_globe(globe) {
    setStyleSheet(QStringLiteral(
        "QWidget { color: #eef2f7; background: transparent; }"
        "QLabel#titre { font-weight: 600; font-size: 13px; }"
        "QPushButton, QLineEdit, QComboBox, QDateTimeEdit { background: rgba(255,255,255,28); border: 1px solid rgba(255,255,255,50); border-radius: 4px; padding: 4px 6px; }"
        "QPushButton:hover { background: rgba(255,255,255,48); }"
        "QPushButton:disabled, QLineEdit:disabled, QComboBox:disabled { color: rgba(238,242,247,110); }"
        "QPushButton#rec:checked { background: rgba(200,40,40,200); }"
        "QComboBox QAbstractItemView { background: #202733; }"
        "QSlider::groove:horizontal { height: 4px; background: rgba(255,255,255,60); border-radius: 2px; }"
        "QSlider::handle:horizontal { width: 14px; margin: -5px 0; border-radius: 7px; background: #ffdd82; }"
        "QSlider::handle:horizontal:disabled { background: rgba(255,255,255,90); }"));
    m_alpha = qBound(60, QSettings().value(QStringLiteral("panneau/opacite"), 165).toInt(), 240);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(10, 8, 6, 10);
    m_fold = new QPushButton(tr("Outils  «"));
    m_fold->setToolTip(tr("Replier ou déplier (P)"));
    connect(m_fold, &QPushButton::clicked, this, [this] { setExpanded(!m_expanded); });
    outer->addWidget(m_fold);

    auto* content = new QWidget;
    auto* column = new QVBoxLayout(content);
    column->setContentsMargins(0, 0, 6, 0);
    column->setSpacing(12);
    column->addWidget(buildLight());
    column->addWidget(buildShading());
    column->addWidget(buildCapture());
    column->addWidget(new QLabel(tr("Opacité du panneau")));
    auto* opacity = realSlider(60, 240, m_alpha, [this](float v) {
        m_alpha = int(v);
        QSettings().setValue(QStringLiteral("panneau/opacite"), m_alpha);
        update();
    });
    column->addWidget(opacity);
    column->addStretch(1);
    m_scroll = new QScrollArea;
    m_scroll->setWidget(content);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(m_scroll);

    globe->installEventFilter(this);
    connect(globe, &GlobeWidget::lightMoved, this, &ToolPanel::showLight);
    connect(&globe->recorder(), &VideoRecorder::finished, this, [this](const QString& path, const QString& error) {
        updateCapture();
        m_captureText->setText(error.isEmpty() ? tr("Enregistré : %1").arg(QDir::toNativeSeparators(path)) : tr("Échec : %1").arg(error));
    });
    auto* tick = new QTimer(this);
    connect(tick, &QTimer::timeout, this, [this] { if (m_globe->recorder().isBusy()) updateCapture(); });
    tick->start(500);
    showLight(m_globe->light().azimuth, m_globe->light().elevation);
    updateCapture();
    place();
}

/**
 * @brief Titre de section.
 *
 * @param text texte
 * @return l'étiquette créée
 */
static QLabel* title(const QString& text) {
    auto* l = new QLabel(text);
    l->setObjectName(QStringLiteral("titre"));
    return l;
}

QWidget* ToolPanel::buildLight() {
    auto* box = new QWidget;
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    v->addWidget(title(tr("Lumière")));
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
    f->addRow(title(tr("Ombrage")));
    f->addRow(check(tr("Ombres portées"), s.shadows));
    f->addRow(tr("Intensité"), realSlider(0, 1, double(s.shadowStrength), bind(s.shadowStrength)));
    f->addRow(tr("Flou"), realSlider(0.5, 6, double(s.shadowSoftness), bind(s.shadowSoftness)));
    f->addRow(tr("Pentes"), realSlider(0, 4, double(s.reliefShading), bind(s.reliefShading)));
    f->addRow(tr("Creux"), realSlider(0, 1, double(s.skyOcclusion), bind(s.skyOcclusion)));
    f->addRow(tr("Exposition"), realSlider(1, 12, double(s.exposure), bind(s.exposure)));
    f->addRow(check(tr("Atmosphère"), s.atmosphere));
    f->addRow(check(tr("Océan animé"), s.water));
    return box;
}

QWidget* ToolPanel::buildCapture() {
    auto* box = new QWidget;
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    QSettings settings;
    v->addWidget(title(tr("Capture vidéo")));

    m_directory = new QLineEdit(QDir::toNativeSeparators(settings.value(QStringLiteral("capture/dossier"), VideoRecorder::defaultDirectory()).toString()));
    m_directory->setToolTip(tr("Dossier d'enregistrement"));
    connect(m_directory, &QLineEdit::editingFinished, this, [this] { QSettings().setValue(QStringLiteral("capture/dossier"), m_directory->text()); });
    m_browse = new QPushButton(tr("Choisir..."));
    connect(m_browse, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(window(), tr("Dossier d'enregistrement"), m_directory->text());
        if (d.isEmpty()) return;
        m_directory->setText(QDir::toNativeSeparators(d));
        QSettings().setValue(QStringLiteral("capture/dossier"), d);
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

void ToolPanel::toggleRecording() {
    if (m_globe->recorder().isRecording()) {
        m_globe->stopRecording();
    } else {
        const int fps = m_fps->currentIndex() == 1 ? 60 : 30;
        QString error;
        if (m_globe->startRecording(m_directory->text(), VideoRecorder::Format(m_format->currentIndex()), fps, error)) {
            QSettings settings;
            settings.setValue(QStringLiteral("capture/format"), m_format->currentIndex());
            settings.setValue(QStringLiteral("capture/ips"), fps);
            m_captureText->clear();
        } else {
            m_captureText->setText(error);
        }
    }
    updateCapture();
}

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

void ToolPanel::setLight(double azimuth, double elevation) {
    m_globe->light().azimuth = azimuth;
    m_globe->light().elevation = elevation;
    if (m_realSun->isChecked()) m_realSun->setChecked(false);   // toucher la lumière quitte le soleil réel
    showLight(azimuth, elevation);
    m_globe->update();
}

void ToolPanel::showLight(double azimuth, double elevation) {
    const QSignalBlocker a(m_azimuth), e(m_elevation);
    m_azimuth->setValue(qRound(azimuth) % 360);
    m_elevation->setValue(qRound(elevation));
    m_dial->setAngles(azimuth, elevation);
    m_azimuthText->setText(tr("Orientation : %1°").arg(qRound(azimuth) % 360));
    m_elevationText->setText(tr("Inclinaison : %1°").arg(qRound(elevation)));
}

void ToolPanel::setExpanded(bool on) {
    m_expanded = on;
    m_scroll->setVisible(on);
    m_fold->setText(on ? tr("Outils  «") : tr("Outils  »"));
    place();
}

void ToolPanel::place() {
    const int h = m_globe->height() - 24;
    setGeometry(12, 12, m_expanded ? 272 : 110, m_expanded ? qMax(120, h) : 48);
    raise();
}

bool ToolPanel::eventFilter(QObject* o, QEvent* e) {
    if (e->type() == QEvent::Resize) place();
    return QWidget::eventFilter(o, e);
}

void ToolPanel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(255, 255, 255, 40), 1));
    p.setBrush(QColor(16, 21, 30, m_alpha));
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);
}

void ToolPanel::mousePressEvent(QMouseEvent* e) { e->accept(); }
void ToolPanel::mouseMoveEvent(QMouseEvent* e) { e->accept(); }
void ToolPanel::wheelEvent(QWheelEvent* e) { e->accept(); }
