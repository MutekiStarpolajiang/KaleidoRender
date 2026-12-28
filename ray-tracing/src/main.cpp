// Whitted 风格光线追踪器（C++17 + OpenMP）
// 用法: rt --scene classic|mesh [--mesh obj] --width 800 --height 600 --spp 16 --out out.ppm
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <chrono>
#include <omp.h>
#include "scene.h"

int main(int argc, char** argv) {
    std::string scene_name = "classic", mesh_path = "", out = "out.ppm";
    int W = 800, H = 600, spp = 16, threads = omp_get_max_threads();
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() { return (i + 1 < argc) ? argv[++i] : ""; };
        if (a == "--scene") scene_name = next();
        else if (a == "--mesh") mesh_path = next();
        else if (a == "--width") W = std::atoi(next());
        else if (a == "--height") H = std::atoi(next());
        else if (a == "--spp") spp = std::atoi(next());
        else if (a == "--threads") threads = std::atoi(next());
        else if (a == "--out") out = next();
    }
    Scene sc = (scene_name == "mesh") ? build_mesh(mesh_path) : build_classic();
    Camera cam;
    if (scene_name == "mesh") {
        cam.lookfrom = {0.0, 1.25, 3.6}; cam.lookat = {0.0, 0.68, 0.0}; cam.vup = {0, 1, 0};
        cam.vfov = 38.0;
    } else {
        cam.lookfrom = {0.0, 1.5, 4.6}; cam.lookat = {0.0, 0.55, 0.0}; cam.vup = {0, 1, 0};
        cam.vfov = 35.0;
    }
    cam.aspect = (double)W / H;
    cam.init();

    int n = std::max(1, (int)std::round(std::sqrt((double)spp)));  // 每像素 n×n 分层采样
    std::vector<unsigned char> img((size_t)W * H * 3);
    auto t0 = std::chrono::steady_clock::now();
    omp_set_num_threads(threads);
#pragma omp parallel for schedule(dynamic, 4)
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            Vec3 acc(0, 0, 0);
            for (int sy = 0; sy < n; ++sy) {
                for (int sx = 0; sx < n; ++sx) {
                    double u = (x + (sx + rand01()) / n) / W;
                    double v = (y + (sy + rand01()) / n) / H;
                    acc += sc.trace(cam.ray(u, v), 0);
                }
            }
            acc = acc / (double)(n * n);
            // 色调映射：Reinhard + gamma 2.2
            auto tonemap = [](double c) {
                c = c / (1.0 + c);
                c = std::pow(std::max(0.0, std::min(1.0, c)), 1.0 / 2.2);
                return (unsigned char)(c * 255.0 + 0.5);
            };
            size_t idx = ((size_t)y * W + x) * 3;
            img[idx + 0] = tonemap(acc.x);
            img[idx + 1] = tonemap(acc.y);
            img[idx + 2] = tonemap(acc.z);
        }
    }
    auto t1 = std::chrono::steady_clock::now();
    double sec = std::chrono::duration<double>(t1 - t0).count();

    FILE* f = std::fopen(out.c_str(), "wb");
    if (!f) { std::fprintf(stderr, "无法写入 %s\n", out.c_str()); return 1; }
    std::fprintf(f, "P6\n%d %d\n255\n", W, H);
    std::fwrite(img.data(), 1, img.size(), f);
    std::fclose(f);
    std::printf("scene=%s %dx%d spp=%d (%dx%d) threads=%d time=%.2fs -> %s\n",
                scene_name.c_str(), W, H, n * n, n, n, threads, sec, out.c_str());
    return 0;
}
