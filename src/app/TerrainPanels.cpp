/**
 * @file
 * @brief Panneaux latéraux de relief et d'altitude.
 */
#include "TerrainPanels.h"
#include "Controls.h"
#include "GlobeWidget.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>

static QLabel* panelTitle(const QString& text) {
    auto* label = new QLabel(text);
    label->setObjectName(QStringLiteral("titre"));
    return label;
}

ReliefPanel::ReliefPanel(GlobeWidget* globe, OverlayPanel* above)
    : OverlayPanel(globe, above, tr("Relief"), QStringLiteral("relief/opacite")) {
    auto* box = new QWidget;
    auto* form = new QFormLayout(box);
    form->setContentsMargins(0, 0, 0, 0);
    gf::RenderSettings& settings = globe->settings();
    form->addRow(panelTitle(tr("Relief")));
    form->addRow(tr("Exagération"), realSlider(1, 5, settings.exaggeration, [globe](float value) {
        globe->settings().exaggeration = value;
        globe->update();
    }));
    auto* cuda = new QCheckBox(tr("Calcul CUDA"));
    cuda->setEnabled(globe->relief().hasCuda());
    cuda->setChecked(globe->relief().hasCuda());
    cuda->setToolTip(tr("Calcule le relief sur une carte graphique NVIDIA compatible."));
    QObject::connect(cuda, &QCheckBox::toggled, globe, [globe](bool on) { globe->relief().setUseCuda(on); });
    form->addRow(cuda);
    setSections({box});
    setExpanded(false);
}

ElevationPanel::ElevationPanel(GlobeWidget* globe, OverlayPanel* above)
    : OverlayPanel(globe, above, tr("Élévation"), QStringLiteral("elevation/opacite")) {
    auto* box = new QWidget;
    auto* form = new QFormLayout(box);
    form->setContentsMargins(0, 0, 0, 0);
    gf::RenderSettings& settings = globe->settings();
    form->addRow(panelTitle(tr("Élévation")));

    auto* opacity = realSlider(0, 1, settings.hypsometry, [globe](float value) {
        globe->settings().hypsometry = value;
        globe->update();
    });
    form->addRow(tr("Intensité des teintes"), opacity);
    auto* palette = new QComboBox;
    palette->addItem(tr("Relief classique"), 0);
    palette->addItem(QStringLiteral("Viridis"), 1);
    palette->addItem(tr("Niveaux de gris"), 2);
    palette->addItem(QStringLiteral("Inferno"), 3);
    palette->setCurrentIndex(qBound(0, settings.elevationPalette, palette->count() - 1));
    QObject::connect(palette, QOverload<int>::of(&QComboBox::currentIndexChanged), globe, [globe, opacity](int index) {
        globe->settings().elevationPalette = index;
        if (globe->settings().hypsometry == 0) opacity->setValue(1000);
        globe->update();
    });
    form->addRow(tr("Palette"), palette);

    const auto makeLimit = [](double value, double minimum, double maximum) {
        auto* spin = new QDoubleSpinBox;
        spin->setRange(minimum, maximum);
        spin->setDecimals(0);
        spin->setSingleStep(100);
        spin->setSuffix(tr(" m"));
        spin->setKeyboardTracking(false);
        spin->setValue(value);
        return spin;
    };
    m_minimum = makeLimit(settings.elevationMin, -12000, 9999);
    m_maximum = makeLimit(settings.elevationMax, -11999, 10000);
    form->addRow(tr("Minimum"), m_minimum);
    form->addRow(tr("Maximum"), m_maximum);
    QObject::connect(m_minimum, &QDoubleSpinBox::valueChanged, this, [this, globe](double value) {
        if (value >= m_maximum->value()) m_maximum->setValue(value + 1);
        globe->settings().elevationMin = float(m_minimum->value());
        globe->settings().elevationMax = float(m_maximum->value());
        globe->update();
    });
    QObject::connect(m_maximum, &QDoubleSpinBox::valueChanged, this, [this, globe](double value) {
        if (value <= m_minimum->value()) m_minimum->setValue(value - 1);
        globe->settings().elevationMin = float(m_minimum->value());
        globe->settings().elevationMax = float(m_maximum->value());
        globe->update();
    });

    auto* autoRange = new QPushButton(tr("Caler sur la vue actuelle"));
    m_rangeStatus = new QLabel;
    m_rangeStatus->setWordWrap(true);
    QObject::connect(autoRange, &QPushButton::clicked, this, [this, globe] {
        double minimum = 0, maximum = 0;
        if (!globe->elevationRangeInView(minimum, maximum)) {
            m_rangeStatus->setText(tr("Aucune donnée de relief chargée dans la vue."));
            return;
        }
        if (maximum - minimum < 1) { minimum -= 1; maximum += 1; }
        {
            const QSignalBlocker blockMinimum(m_minimum), blockMaximum(m_maximum);
            m_minimum->setValue(minimum);
            m_maximum->setValue(maximum);
        }
        globe->settings().elevationMin = float(m_minimum->value());
        globe->settings().elevationMax = float(m_maximum->value());
        m_rangeStatus->setText(tr("Contraste ajusté aux altitudes chargées sous la vue."));
        globe->update();
    });
    form->addRow(autoRange);
    form->addRow(m_rangeStatus);
    setSections({box});
}

TerrainAnalysisPanel::TerrainAnalysisPanel(GlobeWidget* globe, OverlayPanel* above)
    : OverlayPanel(globe, above, tr("Analyse du relief"), QStringLiteral("analyse_relief/opacite")) {
    auto* box = new QWidget;
    auto* form = new QFormLayout(box);
    form->setContentsMargins(0, 0, 0, 0);
    gf::RenderSettings& settings = globe->settings();
    form->addRow(panelTitle(tr("Analyse du relief")));
    form->addRow(tr("Carte des pentes"), realSlider(0, 1, settings.slopeOverlay, [globe](float value) {
        globe->settings().slopeOverlay = value;
        globe->update();
    }));
    form->addRow(tr("Courbes de niveau"), realSlider(0, 1, settings.contours, [globe](float value) {
        globe->settings().contours = value;
        globe->update();
    }));
    form->addRow(tr("Équidistance"), realSlider(10, 500, settings.contourInterval, [globe](float value) {
        globe->settings().contourInterval = value;
        globe->update();
    }));
    auto* wireframe = new QCheckBox(tr("Fil de fer"));
    wireframe->setChecked(settings.wireframe);
    QObject::connect(wireframe, &QCheckBox::toggled, globe, [globe](bool on) {
        globe->settings().wireframe = on;
        globe->update();
    });
    form->addRow(wireframe);
    setSections({box});
    setExpanded(false);
}
