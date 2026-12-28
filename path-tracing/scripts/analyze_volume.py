#!/usr/bin/env python3
"""v0.5 体积路径追踪验证结果汇总

读取：
  results/v05_probe_*_probe_summary.csv   （探针：Rsp/Rd/Tt/A/balance）
  results/v05_probe_*_probe_mu.csv        （探针：出射角度分布 dR/dΩ(μ)）
  results/v05_validate.log                （渲染器 bg=1 / 太阳角度测试的 stats 行）
输出：
  results/v05_validation_summary.csv
  results/v05_angular.png                 （L_r(μ)：探针直方图 vs 渲染器 0°/30°/60°）
"""
import csv
import os
import re

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
RES = os.path.join(HERE, "..", "results")


def load_summary(name):
    d = {}
    with open(os.path.join(RES, f"v05_probe_{name}_probe_summary.csv")) as f:
        for row in csv.DictReader(f):
            try:
                d[row["key"]] = float(row["value"])
            except ValueError:
                d[row["key"]] = row["value"]
    return d


def load_mu(name):
    a = np.genfromtxt(os.path.join(RES, f"v05_probe_{name}_probe_mu.csv"), delimiter=",", names=True)
    return a


def parse_log():
    """解析渲染器测试输出：{section_label: {'R':..., 'se':..., 'time':...}}"""
    out = {}
    label = None
    with open(os.path.join(RES, "v05_validate.log")) as f:
        for line in f:
            line = line.strip()
            if line.startswith("-- "):
                label = line.strip("- ").strip()
            m = re.search(r"stats center_linear R=([\d.]+) G=([\d.]+) B=([\d.]+) \(R se=([\d.]+)", line)
            if m and label:
                out[label] = {"R": float(m.group(1)), "se": float(m.group(4)), "label": label}
            m2 = re.search(r"time=([\d.]+)s", line)
            if m2 and label and label in out and "time" not in out[label]:
                out[label]["time"] = float(m2.group(1))
    return out


def main():
    probes = {
        "slab_matched_layer": load_summary("slab_matched"),
        "slab_matched_delta": load_summary("slab_matched_delta"),
        "semi_inf_layer": load_summary("semi_inf"),
        "semi_inf_delta": load_summary("semi_inf_delta"),
        "blob_delta": load_summary("blob"),
    }
    render = parse_log()
    rows = []

    def add(test, quantity, method, value, se, ref, ref_source):
        diff = value - ref
        rows.append({
            "test": test, "quantity": quantity, "method": method,
            "value": f"{value:.6f}", "se": f"{se:.6f}",
            "reference": f"{ref:.6f}", "reference_source": ref_source,
            "diff": f"{diff:.6f}", "rel_error": f"{diff / ref:.6f}" if ref else "",
        })

    # ---- 探针：slab_matched（n=1, μa=10, μs=90, g=0.75, d=0.02 cm）----
    for key, label in [("slab_matched_layer", "probe layer"), ("slab_matched_delta", "probe delta")]:
        p = probes[key]
        add("slab_matched", "Rd", label, p["rd"], p["rd_se"], 0.097390, "van de Hulst 1980")
        add("slab_matched", "Tt", label, p["tt"], p["tt_se"], 0.660960, "van de Hulst 1980")
        add("slab_matched", "Rd", label, p["rd"], p["rd_se"], 0.097182, "MCML 1.0 code")
        add("slab_matched", "Tt", label, p["tt"], p["tt_se"], 0.661307, "MCML 1.0 code")
        add("slab_matched", "A", label, p["abs"], p["abs_se"], 0.241511, "MCML 1.0 code")
        add("slab_matched", "Rsp+Rd+Tt+A", label, p["balance"], 0.0, 1.0, "energy conservation")
    # ---- 探针：semi_inf n=1.5（μa=10, μs=90, g=0）----
    for key, label in [("semi_inf_layer", "probe layer"), ("semi_inf_delta", "probe delta")]:
        p = probes[key]
        tot = p["rsp"] + p["rd"]
        se_tot = p["rd_se"]  # Rsp 无随机性
        add("semi_inf", "Rsp+Rd", label, tot, se_tot, 0.260000, "Giovanelli 1955")
        add("semi_inf", "Rsp+Rd", label, tot, se_tot, 0.259070, "MCML 1995 Table 6.2")
        add("semi_inf", "Rsp+Rd", label, tot, se_tot, 0.260790, "Prahl 1989")
        add("semi_inf", "Rsp+Rd", label, tot, se_tot, 0.259690, "GEANT4/GAMOS 2013")
        add("semi_inf", "Rd (diffuse)", label, p["rd"], p["rd_se"], 0.220104, "MCML 1.0 code")
        add("semi_inf", "Rsp+Rd+Tt+A", label, p["balance"], 0.0, 1.0, "energy conservation")
    # ---- 探针：异质密度团块（delta tracking）----
    p = probes["blob_delta"]
    add("hetero_blob", "Rsp+Rd+Tt+A", "probe delta", p["balance"], 0.0, 1.0, "energy conservation")

    # ---- 渲染器：背景=1 平板测试 ----
    for label, key, ref, src in [
        ("renderer: bg=1 matched slab (expect 1-A = 0.75838)", "matched", 0.758489, "1 - A (MCML 1.0 code A=0.241511)"),
        ("renderer: bg=1 semi_inf n=1.5 (expect Rsp+Rd = 0.2601)", "semi_inf", 0.260104, "Rsp+Rd (MCML 1.0 code)"),
        ("renderer: bg=1 white furnace (expect 1.0)", "furnace", 1.0, "white furnace (σa=0)"),
    ]:
        if label not in render:
            print(f"[warn] 日志中缺少渲染器测试: {label}")
            continue
        r = render[label]
        add(key, "radiance (bg=1)", "renderer", r["R"], r["se"], ref, src)

    # ---- 渲染器：太阳角度测试 vs 探针角度分布 ----
    mu_l = load_mu("slab_matched")
    mu_d = load_mu("slab_matched_delta")
    ang_rows = []
    # 日志中三条太阳测试共享同一节标题，按出现顺序匹配
    sun_vals = []
    with open(os.path.join(RES, "v05_validate.log")) as f:
        lines = f.readlines()
    in_sec = False
    for line in lines:
        s = line.strip()
        if s.startswith("-- "):
            in_sec = "sun angular" in s
        m = re.search(r"stats center_linear R=([\d.]+) G=([\d.]+) B=([\d.]+) \(R se=([\d.]+)", s)
        if in_sec and m:
            sun_vals.append((float(m.group(1)), float(m.group(4))))
    for ang, (val, se) in zip([0, 30, 60], sun_vals):
        mu = np.cos(np.deg2rad(ang))
        # 探针：L_r(μ) = (dR/dΩ)/μ，在 μ 处线性插值 bin 中心值
        lr_l = np.interp(mu, mu_l["mu_center"], mu_l["rd_density"] / mu_l["mu_center"])
        lr_d = np.interp(mu, mu_d["mu_center"], mu_d["rd_density"] / mu_d["mu_center"])
        # 探针 bin 标准误（除以 μ 近似）
        se_l = np.interp(mu, mu_l["mu_center"], mu_l["rd_density_se"] / mu_l["mu_center"])
        ang_rows.append((ang, mu, val, se, lr_l, se_l, lr_d))
        add("sun_angular", f"L_r(θ={ang}°, μ={mu:.3f})", "renderer", val, se, lr_l, "probe layer L_r(μ) (interp)")
        add("sun_angular", f"L_r(θ={ang}°, μ={mu:.3f})", "renderer", val, se, lr_d, "probe delta L_r(μ) (interp)")

    with open(os.path.join(RES, "v05_validation_summary.csv"), "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=["test", "quantity", "method", "value", "se", "reference", "reference_source", "diff", "rel_error"])
        w.writeheader()
        w.writerows(rows)

    # 打印
    print(f"{'test':<14}{'quantity':<24}{'method':<14}{'value':>10}{'se':>9}{'ref':>10}{'diff':>10}{'rel':>10}  source")
    for r in rows:
        print(f"{r['test']:<14}{r['quantity']:<24}{r['method']:<14}{r['value']:>10}{r['se']:>9}{r['reference']:>10}{r['diff']:>10}{r['rel_error']:>10}  {r['reference_source']}")

    # ---- 图：L_r(μ) 探针 vs 渲染器 ----
    fig, ax = plt.subplots(figsize=(6.4, 4.2), dpi=160)
    ax.errorbar(mu_l["mu_center"], mu_l["rd_density"] / mu_l["mu_center"],
                yerr=mu_l["rd_density_se"] / mu_l["mu_center"], fmt="o", ms=3, lw=0.8,
                color="#1f77b4", label="probe layer (MCML weight method)")
    ax.plot(mu_d["mu_center"], mu_d["rd_density"] / mu_d["mu_center"], "--", lw=1.2,
            color="#ff7f0e", label="probe delta tracking")
    if ang_rows:
        ax.errorbar([r[1] for r in ang_rows], [r[2] for r in ang_rows], yerr=[r[3] for r in ang_rows],
                    fmt="s", ms=6, color="#d62728", capsize=3, label="renderer (sun, 0°/30°/60°)")
    ax.set_xlabel("μ = cos θ (exit direction)")
    ax.set_ylabel("L_r(μ)  [1/sr per unit irradiance]")
    ax.set_title("v0.5 angular distribution: slab_matched (μa=10, μs=90, g=0.75, d=0.02)", fontsize=10)
    ax.grid(alpha=0.3)
    ax.legend(fontsize=8)
    fig.tight_layout()
    fig.savefig(os.path.join(RES, "v05_angular.png"))
    print("wrote results/v05_validation_summary.csv, results/v05_angular.png")


if __name__ == "__main__":
    main()
