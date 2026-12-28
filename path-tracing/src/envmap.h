// HDR 环境贴图（Radiance .hdr RGBE）加载 + 按亮度的重要性采样（2D 边缘/条件 CDF）
// 映射：lat-long，u = atan2(z, x)/(2π) + 0.5，v = acos(y)/π（v=0 为天顶）
#pragma once
#include <vector>
#include <string>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <algorithm>
#include "vec3.h"
#include "rng.h"

struct HDRImage {
    int w = 0, h = 0;
    std::vector<Vec3> tex;   // 行优先，第 0 行 = 图像顶部（v = 0，+Y）
};

// Radiance RGBE 解码（支持新式 RLE 扫描线与 flat 扫描线）
inline bool load_hdr(const std::string& path, HDRImage& img) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char line[256];
    bool ok = false;
    // 头部：直到空行
    while (std::fgets(line, sizeof(line), f)) {
        if (line[0] == '\n' || (line[0] == '\r' && line[1] == '\n')) { ok = true; break; }
        if (std::strncmp(line, "FORMAT=32-bit_rle_rgbe", 22) != 0 && std::strncmp(line, "#?", 2) != 0 &&
            std::strncmp(line, "EXPOSURE", 8) != 0 && std::strncmp(line, "GAMMA", 5) != 0 &&
            std::strncmp(line, "FORMAT", 6) != 0) {
            std::fclose(f);
            return false;   // 未知格式
        }
    }
    if (!ok) { std::fclose(f); return false; }
    // 分辨率行：-Y h +X w
    if (!std::fgets(line, sizeof(line), f)) { std::fclose(f); return false; }
    int h = 0, w = 0;
    if (std::sscanf(line, "-Y %d +X %d", &h, &w) != 2 || w <= 0 || h <= 0) { std::fclose(f); return false; }
    img.w = w; img.h = h;
    img.tex.assign((size_t)w * h, Vec3(0, 0, 0));
    std::vector<unsigned char> scan((size_t)w * 4);
    for (int y = 0; y < h; ++y) {
        unsigned char b[4];
        if (std::fread(b, 1, 4, f) != 4) { std::fclose(f); return false; }
        bool new_rle = (b[0] == 2 && b[1] == 2 && ((b[2] << 8) | b[3]) == w && w >= 8 && w < 32768);
        if (new_rle) {
            for (int c = 0; c < 4; ++c) {
                int x = 0;
                while (x < w) {
                    int cnt = std::fgetc(f);
                    if (cnt == EOF) { std::fclose(f); return false; }
                    if (cnt > 128) {
                        int val = std::fgetc(f);
                        int n = cnt - 128;
                        for (int k = 0; k < n && x < w; ++k) scan[(size_t)x++ * 4 + c] = (unsigned char)val;
                    } else {
                        for (int k = 0; k < cnt && x < w; ++k) {
                            int val = std::fgetc(f);
                            scan[(size_t)x++ * 4 + c] = (unsigned char)val;
                        }
                    }
                }
            }
        } else {
            // flat 扫描线：前 4 字节是第一个像素
            scan[0] = b[0]; scan[1] = b[1]; scan[2] = b[2]; scan[3] = b[3];
            if (std::fread(scan.data() + 4, 1, (size_t)(w - 1) * 4, f) != (size_t)(w - 1) * 4) { std::fclose(f); return false; }
        }
        for (int x = 0; x < w; ++x) {
            int e = scan[(size_t)x * 4 + 3];
            Vec3 c(0, 0, 0);
            if (e > 0) {
                double sc = std::ldexp(1.0, e - (128 + 8));
                c = Vec3((scan[(size_t)x * 4 + 0] + 0.5) * sc,
                         (scan[(size_t)x * 4 + 1] + 0.5) * sc,
                         (scan[(size_t)x * 4 + 2] + 0.5) * sc);
            }
            img.tex[(size_t)y * w + x] = c;
        }
    }
    std::fclose(f);
    return true;
}

struct EnvMap {
    HDRImage img;
    std::vector<double> weight;                 // h*w：亮度 × sinθ
    std::vector<double> row_cdf;                // h+1：行边缘 CDF
    std::vector<std::vector<double>> cond_cdf;  // h × (w+1)：行内条件 CDF
    std::vector<double> row_sin;                // 每行 sinθ
    double total = 0.0;

    bool valid() const { return img.w > 0 && img.h > 0 && total > 0.0; }

    void build() {
        int w = img.w, h = img.h;
        weight.assign((size_t)w * h, 0.0);
        row_cdf.assign(h + 1, 0.0);
        cond_cdf.assign(h, std::vector<double>(w + 1, 0.0));
        row_sin.assign(h, 0.0);
        total = 0.0;
        for (int y = 0; y < h; ++y) {
            double theta = (y + 0.5) / h * M_PI;
            row_sin[y] = std::sin(theta);
            double row_sum = 0.0;
            for (int x = 0; x < w; ++x) {
                const Vec3& c = img.tex[(size_t)y * w + x];
                double lum = 0.2126 * c.x + 0.7152 * c.y + 0.0722 * c.z;
                double wt = std::max(0.0, lum) * row_sin[y];
                weight[(size_t)y * w + x] = wt;
                row_sum += wt;
                cond_cdf[y][x + 1] = row_sum;
            }
            for (int x = 0; x <= w; ++x) cond_cdf[y][x] /= (row_sum > 0.0 ? row_sum : 1.0);
            total += row_sum;
            row_cdf[y + 1] = total;
        }
        for (int y = 0; y <= h; ++y) row_cdf[y] /= (total > 0.0 ? total : 1.0);
    }

    static Vec3 dir_from_uv(double u, double v) {
        double phi = (u - 0.5) * 2.0 * M_PI;
        double theta = v * M_PI;
        double st = std::sin(theta);
        return {st * std::cos(phi), std::cos(theta), st * std::sin(phi)};
    }
    static void uv_from_dir(const Vec3& d, double& u, double& v) {
        u = std::atan2(d.z, d.x) / (2.0 * M_PI) + 0.5;
        u -= std::floor(u);
        v = std::acos(std::max(-1.0, std::min(1.0, d.y))) / M_PI;
    }

    // 双线性插值（u 方向环绕，v 方向钳制）
    Vec3 eval(const Vec3& d) const {
        if (img.w <= 0) return Vec3(0, 0, 0);
        int w = img.w, h = img.h;
        double u, v;
        uv_from_dir(d, u, v);
        double fx = u * w - 0.5, fy = v * h - 0.5;
        int x0 = (int)std::floor(fx), y0 = (int)std::floor(fy);
        double tx = fx - x0, ty = fy - y0;
        auto at = [&](int x, int y) -> const Vec3& {
            x = ((x % w) + w) % w;
            y = std::max(0, std::min(h - 1, y));
            return img.tex[(size_t)y * w + x];
        };
        const Vec3& c00 = at(x0, y0);     const Vec3& c10 = at(x0 + 1, y0);
        const Vec3& c01 = at(x0, y0 + 1); const Vec3& c11 = at(x0 + 1, y0 + 1);
        return c00 * ((1 - tx) * (1 - ty)) + c10 * (tx * (1 - ty)) + c01 * ((1 - tx) * ty) + c11 * (tx * ty);
    }

    // 方向 pdf（立体角，分段常值：取命中纹素）
    double pdf(const Vec3& d) const {
        if (!valid()) return 0.0;
        int w = img.w, h = img.h;
        double u, v;
        uv_from_dir(d, u, v);
        int x = std::min(w - 1, (int)(u * w)), y = std::min(h - 1, (int)(v * h));
        double wt = weight[(size_t)y * w + x];
        if (wt <= 0.0) return 0.0;
        double domega = row_sin[y] * (M_PI / h) * (2.0 * M_PI / w);
        return wt / (total * domega);
    }

    // 按亮度重要性采样一个方向，返回方向并输出其立体角 pdf
    Vec3 sample(double u1, double u2, double& out_pdf) const {
        int w = img.w, h = img.h;
        int y = (int)(std::upper_bound(row_cdf.begin(), row_cdf.end(), u1) - row_cdf.begin()) - 1;
        y = std::max(0, std::min(h - 1, y));
        double span = row_cdf[y + 1] - row_cdf[y];
        double u1r = span > 0.0 ? (u1 - row_cdf[y]) / span : 0.0;
        u1r = std::min(1.0, std::max(0.0, u1r));
        int x = (int)(std::upper_bound(cond_cdf[y].begin(), cond_cdf[y].end(), u1r) - cond_cdf[y].begin()) - 1;
        x = std::max(0, std::min(w - 1, x));
        double u = (x + rand01()) / w;
        double v = (y + rand01()) / h;
        double wt = weight[(size_t)y * w + x];
        double domega = row_sin[y] * (M_PI / h) * (2.0 * M_PI / w);
        out_pdf = (wt > 0.0) ? wt / (total * domega) : 0.0;
        return dir_from_uv(u, v);
    }
};
