# differentiable-rendering — 可微软光栅化与位姿/形状优化

- 路径：`differentiable-rendering/`（纯 PyTorch，RTX 3080 Ti 上约 25 s / 实验；CPU 也能跑，约慢 5–10 倍）
- 定位：把"硬光栅化"换成"可微软光栅化"（SoftRas 风格），用梯度直接优化**位姿（6-DoF）**和**顶点形状**——对应 OTRC 里 CAD 轮廓可微优化的连续版本
- 环境：`pip install torch matplotlib numpy`（torch 2.3.0+cu121 下验证）
- 状态：两个实验均已跑通并出图（位姿 IoU 0.375→0.978、旋转误差 22°→1.35°；形状 IoU 0.637/0.686→0.995/0.996）

![pose](results/pose_compare.png)

![shape](results/shape_compare.png)

## 1. 目录结构

```
differentiable-rendering/
  diffrender/
    __init__.py
    mesh.py        OBJ 加载、归一化、顶点聚类简化（1.5 万面 → 578 面低模）、面法线、边表
    rasterizer.py  Rodrigues / look_at / intrinsics / project；soft_rasterize（可微软光栅化）、
                   hard_rasterize（z-buffer 目标图）、shade_faces（Lambert + 条纹纹理）
    losses.py      soft IoU 轮廓损失、带掩码 L1 光度损失
  train_pose.py    位姿优化：给定目标轮廓+着色图，优化轴角 rvec 与平移 t（Adam）
  train_shape.py   形状优化：给定 2 视角目标轮廓，优化每顶点位移 dV（边长变化正则）
  scripts/
    run_demo.sh    依次跑两个实验
  results/
    pose_compare.png / pose_loss.png / pose_metrics.json
    shape_compare.png / shape_loss.png / shape_metrics.json
    shape_optimized.obj / shape_target.obj
```

## 2. 运行

```bash
cd differentiable-rendering
bash scripts/run_demo.sh                      # 两个实验一起跑（GPU 约 1 分钟）

# 单独跑
PY=python3
$PY train_pose.py  --out results              # 位姿优化（默认 500 步，128×128）
$PY train_shape.py --out results              # 形状优化（默认 300 步，128×128）
```

常用参数：`--steps`、`--size`、`--cluster`（顶点聚类分辨率，默认 10）、`--k-start/--k-end`（软边锐度退火）、`--lr-rot/--lr-t`、`--mesh`。

## 3. 实现要点

- **可微软光栅化**（`diffrender/rasterizer.py`）：
  1. 顶点透视投影 `project` 得到像素坐标 uv 和深度 z，整条链路对顶点 / 位姿可导；
  2. 对每个"像素 × 三角形"算重心坐标 (w0,w1,w2) 与**有向距离 δ**（内部为正）：
     内部用点到三条边直线的距离 `w_i·|area2|/l_i` 取最小；外部用点到三条边**线段**的距离取负；
  3. `alpha = sigmoid(k·δ)`：硬覆盖 0/1 变软覆盖，梯度经 δ 流回顶点；
  4. 轮廓 `mask = 1 − Π(1 − alpha)`（软并集，也是"至少一个三角形覆盖"的概率）；
  5. 软 z-buffer：`w = alpha · exp(−β (z − z_pix_min))`，`color = Σ w·c / Σ w`，
     `z_pix_min` 是每个像素上真正覆盖（alpha>0.05）的三角形里的最近深度——按像素相对深度衰减，平移不变；
  6. `hard_rasterize`：同一套几何量 + 硬 z-buffer，用来生成目标图像和评估。
- **损失**（`losses.py`）：`silhouette_iou_loss = 1 − Σ(p·g)/(Σp+Σg−Σpg)`；`photometric_loss` 是目标轮廓内的 L1。
- **位姿优化**（`train_pose.py`）：`R = R_gt @ Rodrigues(rvec)`，参数 `rvec`(3) + `t`(3)；
  目标图 = GT 位姿的硬光栅化（轮廓 + Lambert 着色 + 物体空间条纹纹理，提供光度线索）；
  初始扰动 22° 旋转 + 平移 0.14；Adam（lr_rot 0.02 / lr_t 0.01）+ 余弦退火；损失 = 轮廓 + 0.05×光度。
- **形状优化**（`train_shape.py`）：目标形状 = 原网格 x 拉长 12%、z 压扁 15%、x≈0.25 处加高斯凸起；
  2 个视角的轮廓监督；参数 `dV`(V×3)；损失 = 平均轮廓损失 + 0.5×边长变化正则 + 0.05×|dV|²。
- **网格简化**：仓库自带的 `assets/wrench_lowpoly.obj` 是 XYZ-IBD 扳手 CAD（7461 顶点 / 14872 面）经顶点聚类（`vertex_cluster`，res=10）
  得到的 578 面低模；脚本读入后还会再做一次聚类（→ 200 顶点 / 457 面）。否则"像素 × 三角形"的张量（128×128×14872）在显存里放不下。

## 4. 调试记录（踩过的坑）

1. **退化细长三角形 → 半平面误判**：外部像素用"到三条边**无限直线**的距离"时，细长三角形的三条边线近似共线，
   外侧大片像素三个距离都为正 → 掩码覆盖整幅图（初始 IoU 只有 0.19、满屏条纹）。
   修复：外部改用点到三条边**线段**的真实距离，并加面积门控 `|area2| > 0.5 px²`。
2. **软边锐度 k 要退火**：k=1 时每个三角形软尾约 ±2 px，几百个三角形软尾叠加把掩码"养胖"（IoU 0.79 卡住、旋转停在 20°）；
   远处梯度也几乎为 0。改成 k: 2.0 → 5.0 几何退火后，IoU 0.98、旋转误差 ~1°。
   （k 太小会卡住，k 从 0.3–0.5 起步反而会掉进 180° 对称局部最优，见 `--k-start` 扫描。）
3. **软 z-buffer 的深度归一化**：最初用全场景 `z_norm=(z−z_min)/(z_max−z_min)` 再 `exp(−β·z_norm)`，
   物体倾斜时背面权重≈0、颜色全黑；而且 `z_min = z.min().clamp(max=1e-3)` 把下限写成了上限，导致 z 被截到 0.001。
   修复：`clamp(min=1e-3)`；软 z-buffer 改为**逐像素相对最近深度** `exp(−β(z−z_pix_min))`；
   三角形外像素的深度用"重心坐标截断到单纯形"的最近点深度，避免外推值污染 `z_pix_min`。
4. **位置/尺度**：目标图像与预测用**同一个聚类后的网格**生成，保证问题可解（否则目标本身无法被模型表示）。

## 5. 结果

| 实验 | 指标 | 初始 | 优化后 |
|---|---|---|---|
| 位姿优化（500 步，22 s） | 轮廓 IoU | 0.375 | **0.978** |
| | 旋转误差 | 22.0° | **1.35°** |
| | 平移误差 | 0.141 | **0.011** |
| 形状优化（300 步，22 s） | 视角 1 IoU | 0.637 | **0.995** |
| | 视角 2 IoU | 0.686 | **0.996** |
| | 平均顶点误差 | 0.052 | 0.063 |

说明：形状优化只靠 2 个视角的轮廓，深度方向不可观，平均顶点误差没有下降（0.052→0.063）——轮廓完全对上但 3D 形状并不唯一，
这正是"可微渲染 + 轮廓监督"的经典病态性，需要多视角/深度/正则来约束。

## 6. 学习任务（按顺序做）

- [ ] **跑通并观察**：跑 `train_pose.py`，看 `pose_loss.png` 的轮廓/光度两条曲线；把 `--steps` 改成 100/300/500 看收敛速度。
- [ ] **梯度校验**：用 `torch.autograd.gradcheck` 或有限差分验证 `soft_rasterize` 对顶点坐标、`rvec`、`t` 的梯度（注意用 float64 小图）。
- [ ] **扫描 k 与初始扰动**：`--k-start 0.5 --k-end 3.0` 会掉进 180° 局部最优（IoU 仍 ~0.9 但旋转误差 77°）——思考轮廓损失的对称性歧义，以及光度项/纹理如何破对称。
- [ ] **只留轮廓、去掉光度项**：`--photo-weight 0` 对比结果；再加一个"只有轮廓、没有纹理"的目标图，观察 180° 歧义。
- [ ] **多尺度 / 多视角**：把位姿优化改成 3 个视角联合（循环 3 个相机渲染、损失取平均），看是否更稳。
- [ ] **形状优化加深度监督**：给 `train_shape.py` 加目标深度图（`hard_rasterize` 已经返回几何量，可加 depth 输出），看顶点误差能否下降。
- [ ] **换硬 z-buffer**：把软 z-buffer 的 `exp(−βΔz)` 换成真正的 argmin（不可导），对比梯度与结果，理解"软"在哪里起作用。
- [ ] **与 OTRC 的轮廓带方法对比**：把 `xyzibd-3dgs` 的"距离变换 + 轮廓带 L1"和这里的"软轮廓 IoU"在同一网格上对比收敛与速度。
- [ ] **进阶**：用 `nvdiffrast` 或 `pytorch3d` 的官方光栅化器替换 `soft_rasterize`，对比速度与数值。

## 7. 与 OTRC 主线的关系

- `xyzibd-3dgs` 的 CAD 轮廓优化是**离散版**：把 CAD 投影成轮廓，对距离变换做梯度下降（只优化轮廓带内的高斯）；
  本项目是**连续版**：轮廓本身就是顶点坐标的光滑函数，梯度直接流到顶点/位姿。
- 位姿优化对应 XYZ-IBD / BOP 的 6D 位姿任务（粗位姿 → 可微渲染精修），是 FoundationPose 一类方法的核心模块；
- 形状优化对应"CAD 模型与真实物体有偏差"时的在线形状校正（工业检测里常见）。

## 8. 延伸阅读

- Liu et al., *Soft Rasterizer: A Differentiable Renderer for Image-based 3D Reasoning*, ICCV 2019
- Chen et al., *DIB-R: Learning to Predict 3D Objects with an Interpreter*, NeurIPS 2019
- Laine et al., *Modular Primitives for High-Performance Differentiable Rendering*（nvdiffrast）, 2020
- Kato et al., *Differentiable Rendering: A Survey*, 2020
- Ravi et al., *Accelerating 3D Deep Learning with PyTorch3D*, 2020
