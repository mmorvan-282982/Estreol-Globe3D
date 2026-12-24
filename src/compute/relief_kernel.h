/**
 * @file
 * @brief Noyau de calcul du relief, partagé mot pour mot entre le C (CPU) et CUDA.
 *
 * Entrée : un ou plusieurs reliefs pondérés, superposés du plus grossier au plus fin.
 * Grandeurs dérivées, par pixel :
 * - [0] pente vers l'est, sans unité
 * - [1] pente vers le nord, sans unité
 * - [2] facteur de vue du ciel, de 0 à 1
 * - [3] courbure (1/m)
 */
#ifndef GF_RELIEF_KERNEL_H
#define GF_RELIEF_KERNEL_H

#include <math.h>

#ifdef __CUDACC__
/** @brief Qualificatifs des fonctions compilées pour le CPU et pour le GPU. */
#define GF_HD static __host__ __device__ inline
#else
#define GF_HD static inline
#endif

/** @brief Réglages du sondage d'horizon. */
typedef struct GfReliefParams {
    int directions;                            /**< Azimuts sondés */
    int steps;                                 /**< Échantillons par azimut */
    float radius_px;                           /**< Portée du sondage */
    /** @brief Réservé, à laisser à 0. */
    float reserved;
} GfReliefParams;

/** @brief Taille maximale de la table d'échantillons. */
#define GF_MAX_SAMPLES 1024
/**
 * @brief Point sondé : décalage en pixels et inverse de sa distance.
 *
 * La table est commune à tous les pixels, donc le CPU et le GPU lisent les mêmes points.
 */
typedef struct GfSample { int dx, dy; float inv_r; } GfSample;

/**
 * @brief Remplit la table des points sondés.
 *
 * @details Pour chaque azimut, place les points à des distances croissantes, de 1,5 pixel jusqu'à la portée. La
 * progression quadratique resserre les points près du pixel, là où le relief compte le plus. Les positions sont
 * arrondies au pixel, et la distance réelle après arrondi est inversée d'avance pour remplacer une division par
 * une multiplication.
 *
 * @param k réglages du sondage
 * @param[out] table au moins GF_MAX_SAMPLES éléments
 * @return le nombre d'échantillons, ou 0 si les réglages sont invalides
 */
static inline int gf_build_samples(const GfReliefParams* k, GfSample* table) {
    int d, s, n = k->directions * k->steps;
    if (k->directions < 1 || k->steps < 1 || n > GF_MAX_SAMPLES) return 0;
    for (d = 0; d < k->directions; ++d) {
        const float a = 6.28318530718f * ((float)d + 0.5f) / (float)k->directions;
        for (s = 0; s < k->steps; ++s) {
            const float f = (float)(s + 1) / (float)k->steps;
            const float r = 1.5f + (k->radius_px - 1.5f) * f * f;
            GfSample* q = table + d * k->steps + s;
            q->dx = (int)floorf(cosf(a) * r + 0.5f);
            q->dy = (int)floorf(sinf(a) * r + 0.5f);
            q->inv_r = 1.0f / sqrtf((float)(q->dx * q->dx + q->dy * q->dy));
        }
    }
    return n;
}

/**
 * @brief Superpose les reliefs en un pixel : chaque couche remplace la précédente selon son poids.
 *
 * @details Part de l'altitude du fond, puis mélange chaque couche par interpolation linéaire. Un poids de 1
 * remplace complètement la valeur, un poids de 0 la conserve, un poids intermédiaire forme le raccord progressif
 * des bords.
 *
 * @param layers count grilles de n altitudes, à la suite
 * @param weights poids de 0 à 1, rangés de la même façon
 * @param count nombre de couches
 * @param n nombre de pixels d'une couche
 * @param i indice du pixel
 * @return l'altitude fusionnée (m)
 */
GF_HD float gf_fuse_pixel(const float* layers, const float* weights, int count, int n, int i) {
    float h = layers[i];
    int k;
    for (k = 1; k < count; ++k) h += (layers[k * n + i] - h) * weights[k * n + i];
    return h;
}

/**
 * @brief Borne un entier.
 *
 * @details Deux comparaisons, sans appel de bibliothèque, pour rester utilisable sur le GPU.
 *
 * @param v valeur
 * @param lo borne basse
 * @param hi borne haute
 * @return @p v ramené entre @p lo et @p hi
 */
GF_HD int gf_clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

/**
 * @brief Calcule les grandeurs dérivées d'un pixel.
 *
 * @details Les pentes viennent de l'écart d'altitude entre les voisins opposés, divisé par leur distance réelle ;
 * au bord de la tuile, le pixel lui-même remplace le voisin manquant. Pour la vue du ciel, chaque azimut est
 * parcouru en gardant la plus forte pente montante : elle fixe l'angle d'horizon, dont le cosinus carré donne la
 * part de ciel visible. Un azimut interrompu par le bord compte en proportion des points lus. La courbure est le
 * laplacien des quatre voisins.
 *
 * @param h altitudes de la tuile (m)
 * @param w largeur (pixels)
 * @param ht hauteur (pixels)
 * @param x colonne
 * @param y ligne, croissante vers le sud
 * @param mpp taille du pixel au sol (m)
 * @param k réglages du sondage
 * @param samples table remplie par gf_build_samples()
 * @param[out] out les 4 grandeurs dérivées
 */
GF_HD void gf_relief_pixel(const float* h, int w, int ht, int x, int y, float mpp,
                           const GfReliefParams* k, const GfSample* samples, float* out) {
    /* Aux bords, différence décentrée divisée par la vraie distance :
     * un simple clamp diviserait la pente par deux et marquerait les jointures. */
    const int x0 = gf_clampi(x - 1, 0, w - 1), x1 = gf_clampi(x + 1, 0, w - 1);
    const int y0 = gf_clampi(y - 1, 0, ht - 1), y1 = gf_clampi(y + 1, 0, ht - 1);
    const float c = h[y * w + x];
    const float hw = h[y * w + x0], he = h[y * w + x1], hn = h[y0 * w + x], hs = h[y1 * w + x];
    const float inv = 1.0f / mpp;
    float sum = 0.0f, weight = 0.0f;
    int d, s;

    out[0] = (he - hw) * inv / (float)(x1 - x0);
    out[1] = (hn - hs) * inv / (float)(y1 - y0);

    for (d = 0; d < k->directions; ++d) {
        const GfSample* q = samples + d * k->steps;
        float tmax = 0.0f;
        int done = 0;
        for (s = 0; s < k->steps; ++s) {
            const int px = x + q[s].dx, py = y + q[s].dy;
            float t;
            if (px < 0 || py < 0 || px >= w || py >= ht) break;
            t = (h[py * w + px] - c) * inv * q[s].inv_r;
            if (t > tmax) tmax = t;
            ++done;
        }
        /* cos² de l'angle d'horizon ; un azimut tronqué par le bord compte moins. */
        sum += (float)done / (1.0f + tmax * tmax);
        weight += (float)done;
    }
    out[2] = weight > 0.0f ? sum / weight : 1.0f;
    out[3] = (hw + he + hn + hs - 4.0f * c) * inv * inv;
}

#endif
