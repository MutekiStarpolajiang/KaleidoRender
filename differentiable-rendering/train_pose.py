"""可微渲染 · 位姿优化（6-DoF）

给定目标物体的轮廓 + 着色图（由 GT 位姿硬光栅化得到），从带扰动的初始位姿出发，
用可微软光栅化 + Adam 优化轴角 rvec 与平移 t，让渲染结果逼近目标。

用法:
  python train_pose.py [--mesh cad_model.obj] [--steps 500] [--size 128] [--out results]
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

from diffrender import (load_obj, normalize, vertex_cluster, rodrigues, look_at, intrinsics,
                        soft_rasterize, hard_rasterize, shade_faces, silhouette_iou_loss, iou_score,
                        photometric_loss)

DEFAULT_MESH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "wrench_lowpoly.obj")


def to_np(img):
    return img.detach().cpu().numpy()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mesh", default=DEFAULT_MESH)
    ap.add_argument("--steps", type=int, default=500)
    ap.add_argument("--size", type=int, default=128)
    ap.add_argument("--cluster", type=int, default=10, help="顶点聚类网格分辨率（越大越精细、越慢）")
    ap.add_argument("--lr-rot", type=float, default=0.02)
    ap.add_argument("--lr-t", type=float, default=0.01)
    ap.add_argument("--photo-weight", type=float, default=0.05)
    ap.add_argument("--k-start", type=float, default=2.0, help="轮廓软边锐度起点（每像素），小=更软、梯度传得更远")
    ap.add_argument("--k-end", type=float, default=5.0, help="轮廓软边锐度终点（几何退火到该值）")
    ap.add_argument("--out", default="results")
    ap.add_argument("--seed", type=int, default=0)
    ap.add_argument("--device", default="cuda" if torch.cuda.is_available() else "cpu")
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    torch.manual_seed(args.seed)
    np.random.seed(args.seed)
    dev = torch.device(args.device)
    H = W = args.size

    # ---------- 网格：加载 → 归一化 → 顶点聚类简化 ----------
    V_np, F_np = load_obj(args.mesh)
    V_np = normalize(V_np)
    V_np, F_np = vertex_cluster(V_np, F_np, res=args.cluster)
    V = torch.tensor(V_np, dtype=torch.float32, device=dev)
    F = torch.tensor(F_np, dtype=torch.long, device=dev)
    print(f"mesh: {V.shape[0]} verts, {F.shape[0]} faces  (cluster res={args.cluster})")

    # ---------- 相机与 GT 位姿 ----------
    eye, target, up = (0.0, 1.15, 1.35), (0.0, 0.0, 0.0), (0.0, 1.0, 0.0)
    R_gt, t_gt = look_at(eye, target, up)
    R_gt, t_gt = R_gt.to(dev), t_gt.to(dev)
    K = intrinsics(H, W, 40.0).to(dev)

    # 目标图像：GT 位姿下的硬光栅化（轮廓 + Lambert 着色）
    with torch.no_grad():
        colors_gt = shade_faces(V, F, R_gt)
        mask_gt, color_gt = hard_rasterize(V, F, colors_gt, R_gt, t_gt, K, H, W)
        mask_gt_f = mask_gt.float()

    # ---------- 扰动初始位姿 ----------
    axis = torch.tensor([0.3, 1.0, 0.4], device=dev)
    axis = axis / axis.norm()
    rvec_pert = axis * np.deg2rad(22.0)
    t_pert = torch.tensor([0.10, -0.06, 0.08], device=dev)

    rvec = rvec_pert.clone().requires_grad_(True)              # R = R_gt @ Rodrigues(rvec)
    t = (t_gt + t_pert).clone().requires_grad_(True)
    opt = torch.optim.Adam([{"params": [rvec], "lr": args.lr_rot},
                            {"params": [t], "lr": args.lr_t}])
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, T_max=args.steps, eta_min=args.lr_rot * 0.05)

    def k_at(step):
        if args.steps <= 1 or args.k_end <= args.k_start:
            return args.k_end
        frac = step / (args.steps - 1)
        return args.k_start * (args.k_end / args.k_start) ** frac

    def render(rvec_, t_, k_edge):
        R = R_gt @ rodrigues(rvec_)
        colors = shade_faces(V, F, R)
        return soft_rasterize(V, F, colors, R, t_, K, H, W, k_edge=k_edge)

    def rot_error_deg():
        with torch.no_grad():
            R_err = R_gt @ rodrigues(rvec) @ R_gt.T
            c = ((R_err.diagonal().sum() - 1.0) * 0.5).clamp(-1.0, 1.0)
            return float(torch.rad2deg(torch.acos(c)))

    # 初始状态
    with torch.no_grad():
        init_out = render(rvec, t, args.k_start)
        iou_init = iou_score(init_out["mask"], mask_gt_f)
        rot_init = rot_error_deg()
        t_init_err = float((t - t_gt).norm())
        init_mask = init_out["mask"].clone()
        init_color = init_out["color"].clone()

    # ---------- 优化 ----------
    hist = {"total": [], "sil": [], "photo": []}
    t0 = time.time()
    for step in range(args.steps):
        opt.zero_grad()
        out = render(rvec, t, k_at(step))
        l_sil = silhouette_iou_loss(out["mask"], mask_gt_f)
        l_photo = photometric_loss(out["color"], color_gt, mask_gt_f)
        loss = l_sil + args.photo_weight * l_photo
        loss.backward()
        opt.step()
        sched.step()
        hist["total"].append(float(loss))
        hist["sil"].append(float(l_sil))
        hist["photo"].append(float(l_photo))
        if step % 50 == 0 or step == args.steps - 1:
            print(f"step {step:4d}  loss={float(loss):.5f}  sil={float(l_sil):.5f}  photo={float(l_photo):.5f}"
                  f"  rot_err={rot_error_deg():6.2f} deg  t_err={float((t - t_gt).norm()):.4f}")
    elapsed = time.time() - t0

    # ---------- 最终评估 ----------
    with torch.no_grad():
        out = render(rvec, t, args.k_end)
        iou_final = iou_score(out["mask"], mask_gt_f)
        rot_final = rot_error_deg()
        t_final_err = float((t - t_gt).norm())
        opt_mask = out["mask"].clone()
        opt_color = out["color"].clone()

    metrics = dict(
        mesh=args.mesh, verts=int(V.shape[0]), faces=int(F.shape[0]), size=H,
        steps=args.steps, seconds=round(elapsed, 2),
        iou_initial=round(iou_init, 4), iou_final=round(iou_final, 4),
        rot_err_deg_initial=round(rot_init, 2), rot_err_deg_final=round(rot_final, 3),
        t_err_initial=round(t_init_err, 4), t_err_final=round(t_final_err, 4),
        loss_initial=round(hist["total"][0], 5), loss_final=round(hist["total"][-1], 5),
    )
    with open(os.path.join(args.out, "pose_metrics.json"), "w") as f:
        json.dump(metrics, f, indent=2, ensure_ascii=False)
    print(json.dumps(metrics, indent=2, ensure_ascii=False))

    # ---------- 可视化 ----------
    fig, axes = plt.subplots(1, 4, figsize=(14, 3.8))
    panels = [
        ("Target (GT pose)", to_np(color_gt)),
        (f"Initial  IoU={iou_init:.3f}", to_np(init_color)),
        (f"Optimized  IoU={iou_final:.3f}", to_np(opt_color)),
    ]
    for ax, (title, img) in zip(axes[:3], panels):
        ax.imshow(np.clip(img, 0, 1))
        ax.set_title(title, fontsize=11)
        ax.axis("off")
    # 第 4 格：轮廓叠加（红=目标，绿=优化后，黄=重合）
    overlay = np.zeros((H, W, 3), dtype=np.float32)
    overlay[..., 0] = to_np(mask_gt_f)
    overlay[..., 1] = to_np(opt_mask > 0.5)
    axes[3].imshow(overlay)
    axes[3].set_title("Silhouette overlay\n(red=GT, green=pred, yellow=overlap)", fontsize=10)
    axes[3].axis("off")
    plt.tight_layout()
    plt.savefig(os.path.join(args.out, "pose_compare.png"), dpi=110)
    plt.close(fig)

    # 损失曲线
    fig, ax = plt.subplots(1, 2, figsize=(11, 3.6))
    ax[0].plot(hist["total"], label="total")
    ax[0].plot(hist["sil"], label="silhouette (1-IoU)")
    ax[0].set_yscale("log")
    ax[0].set_xlabel("step")
    ax[0].set_ylabel("loss (log)")
    ax[0].set_title("Pose optimization loss")
    ax[0].legend()
    ax[0].grid(alpha=0.3)
    ax[1].plot(hist["photo"], color="tab:orange")
    ax[1].set_xlabel("step")
    ax[1].set_ylabel("photometric L1")
    ax[1].set_title("Photometric loss")
    ax[1].grid(alpha=0.3)
    plt.tight_layout()
    plt.savefig(os.path.join(args.out, "pose_loss.png"), dpi=110)
    plt.close(fig)


if __name__ == "__main__":
    main()
