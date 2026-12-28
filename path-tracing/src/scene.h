// 场景与 Monte Carlo 路径追踪积分器
// v0.2：MIS（光源采样 + BSDF 采样平衡启发式）、GGX 微表面材质、程序化环境光、薄透镜景深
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

    bool hit(const Ray& r, double tmin, double tmax, HitRecord& rec) const {
        bool any = false;
        double best = tmax;
        for (auto& s : spheres) { HitRecord tmp; if (s.intersect(r, tmin, best, tmp)) { best = tmp.t; rec = tmp; any = true; } }
        for (auto& p : planes)  { HitRecord tmp; if (p.intersect(r, tmin, best, tmp)) { best = tmp.t; rec = tmp; any = true; } }
        for (auto& q : quads)   { HitRecord tmp; if (q.intersect(r, tmin, best, tmp)) { best = tmp.t; rec = tmp; any = true; } }
        if (has_mesh)           { HitRecord tmp; if (mesh.intersect(r, tmin, best, tmp)) { best = tmp.t; rec = tmp; any = true; } }
        return any;
    }
    bool occluded(const Ray& r, double tmin, double tmax) const {
        for (auto& s : spheres) { HitRecord tmp; if (s.intersect(r, tmin, tmax, tmp)) return true; }
        for (auto& p : planes)  { HitRecord tmp; if (p.intersect(r, tmin, tmax, tmp)) return true; }
        // 光源面片本身不算遮挡：阴影射线原点偏移 eps 后会比采样点早 eps/l.y 到达灯平面，
        // 若不跳过，t = dist - eps/l.y 恰好落在 [eps, dist-eps] 内，直接光会恒为 0。
        for (auto& q : quads)   { if (mats[q.mat].type == MAT_LIGHT) continue; HitRecord tmp; if (q.intersect(r, tmin, tmax, tmp)) return true; }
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

    // 迭代式路径追踪：NEE + BSDF 采样，用平衡启发式做 MIS
    Vec3 trace(const Ray& r0) const {
        Ray r = r0;
        Vec3 throughput(1, 1, 1);
        Vec3 radiance(0, 0, 0);
        const double eps = 1e-4;
        // 上一顶点状态（用于 MIS）：相机顶点视为 delta（pdf = 0）
        bool prev_delta = true;
        double prev_pdf = 0.0;
        Vec3 prev_p(0, 0, 0);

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
                }
                radiance += throughput * m.emit * w;
                break;
            }
            Vec3 p = rec.p, n = rec.n;
            Vec3 albedo = albedo_at(m, p);
            Vec3 wo = -r.d;
            bool delta_mat = (m.type == MAT_METAL || m.type == MAT_GLASS);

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
