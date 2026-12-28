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
