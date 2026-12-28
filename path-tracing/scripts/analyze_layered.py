#!/usr/bin/env python3
"""v0.5.1 多层介质探针验证结果汇总（tissue3 / skin2，layer 采样 vs delta tracking）

读取：
  results/v051_probe_{tissue3,skin2}_{layer,delta}_probe_summary.csv
  results/v051_probe_{tissue3,skin2}_{layer,delta}_probe_layers.csv
  results/v051_probe_{tissue3,skin2}_{layer,delta}_probe_mu.csv
参考值：
  官方 MCML 1.0 代码（t3.in / skin.in，见 ../tissue-optics-mc/reference/mcml_official/）
  MCML 手册（Wang et al. 1995）三层组织基准（表 6.6/6.7，Gardner 1992）
  tissue-optics-mc 本项目结果（10M 光子）
输出：
  results/v051_layered_summary.csv
  results/v051_layered_mu.png     （L_r(μ) = (dR/dΩ)/μ：Rd 与 Tt 角度分布）
"""
import csv
import os

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
RES = os.path.join(HERE, "..", "results")

# 官方 MCML 1.0 代码运行结果（reference/mcml_official/*_RAT.txt）
MCML1 = {
    "tissue3": {"rsp": 0.0243729, "rd": 0.237982, "tt": 0.0961292, "abs": 0.641516},
    "skin2":   {"rsp": 0.0277778, "rd": 0.409866, "tt": 0.291068,  "abs": 0.271288},
}
# MCML 手册表 6.6/6.7（三层组织，Gardner 1992）
HANDBOOK = {
    "tissue3": {"rd": 0.2375, "tt": 0.0965},
}
# tissue-optics-mc 的 10M 光子结果
TOMC = {
    ("tissue3", "layer"): {"rd": 0.237724, "tt": 0.096185, "abs": 0.641718},
    ("tissue3", "delta"): {"rd": 0.237952, "tt": 0.095933, "abs": 0.641743},
    ("skin2", "layer"):   {"rd": 0.410309, "tt": 0.289908, "abs": 0.272006},
}


def load_summary(preset, sampler):
    d = {}
    with open(os.path.join(RES, f"v051_probe_{preset}_{sampler}_probe_summary.csv")) as f:
        for row in csv.DictReader(f):
            try:
                d[row["key"]] = float(row["value"])
            except ValueError:
                d[row["key"]] = row["value"]
    return d


def load_mu(preset, sampler):
    return np.genfromtxt(os.path.join(RES, f"v051_probe_{preset}_{sampler}_probe_mu.csv"),
                         delimiter=",", names=True)


def load_layers(preset, sampler):
    return list(csv.DictReader(open(os.path.join(RES, f"v051_probe_{preset}_{sampler}_probe_layers.csv"))))


def main():
    rows = []

    def add(test, quantity, method, value, se, ref, ref_source):
        diff = value - ref
        rows.append({
            "test": test, "quantity": quantity, "method": method,
            "value": f"{value:.6f}", "se": f"{se:.6f}",
            "reference": f"{ref:.6f}", "reference_source": ref_source,
            "diff": f"{diff:.6f}", "rel_error": f"{diff / ref:.6f}" if ref else "",
        })

    for preset in ("tissue3", "skin2"):
        for sampler in ("layer", "delta"):
            p = load_summary(preset, sampler)
            label = f"probe {sampler}"
            ref = MCML1[preset]
            add(preset, "Rsp", label, p["rsp"], 0.0, ref["rsp"], "MCML 1.0 code")
            add(preset, "Rd", label, p["rd"], p["rd_se"], ref["rd"], "MCML 1.0 code")
            add(preset, "Tt", label, p["tt"], p["tt_se"], ref["tt"], "MCML 1.0 code")
            add(preset, "A", label, p["abs"], p["abs_se"], ref["abs"], "MCML 1.0 code")
            add(preset, "Rsp+Rd+Tt+A", label, p["balance"], 0.0, 1.0, "energy conservation")
            if preset in HANDBOOK:
                h = HANDBOOK[preset]
                add(preset, "Rd", label, p["rd"], p["rd_se"], h["rd"], "MCML 1995 handbook (Gardner 1992)")
                add(preset, "Tt", label, p["tt"], p["tt_se"], h["tt"], "MCML 1995 handbook (Gardner 1992)")
            t = TOMC.get((preset, sampler))
            if t:
                add(preset, "Rd", label, p["rd"], p["rd_se"], t["rd"], "tissue-optics-mc (10M)")
                add(preset, "Tt", label, p["tt"], p["tt_se"], t["tt"], "tissue-optics-mc (10M)")
                add(preset, "A", label, p["abs"], p["abs_se"], t["abs"], "tissue-optics-mc (10M)")

    with open(os.path.join(RES, "v051_layered_summary.csv"), "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=["test", "quantity", "method", "value", "se",
                                          "reference", "reference_source", "diff", "rel_error"])
        w.writeheader()
        w.writerows(rows)

    print(f"{'test':<9}{'quantity':<12}{'method':<13}{'value':>10}{'se':>9}{'ref':>10}{'diff':>10}{'rel':>10}  source")
    for r in rows:
        print(f"{r['test']:<9}{r['quantity']:<12}{r['method']:<13}{r['value']:>10}{r['se']:>9}"
              f"{r['reference']:>10}{r['diff']:>10}{r['rel_error']:>10}  {r['reference_source']}")

    # 每层吸收权重
    print("\nper-layer absorption (value ± se):")
    for preset in ("tissue3", "skin2"):
        for sampler in ("layer", "delta"):
            for r in load_layers(preset, sampler):
                print(f"  {preset:<8}{sampler:<6} layer {r['layer']}: A={float(r['abs']):.5f} ± {float(r['abs_se']):.5f}")

    # ---- 图：L_r(μ) = (dR/dΩ)/μ ----
    fig, axes = plt.subplots(1, 2, figsize=(10.4, 4.2), dpi=160)
    styles = {
        ("tissue3", "layer"): ("#1f77b4", "-"),
        ("tissue3", "delta"): ("#1f77b4", "--"),
        ("skin2", "layer"): ("#d62728", "-"),
        ("skin2", "delta"): ("#d62728", "--"),
    }
    for (preset, sampler), (color, ls) in styles.items():
        a = load_mu(preset, sampler)
        mu = a["mu_center"]
        for ax, key in ((axes[0], "rd"), (axes[1], "tt")):
            y = a[f"{key}_density"] / mu
            se = a[f"{key}_density_se"] / mu
            ax.errorbar(mu, y, yerr=se, fmt="o", ms=2.5, lw=0.8, color=color, ls=ls, alpha=0.85,
                        label=f"{preset} {sampler}")
    for ax, title in ((axes[0], "Rd: L_r(μ) = (dR/dΩ)/μ"), (axes[1], "Tt: L_r(μ) = (dR/dΩ)/μ")):
        ax.set_yscale("log")
        ax.set_xlabel("μ = cos θ (exit direction)")
        ax.set_ylabel("L_r(μ)  [1/sr per unit irradiance]")
        ax.set_title(title, fontsize=10)
        ax.grid(alpha=0.3)
        ax.legend(fontsize=8)
    fig.suptitle("v0.5.1 layered media probe: tissue3 (blue) / skin2 (red), layer vs delta tracking", fontsize=10)
    fig.tight_layout()
    fig.savefig(os.path.join(RES, "v051_layered_mu.png"))
    print("wrote results/v051_layered_summary.csv, results/v051_layered_mu.png")


if __name__ == "__main__":
    main()
