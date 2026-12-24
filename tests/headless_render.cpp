// Rendu hors écran sous Linux (EGL sans surface).
// headless_render <shaders> <sortie> [lat lon vue] [relief local] [imagerie locale]
// Avec des fichiers locaux, le fond procédural est limité au niveau 7.
#include "core/Synthetic.h"
#include "render/GlobeRenderer.h"
#include <chrono>
#include <cstdio>
#include <dlfcn.h>
#include <atomic>
#include <thread>

using namespace gf;
using Proc = void* (*)(const char*);
static Proc g_get;
static void* load(const char* n) { return g_get(n); }

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    void* lib = dlopen("libEGL.so.1", RTLD_NOW);
    if (!lib) { std::puts("libEGL absente"); return 77; }
    g_get = Proc(dlsym(lib, "eglGetProcAddress"));
    auto getDisplay = reinterpret_cast<void* (*)(unsigned, void*, const intptr_t*)>(g_get("eglGetPlatformDisplay"));
    auto initialize = reinterpret_cast<unsigned (*)(void*, int*, int*)>(dlsym(lib, "eglInitialize"));
    auto bindApi = reinterpret_cast<unsigned (*)(unsigned)>(dlsym(lib, "eglBindAPI"));
    auto choose = reinterpret_cast<unsigned (*)(void*, const int*, void**, int, int*)>(dlsym(lib, "eglChooseConfig"));
    auto create = reinterpret_cast<void* (*)(void*, void*, void*, const int*)>(dlsym(lib, "eglCreateContext"));
    auto current = reinterpret_cast<unsigned (*)(void*, void*, void*, void*)>(dlsym(lib, "eglMakeCurrent"));
    void* dpy = getDisplay(0x31DD, nullptr, nullptr);
    if (!initialize(dpy, nullptr, nullptr)) { std::puts("EGL indisponible"); return 77; }
    bindApi(0x30A2);
    const int cfgA[] = {0x3040, 8, 0x3033, 0, 0x3038}, ctxA[] = {0x3098, 4, 0x30FB, 6, 0x30FD, 1, 0x3038};
    void* cfg = nullptr; int count = 0;
    choose(dpy, cfgA, &cfg, 1, &count);
    void* ctx = create(dpy, cfg, nullptr, ctxA);
    if (!ctx || !current(dpy, nullptr, nullptr, ctx)) { std::puts("Contexte OpenGL 4.6 indisponible"); return 77; }

    GlobeRenderer r;
    std::string err;
    if (!r.init(load, argv[1], err)) { std::printf("%s\n", err.c_str()); return 1; }
    std::printf("%s\n", r.deviceInfo().c_str());
    GlApi gl; gl.load(load);
    const bool useLocal = argc > 6;
    LocalLayer dem, ortho;
    if (useLocal && !dem.add(argv[6], {}, 32, 0, err)) { std::printf("%s\n", err.c_str()); return 1; }
    if (argc > 7 && !ortho.add(argv[7], {}, 8, 0, err)) { std::printf("%s\n", err.c_str()); return 1; }
    std::vector<LayerDesc> layers = {{"Relief", LayerType::Elevation, BlendMode::Normal, 0, useLocal ? 7 : 13},
                                     {"Imagerie", LayerType::Imagery, BlendMode::Normal, 0, useLocal ? 7 : 12},
                                     {"Nuit", LayerType::Imagery, BlendMode::Night, 0, 8}};
    const int demBase = layers[0].maxLevel;
    layers[0].local = dem.coverage();
    if (!ortho.empty()) {
        layers.push_back({"Ortho", LayerType::Imagery, BlendMode::Normal, 0, 0});
        layers.back().world = false;
        layers.back().local = ortho.coverage();
    }
    r.setLayers(layers);
    ReliefProcessor relief;

    const int W = 960, H = 600;
    unsigned fbo = 0, tex = 0;
    gl.CreateTextures(glc::TEXTURE_2D, 1, &tex);
    gl.TextureStorage2D(tex, 1, 0x8058, W, H);
    gl.CreateFramebuffers(1, &fbo);
    gl.NamedFramebufferTexture(fbo, glc::COLOR_ATTACHMENT0, tex, 0);

    struct Shot { const char* name; double lat, lon, range, heading, tilt, sunLat, sunLon; RenderSettings s; };
    RenderSettings base, tuned, contour, slope;
    tuned.exaggeration = 1.5f;
    contour.contours = 1.f; contour.hypsometry = 0.6f; contour.contourInterval = 200.f;
    slope.slopeOverlay = 0.75f;
    const double la = argc > 3 ? atof(argv[3]) : 20, lo = argc > 4 ? atof(argv[4]) : 10;
    const int only = argc > 5 ? atoi(argv[5]) : 0;
    const Shot shots[] = {
        {"1_orbite", la, lo, 1.7e7, 0, 0, 15, lo - 45, base},
        {"2_nuit", la, lo, 1.7e7, 0, 0, 5, lo + 115, base},
        {"3_region", la, lo, 4.0e5, 0.4, 62, la + 20, lo - 50, tuned},
        {"4_montagne", la, lo, 3.0e4, 0.9, 74, la + 10, lo - 60, tuned},
        {"5_courbes", la, lo, 4.0e4, 0, 35, la + 20, lo - 45, contour},
        {"6_pentes", la, lo, 4.0e4, 0, 35, la + 20, lo - 45, slope},
    };
    using Clock = std::chrono::steady_clock;
    auto ms = [](Clock::time_point a) { return std::chrono::duration<double, std::milli>(Clock::now() - a).count(); };
    for (const Shot& s : shots) {
        if (only && s.name[0] - '0' != only) continue;
        double tData = 0, tLoop = 0;
        Camera c;
        c.lat = s.lat * kDeg; c.lon = s.lon * kDeg; c.range = s.range; c.heading = s.heading; c.tilt = s.tilt * kDeg;
        r.settings = s.s;
        const Vec3d sun = geodeticUp(s.sunLat * kDeg, s.sunLon * kDeg);
        int loaded = 0;
        for (int it = 0; it < 60; ++it) {
            c.targetHeight = std::max(0.0, r.groundHeight(c.lat, c.lon)) * r.settings.exaggeration;
            // Petite cible et seuil réduit d'autant : même sélection de tuiles, bien plus rapide.
            r.settings.texelError = s.s.texelError / 10;
            auto t0 = Clock::now();
            r.render(fbo, W / 10, H / 10, c, sun, 10.0);
            tLoop += ms(t0);
            t0 = Clock::now();
            if (r.wanted().empty() && !r.uploadsPending()) break;
            std::vector<TileKey> todo(r.wanted().begin(), r.wanted().begin() + std::min<size_t>(48, r.wanted().size()));
            std::atomic<size_t> next{0};
            auto work = [&] {
                for (size_t i; (i = next++) < todo.size();) {
                    TilePayload p;
                    p.key = todo[i]; p.ok = true; p.width = p.height = 256;
                    if (p.key.source == 0) {
                        const TileId base = p.key.id.ancestor(std::min(p.key.id.z, demBase));
                        const auto px = syntheticTile(SyntheticKind::Elevation, base);
                        HeightStack stack;
                        stack.push(upsampleFromAncestor(HeightEncoding().decode(px.data(), 65536), 256, base, p.key.id), std::vector<float>(65536, 1.f));
                        const bool detailed = dem.heights(p.key.id, stack);
                        p.ok = (detailed || base == p.key.id) && relief.process(stack, p.key.id, p);
                        p.permanentFailure = !p.ok;
                    } else if (p.key.source == 3) {
                        p.rgba = ortho.imagery(p.key.id);
                        p.ok = !p.rgba.empty();
                        p.permanentFailure = !p.ok;
                    } else p.rgba = syntheticTile(p.key.source == 1 ? SyntheticKind::Imagery : SyntheticKind::Night, p.key.id);
                    r.submit(std::move(p));
                }
            };
            std::vector<std::thread> pool;
            for (unsigned i = 0; i < std::max(1u, std::thread::hardware_concurrency()); ++i) pool.emplace_back(work);
            for (auto& th : pool) th.join();
            loaded += int(todo.size());
            tData += ms(t0);
        }
        r.settings.texelError = s.s.texelError;
        const auto t1 = Clock::now();
        r.render(fbo, W, H, c, sun, 10.0);
        std::vector<uint8_t> px(size_t(W * H * 4));
        gl.BindFramebuffer(glc::FRAMEBUFFER, fbo);
        gl.ReadPixels(0, 0, W, H, glc::RGBA, glc::UNSIGNED_BYTE, px.data());
        std::printf("  donnees %.0f ms, chargement %.0f ms, image finale %.0f ms\n", tData, tLoop, ms(t1));
        const std::string path = std::string(argv[2]) + "/" + s.name + ".ppm";
        if (FILE* f = std::fopen(path.c_str(), "wb")) {
            std::fprintf(f, "P6\n%d %d\n255\n", W, H);
            for (int y = H - 1; y >= 0; --y)
                for (int x = 0; x < W; ++x) std::fwrite(&px[size_t(y * W + x) * 4], 1, 3, f);
            std::fclose(f);
        }
        std::printf("%-12s tuiles %d, niveau %d, chargees %d, manquantes %d, erreur GL 0x%x\n", s.name, r.stats.tiles,
                    r.stats.deepestLevel, loaded, r.stats.wanted, gl.GetError());
    }
    r.shutdown();
    std::printf("fin, erreur GL 0x%x\n", gl.GetError());
}
