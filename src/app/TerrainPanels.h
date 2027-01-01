/**
 * @file
 * @brief Panneaux de relief et de couleur d'altitude.
 */
#pragma once
#include "OverlayPanel.h"

class QDoubleSpinBox;
class QLabel;

/** @brief Réglages de géométrie du relief. */
class ReliefPanel final : public OverlayPanel {
    Q_OBJECT
public:
    ReliefPanel(GlobeWidget* globe, OverlayPanel* above);
};

/** @brief Palette, contraste et étendue de la carte d'altitude. */
class ElevationPanel final : public OverlayPanel {
    Q_OBJECT
public:
    ElevationPanel(GlobeWidget* globe, OverlayPanel* above);

private:
    QDoubleSpinBox* m_minimum = nullptr;
    QDoubleSpinBox* m_maximum = nullptr;
    QLabel* m_rangeStatus = nullptr;
};

/** @brief Réglages des analyses du relief et de leur fusion avec l'imagerie. */
class TerrainAnalysisPanel final : public OverlayPanel {
    Q_OBJECT
public:
    TerrainAnalysisPanel(GlobeWidget* globe, OverlayPanel* above);
};
