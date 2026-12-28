// 轻量随机数（thread_local，便于以后加 OpenMP）
#pragma once
#include <cstdint>
#include <random>
#include "vec3.h"

inline std::mt19937_64& rng() {
    static thread_local std::mt19937_64 g(std::random_device{}());
    return g;
}
inline double rand01() {
    static thread_local std::uniform_real_distribution<double> d(0.0, 1.0);
    return d(rng());
}
inline double rand_range(double a, double b) { return a + (b - a) * rand01(); }
// v0.5：给当前线程的 RNG 设种子（探针模式按线程可复现）
inline void seed_rng(uint64_t s) { rng().seed(s); }
// 均匀分布在单位球面上
inline Vec3 random_unit_vector() {
    double z = rand_range(-1.0, 1.0);
    double a = rand_range(0.0, 2.0 * M_PI);
    double r = std::sqrt(std::max(0.0, 1.0 - z * z));
    return {r * std::cos(a), r * std::sin(a), z};
}
// 均匀分布在单位圆盘内（用于金属 fuzz 与面光源采样）
inline Vec3 random_in_unit_disk() {
    while (true) {
        Vec3 p(rand_range(-1, 1), rand_range(-1, 1), 0);
        if (p.length2() <= 1.0) return p;
    }
}

// 余弦加权半球采样（局部坐标系：z 为法线方向）
inline Vec3 cosine_hemisphere() {
    double r1 = rand01(), r2 = rand01();
    double phi = 2.0 * M_PI * r1;
    double r = std::sqrt(r2);
    return {r * std::cos(phi), r * std::sin(phi), std::sqrt(std::max(0.0, 1.0 - r2))};
}
// 用 ONB 把局部方向变换到世界坐标
struct ONB {
    Vec3 t, b, n;
    explicit ONB(const Vec3& n_) : n(n_) {
        Vec3 a = (std::fabs(n.x) > 0.9) ? Vec3(0, 1, 0) : Vec3(1, 0, 0);
        t = normalize(cross(a, n));
        b = cross(n, t);
    }
    Vec3 local_to_world(const Vec3& v) const { return t * v.x + b * v.y + n * v.z; }
};
