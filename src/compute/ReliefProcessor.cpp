/**
 * @file
 * @brief Choix du moteur de calcul du relief.
 */
#include "ReliefProcessor.h"
#include <algorithm>

namespace gf {

ReliefProcessor::ReliefProcessor() {
#ifdef GF_WITH_CUDA
    char name[256] = {};
    if (gf_cuda_init(name, sizeof name) == 0) {
        m_device = QString::fromUtf8(name);
        m_cudaPresent = true;
        m_useCuda.storeRelaxed(1);
    }
#endif
}

QString ReliefProcessor::backendName() const { return m_useCuda.loadRelaxed() ? QStringLiteral("CUDA (%1)").arg(m_device) : QStringLiteral("C (CPU)"); }

bool ReliefProcessor::process(const HeightStack& s, const TileId& id, TilePayload& out) {
    const int w = s.size, h = s.size;
    if (w < 2 || s.count < 1) return false;
    const GfReliefParams p = defaults();
    QList<float> mpp(h);
    for (int y = 0; y < h; ++y)
        mpp[y] = float(metersPerPixel(id.z, tileLat(id.y + (y + 0.5) / h, id.z), w));
    out.width = w;
    out.height = h;
    out.heights.resize(qsizetype(w) * h);
    out.derived.resize(qsizetype(w) * h * 4);

    int err = 1;
#ifdef GF_WITH_CUDA
    if (m_useCuda.loadRelaxed()) {
        const QMutexLocker guard(&m_gpuLock);
        err = gf_relief_cuda(s.heights.data(), s.weights.data(), s.count, w, h, mpp.data(), &p, out.heights.data(), out.derived.data());
        if (err) m_useCuda.storeRelaxed(0);
    }
#endif
    if (err) err = gf_relief_cpu(s.heights.data(), s.weights.data(), s.count, w, h, mpp.data(), &p, out.heights.data(), out.derived.data());
    if (err) return false;
    const auto mm = std::minmax_element(out.heights.begin(), out.heights.end());
    out.minHeight = *mm.first;
    out.maxHeight = *mm.second;
    return true;
}

} // namespace gf
