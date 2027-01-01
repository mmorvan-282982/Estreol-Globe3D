/**
 * @file
 * @brief Journal dépliant et translucide des téléchargements.
 */
#include "LogPanel.h"
#include "AppConfig.h"
#include "GlobeWidget.h"
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSizePolicy>
#include <QSlider>
#include <QVBoxLayout>

LogPanel::LogPanel(GlobeWidget* globe) : QWidget(globe, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint), m_globe(globe) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setStyleSheet(QStringLiteral(
        "QWidget { color: #eef2f7; background: transparent; }"
        "QPushButton { background: rgba(255,255,255,28); border: 1px solid rgba(255,255,255,50); border-radius: 4px; padding: 4px 6px; }"
        "QPushButton:hover { background: rgba(255,255,255,48); }"
        "QScrollBar:vertical { width: 8px; background: transparent; }"
        "QScrollBar::handle:vertical { background: rgba(255,255,255,90); border-radius: 4px; min-height: 24px; }"
        "QScrollBar::add-line, QScrollBar::sub-line, QScrollBar::add-page, QScrollBar::sub-page { background: transparent; height: 0; }"
        "QProgressBar { background: rgba(255,255,255,28); border: 1px solid rgba(255,255,255,50); border-radius: 4px; text-align: center; }"
        "QProgressBar::chunk { background: #ffdd82; border-radius: 3px; }"
        "QToolTip { background: #202733; }"));
    m_alpha = qBound(60, QSettings(configPath(), QSettings::IniFormat).value(QStringLiteral("journal/opacite"), 165).toInt(), 240);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(10, 8, 10, 8);
    outer->setSpacing(6);
    auto* row = new QHBoxLayout;
    m_fold = new QPushButton;
    QObject::connect(m_fold, &QPushButton::clicked, this, [this] { setExpanded(!m_expanded); });
    row->addWidget(m_fold);
    m_summary = new QLabel;
    m_summary->setTextFormat(Qt::PlainText);
    m_summary->setMinimumWidth(0);
    m_summary->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    row->addWidget(m_summary, 1);
    m_progress = new QProgressBar;
    m_progress->setRange(0, 100);
    m_progress->setFixedWidth(120);
    row->addWidget(m_progress);
    outer->addLayout(row);

    m_scroll = new QScrollArea;
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_details = new QLabel;
    m_details->setTextFormat(Qt::PlainText);
    m_details->setWordWrap(true);
    m_scroll->setWidget(m_details);
    m_scroll->setFixedHeight(72);
    outer->addWidget(m_scroll);
    m_opacity = new QSlider(Qt::Horizontal);
    m_opacity->setRange(60, 240);
    m_opacity->setValue(m_alpha);
    QObject::connect(m_opacity, &QSlider::valueChanged, this, [this](int value) {
        m_alpha = value;
        QSettings(configPath(), QSettings::IniFormat).setValue(QStringLiteral("journal/opacite"), m_alpha);
        update();
    });
    m_opacityRow = new QWidget;
    auto* opacityLayout = new QHBoxLayout(m_opacityRow);
    opacityLayout->setContentsMargins(0, 0, 0, 0);
    opacityLayout->addWidget(new QLabel(tr("Opacité du journal")));
    opacityLayout->addWidget(m_opacity, 1);
    outer->addWidget(m_opacityRow);

    setExpanded(false);
    arrange();
    globe->installEventFilter(this);
    globe->window()->installEventFilter(this);
}

void LogPanel::setDownloadStatus(const QString& summary, int progress, const QString& details) {
    m_summary->setText(summary);
    m_summary->setToolTip(summary);
    m_progress->setValue(progress);
    m_downloadDetails = details;
    refreshDetails();
}

void LogPanel::setCredits(const QString& credits) {
    m_credits = credits;
    refreshDetails();
}

void LogPanel::refreshDetails() {
    QString details = m_downloadDetails;
    if (!m_credits.isEmpty()) {
        if (!details.isEmpty()) details += QStringLiteral("\n\n");
        details += tr("Sources des données :\n") + m_credits;
    }
    m_details->setText(details);
    m_details->setToolTip(details);
}

void LogPanel::setExpanded(bool on) {
    m_expanded = on;
    m_fold->setText(QStringLiteral("%1  %2").arg(on ? QStringLiteral("▾") : QStringLiteral("▸"), tr("Journal")));
    m_scroll->setVisible(on);
    m_opacityRow->setVisible(on);
    arrange();
}

void LogPanel::arrange() {
    constexpr int kMargin = 12, kCollapsedHeight = 54, kExpandedHeight = 154;
    const int width = qMin(640, qMax(0, m_globe->width() - 2 * kMargin));
    const int height = m_expanded ? kExpandedHeight : kCollapsedHeight;
    const QPoint origin = m_globe->mapToGlobal(QPoint((m_globe->width() - width) / 2, m_globe->height() - height - kMargin));
    setGeometry(QRect(origin, QSize(width, height)));
}

void LogPanel::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(255, 255, 255, 40), 1));
    painter.setBrush(QColor(24, 33, 45, m_alpha));
    painter.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 9, 9);
}

bool LogPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_globe || watched == m_globe->window()) {
        const QEvent::Type type = event->type();
        if (type == QEvent::Show || type == QEvent::WindowStateChange)
            setVisible(m_globe->isVisible() && !m_globe->window()->isMinimized());
        else if (type == QEvent::Hide)
            hide();
        if (type == QEvent::Move || type == QEvent::Resize || type == QEvent::Show || type == QEvent::WindowStateChange)
            arrange();
    }
    return QWidget::eventFilter(watched, event);
}
