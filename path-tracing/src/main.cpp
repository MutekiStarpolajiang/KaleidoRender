// Monte Carlo 路径追踪器（C++17 + OpenMP）
// v0.5.1：多层组织探针（--preset tissue3|skin2 / --layers）+ 线性 raw 输出（--raw-out）与可复现种子（--seed）
// v0.5：参与介质（homogeneous + heterogeneous delta tracking）+ HG 相函数 + 方向光（太阳）+ 体积 NEE / 透过率
// v0.4：PT + 光迹追踪（light tracing）分区式双向路径追踪（焦散）+ MIS + GGX（Kulla–Conty 多次散射补偿）
//       + HDR 环境贴图重要性采样 + 景深 + ACES 色调映射
// 用法: pt --scene cornell|studio|showcase|sunset|caustic|slab|fog [--mesh obj] [--env x.hdr] --width 640 --height 480 --spp 256 --out out.ppm
//       pt --probe --slab-d 0.02 --sigma-a 10 --sigma-s 90 --g 0.75 --ior 1.0 --photons 10000000 --out results/slab_matched
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <chrono>
#include <omp.h>
#include "scene.h"
#include "probe.h"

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
    // v0.5：体积介质 / 探针
    bool probe_mode = false, vol_delta = false, stats = false, no_sun = false, out_set = false;
    long long photons = 1000000;
    int n_mu = 50;
    double slab_d = 0.02, sigma_a = 10.0, sigma_s = 90.0, vol_g = 0.75, vol_ior = 1.0;
    double bg = 0.0, cam_angle = 0.0;
    bool sigma_a_set = false, sigma_s_set = false, g_set = false;
    std::string blobs;
    // v0.5.1：噪声收敛实验——原始线性 float32 输出（不曝光/不色调映射）与可复现种子
    std::string raw_out = "";
    long long seed = 1;
    bool seed_set = false;
    // v0.5.1：多层介质探针
    std::string preset = "", layers_spec = "";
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
        else if (a == "--out") { out = next(); out_set = true; }
        // ---- v0.5 ----
        else if (a == "--probe") probe_mode = true;
        else if (a == "--slab-d") slab_d = std::atof(next());
        else if (a == "--sigma-a") { sigma_a = std::atof(next()); sigma_a_set = true; }
        else if (a == "--sigma-s") { sigma_s = std::atof(next()); sigma_s_set = true; }
        else if (a == "--g") { vol_g = std::atof(next()); g_set = true; }
        else if (a == "--ior") vol_ior = std::atof(next());
        else if (a == "--vol-blob") blobs = next();
        else if (a == "--vol-delta") vol_delta = true;
        else if (a == "--bg") bg = std::atof(next());
        else if (a == "--no-sun") no_sun = true;
        else if (a == "--cam-angle") cam_angle = std::atof(next());
        else if (a == "--stats") stats = true;
        else if (a == "--photons") photons = std::strtoll(next(), nullptr, 10);
        else if (a == "--n-mu") n_mu = std::atoi(next());
        // ---- v0.5.1 ----
        else if (a == "--raw-out") raw_out = next();
        else if (a == "--seed") { seed = std::strtoll(next(), nullptr, 10); seed_set = true; }
        else if (a == "--preset") preset = next();
        else if (a == "--layers") layers_spec = next();
    }
    if (threads < 1) threads = 1;
    if (probe_mode) {
        // MCML 风格光子包探针（复用 volume.h 的介质/相函数/Fresnel 代码）
        VolMedium vol;
        vol.enabled = true; vol.y1 = 0.0; vol.y0 = -slab_d;
        vol.sigma_a = sigma_a; vol.sigma_s = sigma_s; vol.g = vol_g; vol.ior = vol_ior;
        if (!blobs.empty()) { vol.blobs = parse_blobs(blobs); vol.heterogeneous = true; }
        ProbeConfig pc;
        pc.delta = vol_delta || vol.heterogeneous; pc.photons = photons; pc.n_mu = n_mu; pc.threads = threads;
        pc.out = out_set ? out : "";
        if (!layers_spec.empty() || !preset.empty()) {
            LayeredMedium lm;
            std::string pname = preset;
            if (!layers_spec.empty()) {
                lm.layers = parse_layers(layers_spec); lm.finalize();
                if (pname.empty()) pname = "custom";
            } else if (!make_layered_preset(preset, lm)) {
                std::fprintf(stderr, "未知预设 %s（可选 tissue3 | skin2）\n", preset.c_str());
                return 1;
            }
            if (lm.layers.empty()) { std::fprintf(stderr, "无效的 --layers 定义\n"); return 1; }
            return run_probe_layered(lm, pc, pname);
        }
        return run_probe(vol, pc);
    }
    Scene sc;
    if (scene_name == "studio") sc = build_studio(mesh_path);
    else if (scene_name == "showcase") sc = build_showcase();
    else if (scene_name == "sunset") sc = build_sunset(env_path.empty() ? "../assets/sky_sunset.hdr" : env_path);
    else if (scene_name == "caustic") sc = build_caustic();
    else if (scene_name == "slab") sc = build_slab_volume(slab_d, sigma_a, sigma_s, vol_g, vol_ior, blobs);
    else if (scene_name == "fog") {
        sc = build_fog(sigma_a_set ? sigma_a : 0.002, sigma_s_set ? sigma_s : 0.035, g_set ? vol_g : 0.65);
        if (!blobs.empty()) { sc.vol.blobs = parse_blobs(blobs); sc.vol.heterogeneous = true; }
    }
    else sc = build_cornell();
    if (scene_name == "slab") {
        if (no_sun) sc.has_sun = false;
        sc.background = {bg, bg, bg};
    }
    if (vol_delta && sc.vol.enabled) sc.vol.heterogeneous = true;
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
    } else if (scene_name == "slab") {
        // 相机在平板中心正上方沿天顶角 cam_angle 观察（平板侧向无限，辐射亮度与位置无关）
        double th = cam_angle * M_PI / 180.0;
        cam.lookfrom = {3.0 * std::sin(th), 3.0 * std::cos(th), 0.0};
        cam.lookat = {0.0, 0.0, 0.0}; cam.vup = {0, 0, -1}; cam.vfov = 8.0;
    } else {
        cam.lookfrom = {0.0, 1.0, 3.4}; cam.lookat = {0.0, 1.0, 0.0}; cam.vup = {0, 1, 0}; cam.vfov = 40.0;
    }
    cam.aspect = (double)W / H;
    cam.aperture = aperture;
    cam.focus_dist = focus;
    cam.init();
    if (cam.aperture > 0.0) sc.use_lt = false;            // 相机连接目前只支持针孔相机
    if (!sc.env.valid() && !sc.has_light) sc.use_lt = false;   // 没有可采样的光源
    if (sc.vol.enabled) sc.use_lt = false;                // v0.5：光迹追踪暂不支持参与介质

    int n = std::max(1, (int)std::round(std::sqrt((double)spp)));
    int spp_actual = n * n;
    std::vector<Vec3> pt_acc((size_t)W * H, Vec3(0, 0, 0));
    std::vector<std::vector<Vec3>> lt_bufs;
    if (sc.use_lt) lt_bufs.assign(threads, std::vector<Vec3>((size_t)W * H, Vec3(0, 0, 0)));
    std::vector<unsigned char> img((size_t)W * H * 3);
    auto t0 = std::chrono::steady_clock::now();
    omp_set_num_threads(threads);
    auto render_row = [&](int y, Vec3* lbuf) {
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
    };
#pragma omp parallel
    {
        int tid = omp_get_thread_num();
        if (seed_set) seed_rng((uint64_t)seed + 0x9e3779b97f4a7c15ULL * (uint64_t)(tid + 1));   // v0.5.1：可复现种子
        Vec3* lbuf = sc.use_lt ? lt_bufs[tid].data() : nullptr;
        if (seed_set) {
            // 给定种子时用静态调度，同一 (seed, threads, 参数) 逐位可复现
#pragma omp for schedule(static)
            for (int y = 0; y < H; ++y) render_row(y, lbuf);
        } else {
#pragma omp for schedule(dynamic, 2)
            for (int y = 0; y < H; ++y) render_row(y, lbuf);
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
    if (!raw_out.empty()) {
        // v0.5.1：未曝光、未色调映射的线性 float32 RGB（行优先，W·H·3），用于方差/收敛分析
        std::vector<float> raw((size_t)W * H * 3);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                size_t i = (size_t)y * W + x;
                Vec3 acc = pt_acc[i];
                if (sc.use_lt) acc += lt_bufs[0][i] / (double)((size_t)W * H);
                acc = acc / (double)spp_actual;
                raw[i * 3 + 0] = (float)acc.x; raw[i * 3 + 1] = (float)acc.y; raw[i * 3 + 2] = (float)acc.z;
            }
        if (FILE* rf = std::fopen(raw_out.c_str(), "wb")) {
            std::fwrite(raw.data(), sizeof(float), raw.size(), rf);
            std::fclose(rf);
            std::printf("raw linear float32 -> %s (%dx%dx3)\n", raw_out.c_str(), W, H);
        } else std::fprintf(stderr, "无法写入 %s\n", raw_out.c_str());
    }
    if (stats) {
        // v0.5：中心 1/4 区域的平均线性辐射亮度（未曝光/未色调映射），用于数值对照
        int x0 = W * 3 / 8, x1 = W * 5 / 8, y0 = H * 3 / 8, y1 = H * 5 / 8;
        double sr = 0, sg = 0, sb = 0, sr2 = 0;
        long long cnt = 0;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) {
                Vec3 c = pt_acc[(size_t)y * W + x] / (double)spp_actual;
                sr += c.x; sg += c.y; sb += c.z; sr2 += c.x * c.x; ++cnt;
            }
        double mr = sr / cnt;
        double se = std::sqrt(std::max(0.0, sr2 / cnt - mr * mr) / cnt);
        std::printf("stats center_linear R=%.6f G=%.6f B=%.6f (R se=%.6f, pixels=%lld)\n",
                    mr, sg / cnt, sb / cnt, se, cnt);
    }
    FILE* f = std::fopen(out.c_str(), "wb");
    if (!f) { std::fprintf(stderr, "无法写入 %s\n", out.c_str()); return 1; }
    std::fprintf(f, "P6\n%d %d\n255\n", W, H);
    std::fwrite(img.data(), 1, img.size(), f);
    std::fclose(f);
    std::printf("scene=%s %dx%d spp=%d (%dx%d) max_depth=%d clamp=%.1f mis=%d lt=%d%s env=%s%s vol=%s aperture=%.3f exposure=%.2f tonemap=%s threads=%d time=%.2fs -> %s\n",
                scene_name.c_str(), W, H, spp_actual, n, n, max_depth, clamp_val, (int)use_mis,
                (int)sc.use_lt, sc.lt_only ? "(lt-only)" : "",
                sc.env.valid() ? "hdr" : (sc.use_env ? "sky" : "none"), env_uniform ? "(uniform)" : "",
                sc.vol.enabled ? (sc.vol.heterogeneous ? "hetero" : "homog") : "off",
                aperture, exposure, tonemap.c_str(), threads, sec, out.c_str());
    return 0;
}
