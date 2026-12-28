# KaleidoRender

**从零实现的光线追踪 → 路径追踪 → 可微渲染**（C++17 + PyTorch，无渲染库依赖）

> 名字取自万花筒（kaleidoscope）：镜面、玻璃与光转出一个对称的梦。词源是希腊语 *kalos*（美）+ *eidos*（形）+ *skopeo*（看）——「观察美的形状的仪器」。

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![C++17](https://img.shields.io/badge/C%2B%2B-17-blue.svg)]()
[![PyTorch](https://img.shields.io/badge/PyTorch-2.x-ee4c2c.svg)]()

一个用于学习图形学渲染管线的实验仓库：不用任何渲染库，从零实现
① **Whitted 光线追踪**（BVH / 软阴影 / 反射折射）、
② **Monte Carlo 路径追踪渲染器**（MIS / GGX 微表面 + Kulla–Conty 多次散射补偿 / HDR 环境贴图重要性采样 / 景深 / ACES / PT + 光迹追踪分区式 BDPT / 参与介质体积路径追踪 + MCML 基准验证）、
③ **可微软光栅化**（6-DoF 位姿优化 / 顶点形状优化），
并把可微渲染接到工业检测（CAD 轮廓对齐、6D 位姿）上。

| 项目 | 核心内容 | 语言 | 运行环境 | 代表结果 |
|---|---|---|---|---|
| [`ray-tracing/`](ray-tracing) | Whitted 光线追踪、BVH、圆盘面光源软阴影、Lambert/Phong/金属/玻璃 | C++17 + OpenMP | `g++`，无第三方依赖 | 800×600，16 spp，< 1 s |
| [`path-tracing/`](path-tracing) | 渲染方程、NEE + MIS、GGX 微表面材质 + Kulla–Conty 多次散射、HDR 环境贴图 + 亮度重要性采样、薄透镜景深、俄罗斯轮盘、ACES、PT + 光迹追踪分区式 BDPT（焦散）、体积路径追踪（HG 相函数 / delta tracking / ratio tracking / Fresnel 边界）+ MCML 探针验证（含多层组织 tissue3 / skin2）+ std–spp 噪声收敛曲线 | C++17 + OpenMP | `g++`，无第三方依赖 | 800×600，2025 spp，~1–3.5 分钟 |
| [`differentiable-rendering/`](differentiable-rendering) | 可微软光栅化、软轮廓 IoU、位姿/形状优化 | Python + PyTorch | `pip install torch matplotlib numpy` | 128×128，500 步，~25 s（GPU） |

## 效果展示

| ray-tracing：classic | ray-tracing：CAD 网格（BVH） |
|---|---|
| ![classic](ray-tracing/results/classic.png) | ![mesh](ray-tracing/results/mesh_wrench.png) |

| path-tracing：材质展台（GGX + 环境光） | path-tracing：薄透镜景深 |
|---|---|
| ![showcase](path-tracing/results/showcase.png) | ![showcase_dof](path-tracing/results/showcase_dof.png) |

| path-tracing：Cornell box（MIS） | path-tracing：工作室 |
|---|---|
| ![cornell](path-tracing/results/cornell.png) | ![studio](path-tracing/results/studio_wrench.png) |

| path-tracing：焦散场景（PT + 光迹追踪，v0.4） | 只显示光迹追踪的焦散贡献（`--lt-only`） |
|---|---|
| ![caustic](path-tracing/results/caustic.png) | ![caustic_ltonly](path-tracing/results/caustic_ltonly.png) |

| path-tracing：Cornell + 均匀雾（体积路径追踪，v0.5） | 非均匀雾（`--vol-blob`，delta tracking） |
|---|---|
| ![fog](path-tracing/results/fog.png) | ![fog_blobs](path-tracing/results/fog_blobs.png) |

| v0.5 角度分布交叉验证：探针（权重法）vs 渲染器（太阳 0°/30°/60°） |
|---|
| ![v05_angular](path-tracing/results/v05_angular.png) |

| v0.5.1 多层组织探针：tissue3 / skin2 的 L_r(μ) | v0.5.1 噪声收敛：std–spp 曲线（斜率 −0.493 / −0.502） |
|---|---|
| ![v051_layered_mu](path-tracing/results/v051_layered_mu.png) | ![noise_convergence](path-tracing/results/noise_convergence.png) |

| 焦散噪声：`--no-lt`（256 spp，`--clamp 0`） | 焦散噪声：PT+LT（同 spp、同 clamp） |
|---|---|
| ![caustic_noise_nolt](path-tracing/results/caustic_noise_nolt.png) | ![caustic_noise_lt](path-tracing/results/caustic_noise_lt.png) |

| 环境采样：MIS + 重要性采样 | MIS + 均匀采样 | NEE-only（`--no-mis`） |
|---|---|---|
| ![env_mis](path-tracing/results/env_mis.png) | ![env_uniform](path-tracing/results/env_uniform.png) | ![env_nee_only](path-tracing/results/env_nee_only.png) |

| MIS 关（NEE-only，面光源） | MIS 开（同 spp） |
|---|---|
| ![mis_off](path-tracing/results/mis_off.png) | ![mis_on](path-tracing/results/mis_on.png) |

| 可微渲染：位姿优化（22° → 1.35°，IoU 0.375 → 0.978） | 可微渲染：形状优化（IoU 0.64/0.69 → 0.995/0.996） |
|---|---|
| ![pose](differentiable-rendering/results/pose_compare.png) | ![shape](differentiable-rendering/results/shape_compare.png) |

## 功能清单

### ray-tracing — Whitted 光线追踪
- [x] 针孔相机（lookfrom / lookat / vup / vfov）
- [x] 球 / 平面 / 三角形（Möller–Trumbore）/ OBJ 网格加载（居中缩放 + 面积加权顶点法线）
- [x] BVH：最长轴中位数划分、叶子 ≤ 4、AABB slab 测试、显式栈迭代遍历
- [x] 圆盘面光源软阴影（每采样取灯上随机点）
- [x] 材质：Lambert、Phong（高光 + 可调镜面反射）、金属（反射 + fuzz）、玻璃（Snell + Schlick Fresnel + 全内反射）、棋盘格
- [x] 每像素 n×n 分层抖动抗锯齿；Reinhard + gamma 2.2；PPM(P6) 输出
- [ ] 景深（薄透镜相机）
- [ ] 纹理映射 / 程序化纹理

### path-tracing — Monte Carlo 路径追踪渲染器
- [x] 迭代式路径追踪（throughput 累积，非递归），深度上限 8
- [x] 直接光采样 NEE：矩形面积光采样，面积 pdf → 立体角 pdf（`pdf_solid = (1/area)·dist²/cos_light`）
- [x] 余弦加权半球采样 + ONB 局部坐标系
- [x] **MIS 多重重要性采样**：光源采样 + BSDF 采样，平衡启发式 `w = p²/(p²+q²)`；`--no-mis` 可退化对比
- [x] **GGX 微表面材质**（metallic-roughness）：D / Smith G1 / Schlick Fresnel / 半向量采样、漫反射 `(1−F(cosθo))` 能量补偿
- [x] **白炉验证**：BSDF 采样估计与均匀半球积分一致；白色电介质反射率 ≤ 1（0.946–1.000）
- [x] **程序化天空环境光**（地平线 → 天顶渐变）
- [x] **HDR 环境贴图**：Radiance `.hdr`（RGBE + RLE）加载、经纬映射、双线性插值（`--env`，自带 `assets/sky_sunset.hdr`）
- [x] **环境光重要性采样**：亮度 × sinθ 的二维 CDF（行边缘 + 条件 CDF），环境 NEE + BSDF 逃逸 MIS；`--env-uniform` 可对比（方差 2.3×）
- [x] **Kulla–Conty 多次散射能量补偿**：方向反照率 LUT `E(μ, α)`（24×32）+ `f_ms`；白色导体白炉 0.99–1.01（v0.2 为 0.59–0.68 @ r=0.6）
- [x] **薄透镜景深**（`--aperture` / `--focus`）
- [x] 俄罗斯轮盘（第 3 次弹射后，无偏）；火萤钳制（`--clamp`，默认 10）
- [x] 色调映射：ACES filmic（默认）/ Reinhard
- [x] 场景：Cornell box、工作室（棋盘格地面 + CAD 网格 + 三球）、材质展台 showcase、日落 sunset（HDR 环境光，无面光源）、焦散 caustic（45° 小镜面 + 玻璃球 + 顶灯）
- [x] **分区式双向路径追踪（PT + 光迹追踪 light tracing，v0.4）**：焦散路径（漫反射 → 镜面/玻璃 → 光源）由光源侧子路径采样、非 delta 顶点连到针孔相机（tent splat 滤波）；`--no-lt` / `--lt-only`；解析对照 0.3187 vs 0.3186，方差比 镜面焦散斑 59× / 玻璃焦散环 1320×
- [x] **体积路径追踪（v0.5）**：参与介质平板 / 长方体（`--scene slab|fog`）、Henyey–Greenstein 相函数、delta tracking（异质密度团块 `--vol-blob`）、ratio tracking 透过率、体积 NEE（太阳 / 面光源 / HDR + MIS）、Fresnel 边界（进入 / 出射折射与全反射）；`--vol-delta` 对照
- [x] **MCML 基准验证（v0.5）**：`--probe` 权重法光子包探针 + 渲染器背景=1 / 白炉 / 太阳角度测试；slab_matched Rd/Tt 0.09727/0.66105（van de Hulst 0.09739/0.66096），semi_inf n=1.5 Rsp+Rd 0.25995（Giovanelli 0.2600），渲染器 1−A 0.75830（0.75849）、白炉 1.0002、角度分布一致（`scripts/validate_volume.sh`）
- [x] **多层组织探针（v0.5.1）**：`LayeredMedium` / `--preset tissue3|skin2` / `--layers`，外部界面 Fresnel splitting + 层间全或无折射，逐层吸收 CSV；tissue3 Rd/Tt/A 0.23792/0.09606/0.64165（MCML 1.0 代码 0.23798/0.09613/0.64152），skin2 0.41033/0.28998/0.27192（tissue-optics-mc 0.41031/0.28991/0.27201）；layer 与 delta 采样一致（`scripts/validate_layered.sh`）
- [x] **噪声收敛定量验证（v0.5.1）**：`--raw-out` 线性 float32 + `--seed` 可复现种子，`scripts/noise_convergence.py` 独立双渲染 RMS，spp 16→4096 拟合斜率 cornell −0.493 / fog −0.502（理想 −0.5）
- [ ] 渲染器侧多层介质（`trace_vol` 目前单层）；体积模式下的光迹追踪（god rays）
- [ ] 完整 BDPT（顶点连接 + MIS 权重）/ 光子映射（消残余火萤）
- [ ] 光谱渲染

### differentiable-rendering — 可微软光栅化
- [x] 透视投影 + Rodrigues 轴角 + look_at 相机，全链路对顶点 / 位姿可导
- [x] 有向边距 δ（内部：到三条边直线距离取最小；外部：到三条边线段距离取负）+ 面积门控
- [x] 软覆盖 `alpha = sigmoid(k·δ)`；软并集轮廓 `mask = 1 − Π(1 − alpha)`
- [x] 软 z-buffer：`w = alpha·exp(−β(z − z_pix_min))`，逐像素相对最近深度
- [x] 硬光栅化 `hard_rasterize`（生成目标图 / 评估）
- [x] 损失：soft IoU 轮廓损失、带掩码 L1 光度损失
- [x] 6-DoF 位姿优化：`R = R_gt @ Rodrigues(rvec)` + `t`，Adam + 余弦退火，k 2.0→5.0 退火
- [x] 顶点形状优化：每顶点位移 `dV` + 边长变化正则 + L2 正则（2 视角轮廓监督）
- [x] 顶点聚类网格简化（7461 顶点 / 14872 面 → 578 面低模）
- [ ] 多视角联合位姿优化（3+ 相机）
- [ ] 深度监督 / 深度图损失
- [ ] 可微路径追踪（重参数化梯度）
- [ ] 真实数据：XYZ-IBD / BOP 6D 位姿精修（粗位姿 → 可微渲染精修）

路线图与版本计划见 [`docs/ROADMAP.md`](docs/ROADMAP.md)，开发日志见 [`docs/DEVLOG.md`](docs/DEVLOG.md)。

## 仓库结构

```
KaleidoRender/
├── README.md                      # 本文件
├── LICENSE                        # MIT
├── assets/
│   ├── wrench_lowpoly.obj         # 578 面低模扳手（由 XYZ-IBD CAD 顶点聚类得到），演示用
│   └── sky_sunset.hdr             # 程序化日落天空 HDR（1024×512，RGBE；scripts/make_env_hdr.py 生成）
├── ray-tracing/                   # 项目 1：Whitted 光线追踪
│   ├── src/  scripts/  results/  README.md
├── path-tracing/                  # 项目 2：Monte Carlo 路径追踪
│   ├── src/  scripts/  results/  README.md
├── differentiable-rendering/      # 项目 3：可微软光栅化
│   ├── diffrender/  train_pose.py  train_shape.py  scripts/  results/  README.md
├── docs/
│   ├── ROADMAP.md                 # 版本路线图与待办
│   ├── DEVLOG.md                  # 开发日志（含调试记录）
│   ├── OTRC.md                    # 与工业检测（XYZ-IBD / BOP）的连接
│   └── LEARNING_PLAN.md           # 8–11 天学习路线
└── .github/workflows/ci.yml       # CI：编译 + 冒烟渲染 + Python 语法/训练冒烟
```

每个子项目目录下都有独立的 `README.md`：目标、目录、运行方式、实现要点、**调试记录**、学习任务、延伸阅读。

## 快速开始

```bash
# 1) ray-tracing（C++17 + OpenMP）
cd ray-tracing && bash scripts/render_examples.sh     # 编译 + 渲染 classic 与 CAD 网格示例（需 python3 + Pillow 转 PNG）

# 2) path-tracing（C++17 + OpenMP）
cd path-tracing && bash scripts/render_examples.sh    # 编译 + 渲染 showcase / 景深 / Cornell / 工作室 / MIS 对比 / 日落 HDR / 环境采样对比 / 焦散对比（80 线程约 12 分钟）
./build/pt --scene showcase --width 400 --height 300 --spp 64 --out /tmp/s.ppm   # 快速试渲
./build/pt --scene showcase --aperture 0.14 --focus 5.65 --width 800 --height 600 --spp 400 --out /tmp/dof.ppm
./build/pt --scene sunset --width 400 --height 300 --spp 100 --out /tmp/sun.ppm   # 日落 HDR 环境光
./build/pt --scene caustic --width 400 --height 300 --spp 64 --out /tmp/c.ppm     # 焦散（PT + 光迹追踪）；--no-lt / --lt-only 对照
./build/pt --scene fog --width 400 --height 300 --spp 64 --max-depth 24 --out /tmp/fog.ppm   # v0.5 体积路径追踪（Cornell + 雾）
bash scripts/validate_volume.sh   # v0.5 物理验证套件（探针 + 渲染器 bg=1 / 白炉 / 太阳角度）
bash scripts/validate_layered.sh  # v0.5.1 多层组织探针（tissue3 / skin2 × layer / delta）
python3 scripts/noise_convergence.py   # v0.5.1 噪声收敛 std–spp 曲线（cornell / fog）

# 3) differentiable-rendering（PyTorch）
cd differentiable-rendering && bash scripts/run_demo.sh   # 位姿优化 + 形状优化（GPU 约 1 分钟）
```

依赖：`g++`（C++17、OpenMP）；Python 3.9+、`numpy`、`pillow`、`matplotlib`、`torch`。

## 结果

| 实验 | 指标 | 初始 | 优化后 |
|---|---|---|---|
| 位姿优化（500 步，128×128） | 轮廓 IoU | 0.375 | **0.978** |
| | 旋转误差 | 22.0° | **1.35°** |
| | 平移误差 | 0.141 | **0.011** |
| 形状优化（300 步，128×128，2 视角） | 视角 1 / 视角 2 IoU | 0.637 / 0.686 | **0.995 / 0.996** |

## 与研究工作

`docs/OTRC.md` 记录了这个仓库如何接到工业检测研究：XYZ-IBD（BOP-Industrial）物体 6D 位姿与形状估计——
3DGS 新视角合成 → CAD 轮廓可微优化 → 可微渲染位姿 / 形状精修 → BOP 评测。

## 参考

- Peter Shirley, *Ray Tracing in One Weekend* 系列
- *Physically Based Rendering: From Theory to Implementation*（PBRT，含第 11 章体积渲染、第 16 章双向光传输）
- Eric Veach, *Robust Monte Carlo Methods for Light Transport Simulation*（MIS 与双向路径追踪）
- Lihong Wang, Steven Jacques, Liqiong Zheng, *MCML — Monte Carlo modeling of light transport in multi-layered tissues*, CMPB 47 (1995)（v0.5 体积验证基准）
- Jan Novák et al., *Monte Carlo Methods for Volumetric Light Transport Simulation*, Eurographics STAR 2018（delta tracking / ratio tracking）
- Kevin Beason, *smallpt*
- Liu et al., *Soft Rasterizer: A Differentiable Renderer for Image-based 3D Reasoning*, ICCV 2019
- Laine et al., *Modular Primitives for High-Performance Differentiable Rendering*（nvdiffrast）, 2020

## License

[MIT](LICENSE)
