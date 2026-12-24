/**
 * @file
 * @brief Implémentation de la vue 3D.
 */
#include "GlobeWidget.h"
#include <QCoreApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QWheelEvent>

GlobeWidget::GlobeWidget(QWidget* parent) : QOpenGLWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setMinimumSize(480, 320);
    m_sun = gf::sunDirection(double(QDateTime::currentSecsSinceEpoch()));
    m_fetcher.reset(new TileFetcher(
        m_relief, [this](gf::TilePayload&& p) { m_renderer.submit(std::move(p)); }));
    connect(m_fetcher.get(), &TileFetcher::tileReady, this, [this] { update(); });
    m_clock.start();
    m_statusClock.start();
}

GlobeWidget::~GlobeWidget() {
    if (m_recorder.isRecording()) stopRecording();
    m_fetcher.reset();
    if (m_ready) {
        makeCurrent();
        m_renderer.shutdown();
        doneCurrent();
    }
}

void GlobeWidget::initializeGL() {
    QString error;
    const auto loader = [](const char* name) -> void* {
        return reinterpret_cast<void*>(QOpenGLContext::currentContext()->getProcAddress(name));
    };
    const QString dir = QCoreApplication::applicationDirPath() + QStringLiteral("/shaders");
    m_ready = m_renderer.init(loader, dir, error);
    if (!m_ready) {
        QMetaObject::invokeMethod(this, [this, error] { emit errorOccurred(error); }, Qt::QueuedConnection);
        return;
    }
    emit initialized(m_renderer.deviceInfo());
    applySources();
}

void GlobeWidget::setSources(const QList<LayerSource>& sources) {
    m_sources = sources;
    if (!m_ready) return;   // initializeGL() s'en chargera
    makeCurrent();
    applySources();
    doneCurrent();
    update();
}

void GlobeWidget::applySources() {
    QList<gf::LayerDesc> layers;
    for (const LayerSource& s : std::as_const(m_sources)) layers.push_back(s.desc);
    m_fetcher->setSources(m_sources);
    m_renderer.setLayers(std::move(layers));
}

void GlobeWidget::setOpacity(int layer, float opacity) {
    if (layer < 0 || layer >= m_sources.size()) return;
    m_sources[layer].desc.opacity = opacity;
    if (layer < int(m_renderer.layers().size())) m_renderer.layers()[layer].opacity = opacity;
    update();
}

void GlobeWidget::setSunTime(const QDateTime& utc) {
    m_sun = gf::sunDirection(double(utc.toMSecsSinceEpoch()) / 1000.0);
    update();
}

gf::Vec3d GlobeWidget::currentLight() const {
    if (m_light.realSun) return m_sun;
    const double azimuth = m_light.azimuth * gf::kDeg + (m_light.followCamera ? m_camera.heading : 0.0);
    return gf::lightDirection(m_camera.lat, m_camera.lon, azimuth, m_light.elevation * gf::kDeg);
}

bool GlobeWidget::startRecording(const QString& directory, VideoRecorder::Format format, int fps, QString& error) {
    if (!m_ready) { error = QStringLiteral("Le rendu 3D n'est pas prêt."); return false; }
    const qreal ratio = devicePixelRatioF();
    if (!m_recorder.start(directory, format, fps, qRound(width() * ratio), qRound(height() * ratio), error)) return false;
    m_framesDue = 0;
    m_recordClock.start();
    update();
    return true;
}

void GlobeWidget::stopRecording() {
    // Récupère les dernières copies encore en route sur le GPU.
    makeCurrent();
    m_renderer.pollCaptures([this](const quint8* p, int w, int h, int n) { m_recorder.push(p, w, h, n); }, true);
    doneCurrent();
    m_recorder.stop();
    update();
}

void GlobeWidget::captureFrame(int width, int height) {
    m_renderer.pollCaptures([this](const quint8* p, int w, int h, int n) { m_recorder.push(p, w, h, n); }, false);
    if (!m_recorder.isRecording()) return;
    // La vidéo suit l'horloge, pas la cadence d'affichage : une image lente dure plus longtemps.
    const int due = int(double(m_recordClock.elapsed()) / 1000.0 * m_recorder.fps()) + 1;
    if (due > m_framesDue && m_renderer.capture(defaultFramebufferObject(), width, height, due - m_framesDue)) m_framesDue = due;
}

void GlobeWidget::flyTo(double latDeg, double lonDeg, double range) {
    m_camera.lat = latDeg * gf::kDeg;
    m_camera.lon = lonDeg * gf::kDeg;
    m_camera.range = range;
    update();
}

void GlobeWidget::reloadShaders() {
    if (!m_ready) return;
    QString error;
    makeCurrent();
    const bool ok = m_renderer.reloadShaders(error);
    doneCurrent();
    if (!ok) emit errorOccurred(error);
    update();
}

void GlobeWidget::paintGL() {
    if (!m_ready) return;
    const qreal ratio = devicePixelRatioF();
    const int w = qRound(width() * ratio), h = qRound(height() * ratio);

    // Le point visé suit le terrain, et la caméra reste au-dessus du sol.
    const double exag = m_renderer.settings.exaggeration;
    m_camera.targetHeight = qMax(0.0, m_renderer.groundHeight(m_camera.lat, m_camera.lon)) * exag;
    const gf::Geodetic eye = gf::toGeodetic(m_camera.frame(1.0).position);
    const double floor = qMax(0.0, m_renderer.groundHeight(eye.lat, eye.lon)) * exag + 3.0;
    if (eye.h < floor) m_camera.targetHeight += floor - eye.h;

    m_renderer.render(defaultFramebufferObject(), w, h, m_camera, currentLight(), double(m_clock.elapsed()) / 1000.0);
    m_fetcher->update(m_renderer.wanted());
    captureFrame(w, h);
    ++m_frames;
    updateStatus();

    // Rendu continu seulement si quelque chose bouge : batterie et bruit du portable.
    const bool waves = m_renderer.settings.water && m_camera.range < 2.0e5;
    if (m_recorder.isRecording() || waves || m_renderer.uploadsPending() || !m_renderer.wanted().empty()) update();
}

void GlobeWidget::updateStatus() {
    const qint64 ms = m_statusClock.elapsed();
    if (ms < 250) return;
    m_fps = m_frames * 1000.0 / double(ms);
    m_frames = 0;
    m_statusClock.restart();

    const gf::CameraFrame f = m_camera.frame(double(width()) / qMax(1, height()));
    const double nx = 2.0 * m_cursor.x() / width() - 1.0, ny = 1.0 - 2.0 * m_cursor.y() / height();
    const gf::Vec3d ray = gf::normalize(f.forward + f.right * (nx * f.tanHalfFov * f.aspect) + f.up * (ny * f.tanHalfFov));
    QString where = QStringLiteral("hors du globe");
    double t = 0;
    if (gf::intersectEllipsoid(f.position, ray, t)) {
        const gf::Geodetic g = gf::toGeodetic(f.position + ray * t);
        where = QStringLiteral("%1°, %2°, sol %3 m")
                    .arg(g.lat / gf::kDeg, 0, 'f', 4).arg(g.lon / gf::kDeg, 0, 'f', 4)
                    .arg(m_renderer.groundHeight(g.lat, g.lon), 0, 'f', 0);
    }
    if (m_light.realSun) {
        double azimuth = 0, elevation = 0;
        gf::lightAngles(m_sun, m_camera.lat, m_camera.lon, azimuth, elevation);
        emit lightMoved(azimuth < 0 ? azimuth / gf::kDeg + 360.0 : azimuth / gf::kDeg, elevation / gf::kDeg);
    }
    const gf::RenderStats& s = m_renderer.stats;
    emit statusChanged(QStringLiteral("%1  |  distance %2 km  |  %3 img/s  |  %4 tuiles (niveau %5), %6 en attente  |  relief : %7")
        .arg(where).arg(m_camera.range / 1000.0, 0, 'f', 1).arg(m_fps, 0, 'f', 0)
        .arg(s.tiles).arg(s.deepestLevel).arg(s.wanted)
        .arg(m_relief.backendName()));
}

void GlobeWidget::mousePressEvent(QMouseEvent* e) { m_lastMouse = e->position(); }

void GlobeWidget::mouseMoveEvent(QMouseEvent* e) {
    const QPointF d = e->position() - m_lastMouse;
    m_lastMouse = m_cursor = e->position();
    if (e->buttons() & Qt::LeftButton) m_camera.pan(d.x(), d.y(), height());
    else if (e->buttons() & (Qt::RightButton | Qt::MiddleButton)) m_camera.rotate(d.x() * 0.005, -d.y() * 0.005);
    update();
}

void GlobeWidget::wheelEvent(QWheelEvent* e) {
    m_camera.zoom(e->angleDelta().y() / 120.0);
    update();
}

void GlobeWidget::keyPressEvent(QKeyEvent* e) {
    switch (e->key()) {
        case Qt::Key_N: m_camera.heading = 0; break;
        case Qt::Key_Space: m_camera.heading = 0; m_camera.tilt = 0; break;
        case Qt::Key_Plus: m_camera.zoom(1); break;
        case Qt::Key_Minus: m_camera.zoom(-1); break;
        default: QOpenGLWidget::keyPressEvent(e); return;
    }
    update();
}
