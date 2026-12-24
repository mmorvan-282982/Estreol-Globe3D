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
 * @details Exécuté par un thread GPU par pixel. L'indice du pixel se déduit des numéros de bloc et de thread ; les
 * threads en trop du dernier bloc ne font rien. Appelle la même fonction que la version CPU.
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
 * @details Exécuté par un thread GPU par pixel, par blocs de 16 × 16. Lit les altitudes déjà fusionnées et appelle
 * la même fonction que la version CPU.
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

    /**
     * @brief Libère tous les tampons.
     *
     * @details cudaFree accepte un pointeur nul : la fonction peut donc être appelée après une allocation
     * incomplète. Remet ensuite tous les champs à zéro.
     */
    void release() {
        cudaFree(layers); cudaFree(weights); cudaFree(mpp); cudaFree(height); cudaFree(derived); cudaFree(samples);
        layers = weights = mpp = height = derived = nullptr;
        samples = nullptr;
        w = h = count = 0;
    }
    /**
     * @brief Garantit des tampons assez grands.
     *
     * @details Conserve les tampons si les dimensions sont identiques et le nombre de couches suffisant. Sinon,
     * libère tout et alloue de nouveau ; un échec partiel libère ce qui a été obtenu.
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
 * @details Appelle cudaMemcpy dans le sens CPU vers GPU et compare le code de retour.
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
 * @details Appelle cudaMemcpy dans le sens GPU vers CPU. L'appel est bloquant : il attend la fin des noyaux déjà
 * lancés.
 *
 * @param dst adresse CPU
 * @param src adresse GPU
 * @param size taille (octets)
 * @return faux en cas d'échec
 */
bool toHost(void* dst, const void* src, size_t size) { return cudaMemcpy(dst, src, size, cudaMemcpyDeviceToHost) == cudaSuccess; }

} // namespace

/**
 * @brief Cherche une carte CUDA.
 *
 * @details Demande le nombre de cartes, puis les propriétés de la première, dont le nom est copié avec un zéro
 * final garanti.
 *
 * @param[out] name nom de la carte, tronqué si nécessaire
 * @param name_size taille du tampon @p name
 * @return 0 si une carte est utilisable
 */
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

/**
 * @brief Équivalent de gf_relief_cpu() sur le GPU.
 *
 * @details Prépare la table des points sondés sur le CPU, garantit les tampons, envoie les données, lance la
 * fusion puis l'analyse, et relit les deux résultats. Les noyaux s'exécutent dans l'ordre de leur lancement.
 * Chaque étape a son propre code d'erreur.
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
 * @return 0 en cas de succès, sinon l'étape en échec : 1 arguments, 2 mémoire, 3 envoi, 4 calcul, 5 lecture
 * @warning Les tampons GPU sont partagés : l'appelant garantit un seul appel à la fois.
 */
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
