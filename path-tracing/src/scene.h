// 场景与 Monte Carlo 路径追踪积分器
// v0.4：PT + 光迹追踪（light tracing）分区式双向路径追踪——焦散路径（diffuse → delta → 光源）由光迹追踪采样
// v0.5：参与介质（homogeneous + heterogeneous delta tracking）、HG 相函数、方向光（太阳）、介质透过率与体积 NEE
#pragma once
#include <vector>
#include <string>
#include <cmath>
#include <cstdio>
#include "vec3.h"
#include "rng.h"
#include "ray.h"
#include "hittable.h"
#include "bsdf.h"
#include "envmap.h"
#include "volume.h"

struct Camera {
    Vec3 lookfrom, lookat, vup;
    double vfov = 40.0, aspect = 4.0 / 3.0;
    double aperture = 0.0;    // 光圈半径（0 = 针孔相机）
    double focus_dist = 0.0;  // 对焦距离（0 = 自动取 lookfrom→lookat）
    Vec3 u, v, w;
    double half_h = 0, half_w = 0;
    void init() {
        Vec3 ww = normalize(lookfrom - lookat);
        Vec3 uu = normalize(cross(vup, ww));
        Vec3 vv = cross(ww, uu);
        w = ww; u = uu; v = vv;
        double theta = vfov * M_PI / 180.0;
        half_h = std::tan(theta / 2.0);
        half_w = aspect * half_h;
        if (focus_dist <= 0.0) focus_dist = (lookat - lookfrom).length();
    }
    Ray ray(double s, double t) const {
        Vec3 dir = normalize(u * ((2.0 * s - 1.0) * half_w) + v * ((1.0 - 2.0 * t) * half_h) - w);
        if (aperture <= 0.0) return Ray(lookfrom, dir);
        // 薄透镜：在镜头圆盘上取一点，射向对焦平面上对应的点
        double cos_f = std::max(1e-6, dot(dir, -w));
        Vec3 focus_pt = lookfrom + dir * (focus_dist / cos_f);
        Vec3 d2 = random_in_unit_disk();
        Vec3 lens = lookfrom + u * (d2.x * aperture) + v * (d2.y * aperture);
        return Ray(lens, normalize(focus_pt - lens));
    }
};

// 矩形面积光源（用 Quad 表示：center ± u ± v）
struct AreaLight {
    Vec3 center{0, 2, 0}, u{0.3, 0, 0}, v{0, 0, 0.3};
    Vec3 normal{0, -1, 0};
    Vec3 emit{15, 15, 15};   // 光源辐亮度（与 MAT_LIGHT 材质保持一致）
    double area = 1.0;
    void init() {
        normal = normalize(cross(u, v));
        area = 4.0 * cross(u, v).length();
    }
    Vec3 sample_point() const {
        return center + u * (2.0 * rand01() - 1.0) + v * (2.0 * rand01() - 1.0);
    }
};

struct Scene {
    std::vector<Material> mats;
    std::vector<Sphere> spheres;
    std::vector<Plane> planes;
    std::vector<Quad> quads;
    Mesh mesh;
    bool has_mesh = false;
    AreaLight light;
    Vec3 background{0.01, 0.01, 0.02};
    int max_depth = 8;

    // ---- v0.2：环境光（程序化天空渐变；use_env=false 时退回 background 常量）----
    bool use_env = false;
    Vec3 env_horizon{0.55, 0.55, 0.58};
    Vec3 env_zenith{0.18, 0.30, 0.62};
    Vec3 env_ground{0.05, 0.05, 0.055};
    double env_intensity = 1.0;

    bool use_mis = true;   // --no-mis 可关掉 MIS 做对比
    bool has_light = true;      // 场景是否有矩形面光源（决定是否做面光源 NEE）
    EnvMap env;                 // HDR 环境贴图（valid 时启用环境重要性采样 + MIS）
    bool env_uniform = false;   // --env-uniform：环境光按均匀球面采样（对比重要性采样用）
    bool use_lt = true;         // v0.4：光迹追踪（焦散路径）；--no-lt 关闭
    bool lt_only = false;       // --lt-only：只渲染光迹追踪的焦散贡献（调试 / 可视化）

    // ---- v0.5：参与介质与方向光 ----
    VolMedium vol;              // 平板状参与介质（enabled=false 时不影响原有场景）
    bool has_sun = false;       // 方向光（平行光，delta 光源）：从 -sun_dir 方向射来，辐亮度 sun_radiance
    Vec3 sun_dir{0, -1, 0};     // 光传播方向
    Vec3 sun_radiance{1, 1, 1};

    bool hit(const Ray& r, double tmin, double tmax, HitRecord& rec) const {
        bool any = false;
        double best = tmax;
        for (auto& s : spheres) { HitRecord tmp; if (s.intersect(r, tmin, best, tmp)) { best = tmp.t; rec = tmp; any = true; } }
        for (auto& p : planes)  { HitRecord tmp; if (p.intersect(r, tmin, best, tmp)) { best = tmp.t; rec = tmp; any = true; } }
        for (auto& q : quads)   { HitRecord tmp; if (q.intersect(r, tmin, best, tmp)) { best = tmp.t; rec = tmp; any = true; } }
        if (has_mesh)           { HitRecord tmp; if (mesh.intersect(r, tmin, best, tmp)) { best = tmp.t; rec = tmp; any = true; } }
        return any;
    }
    // skip_lights=true：NEE 阴影射线用，光源面片本身不算遮挡（见 v0.1 调试记录）
    // skip_lights=false：相机连接用，光源面片和其他物体一样会遮挡
    bool occluded(const Ray& r, double tmin, double tmax, bool skip_lights = true) const {
        for (auto& s : spheres) { HitRecord tmp; if (s.intersect(r, tmin, tmax, tmp)) return true; }
        for (auto& p : planes)  { HitRecord tmp; if (p.intersect(r, tmin, tmax, tmp)) return true; }
        // 光源面片本身不算遮挡：阴影射线原点偏移 eps 后会比采样点早 eps/l.y 到达灯平面，
        // 若不跳过，t = dist - eps/l.y 恰好落在 [eps, dist-eps] 内，直接光会恒为 0。
        for (auto& q : quads)   { if (skip_lights && mats[q.mat].type == MAT_LIGHT) continue; HitRecord tmp; if (q.intersect(r, tmin, tmax, tmp)) return true; }
        if (has_mesh)           { HitRecord tmp; if (mesh.intersect(r, tmin, tmax, tmp)) return true; }
        return false;
    }

    Vec3 albedo_at(const Material& m, const Vec3& p) const {
        if (m.type == MAT_CHECKER || (m.type == MAT_ROUGH && m.use_checker)) {
            double sc = std::max(m.checker_scale, 1e-6);
            int ix = (int)std::floor(p.x / sc), iz = (int)std::floor(p.z / sc);
            return ((ix + iz) & 1) ? m.albedo2 : m.albedo;
        }
        return m.albedo;
    }

    // 程序化天空：地平线 → 天顶（上方），地平线 → 地面（下方）
    Vec3 env_radiance(const Vec3& d) const {
        double t = std::max(-1.0, std::min(1.0, d.y));
        Vec3 c;
        if (t >= 0.0) {
            double k = std::pow(t, 0.45);
            c = env_horizon * (1.0 - k) + env_zenith * k;
        } else {
            double k = std::min(1.0, -t * 4.0);
            c = env_horizon * (1.0 - k) + env_ground * k;
        }
        return c * env_intensity;
    }

    // 从 from 看向 to（to 在光源面片上）时，光源采样的立体角 pdf
    double light_pdf_solid(const Vec3& from, const Vec3& to) const {
        Vec3 d = to - from;
        double dist2 = d.length2(), dist = std::sqrt(dist2);
        if (dist < 1e-9) return 0.0;
        double cos_l = std::fabs(dot(light.normal, d / dist));
        if (cos_l < 1e-9) return 0.0;
        return (1.0 / light.area) * dist2 / cos_l;
    }

    // 材质 BSDF 统一求值（返回 f_r·cosθ_i，输出立体角 pdf）；delta 材质返回 0
    Vec3 bsdf_eval(const Material& m, const Vec3& albedo, const Vec3& n,
                   const Vec3& wo, const Vec3& wi, double& pdf) const {
        pdf = 0.0;
        if (m.type == MAT_DIFFUSE || m.type == MAT_CHECKER) return bsdf_eval_lambert(albedo, n, wo, wi, pdf);
        if (m.type == MAT_ROUGH) return bsdf_eval_rough(m, albedo, n, wo, wi, pdf);
        return Vec3(0, 0, 0);
    }

    // ================= v0.5：参与介质（体积路径追踪） =================
    // 介质透过率：均匀介质解析 exp(-σt·L)；异质介质用 ratio tracking 无偏估计
    double transmittance(const Vec3& p, const Vec3& dir, double dist) const {
        if (!vol.enabled) return 1.0;
        Ray r(p, dir);
        double t0, t1;
        if (!vol.slab_interval(r, dist, t0, t1)) return 1.0;
        if (!vol.heterogeneous) return std::exp(-vol.sigma_t_base() * (t1 - t0));
        double T = 1.0, t = t0;
        const double stm = vol.sigma_t_max();
        for (int i = 0; i < 10000; ++i) {
            double s = -std::log(1.0 - rand01()) / stm;
            if (t + s >= t1) break;
            t += s;
            T *= 1.0 - vol.sigma_t(r.at(t)) / stm;
            if (T < 1e-5) return 0.0;
        }
        return T;
    }

    // 体积路径追踪（analog 采样）：与 trace() 相同的 NEE + BSDF 采样 + MIS + 俄罗斯轮盘，
    // 区别是在介质段内按 σt 采样真实碰撞（异质用 delta tracking 虚碰撞），HG 相函数散射，
    // 所有 NEE 连到光源的线段乘以介质透过率。表面逻辑与 trace() 一致。
    Vec3 trace_vol(const Ray& r0) const {
        Ray r = r0;
        Vec3 throughput(1, 1, 1);
        Vec3 radiance(0, 0, 0);
        const double eps = 1e-4;
        bool prev_delta = true;
        double prev_pdf = 0.0;
        Vec3 prev_p(0, 0, 0);
        const double st_max = vol.sigma_t_max();

        for (int bounce = 0; bounce <= max_depth; ++bounce) {
            HitRecord rec;
            bool hit_surf = hit(r, eps, 1e30, rec);
            double t_surf = hit_surf ? rec.t : 1e30;

            // ---- 介质事件：进入边界（Fresnel 反射/折射）→ 内部碰撞或出射边界 ----
            if (vol.enabled) {
                const double veps = 1e-7;
                bool inside = vol.strictly_inside(r.o);   // 严格在介质区域内部
                double t0 = 0.0, t1 = 0.0;
                bool seg = vol.slab_interval(r, t_surf, t0, t1);
                if (!inside && seg) {
                    // 从外部到达平板边界：Fresnel 反射（回到空气）或折射进入（ior=1 时为恒等）
                    Vec3 p = r.at(t0);
                    bool refl = false; double R = 0.0;
                    Vec3 nd = slab_refract_or_reflect(r.d, 1.0, vol.ior, refl, R);
                    prev_delta = true; prev_pdf = 0.0; prev_p = p;
                    r = Ray(p + nd * veps, nd);
                    continue;
                }
                if (inside && seg) {
                    double t = 0.0;
                    bool scattered = false;
                    for (int iter = 0; iter < 100000; ++iter) {
                        double st_local = vol.heterogeneous ? st_max : vol.sigma_t_base();
                        double s = (st_local > 0.0) ? -std::log(1.0 - rand01()) / st_local : 1e30;
                        if (t + s >= t1) break;                    // 穿过介质段，无真实碰撞
                        t += s;
                        Vec3 p = r.at(t);
                        if (vol.heterogeneous && rand01() * st_max >= vol.sigma_t(p)) continue;  // 虚碰撞
                        double stp = vol.sigma_t(p), sap = vol.sigma_a_at(p);
                        if (stp <= 0.0) continue;
                        if (rand01() < sap / stp) return radiance; // 吸收
                        // HG 相函数散射
                        Vec3 wi = sample_hg_dir(r.d, vol.g);
                        double pdf_phase = hg_phase(vol.g, dot(r.d, wi));
                        // NEE：方向光（太阳，delta 光源，无需 MIS）
                        if (has_sun) {
                            Vec3 l = normalize(-sun_dir);
                            double T = transmittance(p, l, 1e30);
                            radiance += throughput * sun_radiance * (hg_phase(vol.g, dot(r.d, l)) * T);
                        }
                        // NEE：面积光
                        if (has_light) {
                            Vec3 lp = light.sample_point();
                            Vec3 toL = lp - p;
                            double d2 = toL.length2(), dist = std::sqrt(d2);
                            Vec3 l = toL / dist;
                            double cos_l = std::fabs(dot(light.normal, l));
                            if (cos_l > 1e-6 && dist > eps) {
                                double T = transmittance(p, l, dist - eps);
                                if (T > 0.0 && !occluded(Ray(p + l * eps, l), eps, dist - eps)) {
                                    double pdf_light = (1.0 / light.area) * d2 / cos_l;
                                    double pdf_p = hg_phase(vol.g, dot(r.d, l));
                                    double w = use_mis ? power_heuristic(pdf_light, pdf_p) : 1.0;
                                    radiance += throughput * light.emit * (pdf_p * T * cos_l * light.area / d2 * w);
                                }
                            }
                        }
                        // NEE：HDR 环境贴图
                        if (env.valid()) {
                            Vec3 l; double pdf_env = 0.0;
                            if (env_uniform) { l = random_unit_vector(); pdf_env = 1.0 / (4.0 * M_PI); }
                            else l = env.sample(rand01(), rand01(), pdf_env);
                            if (pdf_env > 0.0) {
                                double T = transmittance(p, l, 1e30);
                                if (T > 0.0 && !occluded(Ray(p + l * eps, l), eps, 1e30)) {
                                    double pdf_p = hg_phase(vol.g, dot(r.d, l));
                                    double w = use_mis ? power_heuristic(pdf_env, pdf_p) : 1.0;
                                    radiance += throughput * env.eval(l) * (pdf_p * T * w / pdf_env);
                                }
                            }
                        }
                        // 相函数采样继续（按相函数精确采样，权重不变）
                        prev_delta = false; prev_pdf = pdf_phase; prev_p = p;
                        r = Ray(p, wi);
                        scattered = true;
                        break;
                    }
                    if (scattered) {
                        if (bounce >= 3) {
                            double q = std::min(0.95, std::max(0.05, std::max({throughput.x, throughput.y, throughput.z})));
                            if (rand01() > q) break;
                            throughput = throughput / q;
                        }
                        continue;
                    }
                    if (t1 < t_surf) {
                        // 出射边界：Fresnel 反射（留在介质内）或折射逸出
                        Vec3 p = r.at(t1);
                        bool refl = false; double R = 0.0;
                        Vec3 nd = slab_refract_or_reflect(r.d, vol.ior, 1.0, refl, R);
                        prev_delta = true; prev_pdf = 0.0; prev_p = p;
                        r = Ray(p + nd * veps, nd);
                        continue;
                    }
                }
            }

            // ---- 未在介质内散射：表面命中或逃逸 ----
            if (!hit_surf) {
                Vec3 Le = use_env ? env_radiance(r.d) : background;
                double w = 1.0;
                if (env.valid()) {
                    Le = env.eval(r.d);
                    if (!prev_delta) {
                        if (use_mis) {
                            double pdf_env = env_uniform ? (1.0 / (4.0 * M_PI)) : env.pdf(r.d);
                            w = power_heuristic(prev_pdf, pdf_env);
                        } else {
                            w = 0.0;
                        }
                    }
                }
                radiance += throughput * Le * w;
                break;
            }
            const Material& m = mats[rec.mat];
            if (m.type == MAT_LIGHT) {
                double w = 1.0;
                if (!prev_delta) {
                    if (use_mis) {
                        double pdf_light = light_pdf_solid(prev_p, rec.p);
                        w = power_heuristic(prev_pdf, pdf_light);
                    } else {
                        w = 0.0;
                    }
                }
                radiance += throughput * m.emit * w;
                break;
            }
            Vec3 p = rec.p, n = rec.n;
            Vec3 albedo = albedo_at(m, p);
            Vec3 wo = -r.d;
            bool delta_mat = (m.type == MAT_METAL || m.type == MAT_GLASS);

            // 直接光：面积光（含介质透过率）
            if (!delta_mat && has_light) {
                Vec3 lp = light.sample_point();
                Vec3 toL = lp - p;
                double dist2 = toL.length2(), dist = std::sqrt(dist2);
                Vec3 l = toL / dist;
                double ndl = dot(n, l);
                double cos_light = std::fabs(dot(light.normal, l));
                if (ndl > 0 && cos_light > 1e-6) {
                    double T = transmittance(p + n * eps, l, dist - eps);
                    if (T > 0.0 && !occluded(Ray(p + n * eps, l), eps, dist - eps)) {
                        double pdf_light = (1.0 / light.area) * dist2 / cos_light;
                        double pdf_bsdf = 0.0;
                        Vec3 fcos = bsdf_eval(m, albedo, n, wo, l, pdf_bsdf);
                        double w = use_mis ? power_heuristic(pdf_light, pdf_bsdf) : 1.0;
                        radiance += throughput * fcos * light.emit * (w * T / pdf_light);
                    }
                }
            }
            // 直接光：方向光（太阳）
            if (!delta_mat && has_sun) {
                Vec3 l = normalize(-sun_dir);
                if (dot(n, l) > 0.0) {
                    double pdf_bsdf = 0.0;
                    Vec3 fcos = bsdf_eval(m, albedo, n, wo, l, pdf_bsdf);
                    double T = transmittance(p + n * eps, l, 1e30);
                    radiance += throughput * fcos * sun_radiance * T;
                }
            }
            // 直接光：HDR 环境贴图
            if (!delta_mat && env.valid()) {
                Vec3 l; double pdf_env = 0.0;
                if (env_uniform) { l = random_unit_vector(); pdf_env = 1.0 / (4.0 * M_PI); }
                else l = env.sample(rand01(), rand01(), pdf_env);
                double ndl = dot(n, l);
                if (ndl > 0 && pdf_env > 0) {
                    double T = transmittance(p + n * eps, l, 1e30);
                    if (T > 0.0 && !occluded(Ray(p + n * eps, l), eps, 1e30)) {
                        double pdf_bsdf = 0.0;
                        Vec3 fcos = bsdf_eval(m, albedo, n, wo, l, pdf_bsdf);
                        double w = use_mis ? power_heuristic(pdf_env, pdf_bsdf) : 1.0;
                        radiance += throughput * fcos * env.eval(l) * (w * T / pdf_env);
                    }
                }
            }

            // BSDF 采样（同 v0.4）
            BSDFSample s;
            if (m.type == MAT_DIFFUSE || m.type == MAT_CHECKER) {
                s = bsdf_sample_lambert(albedo, n);
            } else if (m.type == MAT_ROUGH) {
                s = bsdf_sample_rough(m, albedo, n, wo);
            } else if (m.type == MAT_METAL) {
                Vec3 dir = normalize(reflect(r.d, n)) + random_unit_vector() * m.fuzz;
                if (dot(dir, n) <= 0) break;
                s.dir = dir; s.weight = albedo; s.delta = true;
            } else if (m.type == MAT_GLASS) {
                double eta_ratio = rec.front ? (1.0 / m.ior) : m.ior;
                double cos_theta = std::min(dot(-r.d, n), 1.0);
                double sin_theta = std::sqrt(std::max(0.0, 1.0 - cos_theta * cos_theta));
                if (eta_ratio * sin_theta > 1.0) {
                    s.dir = reflect(r.d, n);
                } else {
                    double r0 = (1.0 - m.ior) / (1.0 + m.ior); r0 *= r0;
                    double fresnel = r0 + (1.0 - r0) * std::pow(1.0 - cos_theta, 5.0);
                    if (rand01() < fresnel) s.dir = reflect(r.d, n);
                    else s.dir = normalize(refract(r.d, n, eta_ratio));
                }
                s.weight = albedo; s.delta = true;
            } else {
                break;
            }
            if (s.weight.length2() <= 0.0) break;
            throughput = throughput * s.weight;
            prev_delta = s.delta; prev_pdf = s.pdf; prev_p = p;
            r = Ray(p + n * (dot(s.dir, n) >= 0 ? eps : -eps), s.dir);
            if (bounce >= 3) {
                double q = std::min(0.95, std::max(0.05, std::max({throughput.x, throughput.y, throughput.z})));
                if (rand01() > q) break;
                throughput = throughput / q;
            }
        }
        return radiance;
    }

    // 迭代式路径追踪：NEE + BSDF 采样，用平衡启发式做 MIS
    // v0.4：焦散路径（相机子路径含非 delta 顶点且以 delta 顶点接到光源，即 diffuse → delta → light）
    //       在这里丢弃（w = 0），交给 trace_light_path 从光源一侧采样——两者按路径类型分区，无重复计数
    Vec3 trace(const Ray& r0) const {
        if (vol.enabled) return trace_vol(r0);   // v0.5：有介质时走体积路径追踪
        Ray r = r0;
        Vec3 throughput(1, 1, 1);
        Vec3 radiance(0, 0, 0);
        const double eps = 1e-4;
        // 上一顶点状态（用于 MIS）：相机顶点视为 delta（pdf = 0）
        bool prev_delta = true;
        double prev_pdf = 0.0;
        Vec3 prev_p(0, 0, 0);
        // v0.4：路径分类状态——是否见过非 delta 顶点、第一个顶点 v1 是否 delta
        bool seen_nondelta = false;
        bool first_delta = false;

        for (int bounce = 0; bounce <= max_depth; ++bounce) {
            HitRecord rec;
            if (!hit(r, eps, 1e30, rec)) {
                Vec3 Le = use_env ? env_radiance(r.d) : background;
                double w = 1.0;
                if (env.valid()) {
                    Le = env.eval(r.d);
                    if (!prev_delta) {
                        if (use_mis) {
                            double pdf_env = env_uniform ? (1.0 / (4.0 * M_PI)) : env.pdf(r.d);
                            w = power_heuristic(prev_pdf, pdf_env);
                        } else {
                            w = 0.0;   // NEE-only：环境光已由 NEE 采样，BSDF 逃逸不再重复计入
                        }
                    } else if (use_lt && seen_nondelta && !first_delta) {
                        w = 0.0;       // 焦散路径（diffuse → delta → 环境）：交给光迹追踪
                    }
                }
                radiance += throughput * Le * w;
                break;
            }
            const Material& m = mats[rec.mat];
            if (m.type == MAT_LIGHT) {
                // BSDF 采样打到光源：非 delta 顶点按 MIS 权重计入
                // --no-mis 时退化为 v0.1 的 NEE-only：非 delta 顶点打到灯直接跳过（否则与 NEE 重复计数）
                double w = 1.0;
                if (!prev_delta) {
                    if (use_mis) {
                        double pdf_light = light_pdf_solid(prev_p, rec.p);
                        w = power_heuristic(prev_pdf, pdf_light);
                    } else {
                        w = 0.0;
                    }
                } else if (use_lt && seen_nondelta && !first_delta) {
                    w = 0.0;           // 焦散路径（diffuse → delta → light）：交给光迹追踪
                }
                radiance += throughput * m.emit * w;
                break;
            }
            Vec3 p = rec.p, n = rec.n;
            Vec3 albedo = albedo_at(m, p);
            Vec3 wo = -r.d;
            bool delta_mat = (m.type == MAT_METAL || m.type == MAT_GLASS);
            if (bounce == 0) first_delta = delta_mat;
            if (!delta_mat) seen_nondelta = true;

            // ---- 直接光：面积光上采样一点（NEE），MIS 权重 w = p_light²/(p_light²+p_bsdf²) ----
            if (!delta_mat && has_light) {
                Vec3 lp = light.sample_point();
                Vec3 toL = lp - p;
                double dist2 = toL.length2(), dist = std::sqrt(dist2);
                Vec3 l = toL / dist;
                double ndl = dot(n, l);
                double cos_light = std::fabs(dot(light.normal, l));
                if (ndl > 0 && cos_light > 1e-6 && !occluded(Ray(p + n * eps, l), eps, dist - eps)) {
                    double pdf_light = (1.0 / light.area) * dist2 / cos_light;
                    double pdf_bsdf = 0.0;
                    Vec3 fcos = bsdf_eval(m, albedo, n, wo, l, pdf_bsdf);
                    double w = use_mis ? power_heuristic(pdf_light, pdf_bsdf) : 1.0;
                    radiance += throughput * fcos * light.emit * (w / pdf_light);
                }
            }

            // ---- 环境光：HDR 贴图按亮度重要性采样（或 --env-uniform 均匀球面）+ MIS ----
            if (!delta_mat && env.valid()) {
                Vec3 l; double pdf_env = 0.0;
                if (env_uniform) { l = random_unit_vector(); pdf_env = 1.0 / (4.0 * M_PI); }
                else l = env.sample(rand01(), rand01(), pdf_env);
                double ndl = dot(n, l);
                if (ndl > 0 && pdf_env > 0 && !occluded(Ray(p + n * eps, l), eps, 1e30)) {
                    double pdf_bsdf = 0.0;
                    Vec3 fcos = bsdf_eval(m, albedo, n, wo, l, pdf_bsdf);
                    double w = use_mis ? power_heuristic(pdf_env, pdf_bsdf) : 1.0;
                    radiance += throughput * fcos * env.eval(l) * (w / pdf_env);
                }
            }

            // ---- BSDF 采样 ----
            BSDFSample s;
            if (m.type == MAT_DIFFUSE || m.type == MAT_CHECKER) {
                s = bsdf_sample_lambert(albedo, n);
            } else if (m.type == MAT_ROUGH) {
                s = bsdf_sample_rough(m, albedo, n, wo);
            } else if (m.type == MAT_METAL) {
                Vec3 dir = normalize(reflect(r.d, n)) + random_unit_vector() * m.fuzz;
                if (dot(dir, n) <= 0) break;
                s.dir = dir; s.weight = albedo; s.delta = true;
            } else if (m.type == MAT_GLASS) {
                double eta_ratio = rec.front ? (1.0 / m.ior) : m.ior;
                double cos_theta = std::min(dot(-r.d, n), 1.0);
                double sin_theta = std::sqrt(std::max(0.0, 1.0 - cos_theta * cos_theta));
                if (eta_ratio * sin_theta > 1.0) {
                    s.dir = reflect(r.d, n);
                } else {
                    double r0 = (1.0 - m.ior) / (1.0 + m.ior); r0 *= r0;
                    double fresnel = r0 + (1.0 - r0) * std::pow(1.0 - cos_theta, 5.0);
                    if (rand01() < fresnel) s.dir = reflect(r.d, n);
                    else s.dir = normalize(refract(r.d, n, eta_ratio));
                }
                s.weight = albedo; s.delta = true;
            } else {
                break;
            }
            if (s.weight.length2() <= 0.0) break;
            throughput = throughput * s.weight;
            prev_delta = s.delta; prev_pdf = s.pdf; prev_p = p;
            r = Ray(p + n * (dot(s.dir, n) >= 0 ? eps : -eps), s.dir);

            // ---- 俄罗斯轮盘（第 3 次弹射后）----
            if (bounce >= 3) {
                double q = std::min(0.95, std::max(0.05, std::max({throughput.x, throughput.y, throughput.z})));
                if (rand01() > q) break;
                throughput = throughput / q;
            }
        }
        return radiance;
    }

    // ================= v0.4：光迹追踪（light tracing）——焦散路径 =================
    // 路径分类（相机 → v1 → … → v_{k-1} → 光源）：
    //   焦散路径 = v_{k-1} 是 delta（镜面/玻璃）且路径含非 delta 顶点且 v1 非 delta
    //   → PT 丢弃（trace 中 w = 0），由这里从光源一侧生成：light → delta → … → 非 delta → 相机
    static bool is_delta(const Material& m) { return m.type == MAT_METAL || m.type == MAT_GLASS; }

    // 相机连接（针孔相机）：把光迹子路径末端顶点 v 直接连到相机
    // 推导（见 README §3.8）：像素值 = (WH/A) ∫_pixel L_i(C, ω) dω / cos³θ_cam，A = 4·half_w·half_h
    //   contribution = beta · f_r·cos_v · (W·H / A) / (cos³θ_cam · dist²)   （可见且落在画幅内时）
    void connect_to_camera(const Camera& cam, const Vec3& beta, const Vec3& p, const Vec3& n,
                           const Material& m, const Vec3& albedo, const Vec3& wo,
                           Vec3* buf, int W, int H) const {
        Vec3 d = cam.lookfrom - p;
        double dist2 = d.length2();
        if (dist2 < 1e-12) return;
        double dist = std::sqrt(dist2);
        Vec3 wi = d / dist;
        if (dot(n, wi) <= 0.0) return;
        double pdf_dummy = 0.0;
        Vec3 fcos = bsdf_eval(m, albedo, n, wo, wi, pdf_dummy);
        if (fcos.x <= 0.0 && fcos.y <= 0.0 && fcos.z <= 0.0) return;
        // 相机一侧：顶点在画幅上的投影
        Vec3 dir = (p - cam.lookfrom) / dist;      // 相机 → 顶点
        double cos_cam = -dot(dir, cam.w);         // 与相机前向（-w）的夹角余弦
        if (cos_cam <= 1e-9) return;
        double sx = 0.5 + dot(dir, cam.u) / (2.0 * cos_cam * cam.half_w);
        double ty = 0.5 - dot(dir, cam.v) / (2.0 * cos_cam * cam.half_h);
        if (sx < 0.0 || sx >= 1.0 || ty < 0.0 || ty >= 1.0) return;
        const double eps = 1e-4;
        if (occluded(Ray(p + n * eps, wi), eps, dist - eps, false)) return;
        double A = 4.0 * cam.half_w * cam.half_h;
        double w_conn = (double)W * (double)H / (A * cos_cam * cos_cam * cos_cam * dist2);
        // 重建滤波（tent，半径 2 像素，归一化 Σk = 1）：单条光迹的 splat 权重 ~1e5，
        // 直接打进单像素会变成火萤；分散到 4x4 像素后方差降 16 倍，模糊仅 ~1 像素，仍无偏
        Vec3 contrib = beta * fcos * w_conn;
        double fx = sx * W - 0.5, fy = ty * H - 0.5;      // 像素中心为整数坐标
        int i0 = (int)std::floor(fx) - 1, j0 = (int)std::floor(fy) - 1;
        for (int j = j0; j <= j0 + 3; ++j) {
            double wy = 1.0 - std::fabs(j - fy) / 2.0;
            if (wy <= 0.0 || j < 0 || j >= H) continue;
            for (int i = i0; i <= i0 + 3; ++i) {
                double wx = 1.0 - std::fabs(i - fx) / 2.0;
                if (wx <= 0.0 || i < 0 || i >= W) continue;
                buf[(size_t)j * W + i] += contrib * (wx * wy * 0.25);
            }
        }
    }

    // 追踪一条光迹子路径（每个像素样本调用一次），贡献 splat 进 buf（每线程一份；总光迹数 = W·H·spp）
    void trace_light_path(const Camera& cam, Vec3* buf, int W, int H) const {
        if (cam.aperture > 0.0) return;                 // 相机连接目前只支持针孔相机
        bool has_env = env.valid();
        if (!has_env && !has_light) return;
        const double eps = 1e-4;
        bool pick_env = has_env && (!has_light || rand01() < 0.5);
        double w_choice = (has_env && has_light) ? 2.0 : 1.0;
        Vec3 beta(0, 0, 0);
        Ray r(Vec3(0, 0, 0), Vec3(0, 0, -1));
        if (pick_env) {
            // 环境光：方向 d 按亮度重要性采样（d 指向天空，光沿 -d 传播）
            double pdf_dir = 0.0;
            Vec3 d = env.sample(rand01(), rand01(), pdf_dir);
            if (pdf_dir <= 0.0) return;
            Vec3 Le = env.eval(d);
            if (Le.length2() <= 0.0) return;
            beta = Le / pdf_dir * w_choice;
            r = Ray(d * 1e3, -d);
        } else {
            // 面积光：均匀取点 + 按余弦分布在发光法线半球上取方向
            Vec3 lp = light.sample_point();
            Vec3 wi = ONB(light.normal).local_to_world(cosine_hemisphere());
            // beta = Le·cos / (pdf_pos · pdf_dir)，pdf_pos = 1/area，pdf_dir = cos/π
            beta = light.emit * (M_PI * light.area) * w_choice;
            // 起点偏移要大于 tmin：偏移 eps 时 t = eps/cosθ 会落进 [eps, …] 重新打中灯面片自己
            r = Ray(lp + light.normal * 1e-3, wi);
        }
        HitRecord rec;
        if (!hit(r, eps, 1e30, rec)) return;
        if (mats[rec.mat].type == MAT_LIGHT) return;
        if (!is_delta(mats[rec.mat])) return;   // 光源侧第一个顶点必须是 delta，否则不是焦散路径（PT 负责）

        for (int depth = 1; depth <= max_depth; ++depth) {
            const Material& m = mats[rec.mat];
            Vec3 p = rec.p, n = rec.n;
            Vec3 wo = -r.d;
            Vec3 albedo = albedo_at(m, p);
            if (!is_delta(m)) connect_to_camera(cam, beta, p, n, m, albedo, wo, buf, W, H);
            BSDFSample s;
            if (m.type == MAT_DIFFUSE || m.type == MAT_CHECKER) {
                s = bsdf_sample_lambert(albedo, n);
            } else if (m.type == MAT_ROUGH) {
                s = bsdf_sample_rough(m, albedo, n, wo);
            } else if (m.type == MAT_METAL) {
                Vec3 dir = normalize(reflect(r.d, n)) + random_unit_vector() * m.fuzz;
                if (dot(dir, n) <= 0) break;
                s.dir = dir; s.weight = albedo; s.delta = true;
            } else if (m.type == MAT_GLASS) {
                double eta_ratio = rec.front ? (1.0 / m.ior) : m.ior;
                double cos_theta = std::min(dot(-r.d, n), 1.0);
                double sin_theta = std::sqrt(std::max(0.0, 1.0 - cos_theta * cos_theta));
                if (eta_ratio * sin_theta > 1.0) {
                    s.dir = reflect(r.d, n);
                } else {
                    double r0 = (1.0 - m.ior) / (1.0 + m.ior); r0 *= r0;
                    double fresnel = r0 + (1.0 - r0) * std::pow(1.0 - cos_theta, 5.0);
                    if (rand01() < fresnel) s.dir = reflect(r.d, n);
                    else s.dir = normalize(refract(r.d, n, eta_ratio));
                }
                s.weight = albedo; s.delta = true;
            } else {
                break;
            }
            if (s.weight.length2() <= 0.0) break;
            beta = beta * s.weight;
            // 俄罗斯轮盘（第 3 次弹射后，无偏）
            if (depth >= 3) {
                double q = std::min(0.95, std::max(0.05, std::max({beta.x, beta.y, beta.z})));
                if (rand01() > q) break;
                beta = beta / q;
            }
            r = Ray(p + n * (dot(s.dir, n) >= 0 ? eps : -eps), s.dir);
            if (!hit(r, eps, 1e30, rec)) break;
            if (mats[rec.mat].type == MAT_LIGHT) break;
        }
    }
};

inline Material make_rough(const Vec3& albedo, double roughness, double metallic = 0.0) {
    Material m;
    m.type = MAT_ROUGH;
    m.albedo = albedo;
    m.roughness = roughness;
    m.metallic = metallic;
    return m;
}

// ---------- 场景 1：Cornell box + 三个球 ----------
inline Scene build_cornell() {
    Scene sc;
    sc.mats = {
        {MAT_DIFFUSE, {0.75, 0.75, 0.75}},      // 0 白墙
        {MAT_DIFFUSE, {0.65, 0.05, 0.05}},      // 1 红墙
        {MAT_DIFFUSE, {0.12, 0.45, 0.15}},      // 2 绿墙
        {MAT_LIGHT,   {0, 0, 0}, {0, 0, 0}, {17.2, 17.2, 17.2}},   // 3 顶灯
        {MAT_DIFFUSE, {0.78, 0.78, 0.78}},      // 4 漫反射球
        {MAT_METAL,   {0.92, 0.85, 0.65}, {0, 0, 0}, {0, 0, 0}, 0.02},  // 5 金属球
        {MAT_GLASS,   {1.0, 1.0, 1.0}, {0, 0, 0}, {0, 0, 0}, 0.0, 1.5}, // 6 玻璃球
    };
    // 墙：q 为原点，u、v 为边向量（法线朝向室内）
    sc.quads.emplace_back(Vec3(-1, 0, 0),  Vec3(2, 0, 0),  Vec3(0, 0, -2), 0);   // 地面
    sc.quads.emplace_back(Vec3(-1, 2, 0),  Vec3(2, 0, 0),  Vec3(0, 0, -2), 0);   // 天花板
    sc.quads.emplace_back(Vec3(-1, 0, -2), Vec3(2, 0, 0),  Vec3(0, 2, 0), 0);    // 后墙
    sc.quads.emplace_back(Vec3(-1, 0, 0),  Vec3(0, 0, -2), Vec3(0, 2, 0), 1);    // 左墙（红）
    sc.quads.emplace_back(Vec3(1, 0, -2),  Vec3(0, 0, 2),  Vec3(0, 2, 0), 2);    // 右墙（绿）
    // 顶灯（朝下）
    sc.light.center = {0.0, 1.90, -1.0};
    sc.light.u = {0.28, 0, 0};
    sc.light.v = {0, 0, 0.28};
    sc.light.emit = {17.2, 17.2, 17.2};
    sc.light.init();
    sc.quads.emplace_back(sc.light.center - sc.light.u - sc.light.v, sc.light.u * 2, sc.light.v * 2, 3);
    // 球
    sc.spheres.emplace_back(Vec3(-0.45, 0.50, -0.95), 0.50, 4);
    sc.spheres.emplace_back(Vec3(0.48, 0.40, -0.80), 0.40, 6);
    sc.spheres.emplace_back(Vec3(-0.10, 0.28, -0.20), 0.28, 5);
    return sc;
}

// ---------- 场景 2：工作室（棋盘格地面 + CAD 网格 + 球 + 面积光） ----------
inline Scene build_studio(const std::string& objpath) {
    Scene sc;
    sc.mats = {
        {MAT_CHECKER, {0.80, 0.80, 0.80}, {0.10, 0.10, 0.10}, {0, 0, 0}, 0.0, 1.5, 0.5},  // 0 地面
        {MAT_DIFFUSE, {0.78, 0.78, 0.80}},      // 1 网格
        {MAT_METAL,   {0.92, 0.80, 0.45}, {0, 0, 0}, {0, 0, 0}, 0.03},  // 2 金属球
        {MAT_GLASS,   {1.0, 1.0, 1.0}, {0, 0, 0}, {0, 0, 0}, 0.0, 1.5},  // 3 玻璃球
        {MAT_DIFFUSE, {0.80, 0.15, 0.15}},      // 4 红球
        {MAT_LIGHT,   {0, 0, 0}, {0, 0, 0}, {50.0, 50.0, 50.0}},  // 5 面光源
    };
    sc.background = {0.01, 0.012, 0.02};
    sc.planes.emplace_back(Vec3(0, 0, 0), Vec3(0, 1, 0), 0);
    Mesh mesh = load_obj(objpath, 1.5, 1);
    if (!mesh.tris.empty()) {
        auto rot = [](Vec3& v) { double y = v.y, z = v.z; v.y = z; v.z = -y; };
        for (auto& t : mesh.tris) { rot(t.v0); rot(t.v1); rot(t.v2); rot(t.n0); rot(t.n1); rot(t.n2); }
        Vec3 mn{1e30, 1e30, 1e30}, mx{-1e30, -1e30, -1e30};
        for (auto& t : mesh.tris) { mn = vmin(mn, t.v0); mn = vmin(mn, t.v1); mn = vmin(mn, t.v2);
                                    mx = vmax(mx, t.v0); mx = vmax(mx, t.v1); mx = vmax(mx, t.v2); }
        Vec3 shift = {-(mn.x + mx.x) * 0.5, -mn.y, -(mn.z + mx.z) * 0.5};
        for (auto& t : mesh.tris) { t.v0 += shift; t.v1 += shift; t.v2 += shift; }
        mesh.build();
        sc.mesh = mesh; sc.has_mesh = true;
    }
    sc.spheres.emplace_back(Vec3(-1.35, 0.36, 0.30), 0.36, 2);
    sc.spheres.emplace_back(Vec3(1.35, 0.32, 0.20), 0.32, 3);
    sc.spheres.emplace_back(Vec3(0.1, 0.30, -1.55), 0.30, 4);
    sc.light.center = {0.0, 3.0, 0.9};
    sc.light.u = {0.6, 0, 0};
    sc.light.v = {0, 0, 0.6};
    sc.light.emit = {50.0, 50.0, 50.0};
    sc.light.init();
    sc.quads.emplace_back(sc.light.center - sc.light.u - sc.light.v, sc.light.u * 2, sc.light.v * 2, 5);
    return sc;
}

// ---------- 场景 3：材质展台（GGX 微表面 + 光滑棋盘格地面 + 天空环境光 + 面光源） ----------
inline Scene build_showcase() {
    Scene sc;
    Material floor = make_rough({0.62, 0.62, 0.64}, 0.18, 0.0);
    floor.albedo2 = {0.22, 0.22, 0.24};
    floor.use_checker = 1;
    floor.checker_scale = 0.7;
    sc.mats = {
        floor,                                      // 0 光滑棋盘格地面（GGX 电介质）
        make_rough({1.00, 0.77, 0.34}, 0.06, 1.0),  // 1 抛光金（导体）
        make_rough({0.95, 0.64, 0.54}, 0.28, 1.0),  // 2 拉丝铜（导体）
        make_rough({0.78, 0.12, 0.10}, 0.22, 0.0),  // 3 红色塑料（电介质）
        make_rough({0.10, 0.30, 0.75}, 0.10, 0.0),  // 4 蓝色高光塑料（电介质）
        make_rough({0.92, 0.92, 0.94}, 0.55, 1.0),  // 5 粗铬（导体）
        {MAT_LIGHT, {0, 0, 0}, {0, 0, 0}, {35.0, 35.0, 35.0}},  // 6 面光源
    };
    sc.use_env = true;
    sc.env_horizon = {0.30, 0.31, 0.36};
    sc.env_zenith  = {0.12, 0.20, 0.45};
    sc.env_ground  = {0.04, 0.04, 0.045};
    sc.env_intensity = 0.7;
    sc.planes.emplace_back(Vec3(0, 0, 0), Vec3(0, 1, 0), 0);
    for (int i = 0; i < 5; ++i) {
        double x = -1.72 + 0.86 * i;
        sc.spheres.emplace_back(Vec3(x, 0.40, -0.20), 0.40, 1 + i);
    }
    sc.light.center = {0.0, 3.1, 0.6};
    sc.light.u = {0.65, 0, 0};
    sc.light.v = {0, 0, 0.65};
    sc.light.emit = {35.0, 35.0, 35.0};
    sc.light.init();
    sc.quads.emplace_back(sc.light.center - sc.light.u - sc.light.v, sc.light.u * 2, sc.light.v * 2, 6);
    return sc;
}

// ---------- 场景 4：日落 HDR 环境光（无面光源；环境重要性采样 + MIS） ----------
inline Scene build_sunset(const std::string& envpath) {
    Scene sc;
    Material floor = make_rough({0.55, 0.55, 0.57}, 0.15, 0.0);
    floor.albedo2 = {0.18, 0.18, 0.20};
    floor.use_checker = 1;
    floor.checker_scale = 0.7;
    sc.mats = {
        floor,                                      // 0 光滑棋盘格地面
        make_rough({1.00, 0.77, 0.34}, 0.05, 1.0),  // 1 抛光金
        make_rough({0.95, 0.64, 0.54}, 0.25, 1.0),  // 2 拉丝铜
        make_rough({0.78, 0.12, 0.10}, 0.20, 0.0),  // 3 红色塑料
        make_rough({0.10, 0.30, 0.75}, 0.10, 0.0),  // 4 蓝色高光塑料
        make_rough({0.92, 0.92, 0.94}, 0.50, 1.0),  // 5 粗铬
    };
    sc.has_light = false;
    sc.use_env = false;
    HDRImage hdr;
    if (load_hdr(envpath, hdr)) {
        sc.env.img = std::move(hdr);
        sc.env.build();
    } else {
        std::fprintf(stderr, "[warn] 无法加载 HDR 环境贴图 %s，退回程序化天空\n", envpath.c_str());
        sc.use_env = true;
        sc.env_horizon = {1.1, 0.6, 0.3};
        sc.env_zenith  = {0.10, 0.16, 0.38};
        sc.env_ground  = {0.03, 0.025, 0.02};
    }
    sc.planes.emplace_back(Vec3(0, 0, 0), Vec3(0, 1, 0), 0);
    for (int i = 0; i < 5; ++i) {
        double x = -1.72 + 0.86 * i;
        sc.spheres.emplace_back(Vec3(x, 0.40, -0.20), 0.40, 1 + i);
    }
    return sc;
}

// ---------- 场景 5：焦散（v0.4）——平面镜把顶灯的光反射到地面 + 玻璃球折射焦散 ----------
// 典型 SDS 路径（diffuse → specular → light）：地面光斑、玻璃球周围的焦散环
inline Scene build_caustic() {
    Scene sc;
    sc.mats = {
        {MAT_DIFFUSE, {0.72, 0.72, 0.70}},      // 0 地面
        {MAT_DIFFUSE, {0.50, 0.50, 0.52}},      // 1 后墙
        {MAT_DIFFUSE, {0.60, 0.16, 0.12}},      // 2 左墙（红）
        {MAT_DIFFUSE, {0.16, 0.45, 0.20}},      // 3 右墙（绿）
        {MAT_GLASS,   {1.0, 1.0, 1.0}, {0, 0, 0}, {0, 0, 0}, 0.0, 1.5},  // 4 玻璃球
        {MAT_METAL,   {0.94, 0.94, 0.94}, {0, 0, 0}, {0, 0, 0}, 0.0},    // 5 平面镜（理想镜面）
        {MAT_DIFFUSE, {0.78, 0.14, 0.10}},      // 6 红球
        make_rough({1.00, 0.77, 0.34}, 0.08, 1.0),  // 7 抛光金
        {MAT_LIGHT,   {0, 0, 0}, {0, 0, 0}, {50.0, 50.0, 50.0}},  // 8 顶灯
    };
    sc.background = {0.005, 0.005, 0.008};
    sc.planes.emplace_back(Vec3(0, 0, 0), Vec3(0, 1, 0), 0);
    sc.quads.emplace_back(Vec3(-3.0, 0, -2.4), Vec3(6.0, 0, 0), Vec3(0, 4.5, 0), 1);   // 后墙
    sc.quads.emplace_back(Vec3(-3.0, 0, -2.4), Vec3(0, 4.5, 0), Vec3(0, 0, 7.0), 2);   // 左墙 x = -3
    sc.quads.emplace_back(Vec3( 3.0, 0, -2.4), Vec3(0, 0, 7.0), Vec3(0, 4.5, 0), 3);   // 右墙 x = +3
    sc.light.center = {-0.9, 2.2, 0.3};
    sc.light.u = {0.18, 0, 0};
    sc.light.v = {0, 0, 0.18};
    sc.light.emit = {50.0, 50.0, 50.0};
    sc.light.init();
    sc.quads.emplace_back(sc.light.center - sc.light.u - sc.light.v, sc.light.u * 2, sc.light.v * 2, 8);
    // 平面镜：法线 = normalize(normalize(L − M) + normalize(T − M))，把顶灯的光反射到地面 T 点
    Vec3 Lc = sc.light.center, M(0.0, 1.4, -0.4), T(0.5, 0.0, 0.6);
    Vec3 n = normalize(normalize(Lc - M) + normalize(T - M));
    Vec3 t1 = normalize(cross(n, Vec3(0, 1, 0)));
    Vec3 t2 = cross(n, t1);
    double hs = 0.16;   // 小镜面：地面焦散斑更集中（斑大小 ≈ 镜面尺寸 × dist(L→T)/dist(L→M)）
    sc.quads.emplace_back(M - t1 * hs - t2 * hs, t1 * (2.0 * hs), t2 * (2.0 * hs), 5);
    // 玻璃球（折射焦散）、红球、金球
    sc.spheres.emplace_back(Vec3(-0.85, 0.45, 0.75), 0.45, 4);
    sc.spheres.emplace_back(Vec3(0.0, 0.32, -0.9), 0.32, 6);
    sc.spheres.emplace_back(Vec3(1.55, 0.35, -0.6), 0.35, 7);
    return sc;
}

// ---------- 场景 6：体积验证平板（v0.5）——无几何，只有参与介质平板 + 方向光/背景 ----------
// 对应 tissue-optics-mc / MCML 的半无限或有限厚平板：y ∈ [-d, 0]，垂直入射的平行光（太阳）
inline Scene build_slab_volume(double d, double sa, double ss, double g, double ior, const std::string& blobs) {
    Scene sc;
    sc.background = {0, 0, 0};
    sc.has_light = false;
    sc.use_env = false;
    sc.has_sun = true;
    sc.sun_dir = normalize(Vec3(0, -1, 0));   // 从正上方垂直入射
    sc.sun_radiance = {1, 1, 1};
    sc.vol.enabled = true;
    sc.vol.y1 = 0.0;
    sc.vol.y0 = -d;
    sc.vol.sigma_a = sa;
    sc.vol.sigma_s = ss;
    sc.vol.g = g;
    sc.vol.ior = ior;
    if (!blobs.empty()) { sc.vol.blobs = parse_blobs(blobs); sc.vol.heterogeneous = true; }
    return sc;
}

// ---------- 场景 7：Cornell + 雾（v0.5）——体积路径追踪演示（均匀雾；--vol-blob 可加密度团块）----------
inline Scene build_fog(double sa = 0.002, double ss = 0.035, double g = 0.65) {
    Scene sc = build_cornell();
    sc.vol.enabled = true;
    sc.vol.box_limited = true;                 // 雾限定在 Cornell 房间内部，不遮挡相机
    sc.vol.x0 = -1.0; sc.vol.x1 = 1.0;
    sc.vol.z0 = -2.0; sc.vol.z1 = 0.0;
    sc.vol.y0 = 0.0;
    sc.vol.y1 = 1.88;
    sc.vol.sigma_a = sa;
    sc.vol.sigma_s = ss;
    sc.vol.g = g;
    sc.vol.ior = 1.0;
    return sc;
}
