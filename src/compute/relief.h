/**
 * @file
 * @brief API C de fusion et d'analyse du relief.
 */
#ifndef GF_RELIEF_H
#define GF_RELIEF_H
#include "relief_kernel.h"
#ifdef __cplusplus
extern "C" {
#endif
/**
 * @brief Fusionne des reliefs et calcule les grandeurs dérivées, sur le CPU.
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
                  const GfReliefParams* params, float* height, float* derived);
#ifdef GF_WITH_CUDA
/**
 * @brief Cherche une carte CUDA.
 *
 * @param[out] name nom de la carte, tronqué si nécessaire
 * @param name_size taille du tampon @p name
 * @return 0 si une carte est utilisable
 */
int gf_cuda_init(char* name, int name_size);
/**
 * @brief Équivalent de gf_relief_cpu() sur le GPU.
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
int gf_relief_cuda(const float* layers, const float* weights, int count, int w, int h, const float* mpp_row,
                   const GfReliefParams* params, float* height, float* derived);
#endif
#ifdef __cplusplus
}
#endif
#endif
