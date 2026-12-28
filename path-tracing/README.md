# path-tracing — Monte Carlo 路径追踪渲染器（v0.2）

- 路径：`path-tracing/`（C++17 + OpenMP，无第三方依赖，`g++` 直接编译）
- 定位：从 Whitted 光线追踪升级到**物理正确的全局光照**，并逐步长成一个完整离线渲染器：
  **MIS 多重重要性采样、GGX 微表面材质（metallic-roughness）、程序化环境光、薄透镜景深、ACES 色调映射**
- 状态：v0.2 已编译并渲染 800×600 / 2025 spp 示例（AutoDL 80 核，每张约 1–1.5 分钟）

![showcase](results/showcase.png)

| 景深（`--aperture 0.14 --focus 5.65`） | Cornell box |
|---|---|
| ![showcase_dof](results/showcase_dof.png) | ![cornell](results/cornell.png) |

![studio](results/studio_wrench.png)

## 1. 目录结构

```
path-tracing/
  src/
    vec3.h      三维向量、反射/折射公式
    rng.h       随机数、余弦加权半球采样、ONB 局部坐标系
    ray.h       光线
    hittable.h  球 / 平面 / 四边形面片 / 三角形网格（OBJ + BVH）、材质结构
    bsdf.h      v0.2：GGX 微表面 BSDF（D / G1 / Schlick Fresnel / 半向量采样）、Lambert、MIS 权重
    scene.h     相机（薄透镜景深）、面积光源、环境光、MIS 路径追踪积分器、三个场景
    main.cpp    CLI、分层采样、火萤钳制、曝光与 ACES/Reinhard 色调映射、PPM 输出
  scripts/
    build.sh           编译（g++ -O3 -std=c++17 -fopenmp）
    render_examples.sh 编译 + 渲染全部示例（showcase / DOF / cornell / studio / MIS 对比）
    ppm_to_png.py      PPM→PNG（需要 Pillow）
  results/             渲染结果（.png）
  build/pt             可执行文件
```

## 2. 运行

```bash
cd path-tracing
bash scripts/render_examples.sh     # 编译 + 渲染全部示例（80 核约 5 分钟）

# 快速试渲（低采样，几秒出图）
./build/pt --scene showcase --width 400 --height 300 --spp 64 --out /tmp/s.ppm
./build/pt --scene cornell  --width 320 --height 240 --spp 64 --out /tmp/c.ppm
./build/pt --scene showcase --width 800 --height 600 --spp 400 --aperture 0.14 --focus 5.65 --out /tmp/dof.ppm
python3 scripts/ppm_to_png.py /tmp/s.ppm /tmp/s.png
```

| 参数 | 说明 |
|---|---|
| `--scene cornell\|studio\|showcase` | 场景（showcase 为 v0.2 材质展台：5 个 GGX 球 + 光滑棋盘格地面 + 天空环境光） |
| `--mesh <obj>` | studio 场景的 OBJ 网格（默认 `../assets/wrench_lowpoly.obj`） |
| `--width` `--height` `--spp` | 分辨率与每像素采样数（自动取 n×n 分层） |
| `--max-depth` | 最大弹射深度，默认 8 |
| `--clamp` | 单样本亮度上限，默认 10，`0` 关闭（见 §5 火萤） |
| `--no-mis` | 关闭 MIS，退化为 v0.1 的 NEE-only（用于对比） |
| `--aperture` `--focus` | 薄透镜光圈半径（默认 0 = 针孔）与对焦距离（默认 0 = 自动取相机到 lookat 的距离） |
| `--exposure` | 曝光倍数，默认 1.0 |
| `--tonemap aces\|reinhard` | 色调映射，默认 ACES filmic（Narkowicz 近似） |
| `--threads` `--out` | 线程数、输出 PPM 路径 |

## 3. 实现要点（v0.2）

### 3.1 MIS：光源采样 + BSDF 采样的平衡启发式

每个非 delta 顶点同时用两种策略估计直接光，再用平衡启发式（power heuristic）合并：

- **光源采样（NEE）**：在面积光上均匀取点，面积 pdf 转立体角 pdf：`pdf_light = (1/area)·dist²/cos_light`；
  贡献 `throughput · f_r·cosθ · emit · w / pdf_light`，其中 `w = p_light² / (p_light² + p_bsdf²)`。
- **BSDF 采样**：按 BSDF 采样方向前进，若打到光源（`MAT_LIGHT`），贡献
  `throughput · emit · w`，其中 `w = p_bsdf² / (p_bsdf² + p_light²)`——`p_bsdf` 是上一顶点采样方向的 pdf，
  `p_light` 是从上一顶点看向命中点的光源立体角 pdf。
- **delta 顶点**（镜面金属 / 玻璃）不做 NEE，打到光源时 `w = 1`；相机直射光源 `w = 1`。
- `--no-mis` 时 NEE 权重恒 1，非 delta 顶点 BSDF 打到光源的贡献直接跳过（`w = 0`），即 v0.1 的 NEE-only。

直觉：漫反射墙 + 小光源时 `p_light ≫ p_bsdf`，权重几乎全给 NEE；光滑金属反射光源时 `p_bsdf ≫ p_light`，
权重几乎全给 BSDF 采样——两种策略各管各擅长的路径。

### 3.2 GGX 微表面材质（metallic-roughness）

`bsdf.h` 中 `MAT_ROUGH` 材质，参数 `albedo`、`roughness`、`metallic`：

- `alpha = roughness²`；`F0 = mix(0.04, albedo, metallic)`；漫反射颜色 `albedo·(1 − metallic)`
- 法线分布 `D(h) = α² / (π·((n·h)²(α²−1)+1)²)`
- Smith 遮蔽 `G1(v) = 2(n·v) / ((n·v) + √(α² + (1−α²)(n·v)²))`，`G = G1(wo)·G1(wi)`
- Schlick Fresnel `F = F0 + (1−F0)(1−cosθ)^5`
- 镜面 BRDF `f_s = D·G·F / (4·(n·wo)·(n·wi))`
- **漫反射能量补偿**：`f_d = albedo·(1−metallic)·(1−F(cosθo))/π`（视角 Fresnel 调制 Lambert，保证白炉反射率 ≤ 1）
- **采样**：按亮度比例在漫反射 lobe（余弦半球）与镜面 lobe（GGX 半向量）之间选择，
  `p_spec = clamp(lum(F0)/(lum(F0)+lum(albedo·(1−metallic))), 0.15, 0.85)`；
  GGX 半向量按 `p(h) = D(h)·(n·h)` 采样（`cosθ = √((1−u)/(1+(α²−1)u))`），`wi = reflect(wo, h)`，
  半向量 pdf 变换到方向 pdf：`p(wi) = D(h)·(n·h) / (4·(wo·h))`。
- 求值与采样共用同一套 `f_r·cosθ` 与 pdf，因此 NEE / MIS 与 BSDF 采样完全自洽（见 §4 白炉验证）。

### 3.3 环境光

`Scene::env_radiance(d)`：程序化天空渐变（地平线 → 天顶 / 地面），`use_env=false` 时退回常量 `background`。
showcase 场景用它做柔和的天光；环境光只在射线未命中时求值（不做环境重要性采样，见 §7 待办）。

### 3.4 薄透镜景深

`Camera::ray(s, t)`：针孔方向 `dir` 与对焦平面交于 `focus_pt = lookfrom + dir·(focus_dist / cos_f)`，
在镜头圆盘（半径 `aperture`）上随机取点 `lens`，光线为 `lens → focus_pt`。`aperture = 0` 时退化为针孔。

### 3.5 其它

- **迭代式路径追踪**：`throughput` 累积透过率，深度上限 8；俄罗斯轮盘（第 3 次弹射后，无偏）
- **火萤钳制**：单样本亮度超过 `--clamp` 时按比例压到上限（保持色相）
- **抗锯齿**：每像素 n×n 分层抖动采样（`spp = n²`）
- **色调映射**：曝光 → ACES filmic（`(x(2.51x+0.03))/(x(2.43x+0.59)+0.14)`）或 Reinhard → gamma 2.2，PPM(P6)

## 4. 验证

### 4.1 BSDF 白炉测试（采样估计 vs 均匀半球积分）

对固定 `wo`，用 20 万次 BSDF 采样估计方向反射率 `E = E[f·cosθ]`，并与均匀半球数值积分交叉验证：

| 材质 | θ = 10° | θ = 45° | θ = 75° |
|---|---|---|---|
| 白色电介质（albedo 1，roughness 0.3） | 0.999 | 1.000 | 0.946 |
| 金导体（F0 = 1.00/0.77/0.34，roughness 0.2） | 0.998 / 0.769 / 0.339 | 0.998 / 0.769 / 0.341 | 0.985 / 0.807 / 0.474 |
| 粗铬导体（F0 = 0.92，roughness 0.55） | 0.804 | 0.776 | 0.748 |

白色电介质在所有角度 ≤ 1（能量守恒）；导体在高粗糙度下的损失来自单散射 GGX 的固有能量损失
（roughness 0.55 约 0.80，roughness 0.6 时 0.82），补偿方法见 §7（Kulla–Conty 多层补偿）。

### 4.2 MIS 开 / 关对比（showcase，400×300，256 spp，`--clamp 0`）

独立渲染两次，用两次结果之差估计噪声 RMS（线性亮度）；均值用于检查无偏性：

| 区域 | 均值差（MIS vs NEE-only） | 噪声 RMS（MIS / NEE-only） | 方差比 |
|---|---|---|---|
| 全图 | +0.24% | 0.0224 / 0.0244 | 1.19× |
| 金球 | — | 0.0250 / 0.0310 | 1.53× |
| 铜球 | — | 0.0277 / 0.0338 | 1.49× |
| 蓝塑料球 | — | 0.0238 / 0.0244 | 1.05× |
| 前景地面 | — | 0.0209 / 0.0247 | 1.40× |

Cornell box（400×300，256 spp）全图均值差 +0.53%、后墙方差比 1.24×。
两种估计器均值在噪声内一致（无偏），金属球与光滑地面上的方差下降来自「BSDF 采样接管了光滑反射光源的路径」。

| NEE-only（`--no-mis`） | MIS（默认） |
|---|---|
| ![mis_off](results/mis_off.png) | ![mis_on](results/mis_on.png) |

## 5. 调试记录

### v0.2

1. **`--no-mis` 双重计数（均值偏亮 12%）**
   关闭 MIS 后若沿用「打到光源就加 `emit·w`、`w=1`」，漫反射顶点 BSDF 采样打到光源的路径会和 NEE 重复计入
   （后墙均值 0.836 vs 0.740）。修复：非 delta 顶点在 `--no-mis` 下 `w = 0`；修复后两种模式均值差回到噪声内（0.2–1.4%）。
2. **白色电介质反射率 > 1（白炉失败）**
   最初漫反射直接加在 GGX 镜面上：albedo=1、roughness=0.3 时 θ=10° 反射率 1.04、θ=75° 达 1.20。
   两次修正：先用 `(1−F(wo·h))` 调制漫反射（75° 仍 1.15），改为**视角 Fresnel** `(1−F(cosθo))` 后所有角度 ≤ 1（0.946–1.000）。
3. **采样与 pdf 的自洽性**
   BSDF 采样均值（0.998/0.769/0.339）与均匀半球积分（1.026/0.790/0.349，均匀采样对尖峰有噪声）一致；
   若 `p(wi)` 漏乘 `p_spec` 或半向量 pdf 少除 `4(wo·h)`，两者的比值会随角度系统性漂移，这个测试能立刻发现。

### v0.1（保留）

4. **光源自遮挡 → 直接光恒为 0**
   NEE 阴影射线原点为 `p + n·eps`，到达灯平面时 `t = dist − eps/l.y < tmax = dist − eps`，
   **光源四边形自己把阴影射线挡住了**，所有漫反射面 NEE 贡献为 0。修复：`occluded()` 跳过 `MAT_LIGHT` 面片。
   修复后地面噪声 std 从 0.018 降到 0.002（1024 spp）。
5. **焦散火萤（diffuse → metal/glass → light）**
   单样本贡献 `emit × throughput ≈ 30–40`，0.04% 的样本贡献了几乎全部方差（std 0.60）。
   处理：按亮度比例钳制（`--clamp`，默认 10），偏差 <1%；彻底解决要上 BDPT / 光子映射。

> 诊断方法：写一个只采样单个像素几万次的小程序，打印分位数和超阈值样本比例，比盯图猜原因快得多。

## 6. 学习任务

- [x] **跑通并观察**：用 `--spp 16/64/256` 渲染 cornell，观察噪声随采样数下降（约 1/√spp）；用 `--max-depth 1/2/4/8` 看色彩溢散。
- [x] **关掉 MIS 对比**：`--no-mis` 渲染 showcase，对比金球/铜球高光与地面反射的噪声（§4.2 已量化）。
- [x] **加景深**：`--aperture 0.14 --focus 5.65`，观察对焦平面与前景/背景的虚化。
- [x] **白炉测试**：验证 GGX 采样与求值自洽、白色电介质能量守恒（§4.1）。
- [ ] **关掉火萤钳制**：`--clamp 0` 渲染 studio，观察玻璃球周围的亮斑，思考钳制的偏差与方差。
- [ ] **方差定量测量**：选一块均匀区域（如后墙），画 std–spp 曲线，验证 1/√N 收敛。
- [ ] **环境光重要性采样**：给天空加一个亮太阳盘，并实现按亮度的重要性采样（与 BSDF 采样做 MIS）。
- [ ] **进阶**：实现 BDPT 或光子映射，消除 §5 的焦散火萤；或给 GGX 加 Kulla–Conty 能量补偿。

## 7. 已知限制与下一步

- **单散射 GGX 能量损失**：roughness 0.55 的导体反射率约 0.80（§4.1）→ Kulla–Conty 方向反照率 LUT 补偿
- **环境光未做 MIS**：亮斑（太阳）会带来高方差 → 环境重要性采样
- **只支持一个矩形面积光**、无纹理 / 法线贴图、无 HDR 环境贴图
- **焦散火萤**：`--clamp` 是有偏折中 → BDPT / 光子映射（v0.3）
- **体积介质、光谱渲染、GPU compute shader**（长期）

## 8. 与 OTRC 主线的关系

- 路径追踪是**物理正确的图像生成器**：XYZ-IBD / 合成数据管线里的真实感渲染数据就来自这类积分器；
  理解它才知道 3DGS / 神经渲染在近似什么。
- **可微渲染**是路径追踪求导（路径重参数化 / 伴随法），本项目把"采样 + 方差 + MIS"讲清楚后，
  `differentiable-rendering` 项目里的软光栅化、轮廓/光度损失会更容易理解。
- 渲染方程的 NEE / MIS 思想在 3DGS 的光栅化混合权重、体渲染积分中都有对应。

## 9. 延伸阅读

- *Physically Based Rendering: From Theory to Implementation*（PBRT）第 8 章（采样与重构）、第 13 章（Monte Carlo 积分）、第 14 章（光传输）
- Eric Veach, *Robust Monte Carlo Methods for Light Transport Simulation*（博士论文，MIS / BDPT 的源头）
- Brent Burley, *Physically Based Shading at Disney*（metallic-roughness 与 Disney BSDF）
- Eric Heitz, *Sampling the GGX Distribution of Visible Normals*, JCGT 2018
- Eric Heitz et al., *The Path Tracing in Unreal Engine 4* / *Multiple-Scattering Microfacet BSDFs with the Smith Model*（Kulla–Conty）
- Kevin Beason, *smallpt*（99 行路径追踪器，结构与本项目 v0.1 接近）
- Peter Shirley, *Ray Tracing: The Rest of Your Life*（Monte Carlo 与重要性采样入门）
