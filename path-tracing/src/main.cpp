// Monte Carlo 路径追踪器（C++17 + OpenMP）
// 用法: pt --scene cornell|studio [--mesh obj] --width 640 --height 480 --spp 256 --out out.ppm
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <chrono>
#include <omp.h>
#include "scene.h"

int main(int argc, char** argv) {
    std::string scene_name = "cornell", mesh_path = "", out = "out.ppm";
    int W = 640, H = 480, spp = 256, threads = omp_get_max_threads(), max_depth = 8;
    double clamp_val = 10.0;   // 单样本亮度上限（<=0 关闭），抑制焦散火萤
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() { return (i + 1 < argc) ? argv[++i] : ""; };
        if (a == "--scene") scene_name = next();
        else if (a == "--mesh") mesh_path = next();
        else if (a == "--width") W = std::atoi(next());
        else if (a == "--height") H = std::atoi(next());
        else if (a == "--spp") spp = std::atoi(next());
        else if (a == "--max-depth") max_depth = std::atoi(next());
        else if (a == "--clamp") clamp_val = std::atof(next());
        else if (a == "--threads") threads = std::atoi(next());
        else if (a == "--out") out = next();
    }
    Scene sc = (scene_name == "studio") ? build_studio(mesh_path) : build_cornell();
    sc.max_depth = max_depth;
    Camera cam;
    if (scene_name == "studio") {
        cam.lookfrom = {0.0, 1.25, 3.6}; cam.lookat = {0.0, 0.68, 0.0}; cam.vup = {0, 1, 0}; cam.vfov = 38.0;
    } else {
        cam.lookfrom = {0.0, 1.0, 3.4}; cam.lookat = {0.0, 1.0, 0.0}; cam.vup = {0, 1, 0}; cam.vfov = 40.0;
    }
    cam.aspect = (double)W / H;
    cam.init();

    int n = std::max(1, (int)std::round(std::sqrt((double)spp)));
    std::vector<unsigned char> img((size_t)W * H * 3);
    auto t0 = std::chrono::steady_clock::now();
    omp_set_num_threads(threads);
#pragma omp parallel for schedule(dynamic, 2)
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            Vec3 acc(0, 0, 0);
            for (int sy = 0; sy < n; ++sy) {
                for (int sx = 0; sx < n; ++sx) {
                    double u = (x + (sx + rand01()) / n) / W;
                    double v = (y + (sy + rand01()) / n) / H;
                    Vec3 c = sc.trace(cam.ray(u, v));
                    // 火萤抑制：单样本亮度过高时按比例压到 clamp（保持色相）
                    // 来源：漫反射 -> 金属/玻璃 -> 光源 的焦散路径，单样本贡献可达 emit*throughput
                    double lum = 0.2126 * c.x + 0.7152 * c.y + 0.0722 * c.z;
                    if (clamp_val > 0 && lum > clamp_val) c = c * (clamp_val / lum);
                    acc += c;
                }
            }
            acc = acc / (double)(n * n) * 1.4;   // 曝光补偿
            auto tonemap = [](double c) {
                c = c / (1.0 + c);   // Reinhard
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
    std::printf("scene=%s %dx%d spp=%d (%dx%d) max_depth=%d clamp=%.1f threads=%d time=%.2fs -> %s\n",
                scene_name.c_str(), W, H, n * n, n, n, max_depth, clamp_val, threads, sec, out.c_str());
    return 0;
}
