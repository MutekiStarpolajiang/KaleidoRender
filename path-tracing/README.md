# path-tracing — Monte Carlo 路径追踪渲染器（v0.3）

- 路径：`path-tracing/`（C++17 + OpenMP，无第三方依赖，`g++` 直接编译）
- 定位：从 Whitted 光线追踪升级到**物理正确的全局光照**，并逐步长成一个完整离线渲染器：
  **MIS 多重重要性采样、GGX 微表面材质（metallic-roughness + Kulla–Conty 多次散射补偿）、
  HDR 环境贴图 + 亮度重要性采样、程序化环境光、薄透镜景深、ACES 色调映射**
- 状态：v0.3 已编译并渲染 800×600 / 2025 spp 示例（AutoDL 80 核，sunset 约 3.5 分钟）

![sunset](results/sunset.png)

日落 HDR 环境光（`--scene sunset`，800×600，2025 spp，无面光源，全部光照来自 `assets/sky_sunset.hdr`）。
环境采样对比（400×300，100 spp，`--clamp 0`）：

| MIS + 亮度重要性采样（默认） | MIS + 均匀球面采样（`--env-uniform`） | NEE-only（`--no-mis`） |
|---|---|---|
| ![env_mis](results/env_mis.png) | ![env_uniform](results/env_uniform.png) | ![env_nee_only](results/env_nee_only.png) |

| 材质展台 showcase（GGX + 程序化天空 + 面光源） | 景深（`--aperture 0.14 --focus 5.65`） |
|---|---|
| ![showcase](results/showcase.png) | ![showcase_dof](results/showcase_dof.png) |

| Cornell box | 工作室（低模扳手） |
|---|---|
| ![cornell](results/cornell.png) | ![studio](results/studio_wrench.png) |

## 1. 目录结构

```
path-tracing/
  src/
    vec3.h      三维向量、反射/折射公式
    rng.h       随机数、余弦加权半球采样、ONB 局部坐标系
    ray.h       光线
    hittable.h  球 / 平面 / 四边形面片 / 三角形网格（OBJ + BVH）、材质结构
    bsdf.h      GGX 微表面 BSDF（D / G1 / Schlick Fresnel / 半向量采样）、Kulla–Conty 多次散射补偿、Lambert、MIS 权重
    envmap.h    v0.3：Radiance .hdr（RGBE + RLE）加载、经纬映射、二维亮度 CDF 重要性采样
    scene.h     相机（薄透镜景深）、面积光源、环境光、MIS 路径追踪积分器、四个场景
    main.cpp    CLI、分层采样、火萤钳制、曝光与 ACES/Reinhard 色调映射、PPM 输出
  scripts/
    build.sh           编译（g++ -O3 -std=c++17 -fopenmp）
    make_env_hdr.py    生成程序化日落 HDR 环境贴图（numpy，RGBE + RLE 写出）
    render_examples.sh 编译 + 渲染全部示例（showcase / DOF / cornell / studio / MIS 对比 / sunset / 环境采样对比）
    ppm_to_png.py      PPM→PNG（需要 Pillow）
  results/             渲染结果（.png）
  build/pt             可执行文件
../assets/sky_sunset.hdr   日落天空 HDR（1024×512，太阳峰值亮度 400）
```

## 2. 运行

```bash
cd path-tracing
bash scripts/render_examples.sh     # 编译 + 渲染全部示例（80 核约 8 分钟）

# 快速试渲（低采样，几秒出图）
./build/pt --scene showcase --width 400 --height 300 --spp 64 --out /tmp/s.ppm
./build/pt --scene sunset   --width 400 --height 300 --spp 100 --out /tmp/sun.ppm
./build/pt --scene cornell  --width 320 --height 240 --spp 64 --out /tmp/c.ppm
./build/pt --scene showcase --width 800 --height 600 --spp 400 --aperture 0.14 --focus 5.65 --out /tmp/dof.ppm
python3 scripts/ppm_to_png.py /tmp/s.ppm /tmp/s.png

# 重新生成 HDR 环境贴图（可选）
python3 scripts/make_env_hdr.py ../assets/sky_sunset.hdr
```

| 参数 | 说明 |
|---|---|
| `--scene cornell\|studio\|showcase\|sunset` | 场景（showcase：GGX 展台 + 程序化天空 + 面光源；sunset：同一展台 + 日落 HDR 环境光，无面光源） |
| `--mesh <obj>` | studio 场景的 OBJ 网格（默认 `../assets/wrench_lowpoly.obj`） |
| `--env <hdr>` | 指定 Radiance `.hdr` 环境贴图（sunset 默认 `../assets/sky_sunset.hdr`；其它场景会用它替代背景） |
| `--env-uniform` | 环境光按均匀球面采样（对比重要性采样用，仍做 MIS） |
| `--width` `--height` `--spp` | 分辨率与每像素采样数（自动取 n×n 分层） |
| `--max-depth` | 最大弹射深度，默认 8 |
| `--clamp` | 单样本亮度上限，默认 10，`0` 关闭（见 §5 火萤） |
| `--no-mis` | 关闭 MIS，退化为 NEE-only（用于对比） |
| `--aperture` `--focus` | 薄透镜光圈半径（默认 0 = 针孔）与对焦距离（默认 0 = 自动取相机到 lookat 的距离） |
| `--exposure` | 曝光倍数，默认 1.0 |
| `--tonemap aces\|reinhard` | 色调映射，默认 ACES filmic（Narkowicz 近似） |
| `--threads` `--out` | 线程数、输出 PPM 路径 |

## 3. 实现要点（v0.3）

### 3.1 MIS：光源采样 + BSDF 采样的平衡启发式

每个非 delta 顶点同时用两种策略估计直接光，再用平衡启发式（power heuristic）合并：

- **光源采样（NEE）**：在面积光上均匀取点，面积 pdf 转立体角 pdf：`pdf_light = (1/area)·dist²/cos_light`；
  贡献 `throughput · f_r·cosθ · emit · w / pdf_light`，其中 `w = p_light² / (p_light² + p_bsdf²)`。
- **BSDF 采样**：按 BSDF 采样方向前进，若打到光源（`MAT_LIGHT`），贡献
  `throughput · emit · w`，其中 `w = p_bsdf² / (p_bsdf² + p_light²)`——`p_bsdf` 是上一顶点采样方向的 pdf，
  `p_light` 是从上一顶点看向命中点的光源立体角 pdf。
- **环境光**同理（v0.3）：NEE 从环境贴图的亮度分布采样方向 `l`，`pdf_env` 为对应立体角 pdf；
  BSDF 采样逃逸到环境时用 `w = p_bsdf²/(p_bsdf² + p_env²)`，其中 `p_env` 为 `env.pdf(r.d)`（`--env-uniform` 时为 `1/4π`）。
- **delta 顶点**（镜面金属 / 玻璃）不做 NEE，打到光源 / 逃逸到环境时 `w = 1`；相机直射光源 `w = 1`。
- `--no-mis` 时 NEE 权重恒 1，非 delta 顶点 BSDF 打到光源 / 逃逸到环境的贡献直接跳过（`w = 0`），即 v0.1 的 NEE-only。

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

### 3.3 Kulla–Conty 多次散射能量补偿（v0.3）

单散射 GGX 在粗糙表面上把「被微表面互相遮挡后再次反射」的能量丢掉了（roughness 0.55 的铬白炉只有 0.80）。
按 Kulla & Conty 2017 的做法补回一个漫反射状的多次散射项：

- **方向反照率 LUT** `E(μ, α)`：`NA = 24` 个对数均匀 `α ∈ [1e-3, 1]` × `NM = 32` 个 `μ ∈ [0, 1]`，
  构造时对每个 `(α, μo)` 用 32×32 分层采样半向量 `h ~ D(h)(n·h)`，估计器
  `E = mean[ G1(μo)·G1(μi)·(wo·h) / (μo·(n·h)) ]`，`wi = 2(wo·h)h − wo`；查表时双线性插值。
- **平均反照率** `E_avg(α) = 2∫₀¹ E(μ) μ dμ`（LUT 上梯形积分）。
- **多次散射 Fresnel**：`F_avg = F0 + (1−F0)/21`，`F_ms = F_avg²·E_avg / (1 − F_avg·(1−E_avg))`。
- **多次散射 BRDF**：`f_ms = F_ms · (1−E_o)(1−E_i) / (π·(1−E_avg))`（`E_avg ≥ 1−1e-4` 时跳过）。
- `f_ms` 并入「漫反射类」lobe（余弦半球采样），在 `p_spec` 里也计入其反照率近似，保证采样与求值自洽。
- LUT 在程序启动时确定性计算（无随机性影响渲染结果），约 2 万次评估。

### 3.4 HDR 环境贴图与亮度重要性采样（v0.3）

`envmap.h`：

- **加载**：Radiance `.hdr`（`#?RADIANCE` 头、`-Y h +X w` 分辨率行、RGBE 4 字节/像素、新式 RLE 扫描线：
  `2 2 hi lo` 后 4 个通道分别「>128 为游程 / ≤128 为字面量」）；解码 `c = (byte + 0.5)·2^(e−136)`。
  求值用双线性插值（`u` 环绕、`v` 钳制）。
- **经纬映射**：`u = atan2(z, x)/(2π) + 0.5`，`v = acos(y)/π`（`v = 0` 为天顶），
  `d = (sinθ·cosφ, cosθ, sinθ·sinφ)`，`θ = πv`，`φ = 2π(u − 0.5)`。
- **重要性采样（二维 CDF）**：每个纹素的权重 `w = lum(texel)·sinθ`（立体角大小 + 亮度），
  先建行边缘 CDF（对 `u` 求和），再建每行的条件 CDF（对 `v`），采样时两次二分 / 线性查找，
  得到纹素内均匀点，返回方向与立体角 pdf `pdf_ω = w / (total·Δω)`，`Δω = sinθ·(π/h)·(2π/w)`。
  贴图为常量时 `pdf_ω = 1/4π`（测试见 §4.3）。
- **用法**：环境 NEE 对每个非 delta 顶点按该分布采样方向（跳过阴影遮挡、按 MIS 加权）；
  BSDF 采样逃逸到环境时按 `env.pdf(d)` 做 MIS。`--env-uniform` 改为 `random_unit_vector()`、`pdf = 1/4π`。
- `scripts/make_env_hdr.py` 生成 `assets/sky_sunset.hdr`：地平线暖橙 → 天顶深蓝渐变 + 太阳圆盘（峰值 400，
  角半径 1.8°–2.3° smoothstep）+ 两层指数光晕（6° / 28°）+ 地面暗区。

### 3.5 程序化天空环境光

`Scene::env_radiance(d)`：程序化天空渐变（地平线 → 天顶 / 地面），`use_env=false` 时退回常量 `background`。
showcase 场景用它做柔和的天光；程序化天空不做重要性采样（没有亮斑），只在射线未命中时求值。

### 3.6 薄透镜景深

`Camera::ray(s, t)`：针孔方向 `dir` 与对焦平面交于 `focus_pt = lookfrom + dir·(focus_dist / cos_f)`，
在镜头圆盘（半径 `aperture`）上随机取点 `lens`，光线为 `lens → focus_pt`。`aperture = 0` 时退化为针孔。

### 3.7 其它

- **迭代式路径追踪**：`throughput` 累积透过率，深度上限 8；俄罗斯轮盘（第 3 次弹射后，无偏）
- **火萤钳制**：单样本亮度超过 `--clamp` 时按比例压到上限（保持色相）
- **抗锯齿**：每像素 n×n 分层抖动采样（`spp = n²`）
- **色调映射**：曝光 → ACES filmic（`(x(2.51x+0.03))/(x(2.43x+0.59)+0.14)`）或 Reinhard → gamma 2.2，PPM(P6)

## 4. 验证

### 4.1 BSDF 白炉测试（采样估计 vs 均匀半球积分）

对固定 `wo`，用 40 万次 BSDF 采样估计方向反射率 `E = E[f·cosθ]`（`--clamp 0` 不需要，这里直接对 BSDF 采样）。
v0.3（含 Kulla–Conty 补偿）：

| 材质 | θ = 10° | θ = 45° | θ = 75° | E_avg |
|---|---|---|---|---|
| 白色导体（F0 = 1，roughness 0.1） | 1.000 | 1.002 | 1.001 | 0.972 |
| 白色导体（F0 = 1，roughness 0.3） | 0.992 | 0.998 | 1.008 | 0.844 |
| 白色导体（F0 = 1，roughness 0.6） | 1.007 | 1.005 | 0.993 | 0.614 |
| 白色导体（F0 = 1，roughness 1.0） | 0.999 | 1.001 | 0.999 | 0.377 |
| 粗铬导体（F0 = 0.92，roughness 0.55） | 0.911 | 0.912 | 0.905 | 0.652 |
| 金导体（F0 = 1.00/0.77/0.34，roughness 0.2） | 0.998 / 0.769 / 0.339 | 0.999 / 0.770 / 0.341 | 1.005 / 0.819 / 0.476 | 0.914 |
| 白色电介质（albedo 1，roughness 0.3） | 0.999 | 1.001 | 0.946 | 0.844 |

对比 v0.2（无补偿）：白色导体 roughness 0.6 只有 0.59–0.68（即单散射方向反照率 `E(μ)`）、roughness 1.0 约 0.31–0.49；
粗铬 0.804 / 0.776 / 0.748。
v0.3 所有白色导体角度下反射率 ≈ 1（0.992–1.008，噪声内）；粗铬 0.911 与 `F0 = 0.92` 吻合
（补偿项按 Fresnel 平均色缩放，不会把 F0 < 1 的导体推到 1）。
白色电介质在 75° 的 0.946 来自单散射电介质在掠射角的固有损失（v0.2 已存在，未加补偿）。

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

### 4.3 HDR 加载与重要性采样自检

- **加载**：`assets/sky_sunset.hdr` 解码后 1024×512，最大纹素约 400（太阳圆盘），与生成器一致。
- **pdf 归一化**：按纹素中点确定性求和 `Σ pdf(d)·Δω = 1.000000`（16×8 小贴图时为 0.9935，
  来自中点法对 `sinθ` 的离散误差，1024×512 下可忽略）。
- **采样覆盖**：20 万次采样中落在太阳 8° 内的比例为 0.398——约 40% 的环境采样打向只占全天立体角约 0.5% 的太阳及光晕
  （太阳圆盘本身角半径约 2°，只占 0.03%），这就是方差下降的来源。
- **单顶点无偏性**：用解析 / 数值积分参考（同一顶点、同一方向积分）对比三种估计器的均值：
  Lambert 面 MIS 0.10002、NEE-only 0.10008，参考 0.10016；金导体 roughness 0.2、电介质 roughness 0.3 同样一致。

### 4.4 环境光采样对比（sunset，400×300，100 spp，`--clamp 0`）

同一 HDR、同一场景，独立双渲染估计噪声 RMS：

| 模式 | 全图均值 | 全图噪声 RMS | 方差比（相对 MIS） | 球体区域方差比 | 地面区域方差比 |
|---|---|---|---|---|---|
| MIS + 重要性采样（默认） | 0.5125 | 0.0371 | 1.0× | 1.0× | 1.0× |
| MIS + 均匀采样（`--env-uniform`） | 0.5029 | 0.0563 | 2.30× | 2.6× | 2.8× |
| NEE-only（`--no-mis`，仍按亮度重要性采样） | 0.3955 | 0.1214 | 10.69× | 10.0× | 5.9× |

- 重要性采样把方差降到均匀采样的 1/2.3（球体上 1/2.6）——太阳圆盘只占全天立体角约 0.03%，均匀采样几乎打不中它。
- NEE-only 的均值（0.3955）明显低于前两者，但这不是偏差：对光滑 GGX 球体，NEE 从环境采样方向再乘
  `f_r·cosθ/pdf_env`，遇到 `f_r` 的尖峰（镜面反射太阳的路径）时是重尾估计器。把 NEE-only 的 spp 加到
  1600 倍（400×300 上 100 → 400 → 1600 spp），全图均值 0.4099 → 0.4331 → 0.4691 持续向上爬升，MIS 为
  0.5220 → 0.5247 → 0.5268（已收敛）。结论：MIS 用 BSDF 采样接管了这些光滑反射路径，是这里正确且高效的选择。
- 默认渲染（800×600，2025 spp）带 `--clamp 10` 抑制残余火萤，对比图用 `--clamp 0` 看估计器本身。

## 5. 调试记录

### v0.3

1. **Kulla–Conty LUT 用余弦半球采样 → 严重过补偿**
   第一版 LUT 构造用余弦加权半球采样估计 `E(μo, α)`，结果导体 F0 = 1、roughness 0.1 的白炉反射率高达 1.75–1.99。
   根因：余弦采样的估计器 `π·f_single = π·D·G/(4μo)` 在 α 小时是一个极尖的峰，有限样本几乎采不到镜面方向，
   `E` 被系统性低估 → `1 − E_avg` 过小 → `f_ms` 爆掉。修复：改为按 GGX 半向量分布 `h ~ D(h)(n·h)` 采样，
   估计器 `G1(μo)·G1(μi)·(wo·h)/(μo·(n·h))`（`wi = 2(wo·h)h − wo`），尖峰被直接采样，F0 = 1 的白炉回到 0.993–1.023。
2. **误以为 NEE-only 偏暗 28% 是 bug**
   环境对比图里 `--no-mis` 全图均值 0.406 vs MIS 0.519（−22%）。排查：写单顶点测试程序，用解析 / 数值积分参考
   对比三种模式在 Lambert、金导体（r 0.2）、电介质（r 0.3）上的单顶点贡献，全部一致（如 Lambert：MIS 0.10002、
   NEE-only 0.10008、参考 0.10016）。再做收敛测试：MIS 100/400/1600 spp 为 0.5220/0.5247/0.5268，NEE-only 为
   0.4099/0.4331/0.4691——单调爬升且无平台。结论：光滑 GGX 上的 NEE-only 是重尾、慢收敛但无偏的估计器，
   MIS 没有问题。教训：对比图关掉 clamp（`--clamp 0`）才能看到估计器本身的收敛行为。
3. **HDR 离散化误差**
   16×8 常量贴图做 pdf 归一化检查时求和为 0.9935（−0.65%）：中点法在每个纹素内用中心 `sinθ` 近似 `∫sinθ dθ`。
   1024×512 下每格 Δθ ≈ 0.35°，误差降到 1e-4 量级；求值与 pdf 用同一套 `Δω`，对渲染无偏。
4. **太阳在画面里的位置与尺寸（三次迭代）**
   第一版 HDR：太阳仰角 12.7°、地平线过亮、渐变太平，渲染出来太阳在画外、整体发灰；第二版降到 5.2° 但用
   512×256 生成，太阳圆盘只有几个像素，呈块状且被画幅上缘裁切；最终 1024×512、太阳方向 (−0.30, 0.06, −0.95)
   （仰角约 3.5°）、圆盘角半径 1.8°–2.3° smoothstep，位于画面左上完整可见，逆光长反射和球体轮廓光都出来了。

### v0.2（保留）

5. **`--no-mis` 双重计数（均值偏亮 12%）**
   关闭 MIS 后若沿用「打到光源就加 `emit·w`、`w=1`」，漫反射顶点 BSDF 采样打到光源的路径会和 NEE 重复计入
   （后墙均值 0.836 vs 0.740）。修复：非 delta 顶点在 `--no-mis` 下 `w = 0`；修复后两种模式均值差回到噪声内（0.2–1.4%）。
6. **白色电介质反射率 > 1（白炉失败）**
   最初漫反射直接加在 GGX 镜面上：albedo=1、roughness=0.3 时 θ=10° 反射率 1.04、θ=75° 达 1.20。
   两次修正：先用 `(1−F(wo·h))` 调制漫反射（75° 仍 1.15），改为**视角 Fresnel** `(1−F(cosθo))` 后所有角度 ≤ 1（0.946–1.000）。
7. **采样与 pdf 的自洽性**
   BSDF 采样均值（0.998/0.769/0.339）与均匀半球积分（1.026/0.790/0.349，均匀采样对尖峰有噪声）一致；
   若 `p(wi)` 漏乘 `p_spec` 或半向量 pdf 少除 `4(wo·h)`，两者的比值会随角度系统性漂移，这个测试能立刻发现。

### v0.1（保留）

8. **光源自遮挡 → 直接光恒为 0**
   NEE 阴影射线原点为 `p + n·eps`，到达灯平面时 `t = dist − eps/l.y < tmax = dist − eps`，
   **光源四边形自己把阴影射线挡住了**，所有漫反射面 NEE 贡献为 0。修复：`occluded()` 跳过 `MAT_LIGHT` 面片。
   修复后地面噪声 std 从 0.018 降到 0.002（1024 spp）。
9. **焦散火萤（diffuse → metal/glass → light）**
   单样本贡献 `emit × throughput ≈ 30–40`，0.04% 的样本贡献了几乎全部方差（std 0.60）。
   处理：按亮度比例钳制（`--clamp`，默认 10），偏差 <1%；彻底解决要上 BDPT / 光子映射。

> 诊断方法：写一个只采样单个像素几万次的小程序，打印分位数和超阈值样本比例，比盯图猜原因快得多。

## 6. 学习任务

- [x] **跑通并观察**：用 `--spp 16/64/256` 渲染 cornell，观察噪声随采样数下降（约 1/√spp）；用 `--max-depth 1/2/4/8` 看色彩溢散。
- [x] **关掉 MIS 对比**：`--no-mis` 渲染 showcase，对比金球/铜球高光与地面反射的噪声（§4.2 已量化）。
- [x] **加景深**：`--aperture 0.14 --focus 5.65`，观察对焦平面与前景/背景的虚化。
- [x] **白炉测试**：验证 GGX 采样与求值自洽、白色电介质能量守恒（§4.1）。
- [x] **环境光重要性采样**：给天空加亮太阳盘（HDR），按亮度 2D CDF 采样并与 BSDF 采样做 MIS（§3.4、§4.4）。
- [x] **Kulla–Conty 能量补偿**：方向反照率 LUT + 多次散射项，白色导体白炉回到 ≈ 1（§3.3、§4.1）。
- [ ] **关掉火萤钳制**：`--clamp 0` 渲染 studio，观察玻璃球周围的亮斑，思考钳制的偏差与方差。
- [ ] **方差定量测量**：选一块均匀区域（如后墙），画 std–spp 曲线，验证 1/√N 收敛。
- [ ] **进阶**：实现 BDPT 或光子映射，消除 §5 的焦散火萤；或加纹理 / 法线贴图。

## 7. 已知限制与下一步

- **焦散火萤**：`--clamp` 是有偏折中 → BDPT / 光子映射
- **电介质掠射角能量损失**：白色电介质 roughness 0.3 在 75° 为 0.946（导体已补偿，电介质未做）
- **只支持一个矩形面积光**、无纹理 / 法线贴图、无球形光源 / 方向光
- **环境贴图是等距柱状投影**，未做重要性采样重映射（太阳占约 40% 的采样概率，够用但不极致）
- **体积介质、光谱渲染、GPU compute shader**（长期）

## 8. 与 OTRC 主线的关系

- 路径追踪是**物理正确的图像生成器**：XYZ-IBD / 合成数据管线里的真实感渲染数据就来自这类积分器；
  理解它才知道 3DGS / 神经渲染在近似什么。
- **可微渲染**是路径追踪求导（路径重参数化 / 伴随法），本项目把"采样 + 方差 + MIS"讲清楚后，
  `differentiable-rendering` 项目里的软光栅化、轮廓/光度损失会更容易理解。
- 渲染方程的 NEE / MIS 思想在 3DGS 的光栅化混合权重、体渲染积分中都有对应。
- HDR 环境贴图 + 重要性采样是工业级离线渲染（Arnold / RenderMan / Cycles）的标准配置，
  也是「从学习项目到真正离线渲染器」的分水岭之一。

## 9. 延伸阅读

- *Physically Based Rendering: From Theory to Implementation*（PBRT）第 8 章（采样与重构）、第 12 章（光源 / 环境光）、第 13 章（Monte Carlo 积分）、第 14 章（光传输）
- Eric Veach, *Robust Monte Carlo Methods for Light Transport Simulation*（博士论文，MIS / BDPT 的源头）
- Brent Burley, *Physically Based Shading at Disney*（metallic-roughness 与 Disney BSDF）
- Eric Heitz, *Sampling the GGX Distribution of Visible Normals*, JCGT 2018
- Christopher Kulla, Alejandro Conty, *Revisiting Physically Based Shading at Imageworks*, SIGGRAPH 2017（多次散射能量补偿）
- Eric Heitz et al., *The Path Tracing in Unreal Engine 4* / *Multiple-Scattering Microfacet BSDFs with the Smith Model*
- Greg Ward, *Real Pixels*, Graphics Gems II, 1991（Radiance RGBE 格式）
- Kevin Beason, *smallpt*（99 行路径追踪器，结构与本项目 v0.1 接近）
- Peter Shirley, *Ray Tracing: The Rest of Your Life*（Monte Carlo 与重要性采样入门）
