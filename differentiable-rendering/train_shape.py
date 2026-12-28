"""可微渲染 · 形状优化（顶点位移）

目标形状是一个"被改过"的网格（各向异性缩放 + 局部凸起），只给 2 个视角的轮廓图；
优化每个顶点的位移 dV，使可微软光栅化的轮廓逼近目标，同时用"边长变化"正则保持局部形状。

用法:
  python train_shape.py [--mesh cad_model.obj] [--steps 300] [--size 128] [--out results]
"""
import argparse
import json
import os
import time

import numpy as np
import torch
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

from diffrender import (load_obj, normalize, vertex_cluster, edge_index, look_at, intrinsics,
                        soft_rasterize, hard_rasterize, shade_faces, silhouette_iou_loss, iou_score)

DEFAULT_MESH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "wrench_lowpoly.obj")


def to_np(img):
    return img.detach().cpu().numpy()


def save_obj(path, V, F):
    with open(path, "w") as f:
        for v in V:
            f.write(f"v {v[0]:.6f} {v[1]:.6f} {v[2]:.6f}\n")
        for tri in F:
            f.write(f"f {tri[0] + 1} {tri[1] + 1} {tri[2] + 1}\n")


def deform_target(V):
    """目标形变：x 拉长 12%、z 压扁 15%，并在 x≈0.25 处沿 +z 加一个高斯凸起。"""
    Vd = V.clone()
    Vd[:, 0] = Vd[:, 0] * 1.12
    Vd[:, 2] = Vd[:, 2] * 0.85
    bump = 0.10 * torch.exp(-((V[:, 0] - 0.25) / 0.10) ** 2)
    Vd[:, 2] = Vd[:, 2] + bump
    return Vd


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mesh", default=DEFAULT_MESH)
    ap.add_argument("--steps", type=int, default=300)
    ap.add_argument("--size", type=int, default=128)
    ap.add_argument("--cluster", type=int, default=10)
    ap.add_argument("--lr", type=float, default=0.01)
    ap.add_argument("--w-edge", type=float, default=0.5, help="边长变化正则权重")
    ap.add_argument("--k-start", type=float, default=2.0, help="轮廓软边锐度起点（每像素）")
    ap.add_argument("--k-end", type=float, default=5.0, help="轮廓软边锐度终点")
    ap.add_argument("--w-l2", type=float, default=0.05, help="位移 L2 正则权重")
    ap.add_argument("--out", default="results")
    ap.add_argument("--seed", type=int, default=0)
    ap.add_argument("--device", default="cuda" if torch.cuda.is_available() else "cpu")
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    torch.manual_seed(args.seed)
    np.random.seed(args.seed)
    dev = torch.device(args.device)
    H = W = args.size

    # ---------- 网格 ----------
    V_np, F_np = load_obj(args.mesh)
    V_np = normalize(V_np)
    V_np, F_np = vertex_cluster(V_np, F_np, res=args.cluster)
    V = torch.tensor(V_np, dtype=torch.float32, device=dev)
    F = torch.tensor(F_np, dtype=torch.long, device=dev)
    E_np = edge_index(F_np)
    E = torch.tensor(E_np, dtype=torch.long, device=dev)
    V_def = deform_target(V)
    print(f"mesh: {V.shape[0]} verts, {F.shape[0]} faces, {E.shape[0]} edges")

    # ---------- 两个视角 ----------
    views = [((0.0, 1.15, 1.35), (0.0, 0.0, 0.0), (0.0, 1.0, 0.0)),
             ((-1.05, 0.85, 0.95), (0.0, 0.0, 0.0), (0.0, 1.0, 0.0))]
    K = intrinsics(H, W, 40.0).to(dev)
    cams = [tuple(x.to(dev) for x in look_at(eye, tgt, up)) for eye, tgt, up in views]

    # 目标轮廓：目标形状的硬光栅化
    targets = []
    with torch.no_grad():
        for R, t in cams:
            colors = shade_faces(V_def, F, R)
            m, _ = hard_rasterize(V_def, F, colors, R, t, K, H, W)
            targets.append(m.float())

    def k_at(step):
        if args.steps <= 1 or args.k_end <= args.k_start:
            return args.k_end
        frac = step / (args.steps - 1)
        return args.k_start * (args.k_end / args.k_start) ** frac

    def render_views(V_cur, k_edge):
        outs = []
        for (R, t) in cams:
            colors = shade_faces(V_cur, F, R)
            outs.append(soft_rasterize(V_cur, F, colors, R, t, K, H, W, k_edge=k_edge))
        return outs

    dV = torch.zeros_like(V, requires_grad=True)
    opt = torch.optim.Adam([dV], lr=args.lr)
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, T_max=args.steps, eta_min=args.lr * 0.05)

    with torch.no_grad():
        init_outs = render_views(V, args.k_start)
        iou_init = [iou_score(o["mask"], tg) for o, tg in zip(init_outs, targets)]

    hist = {"total": [], "sil": [], "edge": [], "l2": []}
    t0 = time.time()
    for step in range(args.steps):
        opt.zero_grad()
        V_cur = V + dV
        outs = render_views(V_cur, k_at(step))
        l_sil = sum(silhouette_iou_loss(o["mask"], tg) for o, tg in zip(outs, targets)) / len(targets)
        # 边长变化正则：优化后边向量与原始边向量的差（保持局部形状、防止收缩/撕裂）
        e_cur = V_cur[E[:, 0]] - V_cur[E[:, 1]]
        e_ref = V[E[:, 0]] - V[E[:, 1]]
        l_edge = ((e_cur - e_ref) ** 2).sum(-1).mean()
        l_l2 = (dV ** 2).sum(-1).mean()
        loss = l_sil + args.w_edge * l_edge + args.w_l2 * l_l2
        loss.backward()
        opt.step()
        sched.step()
        hist["total"].append(float(loss))
        hist["sil"].append(float(l_sil))
        hist["edge"].append(float(l_edge))
        hist["l2"].append(float(l_l2))
        if step % 50 == 0 or step == args.steps - 1:
            print(f"step {step:4d}  loss={float(loss):.5f}  sil={float(l_sil):.5f}  edge={float(l_edge):.5f}  l2={float(l_l2):.5f}")
    elapsed = time.time() - t0

    with torch.no_grad():
        V_opt = V + dV
        opt_outs = render_views(V_opt, args.k_end)
        iou_final = [iou_score(o["mask"], tg) for o, tg in zip(opt_outs, targets)]
        verr_init = float((V - V_def).norm(dim=1).mean())
        verr_final = float((V_opt - V_def).norm(dim=1).mean())

    metrics = dict(
        mesh=args.mesh, verts=int(V.shape[0]), faces=int(F.shape[0]), size=H, steps=args.steps,
        seconds=round(elapsed, 2),
        iou_initial=[round(x, 4) for x in iou_init], iou_final=[round(x, 4) for x in iou_final],
        mean_vertex_err_initial=round(verr_init, 4), mean_vertex_err_final=round(verr_final, 4),
        loss_initial=round(hist["total"][0], 5), loss_final=round(hist["total"][-1], 5),
    )
    with open(os.path.join(args.out, "shape_metrics.json"), "w") as f:
        json.dump(metrics, f, indent=2, ensure_ascii=False)
    print(json.dumps(metrics, indent=2, ensure_ascii=False))

    # ---------- 可视化 ----------
    fig, axes = plt.subplots(2, 4, figsize=(14, 7))
    for row in range(2):
        R, t = cams[row]
        with torch.no_grad():
            _, c_gt = hard_rasterize(V_def, F, shade_faces(V_def, F, R), R, t, K, H, W)
        cols = [
            ("Target", to_np(c_gt)),
            (f"Initial  IoU={iou_init[row]:.3f}", to_np(init_outs[row]["color"])),
            (f"Optimized  IoU={iou_final[row]:.3f}", to_np(opt_outs[row]["color"])),
        ]
        for col, (title, img) in enumerate(cols):
            axes[row, col].imshow(np.clip(img, 0, 1))
            axes[row, col].set_title(f"view {row + 1}: {title}", fontsize=10)
            axes[row, col].axis("off")
        overlay = np.zeros((H, W, 3), dtype=np.float32)
        overlay[..., 0] = to_np(targets[row])
        overlay[..., 1] = to_np(opt_outs[row]["mask"] > 0.5)
        axes[row, 3].imshow(overlay)
        axes[row, 3].set_title("overlay (red=GT, green=pred)", fontsize=10)
        axes[row, 3].axis("off")
    plt.tight_layout()
    plt.savefig(os.path.join(args.out, "shape_compare.png"), dpi=110)
    plt.close(fig)

    fig, ax = plt.subplots(1, 2, figsize=(11, 3.6))
    ax[0].plot(hist["total"], label="total")
    ax[0].plot(hist["sil"], label="silhouette")
    ax[0].set_yscale("log")
    ax[0].set_xlabel("step")
    ax[0].set_title("Shape optimization loss")
    ax[0].legend()
    ax[0].grid(alpha=0.3)
    ax[1].plot(hist["edge"], label="edge-length change")
    ax[1].plot(hist["l2"], label="|dV|^2")
    ax[1].set_yscale("log")
    ax[1].set_xlabel("step")
    ax[1].set_title("Regularizers")
    ax[1].legend()
    ax[1].grid(alpha=0.3)
    plt.tight_layout()
    plt.savefig(os.path.join(args.out, "shape_loss.png"), dpi=110)
    plt.close(fig)

    save_obj(os.path.join(args.out, "shape_optimized.obj"), V_opt.detach().cpu().numpy(), F_np)
    save_obj(os.path.join(args.out, "shape_target.obj"), V_def.detach().cpu().numpy(), F_np)


if __name__ == "__main__":
    main()
