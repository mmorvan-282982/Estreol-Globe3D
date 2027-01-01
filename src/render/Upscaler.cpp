/**
 * @file
 * @brief Implémentation de l'accès à DLSS.
 *
 * Écrit d'après les guides publics de Streamline 2.14 (ProgrammingGuide.md, ProgrammingGuideDLSS.md).
 */
#include "Upscaler.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <string>
#include <type_traits>
#include <utility>

#ifdef GF_WITH_STREAMLINE
#include <sl.h>
#include <sl_consts.h>
#include <sl_dlss.h>
#ifdef GF_WITH_DLSS_NR
#include <sl_dlss_nr.h>
#endif
#if defined(_WIN32) && __has_include(<sl_security.h>)
#include <sl_security.h>
#define GF_CHECK_SIGNATURE
#endif
#endif

namespace gf {

/**
 * @details Un point de l'écran (cx, cy, cz, cw) vient de la position droite·cx·tanX + haut·cy·tanY + avant·cw, à la puissance
 * w = cz / proche, car la profondeur est inversée. Chaque colonne est l'image d'un vecteur de base. Les soustractions de positions se
 * font en double : le résultat garde sa précision à toute altitude.
 */
void clipToClip(const ViewState& a, const ViewState& b, float out[16]) {
    const Vec3d move = a.position - b.position;
    const struct { Vec3d p; double w; } basis[4] = {{a.right * a.tanX, 0}, {a.up * a.tanY, 0}, {move * (1.0 / a.nearPlane), 1.0 / a.nearPlane}, {a.forward, 0}};
    for (int c = 0; c < 4; ++c) {
        out[c * 4] = float(dot(basis[c].p, b.right) / b.tanX);
        out[c * 4 + 1] = float(dot(basis[c].p, b.up) / b.tanY);
        out[c * 4 + 2] = float(basis[c].w * b.nearPlane);
        out[c * 4 + 3] = float(dot(basis[c].p, b.forward));
    }
}

#ifdef GF_WITH_STREAMLINE

/** @brief Fonctions lues dans sl.interposer, pour que le programme démarre aussi sans cette bibliothèque. */
struct Upscaler::Api {
    QLibrary library;
    decltype(&slInit) init = nullptr;
    decltype(&slShutdown) shutdown = nullptr;
    decltype(&slIsFeatureSupported) supported = nullptr;
    decltype(&slGetFeatureFunction) function = nullptr;
    decltype(&slGetNewFrameToken) token = nullptr;
    decltype(&slSetConstants) constants = nullptr;
    decltype(&slSetTagForFrame) tag = nullptr;
    decltype(&slEvaluateFeature) evaluate = nullptr;
    decltype(&slFreeResources) free = nullptr;
    decltype(&slDLSSGetOptimalSettings) optimal = nullptr;
    decltype(&slDLSSSetOptions) options = nullptr;
#ifdef GF_WITH_DLSS_NR
    decltype(&slDLSSNRSetOptions) neuralOptions = nullptr;
    bool neuralPlugin = false;
#endif
    sl::FrameToken* frame = nullptr;   ///< Jeton de l'image en cours
    bool frameReady = false;
    sl::ViewportHandle viewport{0};
};

namespace {
/** @brief Mode DLSS correspondant au réglage. */
sl::DLSSMode dlssMode(Upscale m) {
    switch (m) {
        case Upscale::Quality: return sl::DLSSMode::eMaxQuality;
        case Upscale::Balanced: return sl::DLSSMode::eBalanced;
        case Upscale::Performance: return sl::DLSSMode::eMaxPerformance;
        default: return sl::DLSSMode::eDLAA;
    }
}
/** @brief Range seize nombres dans une matrice de Streamline, ligne par ligne. */
sl::float4x4 matrix(const float m[16]) {
    sl::float4x4 out;
    for (int r = 0; r < 4; ++r) out.setRow(r, sl::float4(m[r * 4], m[r * 4 + 1], m[r * 4 + 2], m[r * 4 + 3]));
    return out;
}
/** @brief Décrit une image Vulkan à Streamline. */
sl::Resource resource(const vk::Image& i, VkImageLayout layout) {
    sl::Resource r(sl::ResourceType::eTex2d, i.handle, nullptr, i.view, uint32_t(layout));
    r.width = uint32_t(i.width);
    r.height = uint32_t(i.height);
    r.nativeFormat = uint32_t(i.format);
    r.mipLevels = 1;
    r.arrayLayers = 1;
    r.usage = uint32_t(i.usage);
    return r;
}

}

bool Upscaler::setFrameConstants(const UpscaleFrame& f) {
    const ViewState& v = f.view;
    const float toClip[16] = {float(1 / v.tanX), 0, 0, 0, 0, float(1 / v.tanY), 0, 0, 0, 0, 0, 1, 0, 0, float(v.nearPlane), 0};
    const float toView[16] = {float(v.tanX), 0, 0, 0, 0, float(v.tanY), 0, 0, 0, 0, 0, float(1 / v.nearPlane), 0, 0, 1, 0};
    float before[16], after[16];
    clipToClip(f.view, f.previous, before);
    clipToClip(f.previous, f.view, after);
    const auto vector = [](const Vec3d& a) { return sl::float3(float(a.x), float(a.y), float(a.z)); };
    sl::Constants c{};
    c.cameraViewToClip = matrix(toClip);
    c.clipToCameraView = matrix(toView);
    c.clipToPrevClip = matrix(before);
    c.prevClipToClip = matrix(after);
    c.jitterOffset = sl::float2(f.jitter[0], f.jitter[1]);
    c.mvecScale = sl::float2(1.f / float(f.motion->width), 1.f / float(f.motion->height));
    c.cameraPinholeOffset = sl::float2(0.f, 0.f);
    c.cameraPos = vector(v.position);
    c.cameraUp = vector(v.up);
    c.cameraRight = vector(v.right);
    c.cameraFwd = vector(v.forward);
    c.cameraNear = float(v.nearPlane);
    c.cameraFar = 1e9f;
    c.cameraFOV = float(2 * qAtan(v.tanY));
    c.cameraAspectRatio = float(v.tanX / v.tanY);
    c.depthInverted = sl::Boolean::eTrue;
    c.cameraMotionIncluded = sl::Boolean::eTrue;
    c.motionVectors3D = sl::Boolean::eFalse;
    c.motionVectorsJittered = sl::Boolean::eFalse;
    c.reset = f.reset ? sl::Boolean::eTrue : sl::Boolean::eFalse;
    return m_api->constants(c, *m_api->frame, m_api->viewport) == sl::Result::eOk;
}

Upscaler::~Upscaler() { stop(); delete m_api; }

/**
 * @details Contrôle la signature NVIDIA de la bibliothèque avant de la charger, comme le guide le demande. slInit() doit précéder tout
 * appel à Vulkan. La bibliothèque sert ensuite de porte d'entrée à Vulkan : elle ajoute seule les extensions nécessaires à DLSS.
 */
QString Upscaler::start(const QString& directory) {
#ifdef _WIN32
    const QString path = directory + QStringLiteral("/sl.interposer.dll");
#else
    const QString path = directory + QStringLiteral("/libsl.interposer.so");
#endif
    if (!QFileInfo::exists(path)) { m_status = QCoreApplication::translate("Engine", "DLSS : bibliothèques Streamline absentes du dossier streamline"); return {}; }
#ifdef GF_CHECK_SIGNATURE
    if (!sl::security::verifyEmbeddedSignature(path.toStdWString().c_str())) { m_status = QCoreApplication::translate("Engine", "DLSS : signature de sl.interposer.dll refusée"); return {}; }
#endif
    m_api = new Api;
    m_api->library.setFileName(path);
    if (!m_api->library.load()) { m_status = QStringLiteral("DLSS : ") + m_api->library.errorString(); return {}; }
    const auto read = [this](auto& f, const char* name) { f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(m_api->library.resolve(name)); return f != nullptr; };
    if (!read(m_api->init, "slInit") || !read(m_api->shutdown, "slShutdown") || !read(m_api->supported, "slIsFeatureSupported") ||
        !read(m_api->function, "slGetFeatureFunction") || !read(m_api->token, "slGetNewFrameToken") || !read(m_api->constants, "slSetConstants") ||
        !read(m_api->tag, "slSetTagForFrame") || !read(m_api->evaluate, "slEvaluateFeature") || !read(m_api->free, "slFreeResources")) {
        m_status = QCoreApplication::translate("Engine", "DLSS : version de Streamline incompatible");
        return {};
    }
    const std::wstring plugins = directory.toStdWString();
    const wchar_t* folders[] = {plugins.c_str()};
#ifdef GF_WITH_DLSS_NR
#ifdef _WIN32
    const bool neuralPlugin = QFileInfo::exists(directory + QStringLiteral("/sl.dlss_nr.dll"));
#else
    const bool neuralPlugin = QFileInfo::exists(directory + QStringLiteral("/libsl.dlss_nr.so"));
#endif
    m_api->neuralPlugin = neuralPlugin;
#endif
    const sl::Feature features[] = {
        sl::kFeatureDLSS,
#ifdef GF_WITH_DLSS_NR
        sl::kFeatureDLSS_NR
#endif
    };
    sl::Preferences p{};
    p.renderAPI = sl::RenderAPI::eVulkan;
    p.engine = sl::EngineType::eCustom;
    p.projectId = "b3f0c2c4-5d0e-4f0c-9a57-61f0be5f0a10";
    p.pathsToPlugins = folders;
    p.numPathsToPlugins = 1;
    p.featuresToLoad = features;
    p.numFeaturesToLoad = uint32_t(sizeof(features) / sizeof(features[0]));
#ifdef GF_WITH_DLSS_NR
    if (!neuralPlugin) p.numFeaturesToLoad = 1;
#endif
    p.logLevel = sl::LogLevel::eDefault;
    p.flags |= sl::PreferenceFlags::eUseFrameBasedResourceTagging;
    sl::Result r = m_api->init(p, sl::kSDKVersion);
#ifdef GF_WITH_DLSS_NR
    // Streamline can be installed without the optional neural-rendering plugin.
    if (r != sl::Result::eOk) { p.numFeaturesToLoad = 1; r = m_api->init(p, sl::kSDKVersion); }
#endif
    if (r != sl::Result::eOk) { m_status = QCoreApplication::translate("Engine", "DLSS : démarrage de Streamline refusé (code %1)").arg(int(r)); return {}; }
    m_started = true;
    return path;
}

void Upscaler::probe(vk::Context& context) {
    if (!m_started) return;
    sl::AdapterInfo card{};
    card.vkPhysicalDevice = context.gpu;
    const sl::Result r = m_api->supported(sl::kFeatureDLSS, card);
    void *optimal = nullptr, *options = nullptr;
    m_dlss = r == sl::Result::eOk && m_api->function(sl::kFeatureDLSS, "slDLSSGetOptimalSettings", optimal) == sl::Result::eOk &&
             m_api->function(sl::kFeatureDLSS, "slDLSSSetOptions", options) == sl::Result::eOk;
    m_api->optimal = reinterpret_cast<decltype(m_api->optimal)>(optimal);
    m_api->options = reinterpret_cast<decltype(m_api->options)>(options);
#ifdef GF_WITH_DLSS_NR
    void* neuralOptions = nullptr;
    m_neural = m_api->neuralPlugin &&
               m_api->supported(sl::kFeatureDLSS_NR, card) == sl::Result::eOk &&
               m_api->function(sl::kFeatureDLSS_NR, "slDLSSNRSetOptions", neuralOptions) == sl::Result::eOk;
    m_api->neuralOptions = reinterpret_cast<decltype(m_api->neuralOptions)>(neuralOptions);
    if (m_neural) {
        sl::DLSSNRConstants options{};
        options.mode = sl::DLSSNRMode::eOn;
        options.intensity = 1.f;
        options.localToneStrength = 1.f;
        options.localStructureStrength = 1.f;
        options.globalToneStrength = 1.f;
        options.skinStructureStrength = 1.f;
        m_neural = m_api->neuralOptions(m_api->viewport, options) == sl::Result::eOk;
    }
#else
    m_neural = false;
#endif
    m_status = m_dlss ? QCoreApplication::translate("Engine", "DLSS actif") : QCoreApplication::translate("Engine", "DLSS indisponible sur cette carte (code %1)").arg(int(r));
    m_status += m_neural ? QCoreApplication::translate("Engine", " ; rendu neuronal DLSS-NR disponible") : QCoreApplication::translate("Engine", " ; rendu neuronal DLSS-NR indisponible");
}

void Upscaler::renderSize(Upscale mode, int& width, int& height) {
    if (m_dlss) {
        sl::DLSSOptions o{};
        o.mode = dlssMode(mode);
        o.outputWidth = uint32_t(width);
        o.outputHeight = uint32_t(height);
        sl::DLSSOptimalSettings s{};
        if (m_api->optimal(o, s) == sl::Result::eOk && s.optimalRenderWidth && s.optimalRenderHeight) {
            width = int(s.optimalRenderWidth);
            height = int(s.optimalRenderHeight);
            return;
        }
    }
    const double k = mode == Upscale::Quality ? 1.5 : mode == Upscale::Balanced ? 1.72 : mode == Upscale::Performance ? 2.0 : 1.0;
    width = qMax(1, qRound(width / k));
    height = qMax(1, qRound(height / k));
}

/**
 * @details Les matrices de Streamline sont rangées par lignes et multiplient un vecteur ligne : ce sont les mêmes seize nombres que les
 * nôtres, rangées par colonnes pour un vecteur colonne. Les trajets sont en pixels de rendu, d'où l'échelle.
 */
bool Upscaler::evaluate(const UpscaleFrame& f) {
    if (!m_dlss) return false;
    m_api->frameReady = false;
    if (m_api->token(m_api->frame, nullptr) != sl::Result::eOk) return false;
    m_api->frameReady = true;
    if (!setFrameConstants(f)) return false;
    sl::DLSSOptions o{};
    o.mode = dlssMode(f.mode);
    o.outputWidth = uint32_t(f.output->width);
    o.outputHeight = uint32_t(f.output->height);
    o.colorBuffersHDR = sl::Boolean::eFalse;   // composite.frag a déjà converti les couleurs pour l'écran
    if (m_api->options(m_api->viewport, o) != sl::Result::eOk) return false;

    sl::Resource color = resource(*f.color, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL), depth = resource(*f.depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    sl::Resource motion = resource(*f.motion, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL), output = resource(*f.output, VK_IMAGE_LAYOUT_GENERAL);
    const sl::Extent inputArea{0, 0, uint32_t(f.color->width), uint32_t(f.color->height)}, outputArea{0, 0, uint32_t(f.output->width), uint32_t(f.output->height)};
    const sl::ResourceTag tags[] = {
        {&color, sl::kBufferTypeScalingInputColor, sl::ResourceLifecycle::eValidUntilEvaluate, &inputArea},
        {&output, sl::kBufferTypeScalingOutputColor, sl::ResourceLifecycle::eValidUntilEvaluate, &outputArea},
        {&depth, sl::kBufferTypeDepth, sl::ResourceLifecycle::eValidUntilPresent, &inputArea},
        {&motion, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eValidUntilPresent, &inputArea}};
    if (m_api->tag(*m_api->frame, m_api->viewport, tags, 4, f.cmd) != sl::Result::eOk) return false;
    const sl::BaseStructure* inputs[] = {&m_api->viewport};
    return m_api->evaluate(sl::kFeatureDLSS, *m_api->frame, inputs, 1, f.cmd) == sl::Result::eOk;
}

bool Upscaler::evaluateNeural(const UpscaleFrame& f) {
#ifdef GF_WITH_DLSS_NR
    if (!hasNeural()) return false;
    if (!m_api->frameReady) {
        const sl::Result tokenResult = m_api->token(m_api->frame, nullptr);
        if (tokenResult != sl::Result::eOk) {
            m_neuralFailed = true;
            m_status = QCoreApplication::translate("Engine", "DLSS-NR frame token failed (code %1)").arg(int(tokenResult));
            return false;
        }
        m_api->frameReady = true;
    }
    if (!setFrameConstants(f)) {
        m_api->frameReady = false;
        m_neuralFailed = true;
        m_status = QCoreApplication::translate("Engine", "DLSS-NR frame constants were rejected");
        return false;
    }
    sl::Resource color = resource(*f.color, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    sl::Resource output = resource(*f.output, VK_IMAGE_LAYOUT_GENERAL);
    sl::Resource depth = resource(*f.depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    sl::Resource motion = resource(*f.motion, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    const sl::Extent outputArea{0, 0, uint32_t(f.output->width), uint32_t(f.output->height)};
    const sl::Extent renderArea{0, 0, uint32_t(f.depth->width), uint32_t(f.depth->height)};
    const sl::ResourceTag tags[] = {
        {&color, sl::kBufferTypeUpliftInputColor, sl::ResourceLifecycle::eValidUntilEvaluate, &outputArea},
        {&output, sl::kBufferTypeUpliftOutputColor, sl::ResourceLifecycle::eValidUntilEvaluate, &outputArea},
        {&depth, sl::kBufferTypeDepth, sl::ResourceLifecycle::eValidUntilEvaluate, &renderArea},
        {&motion, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eValidUntilEvaluate, &renderArea}};
    const sl::Result tagResult = m_api->tag(*m_api->frame, m_api->viewport, tags, 4, f.cmd);
    if (tagResult != sl::Result::eOk) {
        m_api->frameReady = false;
        m_neuralFailed = true;
        m_status = QCoreApplication::translate("Engine", "DLSS-NR resource tagging failed (code %1)").arg(int(tagResult));
        return false;
    }
    const sl::BaseStructure* inputs[] = {&m_api->viewport};
    const sl::Result r = m_api->evaluate(sl::kFeatureDLSS_NR, *m_api->frame, inputs, 1, f.cmd);
    m_api->frameReady = false;
    if (r == sl::Result::eOk) return true;
    m_neuralFailed = true;
    m_status = QCoreApplication::translate("Engine", "Rendu neuronal DLSS-NR refusé par Streamline (code %1)").arg(int(r));
    return false;
#else
    Q_UNUSED(f);
    return false;
#endif
}

void Upscaler::stop() {
    if (!m_started) return;
    if (m_dlss) m_api->free(sl::kFeatureDLSS, m_api->viewport);
#ifdef GF_WITH_DLSS_NR
    if (m_neural) m_api->free(sl::kFeatureDLSS_NR, m_api->viewport);
#endif
    m_api->shutdown();
    m_started = m_dlss = m_neural = m_neuralFailed = false;
}

#else   // sans Streamline : tout est indisponible, le moteur a son propre cumul temporel

struct Upscaler::Api {};
Upscaler::~Upscaler() = default;
QString Upscaler::start(const QString&) { return {}; }
void Upscaler::probe(vk::Context&) {}
void Upscaler::renderSize(Upscale mode, int& width, int& height) {
    const double k = mode == Upscale::Quality ? 1.5 : mode == Upscale::Balanced ? 1.72 : mode == Upscale::Performance ? 2.0 : 1.0;
    width = qMax(1, qRound(width / k));
    height = qMax(1, qRound(height / k));
}
bool Upscaler::evaluate(const UpscaleFrame&) { return false; }
bool Upscaler::evaluateNeural(const UpscaleFrame&) { return false; }
void Upscaler::stop() {}

#endif

} // namespace gf
