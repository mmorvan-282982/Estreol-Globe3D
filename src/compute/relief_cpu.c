/**
 * @file
 * @brief Version CPU de la fusion et de l'analyse du relief.
 */
#include "relief.h"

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
