// 场景、相机与 Whitted 光线追踪积分器（含软阴影）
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
    double vfov = 35.0;   // 垂直视场角（度）
    double aspect = 4.0 / 3.0;
    Vec3 u, v, w;         // 相机基
    double half_h, half_w;

    void init() {
        Vec3 ww = normalize(lookfrom - lookat);
        Vec3 uu = normalize(cross(vup, ww));
        Vec3 vv = cross(ww, uu);
        w = ww; u = uu; v = vv;
        double theta = vfov * M_PI / 180.0;
        half_h = std::tan(theta / 2.0);
        half_w = aspect * half_h;
    }
    // s, t ∈ [0,1]：图像平面坐标（s 向右，t 向下）
    Ray ray(double s, double t) const {
        Vec3 dir = normalize(u * ((2.0 * s - 1.0) * half_w) + v * ((1.0 - 2.0 * t) * half_h) - w);
        return Ray(lookfrom, dir);
    }
};

struct DiskLight {
    Vec3 center{0, 4, 0};
    Vec3 normal{0, -1, 0};  // 发光面朝向
    double radius = 0.5;
    Vec3 color{20, 20, 20};
    Vec3 sample_point() const {
        Vec3 n = normalize(normal);
        Vec3 a = normalize(cross(std::fabs(n.x) < 0.9 ? Vec3(1, 0, 0) : Vec3(0, 1, 0), n));
        Vec3 b = cross(n, a);
        Vec3 d = random_in_unit_disk();
        return center + a * (d.x * radius) + b * (d.y * radius);
    }
};

struct Scene {
    std::vector<Material> mats;
    std::vector<Sphere> spheres;
    std::vector<Plane> planes;
    Mesh mesh;
    bool has_mesh = false;
    DiskLight light;
    Vec3 background{0.05, 0.06, 0.08};
    int max_depth = 8;

    bool hit(const Ray& r, double tmin, double tmax, HitRecord& rec) const {
        bool any = false;
        double best = tmax;
        for (auto& s : spheres) {
            HitRecord tmp;
            if (s.intersect(r, tmin, best, tmp)) { best = tmp.t; rec = tmp; any = true; }
        }
        for (auto& p : planes) {
            HitRecord tmp;
            if (p.intersect(r, tmin, best, tmp)) { best = tmp.t; rec = tmp; any = true; }
        }
        if (has_mesh) {
            HitRecord tmp;
            if (mesh.intersect(r, tmin, best, tmp)) { best = tmp.t; rec = tmp; any = true; }
        }
        return any;
    }
    bool occluded(const Ray& r, double tmin, double tmax) const {
        for (auto& s : spheres) { HitRecord tmp; if (s.intersect(r, tmin, tmax, tmp)) return true; }
        for (auto& p : planes) { HitRecord tmp; if (p.intersect(r, tmin, tmax, tmp)) return true; }
        if (has_mesh) { HitRecord tmp; if (mesh.intersect(r, tmin, tmax, tmp)) return true; }
        return false;
    }

    Vec3 trace(const Ray& r, int depth) const {
        if (depth > max_depth) return Vec3(0, 0, 0);
        HitRecord rec;
        if (!hit(r, 1e-4, 1e30, rec)) return background;
        const Material& m = mats[rec.mat];
        Vec3 p = rec.p, n = rec.n;
        Vec3 v = normalize(-r.d);
        const double eps = 1e-4;

        if (m.type == MAT_EMISSIVE) return m.albedo;

        // 表面基色
        Vec3 albedo = m.albedo;
        if (m.type == MAT_CHECKER) {
            double sc = std::max(m.checker_scale, 1e-6);
            int ix = (int)std::floor(p.x / sc), iz = (int)std::floor(p.z / sc);
            albedo = ((ix + iz) & 1) ? m.albedo2 : m.albedo;
        }

        // 面光源采样 → 漫反射 + Phong 高光（软阴影：每次采样取灯上不同点）
        Vec3 lpos = light.sample_point();
        Vec3 toL = lpos - p;
        double dist = toL.length();
        Vec3 l = toL / dist;
        double ndl = std::max(0.0, dot(n, l));
        Vec3 direct(0, 0, 0);
        if (ndl > 0 && !occluded(Ray(p + n * eps, l), eps, dist - eps)) {
            double atten = 1.0 / (dist * dist);
            Vec3 radiance = light.color * atten;
            if (m.type == MAT_LAMBERT || m.type == MAT_CHECKER || m.type == MAT_PHONG) {
                direct += albedo * radiance * ndl;
            }
            if (m.type == MAT_PHONG) {
                Vec3 h = normalize(l + v);
                double spec = std::pow(std::max(0.0, dot(n, h)), m.shininess);
                direct += radiance * spec;
            }
        }
        // 环境光（很弱，避免纯黑）
        Vec3 ambient = albedo * 0.04;

        if (m.type == MAT_LAMBERT || m.type == MAT_CHECKER) {
            return direct + ambient;
        }
        if (m.type == MAT_PHONG) {
            Vec3 result = direct + ambient;
            if (m.reflectivity > 0) {
                Vec3 rd = normalize(reflect(r.d, n));
                result += trace(Ray(p + n * eps, rd), depth + 1) * m.reflectivity;
            }
            return result;
        }
        if (m.type == MAT_METAL) {
            Vec3 rd = normalize(reflect(r.d, n)) + random_unit_vector() * m.fuzz;
            if (dot(rd, n) <= 0) return Vec3(0, 0, 0);
            return trace(Ray(p + n * eps, rd), depth + 1) * albedo;
        }
        if (m.type == MAT_GLASS) {
            double eta_ratio = rec.front ? (1.0 / m.ior) : m.ior;
            double cos_theta = std::min(dot(-r.d, n), 1.0);
            double sin_theta = std::sqrt(std::max(0.0, 1.0 - cos_theta * cos_theta));
            Vec3 rd;
            if (eta_ratio * sin_theta > 1.0) {
                rd = reflect(r.d, n);  // 全内反射
            } else {
                double r0 = (1.0 - m.ior) / (1.0 + m.ior);
                r0 = r0 * r0;
                double fresnel = r0 + (1.0 - r0) * std::pow(1.0 - cos_theta, 5.0);
                if (rand01() < fresnel) rd = reflect(r.d, n);
                else rd = normalize(refract(r.d, n, eta_ratio));
            }
            return trace(Ray(p + n * eps, rd), depth + 1) * albedo;
        }
        return direct + ambient;
    }
};

// ---------- 场景 1：经典 Whitted 场景（球 + 棋盘格地面 + 面光源） ----------
inline Scene build_classic() {
    Scene sc;
    sc.mats = {
        {MAT_CHECKER, {0.85, 0.85, 0.85}, {0.12, 0.12, 0.12}, 0, 1.5, 64, 0, 1.0},  // 0 棋盘格地面
        {MAT_LAMBERT, {0.80, 0.12, 0.12}, {0, 0, 0}, 0, 1.5, 64, 0, 1},           // 1 红色漫反射
        {MAT_PHONG,   {0.12, 0.30, 0.80}, {0, 0, 0}, 0, 1.5, 128, 0.25, 1},       // 2 蓝色 Phong（带镜面反射）
        {MAT_METAL,   {0.90, 0.78, 0.40}, {0, 0, 0}, 0.04, 1.5, 64, 0, 1},        // 3 金色金属
        {MAT_GLASS,   {1.0, 1.0, 1.0},   {0, 0, 0}, 0, 1.5, 64, 0, 1},            // 4 玻璃
        {MAT_EMISSIVE,{1.0, 1.0, 1.0},   {0, 0, 0}, 0, 1.5, 64, 0, 1},            // 5 自发光（灯）
    };
    sc.planes.emplace_back(Vec3(0, 0, 0), Vec3(0, 1, 0), 0);
    sc.spheres.emplace_back(Vec3(-1.25, 0.5, 0.0), 0.5, 1);
    sc.spheres.emplace_back(Vec3(0.0, 0.5, -0.75), 0.5, 2);
    sc.spheres.emplace_back(Vec3(1.25, 0.5, 0.0), 0.5, 3);
    sc.spheres.emplace_back(Vec3(0.55, 0.32, 0.85), 0.32, 4);
    sc.light.center = {0.0, 4.2, 1.2};
    sc.light.radius = 0.9;
    sc.light.color = {55.0, 55.0, 55.0};
    sc.spheres.emplace_back(sc.light.center, 0.08, 5);  // 可见的小灯球
    return sc;
}

// ---------- 场景 2：CAD 网格 + 球 ----------
inline Scene build_mesh(const std::string& objpath) {
    Scene sc;
    sc.mats = {
        {MAT_CHECKER, {0.82, 0.82, 0.82}, {0.10, 0.10, 0.10}, 0, 1.5, 64, 0, 0.5},  // 0 棋盘格地面
        {MAT_LAMBERT, {0.72, 0.72, 0.75}, {0, 0, 0}, 0, 1.5, 64, 0, 1},             // 1 网格（浅灰）
        {MAT_METAL,   {0.92, 0.80, 0.45}, {0, 0, 0}, 0.05, 1.5, 64, 0, 1},          // 2 金属球
        {MAT_GLASS,   {1.0, 1.0, 1.0},   {0, 0, 0}, 0, 1.5, 64, 0, 1},              // 3 玻璃球
        {MAT_LAMBERT, {0.80, 0.15, 0.15}, {0, 0, 0}, 0, 1.5, 64, 0, 1},             // 4 红色球
        {MAT_EMISSIVE,{1.0, 1.0, 1.0},   {0, 0, 0}, 0, 1.5, 64, 0, 1},              // 5 自发光
    };
    Mesh mesh = load_obj(objpath, 1.5, 1);
    if (!mesh.tris.empty()) {
        // 让平放的零件立起来（绕 X 轴旋转 -90°：z 方向变高度）
        auto rot = [](Vec3& v) { double y = v.y, z = v.z; v.y = z; v.z = -y; };
        for (auto& t : mesh.tris) { rot(t.v0); rot(t.v1); rot(t.v2); rot(t.n0); rot(t.n1); rot(t.n2); }
        Vec3 mn{1e30, 1e30, 1e30}, mx{-1e30, -1e30, -1e30};
        for (auto& t : mesh.tris) { mn = vmin(mn, t.v0); mn = vmin(mn, t.v1); mn = vmin(mn, t.v2);
                                    mx = vmax(mx, t.v0); mx = vmax(mx, t.v1); mx = vmax(mx, t.v2); }
        // 把网格放到地面上（min y = 0），并在 xz 平面居中
        Vec3 shift = {-(mn.x + mx.x) * 0.5, -mn.y, -(mn.z + mx.z) * 0.5};
        for (auto& t : mesh.tris) {
            t.v0 += shift; t.v1 += shift; t.v2 += shift;
        }
        mesh.build();  // 变换后必须重建 BVH（包围盒依赖顶点位置）
        sc.mesh = mesh; sc.has_mesh = true;
    }
    sc.planes.emplace_back(Vec3(0, 0, 0), Vec3(0, 1, 0), 0);
    sc.spheres.emplace_back(Vec3(-1.35, 0.36, 0.30), 0.36, 2);
    sc.spheres.emplace_back(Vec3(1.35, 0.32, 0.20), 0.32, 3);
    sc.spheres.emplace_back(Vec3(0.1, 0.30, -1.55), 0.30, 4);
    sc.light.center = {0.0, 3.4, 1.5};
    sc.light.radius = 1.0;
    sc.light.color = {75.0, 75.0, 75.0};
    sc.spheres.emplace_back(sc.light.center, 0.08, 5);
    return sc;
}
