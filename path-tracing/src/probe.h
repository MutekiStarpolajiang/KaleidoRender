// v0.5：MCML 风格光子包探针 —— 用同一套 VolMedium / Fresnel / HG / delta tracking 代码
// 直接对照 tissue-optics-mc 与 MCML 手册基准（Rsp, Rd, Tt, A 与角度分布 L_r(μ)）
// 权重法与渲染器的 analog 路径追踪互为独立估计器（交叉验证）
#pragma once
#include <cstdio>
#include <cmath>
#include <limits>
#include <vector>
#include <string>
#include <chrono>
#include <omp.h>
#include "volume.h"

struct ProbeConfig {
    bool delta = false;          // true：delta tracking（即使没有密度团块也强制走虚碰撞路径）
    long long photons = 1000000;
    int n_mu = 50;               // 出射方向余弦 bin 数（μ ∈ [0,1]）
    int threads = 0;
    uint64_t seed = 42;
    double w_threshold = 1e-4;
    int rr_m = 10;
    int max_steps = 200000;
    std::string out;             // 输出前缀（空 = 不写文件）
};

struct ProbeAcc {
    double rsp = 0, rd = 0, tt = 0, abs = 0, lost = 0;
    double rd2 = 0, tt2 = 0, abs2 = 0;
    std::vector<double> rd_mu, tt_mu;   // 每 μ bin 的逃逸权重（每光子）
    std::vector<double> rd_mu2, tt_mu2; // 每 μ bin 的平方和（用于标准误）
    std::vector<double> a_layer, a_layer2;  // v0.5.1：多层介质每层吸收权重（每光子）与其平方和
    long long n = 0;
};

inline void probe_trace(const VolMedium& vol, const ProbeConfig& cfg, double st_max, ProbeAcc& acc) {
    double rsp = (1.0 - vol.ior) / (1.0 + vol.ior);
    rsp *= rsp;                                   // 垂直入射镜面反射
    double w = 1.0 - rsp;
    double rd_i = 0, tt_i = 0, abs_i = 0, lost_i = 0;
    Vec3 p(0, 0, 0), u(0, -1, 0);                 // 顶面 (0,0,0) 垂直向下入射（y 轴向上）
    int steps = 0;
    const int nmu = cfg.n_mu;
    while (w > 0.0 && steps < cfg.max_steps) {
        ++steps;
        double st = cfg.delta ? st_max : vol.sigma_t_base();
        double s = (st > 0.0) ? -std::log(1.0 - rand01()) / st : 1e30;
        double dist = 1e30;
        if (u.y < -1e-12) dist = (vol.y0 - p.y) / u.y;
        else if (u.y > 1e-12) dist = (vol.y1 - p.y) / u.y;
        if (s < dist) {
            p = p + u * s;
            if (cfg.delta && rand01() * st_max >= vol.sigma_t(p)) continue;   // 虚碰撞
            double stp = vol.sigma_t(p), sap = vol.sigma_a_at(p);
            if (stp > 0.0) {
                double dw = w * (sap / stp);
                w -= dw; abs_i += dw;
            }
            if (w <= 0.0) break;
            if (w <= cfg.w_threshold) {
                if (rand01() < 1.0 / cfg.rr_m) w *= cfg.rr_m;
                else { lost_i += w; w = 0.0; break; }
            }
            u = sample_hg_dir(u, vol.g);
        } else {
            bool top = (u.y > 0.0);
            p = p + u * dist;
            p.y = top ? vol.y1 : vol.y0;
            double cos_i = std::fabs(u.y);
            double cos_t = 0.0;
            double R = fresnel_dielectric(vol.ior, 1.0, cos_i, cos_t);
            double w_esc = w * (1.0 - R);
            if (w_esc > 0.0) {
                int imu = (int)(cos_t * nmu);
                if (imu >= nmu) imu = nmu - 1;
                if (imu < 0) imu = 0;
                if (top) { rd_i += w_esc; acc.rd_mu[imu] += w_esc; acc.rd_mu2[imu] += w_esc * w_esc; }
                else     { tt_i += w_esc; acc.tt_mu[imu] += w_esc; acc.tt_mu2[imu] += w_esc * w_esc; }
            }
            w *= R;
            if (w <= 0.0) break;
            u.y = -u.y;                           // 部分反射（splitting）：反射回介质
            if (w <= cfg.w_threshold) {
                if (rand01() < 1.0 / cfg.rr_m) w *= cfg.rr_m;
                else { lost_i += w; w = 0.0; break; }
            }
        }
    }
    if (w > 0.0) { lost_i += w; w = 0.0; }
    acc.n += 1;
    acc.rsp += rsp; acc.rd += rd_i; acc.tt += tt_i; acc.abs += abs_i; acc.lost += lost_i;
    acc.rd2 += rd_i * rd_i; acc.tt2 += tt_i * tt_i; acc.abs2 += abs_i * abs_i;
}

inline int run_probe(const VolMedium& vol, const ProbeConfig& cfg) {
    const int T = cfg.threads > 0 ? cfg.threads : omp_get_max_threads();
    const int nmu = std::max(1, cfg.n_mu);
    const double st_max = vol.sigma_t_max();
    std::vector<ProbeAcc> taccs(T);
    for (auto& a : taccs) { a.rd_mu.assign(nmu, 0.0); a.tt_mu.assign(nmu, 0.0); a.rd_mu2.assign(nmu, 0.0); a.tt_mu2.assign(nmu, 0.0); }
    auto t0 = std::chrono::steady_clock::now();
    omp_set_num_threads(T);
#pragma omp parallel
    {
        int tid = omp_get_thread_num();
        seed_rng(cfg.seed + 0x9e3779b97f4a7c15ULL * (uint64_t)(tid + 1));
        ProbeAcc& acc = taccs[tid];
#pragma omp for schedule(dynamic, 2048)
        for (long long i = 0; i < cfg.photons; ++i) probe_trace(vol, cfg, st_max, acc);
    }
    auto t1 = std::chrono::steady_clock::now();
    ProbeAcc tot;
    tot.rd_mu.assign(nmu, 0.0); tot.tt_mu.assign(nmu, 0.0); tot.rd_mu2.assign(nmu, 0.0); tot.tt_mu2.assign(nmu, 0.0);
    for (const auto& a : taccs) {
        tot.n += a.n; tot.rsp += a.rsp; tot.rd += a.rd; tot.tt += a.tt; tot.abs += a.abs; tot.lost += a.lost;
        tot.rd2 += a.rd2; tot.tt2 += a.tt2; tot.abs2 += a.abs2;
        for (int i = 0; i < nmu; ++i) { tot.rd_mu[i] += a.rd_mu[i]; tot.tt_mu[i] += a.tt_mu[i]; tot.rd_mu2[i] += a.rd_mu2[i]; tot.tt_mu2[i] += a.tt_mu2[i]; }
    }
    const double N = (double)std::max(1LL, tot.n), invN = 1.0 / N;
    double rsp = tot.rsp * invN, rd = tot.rd * invN, tt = tot.tt * invN, abs = tot.abs * invN, lost = tot.lost * invN;
    auto se = [&](double s1, double s2) {
        if (tot.n < 2) return 0.0;
        double mean = s1 * invN;
        double var = std::max(0.0, (s2 - N * mean * mean) / (N - 1.0));
        return std::sqrt(var * invN);
    };
    double rd_se = se(tot.rd, tot.rd2), tt_se = se(tot.tt, tot.tt2), abs_se = se(tot.abs, tot.abs2);
    double balance = rsp + rd + tt + abs + lost;
    double sec = std::chrono::duration<double>(t1 - t0).count();
    std::printf("probe sampler=%s photons=%lld threads=%d n_mu=%d time=%.2fs\n",
                cfg.delta ? "delta" : "layer", tot.n, T, nmu, sec);
    std::printf("  Rsp=%.5f Rd=%.5f±%.5f Tt=%.5f±%.5f A=%.5f±%.5f lost=%.6f balance=%.5f\n",
                rsp, rd, rd_se, tt, tt_se, abs, abs_se, lost, balance);
    if (!cfg.out.empty()) {
        std::string fn = cfg.out + "_probe_summary.csv";
        if (FILE* f = std::fopen(fn.c_str(), "w")) {
            std::fprintf(f, "key,value\nsampler,%s\nphotons,%lld\nthreads,%d\ntime_s,%.4f\nn_mu,%d\n",
                         cfg.delta ? "delta" : "layer", tot.n, T, sec, nmu);
            std::fprintf(f, "ior,%.6f\nslab_d,%.6f\nsigma_a,%.6f\nsigma_s,%.6f\ng,%.6f\n",
                         vol.ior, vol.y1 - vol.y0, vol.sigma_a, vol.sigma_s, vol.g);
            std::fprintf(f, "rsp,%.6f\nrd,%.6f\nrd_se,%.6f\ntt,%.6f\ntt_se,%.6f\nabs,%.6f\nabs_se,%.6f\nlost,%.6f\nbalance,%.6f\n",
                         rsp, rd, rd_se, tt, tt_se, abs, abs_se, lost, balance);
            std::fclose(f);
        }
        fn = cfg.out + "_probe_mu.csv";
        if (FILE* f = std::fopen(fn.c_str(), "w")) {
            std::fprintf(f, "mu_center,rd_density,rd_density_se,tt_density,tt_density_se\n");
            const double dmu = 1.0 / nmu;
            for (int i = 0; i < nmu; ++i) {
                double mu = (i + 0.5) * dmu;
                double solid = 2.0 * M_PI * dmu;   // 每个 μ bin 对应的立体角
                std::fprintf(f, "%.6f,%.10e,%.10e,%.10e,%.10e\n", mu,
                             tot.rd_mu[i] * invN / solid, se(tot.rd_mu[i], tot.rd_mu2[i]) / solid,
                             tot.tt_mu[i] * invN / solid, se(tot.tt_mu[i], tot.tt_mu2[i]) / solid);
            }
            std::fclose(f);
        }
        std::printf("  wrote %s_{probe_summary,probe_mu}.csv\n", cfg.out.c_str());
    }
    return 0;
}

// v0.5.1：多层介质光子包追踪 —— 与 tissue-optics-mc 的 trace_photon 逐行对应（y 轴向上，顶面 y=0）
// 外部界面（顶/底）用 splitting：透射部分 (1−R)·w 逃逸并计入 Rd/Tt，反射部分 R·w 继续；
// 层间界面用 MCML 的全或无抽样：以概率 R 镜面反射（权重不变），否则按 Snell 折射进入相邻层（权重不变）。
inline void probe_trace_layered(const LayeredMedium& med, const ProbeConfig& cfg, double st_max, ProbeAcc& acc) {
    const int L = (int)med.layers.size();
    const VolLayer& l0 = med.layers[0];
    double rsp = (med.n_top - l0.n) / (med.n_top + l0.n);
    rsp *= rsp;                                   // 垂直入射的镜面反射
    double w = 1.0 - rsp;
    double rd_i = 0, tt_i = 0, abs_i = 0, lost_i = 0;
    std::vector<double> a_lay(L, 0.0);            // 本光子在各层的吸收权重（用于逐光子平方和）
    const double INF = std::numeric_limits<double>::infinity();
    Vec3 p(0, 0, 0), u(0, -1, 0);                 // 顶面 (0,0,0) 垂直向下入射（y 轴向上）
    int layer = 0;
    int steps = 0;
    const int nmu = cfg.n_mu;
    while (w > 0.0 && steps < cfg.max_steps) {
        ++steps;
        const VolLayer& lay = med.layers[layer];
        const double mu_t = lay.sigma_t();
        double s;
        if (cfg.delta) s = (st_max > 0.0) ? -std::log(1.0 - rand01()) / st_max : INF;
        else           s = (mu_t > 0.0) ? -std::log(1.0 - rand01()) / mu_t : INF;

        // 到最近的 y 界面（沿当前方向）的距离
        double dist = INF;
        if (u.y < -1e-12) {
            const double yb = med.yb[layer + 1];
            if (!std::isinf(yb)) dist = (yb - p.y) / u.y;
        } else if (u.y > 1e-12) {
            dist = (med.yb[layer] - p.y) / u.y;
        }
        if (std::isinf(s) && std::isinf(dist)) { lost_i += w; w = 0.0; break; }

        if (s < dist) {
            p = p + u * s;
            if (cfg.delta && rand01() * st_max >= mu_t) continue;   // 虚碰撞
            if (mu_t > 0.0) {
                const double dw = w * (lay.sigma_a / mu_t);
                if (dw > 0.0) {
                    w -= dw; abs_i += dw;
                    a_lay[layer] += dw;
                }
            }
            if (w <= 0.0) break;
            if (w <= cfg.w_threshold) {
                if (rand01() < 1.0 / cfg.rr_m) w *= cfg.rr_m;
                else { lost_i += w; w = 0.0; break; }
            }
            u = sample_hg_dir(u, lay.g);
        } else {
            p = p + u * dist;
            const bool down = (u.y < 0.0);
            p.y = down ? med.yb[layer + 1] : med.yb[layer];
            if (down && layer == L - 1) {
                // 底面出射：部分反射（splitting）
                double cos_t = 0.0;
                const double R = fresnel_dielectric(lay.n, med.n_bottom, -u.y, cos_t);
                const double w_esc = w * (1.0 - R);
                if (w_esc > 0.0) {
                    tt_i += w_esc;
                    int imu = (int)(cos_t * nmu); if (imu >= nmu) imu = nmu - 1; if (imu < 0) imu = 0;
                    acc.tt_mu[imu] += w_esc; acc.tt_mu2[imu] += w_esc * w_esc;
                }
                w *= R;
                if (w <= 0.0) { w = 0.0; break; }
                u.y = -u.y;
            } else if (!down && layer == 0) {
                // 顶面出射（漫反射）：部分反射（splitting）
                double cos_t = 0.0;
                const double R = fresnel_dielectric(lay.n, med.n_top, u.y, cos_t);
                const double w_esc = w * (1.0 - R);
                if (w_esc > 0.0) {
                    rd_i += w_esc;
                    int imu = (int)(cos_t * nmu); if (imu >= nmu) imu = nmu - 1; if (imu < 0) imu = 0;
                    acc.rd_mu[imu] += w_esc; acc.rd_mu2[imu] += w_esc * w_esc;
                }
                w *= R;
                if (w <= 0.0) { w = 0.0; break; }
                u.y = -u.y;
            } else {
                // 层间界面：全或无（MCML）
                const int next = down ? layer + 1 : layer - 1;
                double cos_t = 0.0;
                const double cos_i = down ? -u.y : u.y;
                const double R = fresnel_dielectric(lay.n, med.layers[next].n, cos_i, cos_t);
                if (rand01() < R) {
                    u.y = -u.y;
                } else {
                    const double eta = lay.n / med.layers[next].n;
                    u.x *= eta; u.z *= eta;
                    u.y = down ? -cos_t : cos_t;
                    u = normalize(u);
                    layer = next;
                }
            }
            if (w > 0.0 && w <= cfg.w_threshold) {
                if (rand01() < 1.0 / cfg.rr_m) w *= cfg.rr_m;
                else { lost_i += w; w = 0.0; break; }
            }
        }
    }
    if (w > 0.0) { lost_i += w; w = 0.0; }
    acc.n += 1;
    acc.rsp += rsp; acc.rd += rd_i; acc.tt += tt_i; acc.abs += abs_i; acc.lost += lost_i;
    acc.rd2 += rd_i * rd_i; acc.tt2 += tt_i * tt_i; acc.abs2 += abs_i * abs_i;
    for (int j = 0; j < L; ++j) { acc.a_layer[j] += a_lay[j]; acc.a_layer2[j] += a_lay[j] * a_lay[j]; }
}

inline int run_probe_layered(const LayeredMedium& med, const ProbeConfig& cfg, const std::string& preset_name) {
    const int L = (int)med.layers.size();
    const int T = cfg.threads > 0 ? cfg.threads : omp_get_max_threads();
    const int nmu = std::max(1, cfg.n_mu);
    const double st_max = med.sigma_t_max();
    std::vector<ProbeAcc> taccs(T);
    for (auto& a : taccs) {
        a.rd_mu.assign(nmu, 0.0); a.tt_mu.assign(nmu, 0.0);
        a.rd_mu2.assign(nmu, 0.0); a.tt_mu2.assign(nmu, 0.0);
        a.a_layer.assign(L, 0.0); a.a_layer2.assign(L, 0.0);
    }
    auto t0 = std::chrono::steady_clock::now();
    omp_set_num_threads(T);
#pragma omp parallel
    {
        int tid = omp_get_thread_num();
        seed_rng(cfg.seed + 0x9e3779b97f4a7c15ULL * (uint64_t)(tid + 1));
        ProbeAcc& acc = taccs[tid];
#pragma omp for schedule(dynamic, 2048)
        for (long long i = 0; i < cfg.photons; ++i) probe_trace_layered(med, cfg, st_max, acc);
    }
    auto t1 = std::chrono::steady_clock::now();
    ProbeAcc tot;
    tot.rd_mu.assign(nmu, 0.0); tot.tt_mu.assign(nmu, 0.0);
    tot.rd_mu2.assign(nmu, 0.0); tot.tt_mu2.assign(nmu, 0.0);
    tot.a_layer.assign(L, 0.0); tot.a_layer2.assign(L, 0.0);
    for (const auto& a : taccs) {
        tot.n += a.n; tot.rsp += a.rsp; tot.rd += a.rd; tot.tt += a.tt; tot.abs += a.abs; tot.lost += a.lost;
        tot.rd2 += a.rd2; tot.tt2 += a.tt2; tot.abs2 += a.abs2;
        for (int i = 0; i < nmu; ++i) { tot.rd_mu[i] += a.rd_mu[i]; tot.tt_mu[i] += a.tt_mu[i]; tot.rd_mu2[i] += a.rd_mu2[i]; tot.tt_mu2[i] += a.tt_mu2[i]; }
        for (int i = 0; i < L; ++i) { tot.a_layer[i] += a.a_layer[i]; tot.a_layer2[i] += a.a_layer2[i]; }
    }
    const double N = (double)std::max(1LL, tot.n), invN = 1.0 / N;
    double rsp = tot.rsp * invN, rd = tot.rd * invN, tt = tot.tt * invN, abs = tot.abs * invN, lost = tot.lost * invN;
    auto se = [&](double s1, double s2) {
        if (tot.n < 2) return 0.0;
        double mean = s1 * invN;
        double var = std::max(0.0, (s2 - N * mean * mean) / (N - 1.0));
        return std::sqrt(var * invN);
    };
    double rd_se = se(tot.rd, tot.rd2), tt_se = se(tot.tt, tot.tt2), abs_se = se(tot.abs, tot.abs2);
    double balance = rsp + rd + tt + abs + lost;
    double sec = std::chrono::duration<double>(t1 - t0).count();
    std::printf("probe layered=%s layers=%d sampler=%s photons=%lld threads=%d n_mu=%d time=%.2fs\n",
                preset_name.c_str(), L, cfg.delta ? "delta" : "layer", tot.n, T, nmu, sec);
    std::printf("  Rsp=%.5f Rd=%.5f±%.5f Tt=%.5f±%.5f A=%.5f±%.5f lost=%.6f balance=%.5f\n",
                rsp, rd, rd_se, tt, tt_se, abs, abs_se, lost, balance);
    for (int i = 0; i < L; ++i)
        std::printf("  layer %d: A=%.5f±%.5f\n", i, tot.a_layer[i] * invN, se(tot.a_layer[i], tot.a_layer2[i]));
    if (!cfg.out.empty()) {
        std::string fn = cfg.out + "_probe_summary.csv";
        if (FILE* f = std::fopen(fn.c_str(), "w")) {
            std::fprintf(f, "key,value\nsampler,%s\npreset,%s\nphotons,%lld\nthreads,%d\ntime_s,%.4f\nn_mu,%d\nn_layers,%d\n",
                         cfg.delta ? "delta" : "layer", preset_name.c_str(), tot.n, T, sec, nmu, L);
            std::fprintf(f, "n_top,%.6f\nn_bottom,%.6f\nior,%.6f\nslab_d,%.6f\nsigma_a,%.6f\nsigma_s,%.6f\ng,%.6f\n",
                         med.n_top, med.n_bottom, med.layers[0].n, med.total_thickness(),
                         med.layers[0].sigma_a, med.layers[0].sigma_s, med.layers[0].g);
            std::fprintf(f, "rsp,%.6f\nrd,%.6f\nrd_se,%.6f\ntt,%.6f\ntt_se,%.6f\nabs,%.6f\nabs_se,%.6f\nlost,%.6f\nbalance,%.6f\n",
                         rsp, rd, rd_se, tt, tt_se, abs, abs_se, lost, balance);
            std::fclose(f);
        }
        fn = cfg.out + "_probe_mu.csv";
        if (FILE* f = std::fopen(fn.c_str(), "w")) {
            std::fprintf(f, "mu_center,rd_density,rd_density_se,tt_density,tt_density_se\n");
            const double dmu = 1.0 / nmu;
            for (int i = 0; i < nmu; ++i) {
                double mu = (i + 0.5) * dmu;
                double solid = 2.0 * M_PI * dmu;
                std::fprintf(f, "%.6f,%.10e,%.10e,%.10e,%.10e\n", mu,
                             tot.rd_mu[i] * invN / solid, se(tot.rd_mu[i], tot.rd_mu2[i]) / solid,
                             tot.tt_mu[i] * invN / solid, se(tot.tt_mu[i], tot.tt_mu2[i]) / solid);
            }
            std::fclose(f);
        }
        fn = cfg.out + "_probe_layers.csv";
        if (FILE* f = std::fopen(fn.c_str(), "w")) {
            std::fprintf(f, "layer,d,n,sigma_a,sigma_s,g,abs,abs_se\n");
            for (int i = 0; i < L; ++i) {
                const VolLayer& l = med.layers[i];
                std::fprintf(f, "%d,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f\n", i, l.d, l.n, l.sigma_a, l.sigma_s, l.g,
                             tot.a_layer[i] * invN, se(tot.a_layer[i], tot.a_layer2[i]));
            }
            std::fclose(f);
        }
        std::printf("  wrote %s_{probe_summary,probe_mu,probe_layers}.csv\n", cfg.out.c_str());
    }
    return 0;
}
