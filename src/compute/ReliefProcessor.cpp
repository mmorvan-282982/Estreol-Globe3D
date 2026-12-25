/**
 * @file
 * @brief Choix du moteur de calcul du relief.
 */
#include "ReliefProcessor.h"
#include <algorithm>

namespace gf {

/**
 * @brief Détecte la carte CUDA et l'active si elle est présente.
 *
 * @details Interroge le pilote CUDA, si le logiciel est compilé avec. En cas de succès, retient le nom de la carte
 * et active le calcul sur GPU.
 */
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

/**
 * @brief Nom du moteur de calcul actif, pour l'affichage.
 *
 * @details Lit l'indicateur atomique : le texte suit donc un éventuel repli sur le CPU.
 *
 * @return « CUDA (carte) » ou « C (CPU) »
 */
QString ReliefProcessor::backendName() const { return m_useCuda.loadRelaxed() ? QStringLiteral("CUDA (%1)").arg(m_device) : QStringLiteral("C (CPU)"); }

/**
 * @brief Fusionne les reliefs et calcule pentes, vue du ciel et courbure.
 *
 * @details Calcule la taille au sol d'un pixel pour chaque ligne, car elle varie avec la latitude. Tente ensuite
 * le calcul CUDA, un seul à la fois ; une erreur désactive le GPU pour la suite, et la tuile est aussitôt refaite
 * en C. Les altitudes extrêmes sont relevées pour la sélection des tuiles.
 *
 * @param s reliefs superposés, du plus grossier au plus fin
 * @param id tuile, dont dépend la taille des pixels au sol
 * @param[out] out tuile à compléter
 * @return faux si les données sont inutilisables
 */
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

/**
 * @brief Lit une grille d'altitudes flottantes sur 32 bits, avec ses trous.
 *
 * @details Convertit chaque valeur, puis calcule la distance au trou le plus proche en deux balayages, l'un vers le bas et
 * l'autre vers le haut. Cette distance, adoucie, devient le poids.
 *
 * @param bytes réponse du serveur
 * @param n côté attendu de la grille
 * @param[out] heights altitudes (m)
 * @param[out] weights poids de 0 à 1
 * @param[out] any vrai si au moins une altitude est présente
 * @return faux si la réponse n'a pas la taille attendue
 */
bool decodeRaw32(const QByteArray& bytes, int n, QList<float>& heights, QList<float>& weights, bool& any) {
    any = false;
    const qsizetype count = qsizetype(n) * n;
    if (n < 2 || bytes.size() != count * 4) return false;
    constexpr float kFade = 16.f;
    heights.resize(count);
    weights.resize(count);
    const char* p = bytes.constData();
    for (qsizetype i = 0; i < count; ++i, p += 4) {
        const float h = qFromLittleEndian<float>(p);
        const bool valid = h > -500.f && h < 9000.f && h != 0.f;   // faux aussi pour NaN
        heights[i] = valid ? h : 0.f;
        weights[i] = valid ? kFade : 0.f;
        any |= valid;
    }
    const auto relax = [&](int x, int y, int dx, int dy, float step) {
        if (x + dx < 0 || x + dx >= n || y + dy < 0 || y + dy >= n) return;
        float& w = weights[qsizetype(y) * n + x];
        w = qMin(w, weights[qsizetype(y + dy) * n + x + dx] + step);
    };
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) { relax(x, y, -1, 0, 1.f); relax(x, y, 0, -1, 1.f); relax(x, y, -1, -1, 1.414f); relax(x, y, 1, -1, 1.414f); }
    for (int y = n; y-- > 0;)
        for (int x = n; x-- > 0;) { relax(x, y, 1, 0, 1.f); relax(x, y, 0, 1, 1.f); relax(x, y, 1, 1, 1.414f); relax(x, y, -1, 1, 1.414f); }
    for (float& w : weights) { const float t = w / kFade; w = t * t * (3.f - 2.f * t); }
    return true;
}

} // namespace gf
