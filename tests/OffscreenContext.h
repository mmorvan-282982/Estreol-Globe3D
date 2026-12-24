/**
 * @file
 * @brief Contexte OpenGL 4.6 sans fenêtre (Linux, EGL), pour les outils de test.
 */
#pragma once
#include <QLibrary>
#include <cstdint>

/** @brief Création d'un contexte OpenGL hors écran. */
namespace offscreen {
/** @brief Type de eglGetProcAddress. */
using Resolver = QFunctionPointer (*)(const char*);
/**
 * @brief Fonction de résolution courante.
 *
 * @details Garde l'adresse de eglGetProcAddress dans une variable statique, partagée par les autres fonctions.
 *
 * @return une référence, nulle avant create()
 */
inline Resolver& resolver() { static Resolver r = nullptr; return r; }
/**
 * @brief Adresse d'une fonction OpenGL, au format attendu par gf::GlApi.
 *
 * @details Appelle eglGetProcAddress et convertit le pointeur de fonction en pointeur générique.
 *
 * @param name nom de la fonction
 * @return son adresse, ou nullptr
 */
inline void* load(const char* name) { return reinterpret_cast<void*>(resolver()(name)); }

/**
 * @brief Crée le contexte et le rend courant.
 *
 * @details Charge libEGL à l'exécution, sans dépendre de ses en-têtes. Demande ensuite l'affichage « sans surface
 * » de Mesa, choisit une configuration OpenGL, crée un contexte 4.6 en profil de base et le rend courant sans
 * fenêtre. Les constantes numériques sont celles de la spécification EGL.
 *
 * @return faux si EGL ou OpenGL 4.6 n'est pas disponible
 */
inline bool create() {
    static QLibrary lib(QStringLiteral("EGL"), 1);
    if (!lib.load()) return false;
    resolver() = reinterpret_cast<Resolver>(lib.resolve("eglGetProcAddress"));
    if (!resolver()) return false;
    const auto getDisplay = reinterpret_cast<void* (*)(unsigned, void*, const intptr_t*)>(resolver()("eglGetPlatformDisplay"));
    const auto initialize = reinterpret_cast<unsigned (*)(void*, int*, int*)>(lib.resolve("eglInitialize"));
    const auto bindApi = reinterpret_cast<unsigned (*)(unsigned)>(lib.resolve("eglBindAPI"));
    const auto choose = reinterpret_cast<unsigned (*)(void*, const int*, void**, int, int*)>(lib.resolve("eglChooseConfig"));
    const auto context = reinterpret_cast<void* (*)(void*, void*, void*, const int*)>(lib.resolve("eglCreateContext"));
    const auto current = reinterpret_cast<unsigned (*)(void*, void*, void*, void*)>(lib.resolve("eglMakeCurrent"));
    if (!getDisplay || !initialize || !bindApi || !choose || !context || !current) return false;
    void* display = getDisplay(0x31DD, nullptr, nullptr);   ///< Sans surface (Mesa)
    if (!initialize(display, nullptr, nullptr)) return false;
    bindApi(0x30A2);
    const int config[] = {0x3040, 8, 0x3033, 0, 0x3038}, version[] = {0x3098, 4, 0x30FB, 6, 0x30FD, 1, 0x3038};
    void* chosen = nullptr;
    int count = 0;
    choose(display, config, &chosen, 1, &count);
    void* c = context(display, chosen, nullptr, version);
    return c && current(display, nullptr, nullptr, c);
}
}
