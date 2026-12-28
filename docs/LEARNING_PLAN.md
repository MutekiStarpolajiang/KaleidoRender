# 图形学实验室学习计划（三个学习项目 → OTRC 主线）

- 制定：2026-12-28
- 目标：用 `ray-tracing → path-tracing → differentiable-rendering` 三个从零实现的项目打通"图形学渲染"这条线，
  为 OTRC 主线（XYZ-IBD 3DGS + CAD 轮廓可微优化 + BOP 6D 位姿）和红鸟硕士作品集提供可验证的动手证据
- 总时长建议：**8–11 天**（每天 2–4 小时），2026-12-28 起，2027-01 中旬前全部完成

## 0. 三个项目一览

| 顺序 | 项目 | 核心概念 | 代码规模 | 运行时间 | 现有产出 |
|---|---|---|---|---|---|
| 1 | `ray-tracing/` | 光线求交、BVH、局部光照、软阴影、反射/折射/金属/玻璃 | C++17 ~900 行 | 0.5–0.8 s / 张（800×600） | `results/classic.png`、`results/mesh_wrench.png` |
| 2 | `path-tracing/` | 渲染方程、Monte Carlo、NEE、余弦半球采样、俄罗斯轮盘、火萤 | C++17 ~1000 行 | 54 s + 80 s（640×480，2025 spp） | `results/cornell.png`、`results/studio_wrench.png` |
| 3 | `differentiable-rendering/` | 可微软光栅化、软轮廓 IoU、6-DoF 位姿优化、顶点形状优化 | PyTorch ~700 行 | 26 s + 27 s（128×128，GPU） | `results/pose_*.png`、`results/shape_*.png`、指标 json |

每个项目目录下都有 `README.md`（目标 / 运行 / 实现要点 / 调试记录 / 学习任务 / 与 OTRC 的关系 / 延伸阅读），
**学习任务 checklist 就是逐日计划**。

## 1. 阶段一：ray-tracing（1–2 天）

**目标**：理解一帧图像是怎么"求交 + 着色"出来的，建立 BVH / 法线 / 投影的直觉。

- Day 1：`bash scripts/render_examples.sh` 跑通；用 `--spp 4/16/64` 观察软阴影噪声；读 `hittable.h`（Möller–Trumbore、BVH 中位数划分、叶子 ≤4）。
- Day 2：完成 README 学习任务 2–5（改材质参数、BVH 叶子阈值对比耗时、加轴对齐盒子、加条纹纹理）。
- **里程碑**：能解释为什么 Whitted 的反射"看起来对"但能量不守恒；能说出 BVH 把复杂度从 O(N) 降到 O(log N) 的原因。

## 2. 阶段二：path-tracing（3–4 天）

**目标**：把渲染方程真正用 Monte Carlo 采样出来，理解"方差"从哪来、怎么压。

- Day 3：`bash scripts/render_examples.sh` 跑通；用 `--spp 16/64/256` 看噪声按 1/√spp 下降；`--max-depth 1/2/4/8` 看色彩溢散。
- Day 4：读 `scene.h::trace`，对照 README §3 的 NEE 公式手推一遍 `pdf_solid` 转换；把 NEE 注释掉只留余弦采样，对比同 spp 噪声。
- Day 5：`--clamp 0` 看焦散火萤（README §4 的第二个坑）；加景深（薄透镜）或 MIS（平衡启发式）。
- Day 6：方差定量测量（均匀区域 std–spp 曲线）；**进阶**：BDPT / 光子映射二选一，消掉焦散火萤。
- **里程碑**：能写出 NEE 的完整估计式并解释每一项；能说清"直接光采样 vs BSDF 采样"各自适合什么场景、MIS 如何合并。

## 3. 阶段三：differentiable-rendering（3–5 天）

**目标**：把渲染器变成可导函数，用梯度做位姿 / 形状估计——直接对接 OTRC 与 BOP。

- Day 7：`bash scripts/run_demo.sh` 跑通；读 `diffrender/rasterizer.py`，手推 `delta`（内部边距 / 外部线段距离）与 `alpha = sigmoid(k·δ)` 的梯度流向。
- Day 8：做梯度校验（`gradcheck` / 有限差分）；扫描 `--k-start/--k-end`，复现 180° 对称局部最优（README §4 坑 2）。
- Day 9：多视角联合位姿优化（3 个相机）；给 `train_shape.py` 加深度监督，观察顶点误差是否下降。
- Day 10：与 `xyzibd-3dgs` 的"距离变换 + 轮廓带 L1"在同一网格上对比；用 `nvdiffrast`/`pytorch3d` 替换自写光栅化器对比速度。
- **里程碑**：能讲清 SoftRas 的"软轮廓 + 软 z-buffer"为什么可导、哪里不可导；能解释轮廓监督的深度病态性与正则的作用。

## 4. 与 OTRC 主线的衔接（学完每个项目后回到主线）

| 学习项目 | 直接迁移到 OTRC 的能力 |
|---|---|
| ray-tracing | 三角形投影 + BVH + 法线：`xyzibd-3dgs` 中 CAD 轮廓投影（逐三角形填充）的几何基础 |
| path-tracing | 物理正确渲染 = 合成数据管线（XYZ-IBD / 合成缺陷数据）；理解 3DGS / 神经渲染在近似什么 |
| differentiable-rendering | 位姿优化 = BOP 6D 位姿精修（粗位姿 → 可微渲染）；形状优化 = CAD 与实物偏差的在线校正；连续版轮廓损失 |

**建议的下一步（2027-01 起）**：
1. 把 `differentiable-rendering` 的位姿精修接到 BOP-Industrial / XYZ-IBD 的真实数据上（粗位姿来自检测器，可微渲染精修）；
2. 把 path-tracing 的渲染器用于生成带缺陷的合成训练数据（与 CVAA 2026 长尾纺织缺陷、MVA 少样本工业异常检测呼应）；
3. 三个学习项目 + OTRC 整理成公开 GitHub 仓库（见 §5）。

## 5. 作品集包装建议（参考 DreamRender 案例）

- **公开仓库 + 持续迭代**：把三个项目合并为一个公开仓库（即 `KaleidoRender`），README 放功能清单 + 结果图 + 运行方式，
  按 DreamRender 的做法持续提交（feature 列表：BVH / NEE / MIS / 景深 / 软光栅 / 位姿优化 / 形状优化 / 可微路径追踪…）；
- **技术报告**：每个项目 README 的"实现要点 + 调试记录"就是技术写作样本（体现"踩坑—诊断—修复"的工程能力）；
- **一条主线**：渲染器（从零实现）→ 可微渲染（梯度反推几何/位姿）→ 工业检测（XYZ-IBD / BOP / 点云异常），
  对应红鸟硕士"智能工业化 / 低空经济"方向。

## 6. 验收标准

- [ ] ray-tracing：两张示例图可复现；能独立加一个盒子/材质/景深；
- [ ] path-tracing：两张 2025 spp 示例图可复现；能解释 NEE 与火萤；至少完成 MIS 或景深之一；
- [ ] differentiable-rendering：位姿 IoU ≥ 0.95、旋转误差 ≤ 2°；形状 IoU ≥ 0.99；能解释软光栅每一步的梯度；
- [ ] 至少一篇技术报告/博客（可基于 README 改写）；
- [ ] 把三个项目与 OTRC 的连接写进作品集说明。
