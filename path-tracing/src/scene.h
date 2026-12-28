// 场景与 Monte Carlo 路径追踪积分器（NEE + 余弦采样 + 俄罗斯轮盘）
#pragma once
#include <vector>
#include <string>
#include <cmath>
#include "vec3.h"
#include "rng.h"
#include "ray.h"
#include "hittable.h"

struct Camera {
    Vec3 lookfrom, lookat, vup;
    double vfov = 40.0, aspect = 4.0 / 3.0;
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
    }
    Ray ray(double s, double t) const {
        Vec3 dir = normalize(u * ((2.0 * s - 1.0) * half_w) + v * ((1.0 - 2.0 * t) * half_h) - w);
        return Ray(lookfrom, dir);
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
        if (m.type == MAT_CHECKER) {
            double sc = std::max(m.checker_scale, 1e-6);
            int ix = (int)std::floor(p.x / sc), iz = (int)std::floor(p.z / sc);
            return ((ix + iz) & 1) ? m.albedo2 : m.albedo;
        }
        return m.albedo;
    }

    // 迭代式路径追踪：throughput 累积，直接光用 NEE，间接光用 BSDF 采样
    Vec3 trace(const Ray& r0) const {
        Ray r = r0;
        Vec3 throughput(1, 1, 1);
        Vec3 radiance(0, 0, 0);
        const double eps = 1e-4;
        // 上一跳是否为镜面/玻璃：决定打到灯时是否计入发光。
        // 漫反射顶点已经用 NEE 采过直接光，BSDF 采样再打到灯要跳过，否则重复计算并产生大量 firefly。
        bool last_specular = true;

        for (int bounce = 0; bounce <= max_depth; ++bounce) {
            HitRecord rec;
            if (!hit(r, eps, 1e30, rec)) {
                radiance += throughput * background;
                break;
            }
            const Material& m = mats[rec.mat];
            if (m.type == MAT_LIGHT) {
                if (bounce == 0 || last_specular) radiance += throughput * m.emit;
                break;
            }
            Vec3 p = rec.p, n = rec.n;
            Vec3 albedo = albedo_at(m, p);

            if (m.type == MAT_DIFFUSE || m.type == MAT_CHECKER) {
                // ---- 直接光：在面积光上采样一个点（NEE）----
                Vec3 lp = light.sample_point();
                Vec3 toL = lp - p;
                double dist2 = toL.length2();
                double dist = std::sqrt(dist2);
                Vec3 l = toL / dist;
                double ndl = dot(n, l);
                double cos_light = std::fabs(dot(light.normal, l));
                if (ndl > 0 && cos_light > 1e-6 && !occluded(Ray(p + n * eps, l), eps, dist - eps)) {
                    double pdf_area = 1.0 / light.area;
                    double pdf_solid = pdf_area * dist2 / cos_light;   // 面积 pdf → 立体角 pdf
                    radiance += throughput * albedo * light.emit * (ndl / M_PI) * (1.0 / pdf_solid);
                }
                // ---- 间接光：余弦加权半球采样 ----
                Vec3 dir = ONB(n).local_to_world(cosine_hemisphere());
                if (dot(dir, n) <= 0) break;
                throughput = throughput * albedo;   // (albedo/π)·cos / (cos/π) = albedo
                r = Ray(p + n * eps, dir);
                last_specular = false;
            } else if (m.type == MAT_METAL) {
                Vec3 dir = normalize(reflect(r.d, n)) + random_unit_vector() * m.fuzz;
                if (dot(dir, n) <= 0) break;
                throughput = throughput * albedo;
                r = Ray(p + n * eps, dir);
                last_specular = true;
            } else if (m.type == MAT_GLASS) {
                double eta_ratio = rec.front ? (1.0 / m.ior) : m.ior;
                double cos_theta = std::min(dot(-r.d, n), 1.0);
                double sin_theta = std::sqrt(std::max(0.0, 1.0 - cos_theta * cos_theta));
                Vec3 dir;
                bool entering = rec.front;
                if (eta_ratio * sin_theta > 1.0) {
                    dir = reflect(r.d, n);
                    r = Ray(p + n * eps, dir);
                } else {
                    double r0 = (1.0 - m.ior) / (1.0 + m.ior); r0 *= r0;
                    double fresnel = r0 + (1.0 - r0) * std::pow(1.0 - cos_theta, 5.0);
                    if (rand01() < fresnel) { dir = reflect(r.d, n); r = Ray(p + n * eps, dir); }
                    else { dir = normalize(refract(r.d, n, eta_ratio)); r = Ray(p - n * eps, dir); }
                }
                (void)entering;
                throughput = throughput * albedo;
                last_specular = true;
            } else {
                break;
            }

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
