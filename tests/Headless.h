/**
 * @file
 * @brief Vulkan sans fenêtre, pour les outils de test.
 */
#pragma once
#include "render/GlobeRenderer.h"

/** @brief Rendu hors écran et relecture des pixels. */
namespace headless {
/**
 * @brief Ouvre une carte graphique sans fenêtre.
 *
 * @details La couche de contrôle de Khronos est activée si elle est installée : une erreur d'usage de Vulkan fait alors échouer le test.
 *
 * @param vk contexte à ouvrir
 * @param[out] error raison de l'échec
 * @return faux si Vulkan 1.3 est absent
 */
inline bool open(gf::vk::Context& vk, QString& error) { return vk.createInstance({}, {}, true, error) && vk.createDevice(VK_NULL_HANDLE, error); }

/**
 * @brief Pixels de la dernière image, première ligne en bas.
 *
 * @param r moteur
 * @param[out] width largeur (pixels)
 * @return les pixels RGBA
 */
inline QByteArray image(gf::GlobeRenderer& r, int& width) {
    QByteArray out;
    if (!r.capture(0)) return out;
    r.pollCaptures([&](const quint8* p, int w, int h, int) { width = w; out = QByteArray(reinterpret_cast<const char*>(p), qsizetype(w) * h * 4); }, true);
    return out;
}
/**
 * @brief Un pixel de la dernière image.
 *
 * @param r moteur
 * @param x colonne
 * @param y ligne, comptée depuis le bas
 * @return ses quatre composantes
 */
inline QByteArray pixel(gf::GlobeRenderer& r, int x, int y) {
    int width = 0;
    const QByteArray all = image(r, width);
    return all.isEmpty() ? QByteArray(4, '\0') : all.mid((qsizetype(y) * width + x) * 4, 4);
}
}
