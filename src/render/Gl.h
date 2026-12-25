/**
 * @file
 * @brief Chargeur OpenGL 4.6 minimal : le moteur ne dépend d'aucun chargeur externe.
 */
#pragma once
#include <cstddef>
#include <cstdint>

#if defined(_WIN32) && !defined(_WIN64)
/** @brief Convention d'appel des fonctions OpenGL. */
#define GF_GLAPI __stdcall
#else
#define GF_GLAPI
#endif

namespace gf {

/** @brief Liste des fonctions chargées, sous la forme X(retour, nom, arguments). */
#define GF_GL_FUNCTIONS(X) \
    X(const unsigned char*, GetString, (unsigned)) \
    X(void, GetIntegerv, (unsigned, int*)) \
    X(unsigned, GetError, ()) \
    X(void, Enable, (unsigned)) \
    X(void, Disable, (unsigned)) \
    X(void, Viewport, (int, int, int, int)) \
    X(void, DepthFunc, (unsigned)) \
    X(void, DepthMask, (unsigned char)) \
    X(void, ClipControl, (unsigned, unsigned)) \
    X(void, PolygonMode, (unsigned, unsigned)) \
    X(void, PixelStorei, (unsigned, int)) \
    X(void, DrawArrays, (unsigned, int, int)) \
    X(void, DrawElements, (unsigned, int, unsigned, const void*)) \
    X(unsigned, CreateShader, (unsigned)) \
    X(void, ShaderSource, (unsigned, int, const char* const*, const int*)) \
    X(void, CompileShader, (unsigned)) \
    X(void, GetShaderiv, (unsigned, unsigned, int*)) \
    X(void, GetShaderInfoLog, (unsigned, int, int*, char*)) \
    X(void, DeleteShader, (unsigned)) \
    X(unsigned, CreateProgram, ()) \
    X(void, AttachShader, (unsigned, unsigned)) \
    X(void, LinkProgram, (unsigned)) \
    X(void, GetProgramiv, (unsigned, unsigned, int*)) \
    X(void, GetProgramInfoLog, (unsigned, int, int*, char*)) \
    X(void, DeleteProgram, (unsigned)) \
    X(void, UseProgram, (unsigned)) \
    X(int, GetUniformLocation, (unsigned, const char*)) \
    X(void, ProgramUniform1i, (unsigned, int, int)) \
    X(void, ProgramUniform1f, (unsigned, int, float)) \
    X(void, ProgramUniform2f, (unsigned, int, float, float)) \
    X(void, ProgramUniform3f, (unsigned, int, float, float, float)) \
    X(void, ProgramUniform4f, (unsigned, int, float, float, float, float)) \
    X(void, ProgramUniformMatrix4fv, (unsigned, int, int, unsigned char, const float*)) \
    X(void, CreateTextures, (unsigned, int, unsigned*)) \
    X(void, DeleteTextures, (int, const unsigned*)) \
    X(void, TextureStorage2D, (unsigned, int, unsigned, int, int)) \
    X(void, TextureSubImage2D, (unsigned, int, int, int, int, int, unsigned, unsigned, const void*)) \
    X(void, TextureParameteri, (unsigned, unsigned, int)) \
    X(void, TextureParameterf, (unsigned, unsigned, float)) \
    X(void, GenerateTextureMipmap, (unsigned)) \
    X(void, BindTextureUnit, (unsigned, unsigned)) \
    X(void, BindImageTexture, (unsigned, unsigned, int, unsigned char, int, unsigned, unsigned)) \
    X(void, DispatchCompute, (unsigned, unsigned, unsigned)) \
    X(void, MemoryBarrierByRegion, (unsigned)) \
    X(void, CreateBuffers, (int, unsigned*)) \
    X(void, DeleteBuffers, (int, const unsigned*)) \
    X(void, NamedBufferStorage, (unsigned, ptrdiff_t, const void*, unsigned)) \
    X(void, NamedBufferSubData, (unsigned, ptrdiff_t, ptrdiff_t, const void*)) \
    X(void, BindBufferBase, (unsigned, unsigned, unsigned)) \
    X(void, CreateVertexArrays, (int, unsigned*)) \
    X(void, DeleteVertexArrays, (int, const unsigned*)) \
    X(void, BindVertexArray, (unsigned)) \
    X(void, VertexArrayVertexBuffer, (unsigned, unsigned, unsigned, ptrdiff_t, int)) \
    X(void, VertexArrayElementBuffer, (unsigned, unsigned)) \
    X(void, EnableVertexArrayAttrib, (unsigned, unsigned)) \
    X(void, VertexArrayAttribFormat, (unsigned, unsigned, int, unsigned, unsigned char, unsigned)) \
    X(void, VertexArrayAttribBinding, (unsigned, unsigned, unsigned)) \
    X(void, CreateFramebuffers, (int, unsigned*)) \
    X(void, DeleteFramebuffers, (int, const unsigned*)) \
    X(void, NamedFramebufferTexture, (unsigned, unsigned, unsigned, int)) \
    X(unsigned, CheckNamedFramebufferStatus, (unsigned, unsigned)) \
    X(void, BindFramebuffer, (unsigned, unsigned)) \
    X(void, ClearNamedFramebufferfv, (unsigned, unsigned, int, const float*)) \
    X(void, TextureStorage3D, (unsigned, int, unsigned, int, int, int)) \
    X(void, TextureSubImage3D, (unsigned, int, int, int, int, int, int, int, unsigned, unsigned, const void*)) \
    X(void, GenTextures, (int, unsigned*)) \
    X(void, TextureView, (unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned)) \
    X(void, NamedFramebufferTextureLayer, (unsigned, unsigned, unsigned, int, int)) \
    X(void, NamedFramebufferDrawBuffer, (unsigned, unsigned)) \
    X(void, NamedFramebufferReadBuffer, (unsigned, unsigned)) \
    X(void, BindBuffer, (unsigned, unsigned)) \
    X(void*, MapNamedBufferRange, (unsigned, ptrdiff_t, ptrdiff_t, unsigned)) \
    X(unsigned char, UnmapNamedBuffer, (unsigned)) \
    X(void*, FenceSync, (unsigned, unsigned)) \
    X(unsigned, ClientWaitSync, (void*, unsigned, quint64)) \
    X(void, DeleteSync, (void*)) \
    X(void, ReadPixels, (int, int, int, int, unsigned, unsigned, void*))

/**
 * @brief Table des fonctions OpenGL, nommées sans le préfixe « gl ».
 *
 * glMemoryBarrier est à part, sous le nom Barrier : MemoryBarrier est une macro de windows.h.
 */
struct GlApi {
#define X(ret, name, args) ret(GF_GLAPI* name) args = nullptr;
    GF_GL_FUNCTIONS(X)
#undef X
    void(GF_GLAPI* Barrier)(unsigned) = nullptr;

    /** @brief Fonction qui rend l'adresse d'une fonction OpenGL d'après son nom. */
    using Loader = void* (*)(const char*);
    /**
     * @brief Charge toutes les fonctions.
     *
     * @details Parcourt la liste GF_GL_FUNCTIONS grâce à une macro : pour chaque nom, demande l'adresse au
     * système, la convertit vers le bon type et s'arrête à la première absence. glMemoryBarrier est chargée
     * séparément.
     *
     * @param get fonction de résolution, contexte OpenGL courant
     * @return le nom de la première fonction absente, ou nullptr si tout est chargé
     */
    const char* load(Loader get) {
#define X(ret, name, args) \
        name = reinterpret_cast<ret(GF_GLAPI*) args>(get("gl" #name)); \
        if (!name) return "gl" #name;
        GF_GL_FUNCTIONS(X)
#undef X
        Barrier = reinterpret_cast<void(GF_GLAPI*)(unsigned)>(get("glMemoryBarrier"));
        return Barrier ? nullptr : "glMemoryBarrier";
    }
};

/** @brief Constantes OpenGL utilisées par le moteur, sans le préfixe « GL_ ». */
namespace glc {   // constantes utilisées par le moteur
/** @brief Valeurs définies par la spécification OpenGL. */
enum : unsigned {
    TRIANGLES = 0x0004, BYTE_ = 0x1400, SHADER_STORAGE_BUFFER = 0x90D2, DYNAMIC_STORAGE_BIT = 0x100, UNSIGNED_SHORT = 0x1403, UNSIGNED_BYTE = 0x1401, FLOAT_ = 0x1406,
    DEPTH_TEST = 0x0B71, CULL_FACE = 0x0B44, BLEND = 0x0BE2, SCISSOR_TEST = 0x0C11, FRAMEBUFFER_SRGB = 0x8DB9,
    LESS = 0x0201, GREATER = 0x0204, FRONT_AND_BACK = 0x0408, LINE = 0x1B01, FILL = 0x1B02,
    LOWER_LEFT = 0x8CA1, NEGATIVE_ONE_TO_ONE = 0x935E, ZERO_TO_ONE = 0x935F,
    VERTEX_SHADER = 0x8B31, FRAGMENT_SHADER = 0x8B30, COMPUTE_SHADER = 0x91B9,
    COMPILE_STATUS = 0x8B81, LINK_STATUS = 0x8B82,
    TEXTURE_2D = 0x0DE1, MAX_TEXTURE_IMAGE_UNITS = 0x8872, TEXTURE_MIN_FILTER = 0x2801, TEXTURE_MAG_FILTER = 0x2800,
    TEXTURE_WRAP_S = 0x2802, TEXTURE_WRAP_T = 0x2803, CLAMP_TO_EDGE = 0x812F,
    NEAREST = 0x2600, LINEAR = 0x2601, LINEAR_MIPMAP_LINEAR = 0x2703, TEXTURE_MAX_ANISOTROPY = 0x84FE,
    RGBA = 0x1908, RED = 0x1903, SRGB8_ALPHA8 = 0x8C43, R32F = 0x822E, R8 = 0x8229, RGBA8 = 0x8058, RGBA16F = 0x881A, DEPTH_COMPONENT32F = 0x8CAC,
    UNPACK_ALIGNMENT = 0x0CF5, PACK_ALIGNMENT = 0x0D05, WRITE_ONLY = 0x88B9, READ_WRITE = 0x88BA, RGBA32F = 0x8814, TEXTURE_UPDATE_BARRIER_BIT = 0x100,
    SHADER_IMAGE_ACCESS_BARRIER_BIT = 0x20, TEXTURE_FETCH_BARRIER_BIT = 0x8,
    FRAMEBUFFER = 0x8D40, COLOR_ATTACHMENT0 = 0x8CE0, DEPTH_ATTACHMENT = 0x8D00,
    FRAMEBUFFER_COMPLETE = 0x8CD5, COLOR = 0x1800, DEPTH = 0x1801,
    TEXTURE_2D_ARRAY = 0x8C1A, TEXTURE_COMPARE_MODE = 0x884C, TEXTURE_COMPARE_FUNC = 0x884D, COMPARE_REF_TO_TEXTURE = 0x884E,
    LEQUAL = 0x0203, NONE = 0,
    PIXEL_PACK_BUFFER = 0x88EB, MAP_READ_BIT = 0x1, SYNC_GPU_COMMANDS_COMPLETE = 0x9117, SYNC_FLUSH_COMMANDS_BIT = 0x1,
    ALREADY_SIGNALED = 0x911A, CONDITION_SATISFIED = 0x911C,
    VENDOR = 0x1F00, RENDERER = 0x1F01, VERSION = 0x1F02, MAJOR_VERSION = 0x821B, MINOR_VERSION = 0x821C
};
}

} // namespace gf
