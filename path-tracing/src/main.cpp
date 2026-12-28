// Monte Carlo 路径追踪器（C++17 + OpenMP）
// v0.4：PT + 光迹追踪（light tracing）分区式双向路径追踪（焦散）+ MIS + GGX（Kulla–Conty 多次散射补偿）
//       + HDR 环境贴图重要性采样 + 景深 + ACES 色调映射
// 用法: pt --scene cornell|studio|showcase|sunset|caustic [--mesh obj] [--env x.hdr] --width 640 --height 480 --spp 256 --out out.ppm
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <chrono>
#include <omp.h>
#include "scene.h"

static double tonemap_aces(double x) {
    // Narkowicz 2015 ACES filmic 近似
    const double a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    x = std::max(0.0, x);
    double y = (x * (a * x + b)) / (x * (c * x + d) + e);
    return std::min(1.0, std::max(0.0, y));
}

int main(int argc, char** argv) {
    std::string scene_name = "cornell", mesh_path = "", out = "out.ppm", tonemap = "aces", env_path = "";
    int W = 640, H = 480, spp = 256, threads = omp_get_max_threads(), max_depth = 8;
    double clamp_val = 10.0;   // 单样本亮度上限（<=0 关闭），抑制焦散火萤
    double exposure = 1.0, aperture = 0.0, focus = 0.0;
    bool use_mis = true, env_uniform = false, use_lt = true, lt_only = false;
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
        else if (a == "--exposure") exposure = std::atof(next());
        else if (a == "--aperture") aperture = std::atof(next());
        else if (a == "--focus") focus = std::atof(next());
        else if (a == "--tonemap") tonemap = next();
        else if (a == "--no-mis") use_mis = false;
        else if (a == "--env") env_path = next();
        else if (a == "--env-uniform") env_uniform = true;
        else if (a == "--no-lt") use_lt = false;
        else if (a == "--lt-only") lt_only = true;
        else if (a == "--threads") threads = std::atoi(next());
        else if (a == "--out") out = next();
    }
    if (threads < 1) threads = 1;
    Scene sc;
    if (scene_name == "studio") sc = build_studio(mesh_path);
    else if (scene_name == "showcase") sc = build_showcase();
    else if (scene_name == "sunset") sc = build_sunset(env_path.empty() ? "../assets/sky_sunset.hdr" : env_path);
    else if (scene_name == "caustic") sc = build_caustic();
    else sc = build_cornell();
    if (scene_name != "sunset" && !env_path.empty()) {
        // 任意场景都可以用 --env 指定 HDR 环境贴图（替代背景 / 程序化天空）
        HDRImage hdr;
        if (load_hdr(env_path, hdr)) { sc.env.img = std::move(hdr); sc.env.build(); }
        else std::fprintf(stderr, "[warn] 无法加载 HDR 环境贴图 %s\n", env_path.c_str());
    }
    sc.max_depth = max_depth;
    sc.use_mis = use_mis;
    sc.env_uniform = env_uniform;
    sc.use_lt = use_lt;
    sc.lt_only = lt_only;
    Camera cam;
    if (scene_name == "studio") {
        cam.lookfrom = {0.0, 1.25, 3.6}; cam.lookat = {0.0, 0.68, 0.0}; cam.vup = {0, 1, 0}; cam.vfov = 38.0;
    } else if (scene_name == "showcase" || scene_name == "sunset") {
        cam.lookfrom = {0.0, 1.45, 5.4}; cam.lookat = {0.0, 0.62, 0.0}; cam.vup = {0, 1, 0}; cam.vfov = 33.0;
    } else if (scene_name == "caustic") {
        cam.lookfrom = {0.1, 1.35, 4.9}; cam.lookat = {0.05, 0.55, 0.0}; cam.vup = {0, 1, 0}; cam.vfov = 34.0;
    } else {
        cam.lookfrom = {0.0, 1.0, 3.4}; cam.lookat = {0.0, 1.0, 0.0}; cam.vup = {0, 1, 0}; cam.vfov = 40.0;
    }
    cam.aspect = (double)W / H;
    cam.aperture = aperture;
    cam.focus_dist = focus;
    cam.init();
    if (cam.aperture > 0.0) sc.use_lt = false;            // 相机连接目前只支持针孔相机
    if (!sc.env.valid() && !sc.has_light) sc.use_lt = false;   // 没有可采样的光源

    int n = std::max(1, (int)std::round(std::sqrt((double)spp)));
    int spp_actual = n * n;
    std::vector<Vec3> pt_acc((size_t)W * H, Vec3(0, 0, 0));
    std::vector<std::vector<Vec3>> lt_bufs;
    if (sc.use_lt) lt_bufs.assign(threads, std::vector<Vec3>((size_t)W * H, Vec3(0, 0, 0)));
    std::vector<unsigned char> img((size_t)W * H * 3);
    auto t0 = std::chrono::steady_clock::now();
    omp_set_num_threads(threads);
#pragma omp parallel for schedule(dynamic, 2)
    for (int y = 0; y < H; ++y) {
        int tid = omp_get_thread_num();
        Vec3* lbuf = sc.use_lt ? lt_bufs[tid].data() : nullptr;
        for (int x = 0; x < W; ++x) {
            Vec3 acc(0, 0, 0);
            for (int sy = 0; sy < n; ++sy) {
                for (int sx = 0; sx < n; ++sx) {
                    double u = (x + (sx + rand01()) / n) / W;
                    double v = (y + (sy + rand01()) / n) / H;
                    Ray ray = cam.ray(u, v);
                    if (!sc.lt_only) {
                        Vec3 c = sc.trace(ray);
                        // 火萤抑制：单样本亮度过高时按比例压到 clamp（保持色相）
                        // 来源：漫反射 -> 金属/玻璃 -> 光源 的焦散路径，单样本贡献可达 emit*throughput
                        double lum = 0.2126 * c.x + 0.7152 * c.y + 0.0722 * c.z;
                        if (clamp_val > 0 && lum > clamp_val) c = c * (clamp_val / lum);
                        acc += c;
                    }
                    // v0.4：每个样本同时追踪一条光迹子路径，焦散贡献 splat 进线程本地缓冲区
                    if (sc.use_lt) sc.trace_light_path(cam, lbuf, W, H);
                }
            }
            pt_acc[(size_t)y * W + x] = acc;
        }
    }
    if (sc.use_lt) {
        for (int t = 1; t < threads; ++t)
            for (size_t i = 0; i < pt_acc.size(); ++i) lt_bufs[0][i] += lt_bufs[t][i];
    }
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            size_t i = (size_t)y * W + x;
            Vec3 acc = pt_acc[i];
            // 光迹在每个像素样本里都追踪一次：总光迹数 = W·H·spp_actual，要除以 W·H
            if (sc.use_lt) acc += lt_bufs[0][i] / (double)((size_t)W * H);
            acc = acc / (double)spp_actual * exposure;
            auto tonemap_fn = [&](double c) {
                c = (tonemap == "reinhard") ? c / (1.0 + c) : tonemap_aces(c);
                c = std::pow(std::max(0.0, std::min(1.0, c)), 1.0 / 2.2);
                return (unsigned char)(c * 255.0 + 0.5);
            };
            img[i * 3 + 0] = tonemap_fn(acc.x);
            img[i * 3 + 1] = tonemap_fn(acc.y);
            img[i * 3 + 2] = tonemap_fn(acc.z);
        }
    }
    auto t1 = std::chrono::steady_clock::now();
    double sec = std::chrono::duration<double>(t1 - t0).count();
    FILE* f = std::fopen(out.c_str(), "wb");
    if (!f) { std::fprintf(stderr, "无法写入 %s\n", out.c_str()); return 1; }
    std::fprintf(f, "P6\n%d %d\n255\n", W, H);
    std::fwrite(img.data(), 1, img.size(), f);
    std::fclose(f);
    std::printf("scene=%s %dx%d spp=%d (%dx%d) max_depth=%d clamp=%.1f mis=%d lt=%d%s env=%s%s aperture=%.3f exposure=%.2f tonemap=%s threads=%d time=%.2fs -> %s\n",
                scene_name.c_str(), W, H, spp_actual, n, n, max_depth, clamp_val, (int)use_mis,
                (int)sc.use_lt, sc.lt_only ? "(lt-only)" : "",
                sc.env.valid() ? "hdr" : (sc.use_env ? "sky" : "none"), env_uniform ? "(uniform)" : "",
                aperture, exposure, tonemap.c_str(), threads, sec, out.c_str());
    return 0;
}
