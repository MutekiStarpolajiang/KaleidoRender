"""可微软光栅化器（SoftRas 风格，纯 PyTorch，无 CUDA 扩展）。

核心思想：
  1. 把网格顶点投影到像素坐标（透视投影），整条链路都对顶点 / 位姿可导；
  2. 每个像素对每个三角形算"到三角形三条边的有向距离" δ（三角形内为正）；
  3. alpha = sigmoid(k * δ)：硬覆盖 0/1 变成软覆盖，梯度通过 δ 流回顶点；
  4. 轮廓 mask = 1 - Π(1 - alpha)（多个三角形覆盖的软并集）；
  5. 颜色用软 z-buffer：w = alpha * exp(-β * z_norm)，color = Σ w·c / Σ w。
"""
import math
import torch


def rodrigues(rvec):
    """轴角 (3,) → 旋转矩阵 (3,3)，在 rvec=0 处梯度也良定义。"""
    theta2 = (rvec * rvec).sum() + 1e-16
    theta = torch.sqrt(theta2)
    k = rvec / theta
    zero = torch.zeros((), dtype=rvec.dtype, device=rvec.device)
    K = torch.stack([
        torch.stack([zero, -k[2], k[1]]),
        torch.stack([k[2], zero, -k[0]]),
        torch.stack([-k[1], k[0], zero]),
    ])
    return torch.eye(3, dtype=rvec.dtype, device=rvec.device) + torch.sin(theta) * K + (1.0 - torch.cos(theta)) * (K @ K)


def look_at(eye, target, up):
    """Look-at 相机：返回 (R, t) 使 p_cam = R @ p_world + t（x 右、y 下、z 前）。"""
    eye = torch.as_tensor(eye, dtype=torch.float32)
    target = torch.as_tensor(target, dtype=torch.float32)
    up = torch.as_tensor(up, dtype=torch.float32)
    f = target - eye
    f = f / f.norm()
    r = torch.linalg.cross(f, up)
    r = r / r.norm()
    u = torch.linalg.cross(r, f)
    R = torch.stack([r, -u, f], 0)
    t = -(R @ eye)
    return R, t


def intrinsics(H, W, fov_deg):
    """针孔相机内参矩阵 K (3,3)。"""
    f = 0.5 * H / math.tan(math.radians(fov_deg) / 2.0)
    return torch.tensor([[f, 0.0, W / 2.0], [0.0, f, H / 2.0], [0.0, 0.0, 1.0]], dtype=torch.float32)


def project(verts, R, t, K):
    """透视投影：verts (V,3) 世界坐标 → uv (V,2) 像素坐标、z (V,) 深度。"""
    pc = verts @ R.T + t
    z = pc[:, 2].clamp(min=1e-3)
    u = K[0, 0] * pc[:, 0] / z + K[0, 2]
    v = K[1, 1] * pc[:, 1] / z + K[1, 2]
    return torch.stack([u, v], -1), z


def _cross2(a, b):
    return a[..., 0] * b[..., 1] - a[..., 1] * b[..., 0]


def _seg_dist2(p, a, b):
    """点 p 到线段 ab 的距离平方。p: (F,P,2)，a,b: (F,1,2)。"""
    ab = b - a
    t = ((p - a) * ab).sum(-1) / (ab * ab).sum(-1).clamp(min=1e-12)
    t = t.clamp(0.0, 1.0)
    q = a + t[..., None] * ab
    return ((p - q) ** 2).sum(-1)


def _triangle_terms(verts, faces, R, t, K, H, W):
    """逐像素 × 逐三角形的几何量：有向边距 delta（内部为正、外部为负）、插值深度 z、有效性 ok。"""
    uv, z = project(verts, R, t, K)
    device = verts.device
    ys, xs = torch.meshgrid(
        torch.arange(H, dtype=verts.dtype, device=device),
        torch.arange(W, dtype=verts.dtype, device=device),
        indexing="ij",
    )
    pix = torch.stack([xs.reshape(-1) + 0.5, ys.reshape(-1) + 0.5], -1)     # (P,2)

    a, b, c = uv[faces[:, 0]], uv[faces[:, 1]], uv[faces[:, 2]]             # (F,2)
    za, zb, zc = z[faces[:, 0]], z[faces[:, 1]], z[faces[:, 2]]             # (F,)

    area2 = _cross2(b - a, c - a)                                           # (F,) 有向面积×2
    # 面积门控：投影后面积 < 0.5 px² 的三角形（侧视成线 / 聚类产生的细条）不参与
    ok = area2.abs() > 0.5
    area2_safe = torch.where(ok, area2, torch.ones_like(area2))

    # 重心坐标（分子分母同号，所以与三角形绕向无关）
    w0 = _cross2((c - b)[:, None], pix[None] - b[:, None]) / area2_safe[:, None]
    w1 = _cross2((a - c)[:, None], pix[None] - c[:, None]) / area2_safe[:, None]
    w2 = _cross2((b - a)[:, None], pix[None] - a[:, None]) / area2_safe[:, None]

    # 内部：到三条边所在直线的有向距离（正 = 内部），单位像素
    l0 = ((c - b).norm(dim=1) + 1e-8)[:, None]
    l1 = ((a - c).norm(dim=1) + 1e-8)[:, None]
    l2 = ((b - a).norm(dim=1) + 1e-8)[:, None]
    abs_area = area2.abs()[:, None]
    d_in = torch.minimum(torch.minimum(w0 * abs_area / l0, w1 * abs_area / l1), w2 * abs_area / l2)

    # 外部：到三条边"线段"的真实距离（取负）。注意必须用线段而不是无限直线，
    # 否则细长/退化三角形的三条边线近似共线，会把外侧大片像素误判为内部。
    A, B, C = a[:, None], b[:, None], c[:, None]
    d_out = torch.minimum(torch.minimum(_seg_dist2(pix[None], B, C), _seg_dist2(pix[None], C, A)),
                          _seg_dist2(pix[None], A, B)).clamp(min=1e-12).sqrt()
    inside = (w0 > 0) & (w1 > 0) & (w2 > 0)
    delta = torch.where(inside, d_in, -d_out)                               # (F,P)

    # 插值深度：三角形内用重心插值；三角形外用"重心坐标截断到单纯形"得到最近点的深度
    # （直接用未截断的重心坐标外推，外部像素的深度会乱跑，污染软 z-buffer）
    z_in = w0 * za[:, None] + w1 * zb[:, None] + w2 * zc[:, None]
    wc0, wc1, wc2 = w0.clamp(min=0.0), w1.clamp(min=0.0), w2.clamp(min=0.0)
    wsum = (wc0 + wc1 + wc2).clamp(min=1e-8)
    z_out = (wc0 * za[:, None] + wc1 * zb[:, None] + wc2 * zc[:, None]) / wsum
    z_min = z.detach().min().clamp(min=1e-3)
    z_max = z.detach().max()
    z_tri = torch.where(inside, z_in, z_out).clamp(z_min, z_max)            # (F,P)
    return dict(delta=delta, z_tri=z_tri, ok=ok, z_min=z_min, z_max=z_max, P=pix.shape[0])


def soft_rasterize(verts, faces, face_colors, R, t, K, H, W,
                   k_edge=1.0, beta_depth=60.0, eps=1e-6):
    """可微软光栅化。

    参数:
      verts (V,3) 世界坐标（可带梯度）; faces (F,3); face_colors (F,3)
      R (3,3), t (3,): 世界 → 相机;  K (3,3): 内参
      k_edge: 轮廓软边锐度（每像素），越大越接近硬光栅化
      beta_depth: 软 z-buffer 深度衰减（对归一化深度）
    返回 dict: mask (H,W), color (H,W,3), depth (H,W)
    """
    terms = _triangle_terms(verts, faces, R, t, K, H, W)
    delta, z_tri, ok, z_min, z_max, P = terms["delta"], terms["z_tri"], terms["ok"], terms["z_min"], terms["z_max"], terms["P"]

    alpha = torch.sigmoid(k_edge * delta) * ok[:, None].to(delta.dtype)     # (F,P)
    # 软 z-buffer：按"相对该像素最近表面"的深度差衰减（平移不变，背面被压到 ~0）
    # 只在真正覆盖该像素（alpha>0.05）的三角形里取最近深度，避免外部外推值污染
    cover = alpha > 0.05
    z_masked = torch.where(cover, z_tri, torch.full_like(z_tri, 1e9))
    z_pix_min = z_masked.detach().min(dim=0).values                         # (P,)
    z_pix_min = torch.where(z_pix_min > 1e8, torch.full_like(z_pix_min, z_max), z_pix_min)
    w = alpha * torch.exp(-beta_depth * (z_tri - z_pix_min[None]))          # (F,P)

    sum_w = w.sum(0)                                                        # (P,)
    color = (w[:, :, None] * face_colors[:, None, :]).sum(0) / (sum_w[:, None] + eps)
    depth = (w * z_tri).sum(0) / (sum_w + eps)
    mask = 1.0 - torch.prod(1.0 - alpha, dim=0)                             # 软并集

    return dict(mask=mask.reshape(H, W),
                color=color.reshape(H, W, 3),
                depth=depth.reshape(H, W))


@torch.no_grad()
def hard_rasterize(verts, faces, face_colors, R, t, K, H, W):
    """硬光栅化（z-buffer），只用来生成目标图像 / 评估。返回 mask (H,W) bool, color (H,W,3)。"""
    terms = _triangle_terms(verts, faces, R, t, K, H, W)
    delta, z_tri, ok = terms["delta"], terms["z_tri"], terms["ok"]
    inside = (delta > 0) & ok[:, None]
    z = torch.where(inside, z_tri, torch.full_like(z_tri, 1e30))
    z_best, idx = z.min(0)                                                      # (P,)
    hit = z_best < 1e29
    color = face_colors[idx] * hit[:, None].to(face_colors.dtype)
    return hit.reshape(H, W), color.reshape(H, W, 3)


def shade_faces(verts, faces, R, base_color=(0.90, 0.50, 0.20), light_dir=(-0.45, -0.55, -0.70),
                pattern_freq=2.0):
    """给每个三角形一个相机空间 Lambert 着色 + 物体空间条纹纹理（提供光度线索，随位姿变化而可导）。"""
    v0, v1, v2 = verts[faces[:, 0]], verts[faces[:, 1]], verts[faces[:, 2]]
    n = torch.linalg.cross(v1 - v0, v2 - v0)
    n = n / (n.norm(dim=1, keepdim=True) + 1e-12)
    n_cam = n @ R.T                                                             # (F,3) 相机空间法线
    L = torch.as_tensor(light_dir, dtype=verts.dtype, device=verts.device)
    L = L / L.norm()
    lam = (n_cam @ L).clamp(min=0.0)
    base = torch.as_tensor(base_color, dtype=verts.dtype, device=verts.device)
    color = base[None, :] * (0.25 + 0.75 * lam[:, None])
    if pattern_freq > 0:
        centroid = (v0 + v1 + v2) / 3.0
        stripe = 0.5 + 0.5 * torch.sin(2.0 * math.pi * pattern_freq * centroid[:, 0] + 0.6)
        color = color * (0.55 + 0.45 * stripe[:, None])                         # 物体空间条纹
    return color
