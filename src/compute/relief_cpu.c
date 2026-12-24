/**
 * @file
 * @brief Version CPU de la fusion et de l'analyse du relief.
 */
#include "relief.h"

/**
 * @brief Fusionne des reliefs et calcule les grandeurs dérivées, sur le CPU.
 *
 * @details Vérifie les arguments, prépare la table des points sondés, fusionne tous les pixels, puis calcule leurs
 * grandeurs dérivées. La fusion doit être terminée avant la seconde boucle, qui lit les pixels voisins.
 *
 * @param layers count grilles de w × h altitudes (m), de la plus grossière à la plus fine
 * @param weights poids de 0 à 1 de chaque valeur ; la couche 0 sert de fond
 * @param count nombre de couches
 * @param w largeur (pixels)
 * @param h hauteur (pixels)
 * @param mpp_row mètres par pixel de chaque ligne, h valeurs
 * @param params réglages du sondage d'horizon
 * @param[out] height w × h altitudes fusionnées (m)
 * @param[out] derived w × h × 4 grandeurs dérivées
 * @return 0 en cas de succès
 */
int gf_relief_cpu(const float* layers, const float* weights, int count, int w, int h, const float* mpp_row,
                  const GfReliefParams* params, float* height, float* derived) {
    GfSample samples[GF_MAX_SAMPLES];
    int x, y;
    if (!layers || !weights || !mpp_row || !params || !height || !derived || count < 1 || w < 2 || h < 2) return 1;
    if (!gf_build_samples(params, samples)) return 1;
    for (y = 0; y < w * h; ++y) height[y] = gf_fuse_pixel(layers, weights, count, w * h, y);
    for (y = 0; y < h; ++y)
        for (x = 0; x < w; ++x)
            gf_relief_pixel(height, w, h, x, y, mpp_row[y], params, samples, derived + 4 * (y * w + x));
    return 0;
}
