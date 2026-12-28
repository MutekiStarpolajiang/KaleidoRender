// 可求交物体：球、平面（可做棋盘格）、三角形网格（BVH）
#pragma once
#include <vector>
#include <array>
#include <algorithm>
#include <memory>
#include <string>
#include <fstream>
#include <sstream>
#include <iostream>
#include "vec3.h"
#include "ray.h"

enum MatType { MAT_LAMBERT = 0, MAT_PHONG = 1, MAT_METAL = 2, MAT_GLASS = 3, MAT_CHECKER = 4, MAT_EMISSIVE = 5 };

struct Material {
    int type = MAT_LAMBERT;
    Vec3 albedo{0.8, 0.8, 0.8};   // 主颜色（CHECKER 时为颜色 A）
    Vec3 albedo2{0.2, 0.2, 0.2};  // CHECKER 时为颜色 B
    double fuzz = 0.0;            // 金属粗糙度
    double ior = 1.5;             // 玻璃折射率
    double shininess = 64.0;      // Phong 高光指数
    double reflectivity = 0.0;    // Phong 的镜面反射比例
    double checker_scale = 1.0;   // 棋盘格边长（米）
};

struct HitRecord {
    double t = 0;
    Vec3 p, n;        // 交点与法线（已朝向入射方向）
    int mat = 0;      // 材质下标
    Vec3 color;       // 顶点色（网格用，可选）
    bool front = true;
};

// ---------- 球 ----------
struct Sphere {
    Vec3 c;
    double r;
    int mat;
    Sphere(const Vec3& c_, double r_, int m_) : c(c_), r(r_), mat(m_) {}
    bool intersect(const Ray& ray, double tmin, double tmax, HitRecord& rec) const {
        Vec3 oc = ray.o - c;
        double a = dot(ray.d, ray.d);
        double b = 2.0 * dot(oc, ray.d);
        double cc = dot(oc, oc) - r * r;
        double disc = b * b - 4 * a * cc;
        if (disc < 0) return false;
        double sq = std::sqrt(disc);
        double t = (-b - sq) / (2 * a);
        if (t < tmin || t > tmax) {
            t = (-b + sq) / (2 * a);
            if (t < tmin || t > tmax) return false;
        }
        rec.t = t;
        rec.p = ray.at(t);
        Vec3 outward = (rec.p - c) / r;
        rec.front = dot(ray.d, outward) < 0;
        rec.n = rec.front ? outward : -outward;
        rec.mat = mat;
        return true;
    }
};

// ---------- 无限平面（法线方向任意，y 向上的地平面用 (0,1,0)） ----------
struct Plane {
    Vec3 p0, normal;
    int mat;
    Plane(const Vec3& p0_, const Vec3& n_, int m_) : p0(p0_), normal(normalize(n_)), mat(m_) {}
    bool intersect(const Ray& ray, double tmin, double tmax, HitRecord& rec) const {
        double denom = dot(ray.d, normal);
        if (std::fabs(denom) < 1e-9) return false;
        double t = dot(p0 - ray.o, normal) / denom;
        if (t < tmin || t > tmax) return false;
        rec.t = t;
        rec.p = ray.at(t);
        rec.front = dot(ray.d, normal) < 0;
        rec.n = rec.front ? normal : -normal;
        rec.mat = mat;
        return true;
    }
};

// ---------- 三角形 + BVH ----------
struct Triangle {
    Vec3 v0, v1, v2;
    Vec3 n0, n1, n2;  // 平滑顶点法线
    Vec3 color{0.7, 0.7, 0.7};
    int mat = 0;
    Vec3 centroid() const { return (v0 + v1 + v2) / 3.0; }
    bool intersect(const Ray& ray, double tmin, double tmax, HitRecord& rec) const {
        Vec3 e1 = v1 - v0, e2 = v2 - v0;
        Vec3 pvec = cross(ray.d, e2);
        double det = dot(e1, pvec);
        if (std::fabs(det) < 1e-12) return false;
        double inv_det = 1.0 / det;
        Vec3 tvec = ray.o - v0;
        double u = dot(tvec, pvec) * inv_det;
        if (u < 0.0 || u > 1.0) return false;
        Vec3 qvec = cross(tvec, e1);
        double v = dot(ray.d, qvec) * inv_det;
        if (v < 0.0 || u + v > 1.0) return false;
        double t = dot(e2, qvec) * inv_det;
        if (t < tmin || t > tmax) return false;
        rec.t = t;
        rec.p = ray.at(t);
        Vec3 ng = normalize(cross(e1, e2));
        Vec3 ns = normalize(n0 * (1.0 - u - v) + n1 * u + n2 * v);
        rec.front = dot(ray.d, ng) < 0;
        rec.n = normalize(rec.front ? ns : -ns);
        rec.mat = mat;
        rec.color = color;
        return true;
    }
};

struct AABB {
    Vec3 mn{1e30, 1e30, 1e30}, mx{-1e30, -1e30, -1e30};
    void expand(const Vec3& p) { mn = vmin(mn, p); mx = vmax(mx, p); }
    void expand(const AABB& b) { mn = vmin(mn, b.mn); mx = vmax(mx, b.mx); }
    double area() const {
        Vec3 d = mx - mn;
        return 2.0 * (d.x * d.y + d.y * d.z + d.z * d.x);
    }
    bool intersect(const Ray& r, double tmin, double tmax) const {
        double t0 = tmin, t1 = tmax;
        for (int i = 0; i < 3; ++i) {
            double inv = 1.0 / (r.d[i] + (r.d[i] >= 0 ? 1e-12 : -1e-12));
            double a = (mn[i] - r.o[i]) * inv;
            double b = (mx[i] - r.o[i]) * inv;
            if (a > b) std::swap(a, b);
            t0 = std::max(t0, a);
            t1 = std::min(t1, b);
            if (t1 < t0) return false;
        }
        return true;
    }
};

class Mesh {
public:
    std::vector<Triangle> tris;
    std::vector<int> order;   // BVH 重排后的三角形下标
    struct Node { AABB box; int left = -1, right = -1, start = 0, count = 0; };
    std::vector<Node> nodes;

    void build() {
        order.resize(tris.size());
        for (size_t i = 0; i < tris.size(); ++i) order[i] = (int)i;
        nodes.clear();
        if (!tris.empty()) build_node(0, (int)tris.size());
    }

    bool intersect(const Ray& r, double tmin, double tmax, HitRecord& rec) const {
        if (nodes.empty()) return false;
        bool hit_any = false;
        double best = tmax;
        int stack[64];
        int sp = 0;
        stack[sp++] = 0;
        while (sp > 0) {
            const Node& n = nodes[stack[--sp]];
            if (!n.box.intersect(r, tmin, best)) continue;
            if (n.count > 0) {
                for (int i = n.start; i < n.start + n.count; ++i) {
                    HitRecord tmp;
                    if (tris[order[i]].intersect(r, tmin, best, tmp)) {
                        best = tmp.t;
                        rec = tmp;
                        hit_any = true;
                    }
                }
            } else {
                stack[sp++] = n.left;
                stack[sp++] = n.right;
            }
        }
        return hit_any;
    }

private:
    int build_node(int start, int end) {
        int idx = (int)nodes.size();
        nodes.push_back(Node());
        AABB box;
        for (int i = start; i < end; ++i) {
            const Triangle& t = tris[order[i]];
            box.expand(t.v0); box.expand(t.v1); box.expand(t.v2);
        }
        nodes[idx].box = box;
        int count = end - start;
        if (count <= 4) {
            nodes[idx].start = start; nodes[idx].count = count;
            return idx;
        }
        Vec3 d = box.mx - box.mn;
        int axis = (d.x > d.y && d.x > d.z) ? 0 : (d.y > d.z ? 1 : 2);
        int mid = (start + end) / 2;
        std::nth_element(order.begin() + start, order.begin() + mid, order.begin() + end,
                         [&](int a, int b) { return tris[a].centroid()[axis] < tris[b].centroid()[axis]; });
        int l = build_node(start, mid);
        int r = build_node(mid, end);
        nodes[idx].left = l; nodes[idx].right = r; nodes[idx].count = 0;
        return idx;
    }
};

// 读取 OBJ（v / f，支持 v/vt/vn、v//vn、负索引），自动居中并缩放到指定尺寸
inline Mesh load_obj(const std::string& path, double target_size, int mat) {
    std::vector<Vec3> V;
    std::vector<std::array<int, 3>> F;
    std::ifstream in(path);
    if (!in) { std::cerr << "无法打开 OBJ: " << path << "\n"; return Mesh(); }
    std::string line;
    while (std::getline(in, line)) {
        if (line.size() < 2) continue;
        std::istringstream ss(line);
        std::string tag; ss >> tag;
        if (tag == "v") {
            double x, y, z; ss >> x >> y >> z;
            V.push_back({x, y, z});
        } else if (tag == "f") {
            std::vector<int> idx;
            std::string tok;
            while (ss >> tok) {
                int vi = std::atoi(tok.c_str());
                if (vi < 0) vi = (int)V.size() + vi;
                else vi -= 1;
                idx.push_back(vi);
            }
            for (size_t k = 1; k + 1 < idx.size(); ++k) F.push_back({idx[0], idx[k], idx[k + 1]});
        }
    }
    if (V.empty() || F.empty()) { std::cerr << "OBJ 为空: " << path << "\n"; return Mesh(); }
    // 包围盒居中 + 缩放
    Vec3 mn = V[0], mx = V[0];
    for (auto& p : V) { mn = vmin(mn, p); mx = vmax(mx, p); }
    Vec3 c = (mn + mx) * 0.5;
    double s = target_size / std::max({mx.x - mn.x, mx.y - mn.y, mx.z - mn.z});
    for (auto& p : V) p = (p - c) * s;
    // 顶点法线（面积加权）
    std::vector<Vec3> N(V.size(), Vec3(0, 0, 0));
    for (auto& f : F) {
        Vec3 fn = cross(V[f[1]] - V[f[0]], V[f[2]] - V[f[0]]);
        N[f[0]] += fn; N[f[1]] += fn; N[f[2]] += fn;
    }
    for (auto& n : N) n = normalize(n);
    Mesh m;
    m.tris.reserve(F.size());
    for (auto& f : F) {
        Triangle t;
        t.v0 = V[f[0]]; t.v1 = V[f[1]]; t.v2 = V[f[2]];
        t.n0 = N[f[0]]; t.n1 = N[f[1]]; t.n2 = N[f[2]];
        t.mat = mat;
        m.tris.push_back(t);
    }
    m.build();
    return m;
}
