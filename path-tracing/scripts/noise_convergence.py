#!/usr/bin/env python3
"""v0.5.1 噪声收敛实验：均匀区域 std–spp 曲线（验证 Monte Carlo 的 1/√N 收敛）

方法：对每个 spp 用两个不同 --seed 独立渲染同一场景（--raw-out 输出未曝光、未色调映射的
线性 float32 RGB），在均匀区域（默认后墙，占画面 x∈[0.44,0.56], y∈[0.32,0.42]）计算
    RMS = sqrt(mean(((A − B)/√2)²))   （对亮度 L = 0.2126R + 0.7152G + 0.0722B）
它是单次渲染在该区域的噪声标准差的无偏估计（A、B 独立同分布）。对 log RMS – log spp 做
最小二乘直线拟合，斜率应 ≈ −0.5（方差 ∝ 1/N）。

输出：
  results/noise_convergence.csv        scene,spp,rms_lum,rel_rms,mean_lum,time_s
  results/noise_convergence_fit.csv    scene,slope,intercept,rmse_log,ratio_to_0.5
  results/noise_convergence.png        std–spp 双对数图（每场景一个子图）

用法：
  python3 scripts/noise_convergence.py                 # 渲染 + 拟合 + 画图
  python3 scripts/noise_convergence.py --plot-only     # 只读已有 CSV 画图（无渲染）
  python3 scripts/noise_convergence.py --no-plot       # 只渲染 + 拟合（AutoDL 上无 matplotlib 时）
"""
import argparse
import csv
import os
import re
import shutil
import subprocess
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
RES = os.path.normpath(os.path.join(HERE, "..", "results"))
PT = os.path.normpath(os.path.join(HERE, "..", "build", "pt"))


def run_render(cmd):
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if p.returncode != 0:
        sys.stderr.write(p.stdout)
        raise SystemExit(f"渲染失败: {' '.join(cmd)}")
    m = re.search(r"spp=(\d+).*time=([\d.]+)s", p.stdout)
    spp_actual = int(m.group(1)) if m else 0
    sec = float(m.group(2)) if m else 0.0
    return spp_actual, sec


def render_scene(args, scene, spp_list, tmp):
    md = args.max_depth_cornell if scene == "cornell" else args.max_depth_fog
    rows = []
    for i, spp in enumerate(spp_list):
        arrs = []
        times = []
        actual = spp
        for k in range(2):
            seed = args.seed_base + 1000 * args.scenes.index(scene) + 2 * i + k
            raw = os.path.join(tmp, f"{scene}_{spp}_{k}.raw")
            ppm = os.path.join(tmp, f"{scene}_{spp}_{k}.ppm")
            cmd = [args.pt, "--scene", scene, "--width", str(args.width), "--height", str(args.height),
                   "--spp", str(spp), "--max-depth", str(md), "--threads", str(args.threads),
                   "--seed", str(seed), "--raw-out", raw, "--out", ppm]
            actual, sec = run_render(cmd)
            arrs.append(np.fromfile(raw, dtype=np.float32).reshape(args.height, args.width, 3))
            times.append(sec)
            os.remove(raw)
            if os.path.exists(ppm):
                os.remove(ppm)
        A, B = arrs
        H, W = args.height, args.width
        x0, y0, x1, y1 = args.region
        xs = slice(int(x0 * W), int(x1 * W))
        ys = slice(int(y0 * H), int(y1 * H))
        lum = lambda im: 0.2126 * im[..., 0] + 0.7152 * im[..., 1] + 0.0722 * im[..., 2]
        La, Lb = lum(A)[ys, xs], lum(B)[ys, xs]
        diff = (La - Lb) / np.sqrt(2.0)
        rms = float(np.sqrt(np.mean(diff.astype(np.float64) ** 2)))
        mean_lum = float(0.5 * (La.mean() + Lb.mean()))
        row = {"scene": scene, "spp": actual, "rms_lum": f"{rms:.6e}",
               "rel_rms": f"{rms / mean_lum:.6e}", "mean_lum": f"{mean_lum:.6f}",
               "time_s": f"{0.5 * sum(times):.2f}"}
        rows.append(row)
        print(f"[{scene}] spp={actual:5d}  rms={rms:.5f}  rel={rms / mean_lum:.4f}  "
              f"mean={mean_lum:.4f}  t={0.5 * sum(times):.1f}s", flush=True)
    return rows


def fit_scene(rows):
    spp = np.array([float(r["spp"]) for r in rows])
    rms = np.array([float(r["rms_lum"]) for r in rows])
    slope, intercept = np.polyfit(np.log(spp), np.log(rms), 1)
    pred = slope * np.log(spp) + intercept
    rmse_log = float(np.sqrt(np.mean((np.log(rms) - pred) ** 2)))
    return {"slope": slope, "intercept": intercept, "rmse_log": rmse_log}


def plot(scenes, rows_by_scene, fits):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    n = len(scenes)
    fig, axes = plt.subplots(1, n, figsize=(5.2 * n, 4.0), dpi=160, squeeze=False)
    for ax, scene in zip(axes[0], scenes):
        rows = rows_by_scene[scene]
        spp = np.array([float(r["spp"]) for r in rows])
        rms = np.array([float(r["rms_lum"]) for r in rows])
        rel = np.array([float(r["rel_rms"]) for r in rows])
        f = fits[scene]
        ax.loglog(spp, rms, "o", ms=5, color="#1f77b4", label="measured (independent-pair RMS)")
        xs = np.array([spp.min(), spp.max()])
        ax.loglog(xs, np.exp(f["intercept"]) * xs ** f["slope"], "-", lw=1.2, color="#d62728",
                  label=f"fit: slope = {f['slope']:.3f}")
        ax.loglog(xs, rms[0] * (xs / spp[0]) ** -0.5, "--", lw=1.2, color="#2ca02c",
                  label="reference: N$^{-1/2}$")
        ax.set_xlabel("spp (samples per pixel)")
        ax.set_ylabel("RMS noise of luminance (linear)")
        ax.set_title(f"{scene}: std–spp (uniform region, rel. RMS at max spp = {rel[-1]:.3f})", fontsize=9)
        ax.grid(alpha=0.3, which="both")
        ax.legend(fontsize=7)
    fig.tight_layout()
    out = os.path.join(RES, "noise_convergence.png")
    fig.savefig(out)
    print(f"wrote {out}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--pt", default=PT)
    ap.add_argument("--scenes", default="cornell,fog")
    ap.add_argument("--width", type=int, default=320)
    ap.add_argument("--height", type=int, default=240)
    ap.add_argument("--spp", default="16,64,256,1024,4096")
    ap.add_argument("--threads", type=int, default=os.cpu_count() or 1)
    ap.add_argument("--region", default="0.44,0.32,0.56,0.42",
                    help="均匀区域（分数坐标 x0,y0,x1,y1）")
    ap.add_argument("--max-depth-cornell", type=int, default=8)
    ap.add_argument("--max-depth-fog", type=int, default=24)
    ap.add_argument("--seed-base", type=int, default=1000)
    ap.add_argument("--no-plot", action="store_true")
    ap.add_argument("--plot-only", action="store_true")
    args = ap.parse_args()
    args.scenes = [s.strip() for s in args.scenes.split(",") if s.strip()]
    args.region = tuple(float(v) for v in args.region.split(","))
    spp_list = [int(v) for v in args.spp.split(",")]

    csv_path = os.path.join(RES, "noise_convergence.csv")
    fit_path = os.path.join(RES, "noise_convergence_fit.csv")
    os.makedirs(RES, exist_ok=True)

    if args.plot_only:
        rows_by_scene = {}
        with open(csv_path) as f:
            for r in csv.DictReader(f):
                rows_by_scene.setdefault(r["scene"], []).append(r)
        scenes = [s for s in args.scenes if s in rows_by_scene] or list(rows_by_scene)
        fits = {s: fit_scene(rows_by_scene[s]) for s in scenes}
        plot(scenes, rows_by_scene, fits)
        return

    all_rows = []
    rows_by_scene = {}
    tmp = tempfile.mkdtemp(prefix="noise_conv_")
    try:
        for scene in args.scenes:
            rows = render_scene(args, scene, spp_list, tmp)
            rows_by_scene[scene] = rows
            all_rows.extend(rows)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    with open(csv_path, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=["scene", "spp", "rms_lum", "rel_rms", "mean_lum", "time_s"])
        w.writeheader()
        w.writerows(all_rows)

    fits = {}
    with open(fit_path, "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["scene", "slope", "intercept", "rmse_log", "ratio_to_minus_half"])
        for scene in args.scenes:
            ft = fit_scene(rows_by_scene[scene])
            fits[scene] = ft
            w.writerow([scene, f"{ft['slope']:.6f}", f"{ft['intercept']:.6f}", f"{ft['rmse_log']:.6f}",
                        f"{ft['slope'] / -0.5:.4f}"])
            print(f"[{scene}] log-log slope = {ft['slope']:.4f} (expect -0.5, ratio {ft['slope'] / -0.5:.3f}), "
                  f"log-fit rmse = {ft['rmse_log']:.4f}")
    print(f"wrote {csv_path}, {fit_path}")

    if not args.no_plot:
        try:
            plot(args.scenes, rows_by_scene, fits)
        except ImportError:
            print("[warn] 无 matplotlib，跳过画图（可用 --plot-only 在本地重画）")


if __name__ == "__main__":
    main()
