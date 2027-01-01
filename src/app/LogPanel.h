/**
 * @file
 * @brief Panneau de journal dépliant en bas de la vue.
 */
#pragma once
#include <QString>
#include <QWidget>

class GlobeWidget;
class QLabel;
class QPushButton;
class QProgressBar;
class QScrollArea;
class QSlider;
class QWidget;

/** @brief Résumé permanent des téléchargements, avec détails dépliables. */
class LogPanel final : public QWidget {
    Q_OBJECT
public:
    explicit LogPanel(GlobeWidget* globe);
    /** @brief Met à jour le résumé et les détails des téléchargements. */
    void setDownloadStatus(const QString& summary, int progress, const QString& details);
    /** @brief Met à jour les attributions, visibles dans les détails dépliés. */
    void setCredits(const QString& credits);

protected:
    void paintEvent(QPaintEvent*) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void setExpanded(bool on);
    void arrange();
    void refreshDetails();

    GlobeWidget* m_globe = nullptr;
    QPushButton* m_fold = nullptr;
    QLabel* m_summary = nullptr;
    QLabel* m_details = nullptr;
    QProgressBar* m_progress = nullptr;
    QScrollArea* m_scroll = nullptr;
    QWidget* m_opacityRow = nullptr;
    QSlider* m_opacity = nullptr;
    QString m_downloadDetails;
    QString m_credits;
    int m_alpha = 165;
    bool m_expanded = false;
};
