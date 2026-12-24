/**
 * @file
 * @brief Version CUDA : mêmes formules que le C, un thread GPU par pixel.
 */
#include "relief.h"
#include <cuda_runtime.h>
#include <string.h>

/**
 * @brief Noyau de fusion des reliefs.
 *
 * @param layers count grilles de n altitudes
 * @param weights poids correspondants
 * @param count nombre de couches
 * @param n nombre de pixels
 * @param[out] height altitudes fusionnées
 */
__global__ void fuseKernel(const float* layers, const float* weights, int count, int n, float* height) {
    const int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i < n) height[i] = gf_fuse_pixel(layers, weights, count, n, i);
}

/**
 * @brief Noyau de calcul des grandeurs dérivées.
 *
 * @param height altitudes fusionnées
 * @param w largeur (pixels)
 * @param h hauteur (pixels)
 * @param mpp mètres par pixel de chaque ligne
 * @param p réglages du sondage
 * @param samples table des points sondés
 * @param[out] derived 4 valeurs par pixel
 */
__global__ void reliefKernel(const float* height, int w, int h, const float* mpp, GfReliefParams p,
                             const GfSample* samples, float* derived) {
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;
    gf_relief_pixel(height, w, h, x, y, mpp[y], &p, samples, derived + 4 * (y * w + x));
}

namespace {

/**
 * @brief Tampons GPU réutilisés d'une tuile à l'autre.
 *
 * Un seul appel à la fois : ReliefProcessor pose le verrou, ce fichier reste sans dépendance hors CUDA.
 */
struct Buffers {
    float *layers = nullptr, *weights = nullptr, *mpp = nullptr, *height = nullptr, *derived = nullptr;
    GfSample* samples = nullptr;
    int w = 0, h = 0, count = 0;

    /** @brief Libère tous les tampons. */
    void release() {
        cudaFree(layers); cudaFree(weights); cudaFree(mpp); cudaFree(height); cudaFree(derived); cudaFree(samples);
        layers = weights = mpp = height = derived = nullptr;
        samples = nullptr;
        w = h = count = 0;
    }
    /**
     * @brief Garantit des tampons assez grands.
     *
     * @param nw largeur (pixels)
     * @param nh hauteur (pixels)
     * @param nc nombre de couches
     * @return faux si la mémoire GPU manque
     */
    bool reserve(int nw, int nh, int nc) {
        if (nw == w && nh == h && nc <= count) return true;
        release();
        const size_t n = size_t(nw) * size_t(nh);
        if (cudaMalloc((void**)&layers, n * size_t(nc) * sizeof(float)) != cudaSuccess ||
            cudaMalloc((void**)&weights, n * size_t(nc) * sizeof(float)) != cudaSuccess ||
            cudaMalloc((void**)&samples, GF_MAX_SAMPLES * sizeof(GfSample)) != cudaSuccess ||
            cudaMalloc((void**)&mpp, size_t(nh) * sizeof(float)) != cudaSuccess ||
            cudaMalloc((void**)&height, n * sizeof(float)) != cudaSuccess ||
            cudaMalloc((void**)&derived, n * 4 * sizeof(float)) != cudaSuccess) {
            release();
            return false;
        }
        w = nw; h = nh; count = nc;
        return true;
    }
} g_buf;

/**
 * @brief Copie vers le GPU.
 *
 * @param dst adresse GPU
 * @param src adresse CPU
 * @param size taille (octets)
 * @return faux en cas d'échec
 */
bool toGpu(void* dst, const void* src, size_t size) { return cudaMemcpy(dst, src, size, cudaMemcpyHostToDevice) == cudaSuccess; }
/**
 * @brief Copie vers le CPU ; attend la fin des noyaux en cours.
 *
 * @param dst adresse CPU
 * @param src adresse GPU
 * @param size taille (octets)
 * @return faux en cas d'échec
 */
bool toHost(void* dst, const void* src, size_t size) { return cudaMemcpy(dst, src, size, cudaMemcpyDeviceToHost) == cudaSuccess; }

} // namespace

extern "C" int gf_cuda_init(char* name, int name_size) {
    int count = 0;
    if (cudaGetDeviceCount(&count) != cudaSuccess || count == 0) return 1;
    cudaDeviceProp prop;
    if (cudaGetDeviceProperties(&prop, 0) != cudaSuccess) return 2;
    if (name && name_size > 0) {
        strncpy(name, prop.name, size_t(name_size) - 1);
        name[name_size - 1] = '\0';
    }
    return 0;
}

extern "C" int gf_relief_cuda(const float* layers, const float* weights, int count, int w, int h, const float* mpp_row,
                              const GfReliefParams* params, float* height, float* derived) {
    if (!layers || !weights || !mpp_row || !params || !height || !derived || count < 1 || w < 2 || h < 2) return 1;
    GfSample table[GF_MAX_SAMPLES];
    const int samples = gf_build_samples(params, table);
    if (!samples) return 1;
    if (cudaSetDevice(0) != cudaSuccess || !g_buf.reserve(w, h, count)) return 2;
    const size_t n = size_t(w) * size_t(h), stack = n * size_t(count) * sizeof(float);
    if (!toGpu(g_buf.layers, layers, stack) || !toGpu(g_buf.weights, weights, stack) ||
        !toGpu(g_buf.mpp, mpp_row, size_t(h) * sizeof(float)) ||
        !toGpu(g_buf.samples, table, size_t(samples) * sizeof(GfSample))) return 3;

    fuseKernel<<<(int(n) + 255) / 256, 256>>>(g_buf.layers, g_buf.weights, count, int(n), g_buf.height);
    reliefKernel<<<dim3((w + 15) / 16, (h + 15) / 16), dim3(16, 16)>>>(
        g_buf.height, w, h, g_buf.mpp, *params, g_buf.samples, g_buf.derived);
    if (cudaGetLastError() != cudaSuccess) return 4;

    // cudaMemcpy attend la fin des noyaux avant de copier.
    if (!toHost(height, g_buf.height, n * sizeof(float)) || !toHost(derived, g_buf.derived, n * 4 * sizeof(float))) return 5;
    return 0;
}
