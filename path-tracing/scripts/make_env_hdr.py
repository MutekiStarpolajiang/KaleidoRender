#!/usr/bin/env python3
"""生成程序化日落天空 HDR 环境贴图（Radiance .hdr，RGBE + RLE）

用法: python3 scripts/make_env_hdr.py [out.hdr] [--width 1024] [--height 512]
场景: 地平线暖橙 → 天顶深蓝渐变 + 太阳圆盘（高动态范围 ~400）+ 太阳周围光晕。
太阳方向 (-0.30, 0.06, -0.95)（左后方、仰角约 3.5°），位于相机视野左上方，形成逆光与长阴影。
"""
import argparse
import math
import numpy as np


def smoothstep(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def build_sky(w, h):
    v = (np.arange(h) + 0.5) / h          # 0 = 天顶，1 = 天底
    u = (np.arange(w) + 0.5) / w
    phi = (u - 0.5) * 2.0 * math.pi       # 方位角
    theta = v * math.pi                   # 极角
    sin_t = np.sin(theta)[:, None]
    d = np.stack([sin_t * np.cos(phi)[None, :],
                  np.cos(theta)[:, None] * np.ones((1, w)),
                  sin_t * np.sin(phi)[None, :]], axis=-1)   # (h, w, 3)

    sun_dir = np.array([-0.30, 0.06, -0.95], dtype=np.float64)
    sun_dir /= np.linalg.norm(sun_dir)
    cosang = np.clip(d @ sun_dir, -1.0, 1.0)
    ang = np.arccos(cosang)

    horizon = np.array([0.95, 0.42, 0.16])
    zenith = np.array([0.05, 0.09, 0.26])
    ground = np.array([0.025, 0.020, 0.018])
    sun_col = np.array([1.00, 0.72, 0.42]) * 400.0
    glow_col = np.array([1.00, 0.45, 0.15])

    y = d[..., 1]
    t = (1.0 - np.exp(-np.clip(y, 0.0, 1.0) / 0.10))[..., None]   # 地平线附近快速过渡到天顶蓝
    sky = horizon * (1.0 - t) + zenith * t
    # 太阳周围光晕（窄 + 宽两层）
    glow = np.exp(-ang / math.radians(6.0))[..., None] * 1.6 + \
           np.exp(-ang / math.radians(28.0))[..., None] * 0.45
    sky = sky + glow_col * glow
    # 太阳圆盘（边缘 0.5° 过渡）
    disk = 1.0 - smoothstep(math.radians(1.8), math.radians(2.3), ang)
    sky = sky * (1.0 - disk[..., None]) + sun_col * disk[..., None]
    # 地面：地平线以下迅速变暗
    tg = np.minimum(1.0, -y * 5.0)[..., None]
    gnd = (horizon * 0.30) * (1.0 - tg) + ground * tg
    out = np.where((y >= 0.0)[..., None], sky, gnd)
    return np.maximum(out, 0.0)


def to_rgbe(rgb):
    h, w, _ = rgb.shape
    out = np.zeros((h, w, 4), dtype=np.uint8)
    v = rgb.max(axis=-1)
    nz = v > 1e-32
    m, e = np.frexp(v[nz])
    scale = m * 256.0 / v[nz]
    out[..., 0][nz] = np.clip(rgb[..., 0][nz] * scale, 0, 255).astype(np.uint8)
    out[..., 1][nz] = np.clip(rgb[..., 1][nz] * scale, 0, 255).astype(np.uint8)
    out[..., 2][nz] = np.clip(rgb[..., 2][nz] * scale, 0, 255).astype(np.uint8)
    out[..., 3][nz] = np.clip(e + 128, 0, 255).astype(np.uint8)
    return out


def rle_channel(data: np.ndarray) -> bytes:
    out = bytearray()
    i, n = 0, len(data)
    while i < n:
        j = i
        while j < n and data[j] == data[i] and j - i < 127:
            j += 1
        run = j - i
        if run >= 4:
            out += bytes([128 + run, int(data[i])])
            i = j
        else:
            start = i
            while i < n and i - start < 128:
                if i + 3 < n and data[i] == data[i + 1] == data[i + 2] == data[i + 3]:
                    break
                i += 1
            lit = data[start:i]
            out.append(len(lit))
            out += lit.tobytes()
    return bytes(out)


def write_hdr(path, rgb):
    h, w, _ = rgb.shape
    rgbe = to_rgbe(rgb)
    with open(path, "wb") as f:
        f.write(b"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n")
        f.write(f"-Y {h} +X {w}\n".encode())
        for y in range(h):
            row = rgbe[y]
            f.write(bytes([2, 2, (w >> 8) & 0xFF, w & 0xFF]))
            for c in range(4):
                f.write(rle_channel(row[:, c]))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out", nargs="?", default="../assets/sky_sunset.hdr")
    ap.add_argument("--width", type=int, default=1024)
    ap.add_argument("--height", type=int, default=512)
    args = ap.parse_args()
    rgb = build_sky(args.width, args.height)
    write_hdr(args.out, rgb)
    print(f"wrote {args.out}: {args.width}x{args.height}, max radiance {rgb.max():.1f}")


if __name__ == "__main__":
    main()
