// 微表面 BSDF（GGX + Smith + Schlick Fresnel）与 MIS 权重
// 材质模型：metallic-roughness
//   F0 = mix(0.04, albedo, metallic)，漫反射 = albedo·(1-metallic)，粗糙度 alpha = roughness²
#pragma once
#include <cmath>
#include "vec3.h"
#include "rng.h"
#include "hittable.h"

// 平衡启发式（power heuristic）：w = p² / (p² + q²)
inline double power_heuristic(double a, double b) {
    double a2 = a * a, b2 = b * b;
    return (a2 + b2 > 0.0) ? a2 / (a2 + b2) : 0.0;
}

struct BSDFSample {
    Vec3 dir{0, 0, 0};
    Vec3 weight{0, 0, 0};
    double pdf = 0.0;
    bool delta = false;
};

inline Vec3 world_to_local(const ONB& onb, const Vec3& w) {
    return {dot(w, onb.t), dot(w, onb.b), dot(w, onb.n)};
}

// ---------- GGX 微表面 ----------
// 法线分布 D(h)（alpha = roughness²）
inline double ggx_D(double alpha, double ndh) {
    double a2 = alpha * alpha;
    double d = ndh * ndh * (a2 - 1.0) + 1.0;
    return a2 / (M_PI * d * d + 1e-12);
}
// Smith 遮蔽函数 G1
inline double ggx_G1(double alpha, double ndv) {
    double a2 = alpha * alpha;
    return 2.0 * ndv / (ndv + std::sqrt(a2 + (1.0 - a2) * ndv * ndv) + 1e-12);
}
// 采样 GGX 半向量：p(h) = D(h)·(n·h)（局部系，n = +z）
inline Vec3 sample_ggx_half(double alpha, double u1, double u2) {
    double phi = 2.0 * M_PI * u1;
    double cos2 = (1.0 - u2) / (1.0 + (alpha * alpha - 1.0) * u2 + 1e-12);
    double ct = std::sqrt(std::max(0.0, std::min(1.0, cos2)));
    double st = std::sqrt(std::max(0.0, 1.0 - ct * ct));
    return {st * std::cos(phi), st * std::sin(phi), ct};
}
// Schlick Fresnel（逐通道）
inline Vec3 fresnel_schlick(const Vec3& f0, double cos_theta) {
    double m = std::max(0.0, 1.0 - cos_theta);
    double m2 = m * m;
    double f = m2 * m2 * m;
    return f0 + (Vec3(1, 1, 1) - f0) * f;
}

struct MicrofacetParams {
    double alpha;
    Vec3 f0;
    Vec3 diffuse;
};

inline MicrofacetParams mf_params(const Material& m, const Vec3& albedo) {
    MicrofacetParams p;
    double r = std::min(1.0, std::max(1e-3, m.roughness));
    p.alpha = r * r;
    double k = std::max(0.0, std::min(1.0, m.metallic));
    p.f0 = Vec3(0.04 + (albedo.x - 0.04) * k,
                0.04 + (albedo.y - 0.04) * k,
                0.04 + (albedo.z - 0.04) * k);
    p.diffuse = albedo * (1.0 - k);
    return p;
}

// ---------- Kulla–Conty 多次散射能量补偿 ----------
// 单散射 GGX（F=1）的方向反照率 E(μo, α) 与平均反照率 E_avg(α) 查找表：
// 启动时用 32×32 分层余弦采样确定性积分一次（α 取对数网格 1e-3..1，μ 取 0..1）
struct KCLut {
    static constexpr int NA = 24;
    static constexpr int NM = 32;
    double E[NA][NM];
    double Eavg[NA];
    static double alpha_of(int i) { return std::pow(10.0, -3.0 + 3.0 * (double)i / (NA - 1)); }
    static double mu_of(int j) { return (double)j / (NM - 1); }
    KCLut() {
        // 对 h ~ D(h)·(n·h) 做分层重要性采样（对尖锐镜面也稳定）：
        // E(μo) = E_h[ G1(μo)·G1(μi)·(wo·h) / (μo·(n·h)) ]，wi = reflect(wo, h)，μi ≤ 0 记 0
        const int S = 32;
        for (int i = 0; i < NA; ++i) {
            double a = alpha_of(i);
            for (int j = 0; j < NM; ++j) {
                double mu_o = mu_of(j);
                if (mu_o < 1e-6) { E[i][j] = 0.0; continue; }
                double sin_o = std::sqrt(std::max(0.0, 1.0 - mu_o * mu_o));
                Vec3 wo(sin_o, 0.0, mu_o);
                double g1o = ggx_G1(a, mu_o);
                double sum = 0.0;
                for (int sy = 0; sy < S; ++sy) {
                    for (int sx = 0; sx < S; ++sx) {
                        double u1 = (sx + 0.5) / S, u2 = (sy + 0.5) / S;
                        Vec3 h = sample_ggx_half(a, u1, u2);
                        double vdh = dot(wo, h);
                        if (vdh <= 1e-9 || h.z <= 1e-9) continue;
                        Vec3 wi = h * (2.0 * vdh) - wo;
                        if (wi.z <= 1e-9) continue;
                        sum += g1o * ggx_G1(a, wi.z) * vdh / (mu_o * h.z);
                    }
                }
                E[i][j] = std::min(1.0, sum / (double)(S * S));
            }
            double acc = 0.0;   // E_avg = 2 ∫_0^1 E(μ)·μ dμ（梯形法）
            for (int j = 0; j + 1 < NM; ++j) {
                double m0 = mu_of(j), m1 = mu_of(j + 1);
                acc += 0.5 * (E[i][j] * m0 + E[i][j + 1] * m1) * (m1 - m0);
            }
            Eavg[i] = std::min(1.0, 2.0 * acc);
        }
    }
    double lookup(double alpha, double mu) const {
        double la = std::log10(std::max(1e-3, std::min(1.0, alpha)));
        double fa = (la + 3.0) / 3.0 * (NA - 1);
        int i0 = (int)std::floor(fa); i0 = std::max(0, std::min(NA - 2, i0)); double ta = fa - i0;
        double fm = std::max(0.0, std::min(1.0, mu)) * (NM - 1);
        int j0 = (int)std::floor(fm); j0 = std::max(0, std::min(NM - 2, j0)); double tm = fm - j0;
        double e00 = E[i0][j0], e10 = E[i0 + 1][j0], e01 = E[i0][j0 + 1], e11 = E[i0 + 1][j0 + 1];
        return (e00 * (1 - ta) + e10 * ta) * (1 - tm) + (e01 * (1 - ta) + e11 * ta) * tm;
    }
    double lookup_avg(double alpha) const {
        double la = std::log10(std::max(1e-3, std::min(1.0, alpha)));
        double fa = (la + 3.0) / 3.0 * (NA - 1);
        int i0 = (int)std::floor(fa); i0 = std::max(0, std::min(NA - 2, i0)); double ta = fa - i0;
        return Eavg[i0] * (1 - ta) + Eavg[i0 + 1] * ta;
    }
};
inline const KCLut& kc_lut() { static KCLut lut; return lut; }
inline double kc_E(double alpha, double mu) { return kc_lut().lookup(alpha, mu); }
inline double kc_Eavg(double alpha) { return kc_lut().lookup_avg(alpha); }
inline double lum3(const Vec3& c) { return 0.2126 * c.x + 0.7152 * c.y + 0.0722 * c.z; }
// Kulla–Conty 多次散射项的 Fresnel 因子与 BRDF（不含 cos）
inline Vec3 kc_fms(const MicrofacetParams& p, double Eo, double Ei, double Eavg) {
    if (Eavg >= 1.0 - 1e-4) return Vec3(0, 0, 0);
    Vec3 Favg = p.f0 + (Vec3(1, 1, 1) - p.f0) * (1.0 / 21.0);   // Schlick 半球平均
    Vec3 Fms = Favg * Favg * Eavg / (Vec3(1, 1, 1) - Favg * (1.0 - Eavg));
    return Fms * ((1.0 - Eo) * (1.0 - Ei) / (M_PI * (1.0 - Eavg)));
}

// 镜面 lobe 的采样概率（按亮度分配，夹在 [0.15, 0.85]）
// ld 包含漫反射（Fresnel 调制后）与 Kulla–Conty 多次散射项的近似反照率
inline double mf_spec_prob(const MicrofacetParams& p, double ndv) {
    double lf = lum3(p.f0);
    Vec3 Fv = fresnel_schlick(p.f0, ndv);
    double ld = lum3(p.diffuse * (Vec3(1, 1, 1) - Fv));
    double Eo = kc_E(p.alpha, ndv);
    double Eavg = kc_Eavg(p.alpha);
    if (Eavg < 1.0 - 1e-4) {
        Vec3 Favg = p.f0 + (Vec3(1, 1, 1) - p.f0) * (1.0 / 21.0);
        Vec3 Fms = Favg * Favg * Eavg / (Vec3(1, 1, 1) - Favg * (1.0 - Eavg));
        ld += lum3(Fms) * (1.0 - Eo) * (1.0 - Eo) / (1.0 - Eavg);
    }
    if (ld < 1e-6) return 1.0;
    if (lf < 1e-6) return 0.0;
    return std::min(0.85, std::max(0.15, lf / (lf + ld)));
}

// 求值：返回 f_r·cosθ_i，并输出 pdf（立体角）
inline Vec3 bsdf_eval_rough(const Material& m, const Vec3& albedo, const Vec3& n,
                            const Vec3& wo, const Vec3& wi, double& pdf) {
    pdf = 0.0;
    double ndl = dot(n, wi), ndv = dot(n, wo);
    if (ndl <= 1e-6 || ndv <= 1e-6) return Vec3(0, 0, 0);
    MicrofacetParams p = mf_params(m, albedo);
    double ps = mf_spec_prob(p, ndv);
    Vec3 h = normalize(wi + wo);
    double ndh = dot(n, h), vdh = dot(wo, h);
    Vec3 F(0, 0, 0), spec(0, 0, 0);
    double pdf_spec = 0.0;
    if (ndh > 1e-6 && vdh > 1e-6) {
        double D = ggx_D(p.alpha, ndh);
        double G = ggx_G1(p.alpha, ndv) * ggx_G1(p.alpha, ndl);
        F = fresnel_schlick(p.f0, vdh);
        spec = F * (D * G / (4.0 * ndv * ndl));   // 镜面 lobe：D·G·F / (4·cosθo·cosθi)
        pdf_spec = D * ndh / (4.0 * vdh) * ps;    // 半向量 pdf 变换到 wi 的立体角
    }
    // 漫反射按 (1 - F(cosθo)) 做能量补偿（Fresnel 调制 Lambert），避免白炉反射率超过 1
    Vec3 Fv = fresnel_schlick(p.f0, ndv);
    // Kulla–Conty 多次散射补偿：补回单散射 GGX 在高粗糙度下的能量损失
    double Eo = kc_E(p.alpha, ndv), Ei = kc_E(p.alpha, ndl), Eavg = kc_Eavg(p.alpha);
    Vec3 f_ms = kc_fms(p, Eo, Ei, Eavg);
    Vec3 f = p.diffuse * (Vec3(1, 1, 1) - Fv) * (1.0 / M_PI) + f_ms + spec;
    pdf = ndl / M_PI * (1.0 - ps) + pdf_spec;
    return f * ndl;
}

// 采样：按亮度在漫反射 / 镜面 lobe 之间选择，再按 pdf 加权
inline BSDFSample bsdf_sample_rough(const Material& m, const Vec3& albedo, const Vec3& n, const Vec3& wo) {
    BSDFSample s;
    MicrofacetParams p = mf_params(m, albedo);
    ONB onb(n);
    Vec3 wo_l = world_to_local(onb, wo);
    if (wo_l.z <= 1e-6) return s;
    double ps = mf_spec_prob(p, wo_l.z);
    Vec3 wi_l;
    if (rand01() < ps) {
        Vec3 h_l = sample_ggx_half(p.alpha, rand01(), rand01());
        wi_l = h_l * (2.0 * dot(wo_l, h_l)) - wo_l;   // 关于 h 反射
    } else {
        wi_l = cosine_hemisphere();
    }
    if (wi_l.z <= 1e-6) return s;
    Vec3 wi = onb.local_to_world(wi_l);
    double pdf = 0.0;
    Vec3 fcos = bsdf_eval_rough(m, albedo, n, wo, wi, pdf);
    if (pdf <= 1e-9) return s;
    s.dir = wi;
    s.pdf = pdf;
    s.weight = fcos / pdf;
    return s;
}

// ---------- Lambert ----------
inline Vec3 bsdf_eval_lambert(const Vec3& albedo, const Vec3& n, const Vec3& wo, const Vec3& wi, double& pdf) {
    pdf = 0.0;
    double ndl = dot(n, wi), ndv = dot(n, wo);
    if (ndl <= 1e-6 || ndv <= 1e-6) return Vec3(0, 0, 0);
    pdf = ndl / M_PI;
    return albedo * (ndl / M_PI);
}

inline BSDFSample bsdf_sample_lambert(const Vec3& albedo, const Vec3& n) {
    BSDFSample s;
    Vec3 wi = ONB(n).local_to_world(cosine_hemisphere());
    double ndl = dot(n, wi);
    if (ndl <= 1e-6) return s;
    s.dir = wi;
    s.pdf = ndl / M_PI;
    s.weight = albedo;     // (albedo/π)·cos / (cos/π) = albedo
    return s;
}
