// v0.5：参与介质（平板介质 + 可选密度场）、Henyey–Greenstein 相函数、Fresnel 边界
// 物理对应组织光学里的分层浑浊介质（见 tissue-optics-mc）：σa 吸收、σs 散射、g 各向异性、n 折射率
// 参考：Wang, Jacques & Zheng, MCML (1995)；PBRT 第 11 章（delta tracking / ratio tracking）
#pragma once
#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>
#include <string>
#include <algorithm>
#include "vec3.h"
#include "rng.h"
#include "ray.h"

// Henyey–Greenstein 相函数 p(cosθ) [1/sr]，∫_{4π} p dω = 1
inline double hg_phase(double g, double cos_theta) {
    double denom = 1.0 + g * g - 2.0 * g * cos_theta;
    return (1.0 - g * g) / (4.0 * M_PI * denom * std::sqrt(denom));
}

// 采样 HG 散射角余弦（相对入射方向）；g=0 退化为各向同性
inline double sample_hg_cos(double g, double xi) {
    if (std::fabs(g) < 1e-4) return 2.0 * xi - 1.0;
    double s = (1.0 - g * g) / (1.0 - g + 2.0 * g * xi);
    double c = (1.0 + g * g - s * s) / (2.0 * g);
    return std::max(-1.0, std::min(1.0, c));
}

// 以入射方向 d 为轴、按 HG 相函数采样新的传播方向
inline Vec3 sample_hg_dir(const Vec3& d, double g) {
    double c = sample_hg_cos(g, rand01());
    double s = std::sqrt(std::max(0.0, 1.0 - c * c));
    double phi = 2.0 * M_PI * rand01();
    ONB onb(d);
    return normalize(onb.local_to_world(Vec3(s * std::cos(phi), s * std::sin(phi), c)));
}

// Fresnel 反射率（非偏振平均）。cos_i 为入射角余弦（>0），cos_t 输出透射角余弦；
// 全反射时返回 1 且 cos_t = 0。与 tissue-optics-mc 的 fresnel_reflectance 相同。
inline double fresnel_dielectric(double n1, double n2, double cos_i, double& cos_t) {
    double sin2_i = std::max(0.0, 1.0 - cos_i * cos_i);
    double eta = n1 / n2;
    double sin2_t = eta * eta * sin2_i;
    if (sin2_t >= 1.0) { cos_t = 0.0; return 1.0; }
    cos_t = std::sqrt(1.0 - sin2_t);
    double rs = (n1 * cos_i - n2 * cos_t) / (n1 * cos_i + n2 * cos_t);
    double rp = (n2 * cos_i - n1 * cos_t) / (n2 * cos_i + n1 * cos_t);
    return 0.5 * (rs * rs + rp * rp);
}

// 密度团块：density(p) = 1 + boost·(1 - |p-c|²/r²)²（球内平滑衰减到 1）
struct DensityBlob {
    Vec3 c{0, 0, 0};
    double r = 1.0;
    double boost = 1.0;
};

// 平板状参与介质：y ∈ [y0, y1]；默认 x/z 方向无限（MCML 平板），可选 box_limited 限定为长方体
struct VolMedium {
    bool enabled = false;
    double y0 = -0.02, y1 = 0.0;       // 上表面 y1，下表面 y0（y0 < y1）
    double sigma_a = 10.0, sigma_s = 90.0, g = 0.75;
    double ior = 1.0;                   // 介质折射率（外部为 1；1 = 匹配边界）
    bool heterogeneous = false;         // true：密度场 + delta tracking（否则按层均匀解析采样）
    bool box_limited = false;           // true：侧向也限定在 [x0,x1]×[z0,z1]（Fresnel 仅作用于 y 面）
    double x0 = -1.0, x1 = 1.0, z0 = -1.0, z1 = 1.0;
    std::vector<DensityBlob> blobs;

    double sigma_t_base() const { return sigma_a + sigma_s; }
    bool in_slab(const Vec3& p) const { return p.y >= y0 && p.y <= y1; }
    bool strictly_inside(const Vec3& p) const {
        if (!(p.y > y0 && p.y < y1)) return false;
        if (box_limited && !(p.x > x0 && p.x < x1 && p.z > z0 && p.z < z1)) return false;
        return true;
    }
    double density(const Vec3& p) const {
        double d = 1.0;
        for (const auto& b : blobs) {
            double q = (p - b.c).length2() / (b.r * b.r);
            if (q < 1.0) { double t = 1.0 - q; d += b.boost * t * t; }
        }
        return d;
    }
    double sigma_t(const Vec3& p) const { return in_slab(p) ? sigma_t_base() * density(p) : 0.0; }
    double sigma_a_at(const Vec3& p) const { return in_slab(p) ? sigma_a * density(p) : 0.0; }
    double sigma_t_max() const {
        double dmax = 1.0;
        for (const auto& b : blobs) dmax = std::max(dmax, 1.0 + b.boost);
        return sigma_t_base() * dmax;
    }
    static bool clip_axis(double o, double d, double lo, double hi, double& t0, double& t1) {
        if (std::fabs(d) < 1e-12) return o > lo && o < hi;
        double ta = (lo - o) / d, tb = (hi - o) / d;
        if (ta > tb) std::swap(ta, tb);
        t0 = std::max(t0, ta);
        t1 = std::min(t1, tb);
        return t1 > t0;
    }
    // 射线与介质区域相交区间 [t0, t1] ∩ [0, tmax]；无交段返回 false
    bool slab_interval(const Ray& r, double tmax, double& t0, double& t1) const {
        t0 = 0.0;
        t1 = tmax;
        if (!clip_axis(r.o.y, r.d.y, y0, y1, t0, t1)) return false;
        if (box_limited) {
            if (!clip_axis(r.o.x, r.d.x, x0, x1, t0, t1)) return false;
            if (!clip_axis(r.o.z, r.d.z, z0, z1, t0, t1)) return false;
        }
        return t1 > t0;
    }
};

// 平板边界（法线沿 y）的 Fresnel 事件：analog 采样反射或折射。返回新传播方向；reflected 输出是否反射。
inline Vec3 slab_refract_or_reflect(const Vec3& d, double n_from, double n_to, bool& reflected, double& R_out) {
    double cos_i = std::fabs(d.y);
    double cos_t = 0.0;
    double R = fresnel_dielectric(n_from, n_to, cos_i, cos_t);
    R_out = R;
    if (rand01() < R) { reflected = true; return Vec3(d.x, -d.y, d.z); }
    reflected = false;
    double eta = n_from / n_to;
    double sy = (d.y > 0.0) ? 1.0 : -1.0;
    return normalize(Vec3(d.x * eta, sy * cos_t, d.z * eta));
}

// 解析 "x,y,z,r,boost;x,y,z,r,boost" 形式的团块列表
inline std::vector<DensityBlob> parse_blobs(const std::string& spec) {
    std::vector<DensityBlob> out;
    size_t pos = 0;
    while (pos < spec.size()) {
        size_t semi = spec.find(';', pos);
        std::string item = spec.substr(pos, semi == std::string::npos ? std::string::npos : semi - pos);
        if (!item.empty()) {
            DensityBlob b;
            if (std::sscanf(item.c_str(), "%lf,%lf,%lf,%lf,%lf", &b.c.x, &b.c.y, &b.c.z, &b.r, &b.boost) == 5)
                out.push_back(b);
        }
        if (semi == std::string::npos) break;
        pos = semi + 1;
    }
    return out;
}

// ---------------------------------------------------------------------------
// v0.5.1：多层介质（分层组织平板，对应 tissue-optics-mc / MCML 的多层模型）
// 层自上而下排列；y 轴向上，顶面 y = 0，第 i 层占据 [yb[i+1], yb[i]]；
// 最后一层厚度可为 inf（半无限底层）。层间界面与外部界面统一由 probe 的 Fresnel 事件处理。
// ---------------------------------------------------------------------------
struct VolLayer {
    double d = 0.02;                     // 厚度 (cm)；inf = 半无限
    double n = 1.0;                      // 折射率
    double sigma_a = 10.0, sigma_s = 90.0, g = 0.75;
    double sigma_t() const { return sigma_a + sigma_s; }
};

struct LayeredMedium {
    std::vector<VolLayer> layers;        // 从顶到底
    double n_top = 1.0;                  // 顶面外部介质折射率
    double n_bottom = 1.0;               // 底面外部介质折射率
    std::vector<double> yb;              // 界面 y 坐标：yb[0] = 0，yb[i+1] = yb[i] − d_i；半无限底层 yb[L] = −inf

    void finalize() {
        const double ninf = -std::numeric_limits<double>::infinity();
        yb.assign(layers.size() + 1, ninf);
        yb[0] = 0.0;
        for (size_t i = 0; i < layers.size(); ++i) {
            if (std::isinf(layers[i].d)) break;
            yb[i + 1] = yb[i] - layers[i].d;
        }
    }
    double sigma_t_max() const {
        double m = 0.0;
        for (const auto& l : layers) m = std::max(m, l.sigma_t());
        return m;
    }
    double total_thickness() const {
        double t = 0.0;
        for (const auto& l : layers) t += l.d;
        return t;
    }
    bool semi_infinite() const { return !layers.empty() && std::isinf(layers.back().d); }
};

// 解析 "d,n,mua,mus,g;..." 形式的分层定义（d 可为 inf）
inline std::vector<VolLayer> parse_layers(const std::string& spec) {
    std::vector<VolLayer> out;
    size_t pos = 0;
    while (pos < spec.size()) {
        size_t semi = spec.find(';', pos);
        std::string item = spec.substr(pos, semi == std::string::npos ? std::string::npos : semi - pos);
        if (!item.empty()) {
            VolLayer l;
            if (std::sscanf(item.c_str(), "%lf,%lf,%lf,%lf,%lf", &l.d, &l.n, &l.sigma_a, &l.sigma_s, &l.g) == 5)
                out.push_back(l);
        }
        if (semi == std::string::npos) break;
        pos = semi + 1;
    }
    return out;
}

// 与 tissue-optics-mc 相同的预设：tissue3（三层皮肤组织，MCML 手册表 6.6）与 skin2（两层皮肤，表 6.7）
inline bool make_layered_preset(const std::string& name, LayeredMedium& med) {
    med = LayeredMedium();
    if (name == "tissue3") {
        med.layers = {{0.1, 1.37, 1.0, 100.0, 0.9}, {0.1, 1.37, 1.0, 10.0, 0.0}, {0.2, 1.37, 2.0, 10.0, 0.7}};
    } else if (name == "skin2") {
        med.layers = {{0.01, 1.4, 1.0, 50.0, 0.8}, {0.15, 1.4, 0.5, 100.0, 0.8}};
    } else {
        return false;
    }
    med.finalize();
    return true;
}
