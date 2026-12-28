# path-tracing — Monte Carlo 路径追踪渲染器（v0.5.1）

- 路径：`path-tracing/`（C++17 + OpenMP，无第三方依赖，`g++` 直接编译）
- 定位：从 Whitted 光线追踪升级到**物理正确的全局光照**，并逐步长成一个完整离线渲染器：
  **MIS 多重重要性采样、GGX 微表面材质（metallic-roughness + Kulla–Conty 多次散射补偿）、
  HDR 环境贴图 + 亮度重要性采样、程序化环境光、薄透镜景深、ACES 色调映射、
  PT + 光迹追踪（light tracing）分区式双向路径追踪（焦散）、
  参与介质体积路径追踪（Henyey–Greenstein 相函数、delta tracking / ratio tracking、Fresnel 边界）、
  多层组织介质探针（tissue3 / skin2）、噪声收敛的定量测量（std–spp 曲线）**
- 状态：v0.5 已编译并通过全部物理验证（探针与 MCML 基准、渲染器背景=1 / 白炉 / 太阳角度测试），
  AutoDL 80 线程渲染 800×600 / 2025 spp 示例；v0.5.1 补齐多层组织探针与 1/√N 噪声收敛验证

![fog](results/fog.png)

Cornell + 雾 `fog`（v0.5，800×600，2025 spp，体积路径追踪）：顶灯在雾中形成光晕、墙面和球体被雾柔化。
雾限定在房间内部（`box_limited`），相机不在介质里。

| 均匀雾（默认 σa=0.002, σs=0.035, g=0.65） | 非均匀雾（`--vol-blob` 两个密度团块，delta tracking） |
|---|---|
| ![fog](results/fog.png) | ![fog_blobs](results/fog_blobs.png) |

v0.5 物理验证（与 tissue-optics-mc / MCML 同一套基准，详见 §4.6）：

| 测试 | 本渲染器 | 参考 |
|---|---|---|
| 探针 slab_matched（n=1, μa=10, μs=90, g=0.75, d=0.02）Rd / Tt | 0.09727±0.00007 / 0.66105±0.00010 | 0.09739 / 0.66096（van de Hulst 1980） |
| 探针 slab_matched（delta tracking）Rd / Tt | 0.09734±0.00007 / 0.66108±0.00010 | 同上 |
| 探针 semi_inf（n=1.5, g=0）Rsp+Rd / Rd | 0.25995±0.00009 / 0.21995±0.00009 | 0.2600（Giovanelli 1955）/ 0.22010（MCML 1.0 代码） |
| 探针异质密度团块（delta tracking）能量守恒 Rsp+Rd+Tt+A | 1.000000 | 1 |
| 渲染器 背景=1 matched 平板 → 1−A | 0.75830±0.00022 | 0.75849（MCML 1.0 代码 A=0.241511） |
| 渲染器 背景=1 semi_inf n=1.5 → Rsp+Rd | 0.26013±0.00023 | 0.26010（MCML 1.0 代码） |
| 渲染器 白炉（σa=0） | 1.00021±0.00013 | 1 |
| 渲染器 太阳入射 0°/30°/60° 的 L_r 对照探针角度分布 | 0.01961 / 0.02383 / 0.03800 | 0.01973 / 0.02378 / 0.03815（探针直方图） |
| v0.5.1 探针 tissue3（三层组织）Rd / Tt / A | 0.23792±0.00010 / 0.09606±0.00006 / 0.64165±0.00009 | 0.23798 / 0.09613 / 0.64152（MCML 1.0 代码） |
| v0.5.1 探针 skin2（两层皮肤）Rd / Tt / A | 0.41033±0.00012 / 0.28998±0.00011 / 0.27192±0.00005 | 0.41031 / 0.28991 / 0.27201（tissue-optics-mc，10M 光子） |

![v05_angular](results/v05_angular.png)

角度分布交叉验证：探针（MCML 权重法 layer / delta tracking）与渲染器（太阳入射，0°/30°/60°）两条独立估计器一致。

v0.5.1 多层组织探针（tissue3 / skin2，layer 采样与 delta tracking 各 1000 万光子，详见 §4.6.6）：
与官方 MCML 1.0 代码、tissue-optics-mc 的 10M 光子结果一致；噪声收敛（独立双渲染 RMS，spp 16→4096，
cornell 与 fog 两个场景）拟合斜率 ≈ −0.5（§4.7）。

![v051_layered_mu](results/v051_layered_mu.png)

![noise_convergence](results/noise_convergence.png)

其余场景（v0.4）：焦散场景 `caustic`（PT + 光迹追踪分区式 BDPT）。

![caustic](results/caustic.png)

焦散场景 `caustic`（800×600，2025 spp，PT + 光迹追踪分区式 BDPT）：顶灯经 45° 小镜面反射到地面的焦散斑
（前景中右侧的亮斑）和玻璃球折射焦散（球底亮环）都由光迹追踪从光源一侧采样；镜面里映出的是玻璃球。

| `--no-lt`（纯 PT，焦散由 BSDF 采样估计） | `--lt-only`（只显示光迹追踪的焦散贡献） |
|---|---|
| ![caustic_nolt](results/caustic_nolt.png) | ![caustic_ltonly](results/caustic_ltonly.png) |

噪声对比（400×300，256 spp，`--clamp 0`，独立双渲染，线性亮度 RMS）：`--no-lt` 焦散区 RMS 为 0.054
（镜面焦散斑）/ 0.335（玻璃焦散环），PT+LT 为 0.0070 / 0.0092（方差比 59× / 1320×），见 §4.5。

| `--no-lt`（`--clamp 0`：焦散火萤） | PT+LT（同 spp、同 clamp） |
|---|---|
| ![caustic_noise_nolt](results/caustic_noise_nolt.png) | ![caustic_noise_lt](results/caustic_noise_lt.png) |

其余场景（v0.3）：日落 HDR 环境光 `sunset`（800×600，2025 spp，无面光源，全部光照来自 `assets/sky_sunset.hdr`）。
环境采样对比（400×300，100 spp，`--clamp 0`）：

| MIS + 亮度重要性采样（默认） | MIS + 均匀球面采样（`--env-uniform`） | NEE-only（`--no-mis`） |
|---|---|---|
| ![env_mis](results/env_mis.png) | ![env_uniform](results/env_uniform.png) | ![env_nee_only](results/env_nee_only.png) |

| 材质展台 showcase（GGX + 程序化天空 + 面光源） | 景深（`--aperture 0.14 --focus 5.65`） |
|---|---|
| ![showcase](results/showcase.png) | ![showcase_dof](results/showcase_dof.png) |

| Cornell box（v0.4 重渲染，含光迹追踪） | 工作室（低模扳手，v0.4 重渲染） |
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
    volume.h    v0.5：Henyey–Greenstein 相函数、Fresnel 边界、VolMedium（平板 / 长方体介质 + 密度团块）、
                delta tracking 与 ratio tracking 所需的 σt(p) / σt_max；
                v0.5.1：LayeredMedium / VolLayer（多层组织，tissue3 / skin2 预设，--layers 解析）
    probe.h     v0.5：MCML 风格光子包探针（权重法，独立估计器，直接对照 tissue-optics-mc 基准）；
                v0.5.1：run_probe_layered（多层介质，外部界面 splitting + 层间全或无 Fresnel，逐层吸收 CSV）
    scene.h     相机（薄透镜景深）、面积光源、环境光、MIS 路径追踪积分器、
                光迹追踪（光源子路径 + 相机连接 + tent splat 滤波）、
                v0.5：体积路径追踪 trace_vol（HG 相函数、delta tracking、体积 NEE + 透过率）、七个场景
    main.cpp    CLI、分层采样、光迹缓冲、火萤钳制、曝光与 ACES/Reinhard 色调映射、PPM 输出、探针模式
  scripts/
    build.sh           编译（g++ -O3 -std=c++17 -fopenmp）
    make_env_hdr.py    生成程序化日落 HDR 环境贴图（numpy，RGBE + RLE 写出）
    render_examples.sh 编译 + 渲染全部示例（showcase / DOF / cornell / studio / MIS 对比 / sunset / 环境采样对比 / caustic 焦散对比 / fog 雾）
    validate_volume.sh v0.5 物理验证套件（探针 + 渲染器 bg=1 / 白炉 / 太阳角度测试）
    analyze_volume.py  汇总验证结果（v05_validation_summary.csv）并画角度分布图
    validate_layered.sh v0.5.1 多层组织探针验证（tissue3 / skin2 × layer / delta，1000 万光子）
    analyze_layered.py 汇总多层探针结果（v051_layered_summary.csv）并画 L_r(μ) 图
    noise_convergence.py v0.5.1 噪声收敛实验（均匀区域 std–spp 曲线，独立双渲染 RMS，CSV + PNG）
    ppm_to_png.py      PPM→PNG（需要 Pillow）
  results/             渲染结果（.png）与验证数据（v05_* / v051_* / noise_convergence*）
  build/pt             可执行文件
../assets/sky_sunset.hdr   日落天空 HDR（1024×512，太阳峰值亮度 400）
```

## 2. 运行

```bash
cd path-tracing
bash scripts/render_examples.sh     # 编译 + 渲染全部示例（80 线程约 12 分钟）

# 快速试渲（低采样，几秒出图）
./build/pt --scene caustic  --width 400 --height 300 --spp 64 --out /tmp/c.ppm
./build/pt --scene caustic  --width 400 --height 300 --spp 64 --no-lt --out /tmp/c_nolt.ppm
./build/pt --scene showcase --width 400 --height 300 --spp 64 --out /tmp/s.ppm
./build/pt --scene sunset   --width 400 --height 300 --spp 100 --out /tmp/sun.ppm
./build/pt --scene cornell  --width 320 --height 240 --spp 64 --out /tmp/cor.ppm
./build/pt --scene showcase --width 800 --height 600 --spp 400 --aperture 0.14 --focus 5.65 --out /tmp/dof.ppm
python3 scripts/ppm_to_png.py /tmp/s.ppm /tmp/s.png

# v0.5：雾场景 / 非均匀雾 / 探针 / 物理验证
./build/pt --scene fog --width 800 --height 600 --spp 2025 --max-depth 24 --out results/fog.ppm
./build/pt --scene fog --width 800 --height 600 --spp 2025 --max-depth 24 \
  --vol-blob "0.0,1.15,-1.0,0.55,30; 0.55,0.45,-0.45,0.40,12" --out results/fog_blobs.ppm
./build/pt --probe --slab-d 0.02 --sigma-a 10 --sigma-s 90 --g 0.75 --ior 1.0 --photons 10000000 --out results/v05_probe_slab_matched
bash scripts/validate_volume.sh    # 全部验证（约 2 分钟，80 线程）

# v0.5.1：多层组织探针（tissue3 / skin2）与噪声收敛曲线
./build/pt --probe --preset tissue3 --photons 10000000 --n-mu 100 --out results/v051_probe_tissue3_layer
./build/pt --probe --preset tissue3 --vol-delta --photons 10000000 --n-mu 100 --out results/v051_probe_tissue3_delta
./build/pt --probe --layers "0.1,1.37,1.0,100.0,0.9;0.1,1.37,1.0,10.0,0.0;0.2,1.37,2.0,10.0,0.7" --photons 10000000 --out /tmp/custom3
bash scripts/validate_layered.sh   # 4 次 1000 万光子探针 + 汇总 + 画图（4 线程约 3 分钟）
python3 scripts/noise_convergence.py   # 渲染 cornell / fog 的 std–spp 曲线（320×240，16→4096 spp，约 8 分钟，80 线程）

# 重新生成 HDR 环境贴图（可选）
python3 scripts/make_env_hdr.py ../assets/sky_sunset.hdr
```

| 参数 | 说明 |
|---|---|
| `--scene cornell\|studio\|showcase\|sunset\|caustic\|slab\|fog` | 场景（showcase：GGX 展台 + 程序化天空 + 面光源；sunset：同一展台 + 日落 HDR 环境光，无面光源；caustic：镜面焦散 + 玻璃球焦散；v0.5：slab 体积验证平板，fog Cornell + 雾） |
| `--mesh <obj>` | studio 场景的 OBJ 网格（默认 `../assets/wrench_lowpoly.obj`） |
| `--env <hdr>` | 指定 Radiance `.hdr` 环境贴图（sunset 默认 `../assets/sky_sunset.hdr`；其它场景会用它替代背景） |
| `--env-uniform` | 环境光按均匀球面采样（对比重要性采样用，仍做 MIS） |
| `--no-lt` | v0.4：关闭光迹追踪（纯 PT，焦散路径由 BSDF 采样估计，用于对比） |
| `--lt-only` | v0.4：只输出光迹追踪的焦散贡献（调试 / 可视化） |
| `--probe` | v0.5：MCML 风格光子包探针模式（不渲染图像，输出 Rsp/Rd/Tt/A 与角度分布 CSV） |
| `--slab-d` `--sigma-a` `--sigma-s` `--g` `--ior` | v0.5：平板厚度（cm）、吸收 / 散射系数、HG 各向异性、折射率（slab 场景与探针共用） |
| `--vol-blob "x,y,z,r,boost;..."` | v0.5：在介质里加密度团块 `ρ(p) = 1 + boost·(1−|p−c|²/r²)²`（自动启用 delta tracking） |
| `--vol-delta` | v0.5：即使均匀介质也强制走 delta tracking 采样（对照用） |
| `--no-sun` `--bg <v>` `--cam-angle <deg>` | v0.5：slab 场景关闭方向光、设置背景亮度、相机天顶角 |
| `--stats` | v0.5：打印中心 1/4 区域的平均线性辐射亮度（未曝光，带标准误） |
| `--photons` `--n-mu` | v0.5：探针光子数与角度分布 bin 数 |
| `--preset tissue3\|skin2` | v0.5.1：探针模式下使用多层组织预设（与 tissue-optics-mc 相同参数） |
| `--layers "d,n,mua,mus,g;..."` | v0.5.1：探针模式下自定义分层（自上而下；最后一层 `d` 可为 `inf`） |
| `--raw-out <file>` | v0.5.1：额外写出未曝光、未色调映射的线性 float32 RGB（W·H·3，行优先），供方差分析 |
| `--seed <n>` | v0.5.1：固定每线程随机种子（静态调度），同一 (seed, threads, 参数) 逐位可复现；不同种子给出独立样本 |
| `--width` `--height` `--spp` | 分辨率与每像素采样数（自动取 n×n 分层） |
| `--max-depth` | 最大弹射深度，默认 8 |
| `--clamp` | 单样本亮度上限，默认 10，`0` 关闭（只作用于 PT 样本，见 §5 火萤） |
| `--no-mis` | 关闭 MIS，退化为 NEE-only（用于对比） |
| `--aperture` `--focus` | 薄透镜光圈半径（默认 0 = 针孔）与对焦距离（默认 0 = 自动取相机到 lookat 的距离） |
| `--exposure` | 曝光倍数，默认 1.0 |
| `--tonemap aces\|reinhard` | 色调映射，默认 ACES filmic（Narkowicz 近似） |
| `--threads` `--out` | 线程数、输出 PPM 路径 |

> 景深（`--aperture > 0`）时相机连接不成立，光迹追踪自动关闭；没有可采样光源（无面光源且无 HDR）时同样关闭。

## 3. 实现要点（v0.4）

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

### 3.8 分区式双向路径追踪：PT + 光迹追踪（v0.4）

**动机**：「漫反射 → 镜面/玻璃 → 光源」的焦散路径（SDS：specular–diffuse–specular）在纯 PT 里只能靠 BSDF 采样
「碰巧」打到光源：概率极低、单样本贡献 `emit × throughput ≈ 30–50`，是火萤和方差的主要来源（v0.1 起用 `--clamp` 压制）。
v0.4 把这类路径交给从光源一侧出发的**光迹追踪（light tracing）**采样。

**路径分区（穷尽且互斥）**：把相机路径写成 `相机 → v1 → v2 → … → v_{k−1} → 光源`（光源是最后一个顶点，逃逸到环境算光源在无穷远）。
定义**焦散路径** = `v_{k−1}` 是 delta（镜面 / 玻璃）**且**路径里至少有一个非 delta 顶点**且** `v1` 不是 delta。

- `trace()` 维护 `seen_nondelta`（是否见过非 delta 顶点）与 `first_delta`（`v1` 是否 delta）；命中光源或逃逸到环境时，
  若 `prev_delta && seen_nondelta && !first_delta` 则 `w = 0`（丢弃），其余路径照旧由 PT 的 NEE + BSDF 采样 + MIS 估计。
- `trace_light_path()` 从光源一侧生成「光源 → delta → … → 非 delta → 相机」：光源侧第一个命中点必须是 delta，
  之后每个非 delta 顶点都尝试连到相机（`connect_to_camera`），并继续按 BSDF 弹射（可以多次漫反射后再连相机）。
- 两条规则把路径空间切成互不相交的两半，合起来无偏（§4.5）。

**光迹子路径采样**：
- 面积光：位置 `y0` 在四边形上均匀（`pdf = 1/A`），方向在发光法线半球上余弦分布（`pdf = cosθ/π`），
  初始权重 `beta = Le·cosθ / (pdf_pos·pdf_dir) = Le·π·A`（与方向无关）。
- HDR 环境：方向 `d` 按 v0.3 的亮度 2D CDF 采样，`beta = Le(d)/pdf_ω(d)`，起点 `d·1e3`、方向 `−d`。
- 同时有面光源和 HDR 时各以 1/2 概率选择、`beta ×2`；之后与 PT 相同的 BSDF 采样（Lambert / GGX / 镜面 / 玻璃）与俄罗斯轮盘。

**相机连接（针孔）**：像素值写成相机方向的积分
`pixel = (W·H/A) ∫_pixel L_i(C, ω) dω / cos³θ_cam`，`A = 4·half_w·half_h` 是 z = 1 处像平面的面积。
光迹末端顶点 `p`（法线 `n`、BSDF `f_r`）对像素的贡献（与 PBRT `ConnectBDPT` 的 t = 1 连接等价）：

```
w_conn       = (W·H / A) / (cos³θ_cam · dist²)
contribution = beta · f_r·cos(n, wi) · w_conn        （wi 指向相机，可见且落在画幅内时）
```

`cosθ_cam = −dot(normalize(p − C), cam.w)`，`dist = |p − C|`；可见性用 `occluded(..., skip_lights=false)`（光源面片同样遮挡）。
推导：`dω = cos(n,wi)/dist² dA`，把对相机方向的积分换成对顶点位置的积分后，`pixel` 里恰好剩下 `(W·H/A)·f_r·cos/(cos³·dist²)`。
解析验证见 §4.5.1。

**splat 与归一化**：
- 单条光迹的贡献量级 `~1e5`（∝ W·H），直接打进单像素会成为新的火萤 → 用归一化的 tent 重建滤波
  （半径 2 像素，`k = (1−|dx|/2)(1−|dy|/2)/4`，Σk = 1）分散到 4×4 像素，模糊约 1 像素，仍无偏。
- 每个线程一份 `W×H` 的 LT 缓冲（80 线程 × 800×600 × 24 B ≈ 0.9 GB），最后归约；每个像素样本追踪一条光迹，
  所以总光迹数 = `W·H·spp`，输出时 LT 缓冲先除以 `W·H`，再和 PT 累加器一起除以 `spp`。
- 代价：caustic 场景 800×600 / 2025 spp，`--no-lt` 118 s → PT+LT 187 s（1.58×）。
- 景深（`--aperture > 0`）时相机连接不成立，自动关闭光迹追踪；没有可采样光源时同样关闭。

### 3.9 体积路径追踪（v0.5）

动机：真实感场景里的雾、烟、皮肤 / 组织都是**参与介质**；同时 tissue-optics-mc 的 MCML 基准
（`slab_matched`、`semi_inf_mismatch`）给了现成的物理对照。v0.5 在同一个渲染器里实现体积路径追踪，
并用**同一套介质代码**写了一个 MCML 风格探针做交叉验证（§4.6）。

**介质模型（`volume.h`）**

- `VolMedium`：平板 y ∈ [y0, y1]，默认 x/z 方向无限（MCML 平板）；`box_limited` 时再限定 [x0,x1]×[z0,z1]
  （fog 场景把雾限定在 Cornell 房间内部，侧面按 n=1 透射面处理，只有 y 面做 Fresnel）。
- 系数：σt = σa + σs；密度场 `ρ(p) = 1 + Σ boost·(1 − |p−c|²/r²)²`（球内平滑衰减到 1），
  `σa(p) = σa·ρ(p)`，`σs(p) = σs·ρ(p)`，`σt_max = σt·(1 + max boost)`。
- **Henyey–Greenstein 相函数** `p(cosθ) = (1−g²) / (4π·(1+g²−2g·cosθ)^{3/2})`（∫p dω = 1，g=0 退化为各向同性）；
  逆变换采样 `cosθ = (1+g² − s²)/(2g)`，`s = (1−g²)/(1−g+2gξ)`，方位角均匀，用 ONB 旋转到入射方向。
- **Fresnel**：非偏振平均 `R = (Rs²+Rp²)/2`；`slab_refract_or_reflect` 按 R 采样反射（d.y 取反）或折射（Snell，
  TIR 时 R=1）。与 tissue-optics-mc 的 `fresnel_reflectance` 相同。

**体积路径追踪 `Scene::trace_vol`（analog 采样）**

- 每轮先求射线与介质区域的交段 `[t0, t1] ∩ [0, t_surf]`（`slab_interval`，AABB 裁剪）。
- **进入边界**（起点在介质外且有交段）：在 t0 处做 Fresnel 反射 / 折射事件（ior=1 时为恒等；n=1.5 时垂直入射
  约 4% 镜面反射，正是 MCML 的 Rsp）。
- **段内碰撞**：均匀介质按 `s = −ln(1−ξ)/σt` 采样自由程；异质介质用 **delta tracking**（Woodcock）：
  `s = −ln(1−ξ)/σt_max`，以概率 `1 − σt(p)/σt_max` 判定为虚碰撞并继续前进，真实碰撞处权重不变。
- **碰撞处**：以概率 `σa(p)/σt(p)` 吸收（终止）；否则按 HG 相函数采样新方向（按相函数精确采样，权重不变），
  并做 NEE：方向光（太阳，delta 光源，贡献 `hg_phase(ω·ω_l)·T`，无 MIS）、面积光 / HDR 环境
  （`pdf_light` 与 `hg_phase` 用平衡启发式 MIS），`T` 为碰撞点到光源的透过率。
- **透过率**：均匀介质解析 `exp(−σt·L)`；异质介质用 **ratio tracking** `T *= 1 − σt(p)/σt_max`
  （`transmittance()`，碰撞点 NEE 与表面 NEE 共用）。
- **出射边界**：t1 < t_surf 时在 t1 处 Fresnel 反射（留在介质内，权重 ×R，等价于 splitting）或折射逸出；
  折射逸出后光线继续（穿过空气或命中表面）。
- **表面交互**与 v0.4 相同（NEE + BSDF 采样 + MIS + 俄罗斯轮盘）；区别是表面 NEE 连到光源的线段乘 `T`，
  太阳 NEE 同样乘 `T`。介质模式下光迹追踪（LT）自动关闭。

**探针 `probe.h`（独立估计器）**

MCML 权重法：光子包从顶面 (0,0,0) 垂直向下入射，初始权重 `w = 1 − Rsp`；按 σt 采样自由程
（`--vol-delta` 或异质介质时按 σt_max + 虚碰撞）；碰撞处 `dw = w·σa/σt` 计入吸收、`w −= dw`，HG 采样方向；
到达边界按 Fresnel **splitting**：`w_esc = w(1−R)` 计入 Rd / Tt（出射角 cosθ 记入 n_mu 个 bin），`w ← w·R` 反射回介质；
`w ≤ 1e-4` 时俄罗斯轮盘（1/10 存活、权重 ×10）。输出 `Rsp, Rd, Tt, A, lost, balance` 和每 μ bin 的
`dR/dΩ`（`L_r(μ) = (dR/dΩ)/μ`）。探针与渲染器共用 `volume.h` 的相函数 / Fresnel / 密度场，
但估计器完全独立（权重法 + 边界 splitting vs analog 路径追踪 + NEE）——两者的交叉验证见 §4.6。

**多层介质（v0.5.1）**

- `LayeredMedium` / `VolLayer`：层自上而下排列，y 轴向上，顶面 y = 0，第 i 层占据 `[yb[i+1], yb[i]]`，
  每层有自己的 `d, n, σa, σs, g`；最后一层 `d = inf` 表示半无限底层；`n_top / n_bottom` 为上下方环境折射率。
  预设 `tissue3`（三层组织，n=1.37）与 `skin2`（两层皮肤，n=1.4）与 tissue-optics-mc 完全相同，
  也可用 `--layers "d,n,mua,mus,g;..."` 自定义。
- `run_probe_layered`（`probe_trace_layered`）与 tissue-optics-mc 的 `trace_photon` 逐行对应：
  **外部界面**（顶面 / 底面）按 Fresnel splitting（透射部分 `(1−R)w` 计入 Rd / Tt，反射部分 `Rw` 留在介质内）；
  **层间界面**按 MCML 的全或无抽样——以概率 R 镜面反射（`u.y` 取反、权重不变），否则按 Snell 折射进入相邻层
  （切向分量乘 `n_from/n_to`，法向取 ±cosθt，权重不变）。吸收 `dw = w·σa/σt` 按层记入 `a_layer[layer]`，
  输出 `_probe_layers.csv`（逐层吸收与标准误）；delta tracking 在层间界面切换时用全局 `σt_max` 做虚碰撞。
- 渲染器的 `trace_vol` 目前仍是单层平板 / 长方体；多层版本留给后续（渲染器侧需要按界面逐层跟踪 + 层间折射）。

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

### 4.5 分区式 BDPT 验证（v0.4）

#### 4.5.1 解析对照：45° 斜镜把顶灯反射到侧墙

一个可以手算的场景（`/tmp` 测试程序，不进仓库）：顶灯 `(0, 3, 0)` 朝下（emit 70，0.36×0.36），
45° 理想镜面（中心 `(0, 1.5, 0)`，法线 `(1, −1, 0)/√2`，反射率 0.94）把光反射到 `x = −2` 的漫反射墙（albedo 0.72），
相机看向墙面中心 `(−2, 1.5, 0)`。墙点辐亮度 = 直接光（顶灯直射）+ 镜面像光（灯的镜像在 `(1.5, 1.5, 0)`），
两者都对灯面积做 600×600 数值积分：direct 0.1596、caustic 0.1590、合计 0.3186。

| 估计器（200×150，墙面中心 5×5 邻域） | 数值 | 参考 |
|---|---|---|
| PT（`use_lt=1`，丢弃焦散路径） | 0.1589 | direct 0.1596 |
| LT（400 万条光迹，`--lt-only`） | 0.1598 | caustic 0.1590 |
| PT + LT | 0.3187 | total 0.3186 |

误差 < 0.5%（噪声内）。这个测试先于整图渲染：它把「光迹采样 + 镜面弹射 + 相机连接」的归一化单独钉死。

#### 4.5.2 无偏性（caustic 场景，400×300，`--clamp 0`）

| 区域 | `--no-lt` 均值（100 / 400 / 1600 spp） | PT+LT 均值（100 / 400 / 1600 spp） |
|---|---|---|
| 全图 | 0.0868 / 0.0867 / 0.0867 | 0.0867 / 0.0866 / 0.0867 |
| 镜面焦散斑 | 0.1786 / 0.1791 / 0.1784 | 0.1788 / 0.1785 / 0.1787 |
| 玻璃焦散环 | 0.9689 / 0.9584 / 0.9561 | 0.9578 / 0.9557 / 0.9568 |
| 后墙 | 0.0441 / 0.0441 / 0.0443 | 0.0443 / 0.0442 / 0.0442 |

两种估计器在各区域的均值一致（差异在噪声内）：分区不重复计数、不丢路径。

#### 4.5.3 噪声（400×300，256 spp，`--clamp 0`，独立双渲染）

RMS = rms((A − B)/√2)，线性亮度：

| 区域 | `--no-lt` 均值 / RMS | PT+LT 均值 / RMS | 方差比 |
|---|---|---|---|
| 全图 | 0.0867 / 0.0384 | 0.0867 / 0.0220 | 3.0× |
| 镜面焦散斑 | 0.1792 / 0.0540（30%） | 0.1786 / 0.0070（3.9%） | 59× |
| 玻璃焦散环 | 0.9576 / 0.3345（35%） | 0.9562 / 0.0092（0.97%） | 1320× |
| 玻璃球下缘（相机透过玻璃看灯，仍由 PT 负责） | 0.3462 / 0.2402 | 0.3502 / 0.1757 | 1.9× |
| 后墙 | 0.0443 / 0.0072 | 0.0442 / 0.0029 | 6.2× |
| 右前地面 | 0.0799 / 0.0076 | 0.0800 / 0.0033 | 5.3× |

- 光迹追踪自己的噪声（`--lt-only`，同条件双渲染）：全图 0.0013、镜面焦散斑 0.0011、玻璃焦散环 0.0083——焦散几乎无噪。
- PT+LT 的残余噪声主要来自仍由 PT 负责的「相机直接看到 delta 顶点」类路径（如镜面里映出的抛光金球再反射顶灯，
  `first_delta = true`），这类路径用 `--clamp` 压制。
- 后墙、右前地面的方差也降了 5–6×：`--no-lt` 时这些区域接收的间接焦散光（相机 → 墙 → 焦散地面 → 光源）同样是重尾路径。

#### 4.5.4 结果与耗时（800×600 / 2025 spp，AutoDL 80 线程）

| 渲染 | 时间 | 备注 |
|---|---|---|
| caustic（PT+LT，默认 `--clamp 10`） | 187 s | 焦散斑与玻璃焦散环干净 |
| caustic `--no-lt` | 118 s | 同 spp 下焦散区仍有火萤（被 clamp 压制） |
| caustic `--lt-only` | 42 s | 只含光迹贡献 |
| cornell（v0.4 重渲染） | 79 s | 与 v0.3 结果平均绝对差 1.7/255，火萤更少 |
| studio_wrench（v0.4 重渲染） | 88 s | 与 v0.3 结果平均绝对差 0.5/255 |

### 4.6 体积路径追踪验证（v0.5）

脚本：`bash scripts/validate_volume.sh`（探针每次 1000 万光子；渲染器 160×120 / 4096 spp / max-depth 200），
汇总数据在 `results/v05_validation_summary.csv` 与 `results/v05_validate.log`。基准与 tissue-optics-mc 完全相同
（该项目的 MCML 1.0 官方代码对照见其 `reference/mcml_official/`）。

#### 4.6.1 探针 vs MCML 基准（权重法）

| 测试 | 采样器 | 量 | 本探针 | 参考 | 相对误差 |
|---|---|---|---|---|---|
| slab_matched（n=1, μa=10, μs=90, g=0.75, d=0.02） | layer | Rd | 0.097271±0.000074 | 0.097390（van de Hulst 1980） | −0.12% |
| | layer | Tt | 0.661045±0.000104 | 0.660960（van de Hulst 1980） | +0.01% |
| | layer | Rd / Tt / A | 0.097271 / 0.661045 / 0.241684 | 0.097182 / 0.661307 / 0.241511（MCML 1.0 代码） | +0.09% / −0.04% / +0.07% |
| | delta | Rd / Tt / A | 0.097339 / 0.661084 / 0.241577 | 同上 | +0.16% / −0.03% / +0.03% |
| semi_inf（n=1.5, μa=10, μs=90, g=0, d=0.5） | layer | Rsp+Rd | 0.259954±0.000088 | 0.260000（Giovanelli 1955） | −0.02% |
| | layer | Rsp+Rd | 0.259954 | 0.259070（MCML 1995 表 6.2，含镜面）/ 0.260790（Prahl 1989）/ 0.259690（GEANT4） | +0.34% / −0.32% / +0.10% |
| | layer | Rd（漫反射） | 0.219954±0.000088 | 0.220104（MCML 1.0 代码，Rsp=0.04） | −0.07% |
| | delta | Rsp+Rd / Rd | 0.259884 / 0.219884 | 同上 | −0.04% / −0.10% |

能量守恒 `Rsp+Rd+Tt+A = 1.000000`（layer / delta），semi_inf 为 `1.000078`（`lost` 来自俄罗斯轮盘截断，< 1e-4）。

> **表 6.2 的口径**：手册 Table 6.2 的 0.25907 是**总反射率**（含镜面 0.04）；官方 MCML 1.0 代码输出
> `Rsp=0.04, Rd=0.220104`（合计 0.260104），与 Giovanelli / Prahl / GEANT4 一致。本探针的 Rsp 用解析
> `((n−1)/(n+1))² = 0.04`，Rd 与官方代码差 −0.07%。

#### 4.6.2 渲染器：背景=1 平板测试（analog 路径追踪）

把平板放在各向同性均匀辐射场 `L = 1`（`--bg 1 --no-sun`）中、相机从正上方观察：像素值 = 1 − A（有限厚），
半无限 n=1.5 时 = Rsp + Rd，白炉（σa=0）= 1。每条路径的 NEE / 相函数采样 / 透过率全部经过。

| 测试 | 渲染器（中心区域均值 ± SE） | 参考 | 相对误差 |
|---|---|---|---|
| matched 平板（n=1, σa=10, σs=90, g=0.75, d=0.02）→ 1−A | 0.758303 ± 0.000215 | 0.758489（1 − 0.241511，MCML 1.0 代码） | −0.02% |
| semi_inf（n=1.5, σa=10, σs=90, g=0, d=0.5）→ Rsp+Rd | 0.260134 ± 0.000227 | 0.260104（0.04 + 0.220104） | +0.01% |
| 白炉（σa=0, σs=90, g=0.75, d=0.02） | 1.000205 ± 0.000125 | 1 | +0.02% |

#### 4.6.3 渲染器：太阳角度测试 vs 探针角度分布

平板 slab_matched，太阳从正上方垂直入射（辐照度 1），相机分别在天顶角 0°/30°/60° 处测辐射亮度 `L_r(μ)`
（`--stats` 取中心 1/4 区域；`L_r(μ) = (dR/dΩ)/μ`，探针直方图 100 个 μ bin，线性插值）：

| 天顶角 | μ | 渲染器 L_r | 探针 layer L_r | 相对差 |
|---|---|---|---|---|
| 0° | 1.000 | 0.019607 ± 0.000040 | 0.019727 | −0.61% |
| 30° | 0.866 | 0.023825 ± 0.000045 | 0.023779 | +0.20% |
| 60° | 0.500 | 0.038004 ± 0.000053 | 0.038153 | −0.39% |

偏差在探针直方图 0.01 的 bin 宽度内（L_r 在 μ→1 附近斜率最大，bin 平均与点值的差约 0.5%），
两条独立估计器（权重法 splitting vs analog 路径追踪 + NEE）在整条角度分布上一致（`results/v05_angular.png`）。

#### 4.6.4 异质介质（delta tracking + ratio tracking）

- 探针：slab_matched 平板上叠一个密度团块 `(0, −0.01, 0, r=0.012, boost=6)`（团内 σt 最高 7×），
  delta tracking 采样，能量守恒 `Rsp+Rd+Tt+A = 1.000000`。
- 渲染器：`fog` 场景加两个团块 `(0, 1.15, −1.0, r=0.55, boost=30)`（顶灯下方的雾团）与
  `(0.55, 0.45, −0.45, r=0.40, boost=12)`，碰撞用 delta tracking、NEE 透过率用 ratio tracking
  （`results/fog_blobs.png`；团内 σt 最高 31× / 13×）。
- 均匀介质下 `--vol-delta` 与解析采样结果一致（§4.6.1 的 delta 列）。

#### 4.6.5 耗时（AutoDL，80 线程）

| 运行 | 时间 |
|---|---|
| validate_volume.sh 全套（5 次 1000 万光子探针 + 6 次 160×120 / 4096 spp 渲染） | 约 1.5 分钟 |
| fog 800×600 / 2025 spp（均匀雾，max-depth 24） | 139 s |
| fog_blobs 800×600 / 2025 spp（非均匀雾，delta + ratio tracking） | 301 s |
| v0.5.1 validate_layered.sh（4 次 1000 万光子分层探针） | 本地 4 线程 28–58 s / 例；AutoDL 80 线程约 1/10 |

#### 4.6.6 多层组织探针（v0.5.1）

脚本：`bash scripts/validate_layered.sh`（每例 1000 万光子、μ 分箱 100；汇总在 `results/v051_layered_summary.csv`，
日志 `results/v051_validate.log`）。预设参数与 tissue-optics-mc 完全相同，参考值来自官方 MCML 1.0 代码
（`../tissue-optics-mc/reference/mcml_official/` 的 `t3.in` / `skin.in` 运行结果）、MCML 手册三层组织基准，
以及 tissue-optics-mc 自身的 10M 光子结果。

| 测试 | 采样器 | 量 | 本探针 | 参考（MCML 1.0 代码） | 相对误差 | 参考（tissue-optics-mc，10M） | 相对误差 |
|---|---|---|---|---|---|---|---|
| tissue3（n=1.37，0.1+0.1+0.2 cm） | layer | Rsp | 0.024373 | 0.0243729 | +0.00% | 0.024373 | — |
| | layer | Rd | 0.237918±0.000095 | 0.237982 | −0.03% | 0.237724 | +0.08% |
| | layer | Tt | 0.096055±0.000057 | 0.096129 | −0.08% | 0.096185 | −0.13% |
| | layer | A | 0.641653±0.000089 | 0.641516 | +0.02% | 0.641718 | −0.01% |
| | delta | Rd / Tt / A | 0.237882 / 0.096054 / 0.641691 | 0.237982 / 0.096129 / 0.641516 | −0.04% / −0.08% / +0.03% | 0.237952 / 0.095933 / 0.641743 | −0.03% / +0.13% / −0.01% |
| skin2（n=1.4，0.01+0.15 cm） | layer | Rsp | 0.027778 | 0.0277778 | +0.00% | 0.027778 | — |
| | layer | Rd | 0.410330±0.000116 | 0.409866 | +0.11% | 0.410309 | +0.005% |
| | layer | Tt | 0.289976±0.000107 | 0.291068 | −0.38% | 0.289908 | +0.02% |
| | layer | A | 0.271916±0.000054 | 0.271288 | +0.23% | 0.272006 | −0.03% |
| | delta | Rd / Tt / A | 0.410460 / 0.289853 / 0.271909 | 同上 | +0.14% / −0.42% / +0.23% | — | — |

- 能量守恒 `Rsp+Rd+Tt+A`：tissue3 `1.000058`、skin2 `1.000035`（`lost` 为俄罗斯轮盘截断，< 6e-5）；layer 与 delta 一致。
- 逐层吸收（`_probe_layers.csv`，value ± SE）：tissue3 layer 0.26199±0.00005 / 0.14875±0.00005 / 0.23091±0.00008，
  delta 0.26187 / 0.14878 / 0.23105（tissue-optics-mc：0.26194 / 0.14881 / 0.23096 与 0.26187 / 0.14874 / 0.23113）；
  skin2 layer 0.04089±0.00002 / 0.23103±0.00005，delta 0.04088 / 0.23102（tissue-optics-mc：0.04092 / 0.23109）。
- **skin2 与官方 MCML 1.0 代码的 −0.38% Tt 差**与 tissue-optics-mc 记录的 −0.40% 相同（参数逐项一致，
  本探针与 tissue-optics-mc 在 0.02% 内一致）；该差异在 tissue-optics-mc 中未进一步定位，
  本版本确认它不是移植引入的——tissue3 与官方代码在 0.08% 内吻合，且 skin2 的 layer / delta 两条采样器彼此一致。
- 角度分布 `L_r(μ) = (dR/dΩ)/μ`：layer 与 delta 两条曲线重合（`results/v051_layered_mu.png`）。

### 4.7 噪声收敛：std–spp 曲线（v0.5.1）

脚本：`python3 scripts/noise_convergence.py`（320×240，spp 16 / 64 / 256 / 1024 / 4096，AutoDL 80 线程约 5 分钟；
数据 `results/noise_convergence.csv`、`results/noise_convergence_fit.csv`，图 `results/noise_convergence.png`）。
每个 spp 用两个不同 `--seed` 独立渲染（`--raw-out` 输出未曝光、未色调映射的线性 float32），在均匀区域
（后墙，x∈[0.44,0.56]、y∈[0.32,0.42]，38×24 像素）计算 `RMS = sqrt(mean(((A−B)/√2)²))`（亮度），
它是单次渲染噪声标准差的无偏估计。cornell 用默认设置（max-depth 8、clamp 10、PT+LT），fog 用 max-depth 24。

| spp | cornell RMS（相对） | fog RMS（相对） | 单次渲染时间 cornell / fog（s） |
|---|---|---|---|
| 16 | 0.26030（39.1%） | 0.52508（51.5%） | 0.3 / 0.4 |
| 64 | 0.13027（19.8%） | 0.24473（24.7%） | 1.1 / 1.3 |
| 256 | 0.06572（9.9%） | 0.12292（12.3%） | 4.2 / 3.8 |
| 1024 | 0.03491（5.3%） | 0.06307（6.3%） | 14.3 / 16.6 |
| 4096 | 0.01651（2.5%） | 0.03197（3.2%） | 51.9 / 52.5 |

- log–log 最小二乘斜率：**cornell −0.493**（与 −0.5 之比 0.986，拟合残差 0.022）、**fog −0.502**（1.003，0.026）。
  16→4096 spp（256×）RMS 下降 15.8× / 16.4×（理想 16×）。
- 逐倍比值（相邻 spp 的 RMS 比）：cornell 0.500 / 0.505 / 0.531 / 0.473；fog 0.466 / 0.502 / 0.513 / 0.507——
  38×24 像素上 RMS 估计本身的相对标准误约 2.3%，相邻倍比值的标准误约 3%，都在涨落内。
- 区域均值在各 spp 间一致（cornell 0.659–0.665，fog 0.990–1.019，差异在均值 SE 内）：增加采样只降噪声、不引入偏移。
- cornell 含光迹追踪（LT）贡献，fog 含体积散射路径（HG + NEE + 透过率），两条估计路径都保持 1/√N；
  同时也兑现了 ROADMAP v0.2 遗留的「方差定量测量脚本」验收项。

## 5. 调试记录

### v0.5.1

1. **分层探针逐层吸收的标准误为 0**
   第一版在每次碰撞处累加 `a_layer2[layer] += dw*dw`（单次吸收的平方），但标准误需要的是**每个光子**在该层的
   总吸收的平方和；逐碰撞平方和远小于 `N·mean²`，方差被 `max(0, ·)` 截成 0。修复：每个光子在局部数组
   `a_lay[layer]` 累加，光子结束后再 `a_layer += a_lay; a_layer2 += a_lay²`。修复后 tissue3 各层 SE 约 5e-5。
2. **`--seed` 下的可复现性**
   默认渲染用 `schedule(dynamic, 2)` 按行分配，同一行可能被不同线程处理，即使每线程种子固定也无法逐位复现。
   修复：给定 `--seed` 时改用 `schedule(static)`（每线程种子 `seed + 0x9e3779b97f4a7c15·(tid+1)`），
   同一 (seed, threads, 参数) 两次输出逐位相同；不同 seed 的渲染对互相独立（噪声收敛实验的前提）。
3. **小分辨率下 16→64 spp 的斜率看起来只有 −0.33**
   80×60 冒烟测试里 16→64 spp 的 RMS 比 0.63（应 0.50），但 16→1024 spp 拟合回 −0.48。原因是均匀区域只有
   ~120 像素，RMS 估计的相对 SE 约 6–9%，低 spp 的比值涨落大。正式实验用 320×240（区域 912 像素）5 个 spp 点，
   斜率 −0.493 / −0.502。

### v0.5

1. **渲染器背景=1 测试：n=1.5 半无限平板只有 0.4094（≈匹配边界的 1−A），不是 0.2601**
   第一版 `trace_vol` 只在介质内部做碰撞，射线从空气进入平板时直接进入介质（没有 Fresnel 反射 / 折射），
   相当于把 n=1.5 的平板当成折射率匹配的平板。修复：加入**进入 / 出射边界事件**（`slab_refract_or_reflect`：
   按 Fresnel 概率反射或折射；全反射 R=1），用严格内部判断 `strictly_inside(r.o)` 区分「从外到达边界」与
   「在内部到达边界」，边界事件后起点沿新方向偏移 `veps = 1e-7` 避免数值上卡在边界。修复后 256 spp 为 0.2631，
   4096 spp 为 0.2594–0.2598（期望 0.2601）。
2. **雾场景 `lt=1`（体积模式下光迹追踪没关掉）**
   `main.cpp` 里 `sc.use_lt = use_lt;` 在场景构造之后执行，把 `build_fog()` 之后的 `sc.use_lt = false` 覆盖回去了。
   修复：把 `if (sc.vol.enabled) sc.use_lt = false;` 移到该赋值之后（`--aperture`、无光源的判断同样在之后）。
3. **白炉 0.914 / matched 0.718（比参考低 8% / 5%）——max-depth 截断**
   默认 `--max-depth 8` 把散射次数 > 8 的路径直接截断（白炉里 σs·d = 1.8，长路径不少）。这是测试设置问题：
   体积验证统一用 `--max-depth 200`，白炉回到 1.0002、matched 回到 0.7583。也提醒：路径追踪的「无偏」依赖
   足够大的深度上限或俄罗斯轮盘（本项目 RR 在 bounce ≥ 3 后开启）。
4. **雾把整个画面蒙住（相机到房间的光程 3.4 m）**
   最初 `VolMedium` 是 x/z 无限平板，相机在 z = 3.4 处、雾从 z = 0 一直延伸到相机，前方 3.4 m 的光程
   （τ ≈ 1.07）把 Cornell box 整个洗白。修复：给 `VolMedium` 加 `box_limited`（x/z 也裁剪，AABB 六面），
   fog 场景把雾限定在房间内部 [−1,1]×[0,1.88]×[−2,0]；侧面的 n=1 界面 `slab_refract_or_reflect` 自动退化为恒等。
   同时把雾调薄到 σa=0.002、σs=0.035、g=0.65，光晕和对比度都保留。
5. **误读 `--stats` 的标准误（把 5–12σ 的差异当成 bug）**
   `R se` 是**均值**的标准误（像素间方差 / cnt），不是像素标准差；按均值 SE 重新比较后所有差异都在 ~1σ 内。
6. **探针角度分布对比 0° 处差 0.6%**
   探针直方图 bin 宽 0.01（μ ∈ [0.99, 1.0]，中心 0.995），而相机 0° 测的是 μ = 1.000 的点值；L_r(μ) 在 μ→1
   斜率最大，bin 平均与点值差约 0.5%。属于离散化误差，不是估计器偏差（30°/60° 在 0.2%–0.4% 内）。
7. **fog 场景整图几乎全黑（中心线性亮度 0.0016）**
   给 `build_fog()` 加了参数默认值 σa=0.002 / σs=0.035 / g=0.65 后，`main.cpp` 仍把 CLI 变量的默认值
   （σa=10、σs=90、g=0.75，供 slab 验证用）传给 `build_fog()` → 雾变成 σt=100/cm 的不透明墙。
   修复：记录 `--sigma-a/--sigma-s/--g` 是否显式给出（`*_set` 标志），fog 场景只在显式给出时覆盖默认值；
   修复后中心线性亮度 0.88。教训：CLI 默认值与场景默认值混用时，必须区分「用户指定」与「变量初值」。

### v0.4

1. **光迹追踪恒为 0（灯面片自遮挡）**
   第一版 `trace_light_path` 的光线起点为 `lp + light.normal·eps`（eps = 1e-4），方向在发光半球内。
   与灯面片的交点 `t = eps/cosθ ≥ eps` 正好落进 `[tmin, tmax] = [eps, ∞)` → 重新打中灯面片自己 → 直接 return。
   解析场景里 LT 恒为 0 才暴露出来。修复：光迹起点偏移改为 `1e-3`（10·eps）。
2. **LT 归一化漏除 `W·H`（焦散亮 19200 倍）**
   解析场景里 PT 0.1589 / LT 0.1586 / 参考 0.1590——公式是对的；但整图渲染 caustic 场景时 `--lt-only` 全图均值 167.7
   （应为 0.01 量级）。根因：光迹在每个像素样本里都追踪一次（总光迹数 `W·H·spp`），`main.cpp` 却只除以 `spp`，
   多乘了 `W·H = 19200`。修复：输出时 LT 缓冲先除以 `W·H`。修复后 `--lt-only` 全图 0.0087，`--no-lt` 0.0926 vs PT+LT 0.1013。
3. **splat 火萤（单条光迹 ~1e5）**
   光迹连接的贡献 `beta·fcos·w_conn` 里 `w_conn ∝ W·H`，单条光迹 1e5 量级直接打进单像素 → 图上出现白点。
   修复：归一化 tent 重建滤波（半径 2 像素，4×4 像素，Σk = 1），单条光迹的方差降 16 倍、模糊约 1 像素，无偏（解析对照仍 0.1598）。
4. **caustic 场景构图迭代**
   第一版镜面法线 = 二分「镜面→灯」与「镜面→地面目标点」，相机在镜中看到的是左侧红墙（一块红色面板），
   而且镜中映出的内容不可控；把顶灯降到 y = 2.2（画外）后镜面法线更朝向相机，可以映出玻璃球；
   镜面缩到 0.32 m 让地面焦散斑更集中（斑大小 ≈ 镜面尺寸 × dist(L→T)/dist(L→M)）；墙面加高到 4.5 避免镜中映出背景黑边。
5. **噪声统计程序里 `--no-lt` 没同步 `sc.use_lt`**
   线性统计程序把 `use_lt` 当成「是否调用 trace_light_path」，却忘了同时设置 `sc.use_lt`（`trace()` 的焦散丢弃开关），
   导致「--no-lt」实际是「丢弃焦散且不追踪光迹」→ 玻璃焦散区均值 0.087 vs PT+LT 0.53。修复：`render()` 开头 `sc.use_lt = use_lt`；
   修复后两模式均值一致（0.5294 vs 0.5279）。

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
   处理：按亮度比例钳制（`--clamp`，默认 10），偏差 <1%；v0.4 起这类路径改由光迹追踪采样（§3.8）。

> 诊断方法：写一个只采样单个像素几万次的小程序，打印分位数和超阈值样本比例，比盯图猜原因快得多。

## 6. 学习任务

- [x] **跑通并观察**：用 `--spp 16/64/256` 渲染 cornell，观察噪声随采样数下降（约 1/√spp）；用 `--max-depth 1/2/4/8` 看色彩溢散。
- [x] **关掉 MIS 对比**：`--no-mis` 渲染 showcase，对比金球/铜球高光与地面反射的噪声（§4.2 已量化）。
- [x] **加景深**：`--aperture 0.14 --focus 5.65`，观察对焦平面与前景/背景的虚化。
- [x] **白炉测试**：验证 GGX 采样与求值自洽、白色电介质能量守恒（§4.1）。
- [x] **环境光重要性采样**：给天空加亮太阳盘（HDR），按亮度 2D CDF 采样并与 BSDF 采样做 MIS（§3.4、§4.4）。
- [x] **Kulla–Conty 能量补偿**：方向反照率 LUT + 多次散射项，白色导体白炉回到 ≈ 1（§3.3、§4.1）。
- [ ] **关掉火萤钳制**：`--clamp 0` 渲染 studio，观察玻璃球周围的亮斑，思考钳制的偏差与方差。
- [x] **方差定量测量**：选一块均匀区域（如后墙），画 std–spp 曲线，验证 1/√N 收敛（v0.5.1，§4.7：cornell −0.493、fog −0.502）。
- [x] **分区式 BDPT**：把焦散路径（漫反射 → 镜面/玻璃 → 光源）交给光迹追踪，用解析场景验证相机连接归一化，
  并量化方差下降（§3.8、§4.5）。
- [x] **体积路径追踪**：HG 相函数 + delta tracking + 体积 NEE / 透过率，用 MCML 基准（slab_matched / semi_inf）
  验证探针与渲染器两条估计器（§3.9、§4.6）。
- [ ] **体积模式下的光迹追踪 / 双向路径追踪**：目前介质场景关闭 LT（体积焦散，如雾中的光柱 / god rays 由 NEE 采样）
- [x] **多层介质**：tissue3 / skin2 这类分层组织（每层不同 n、σa、σs、g，层间 Fresnel 折射）——v0.5.1 在探针中实现
  （§3.9、§4.6.6）；渲染器 `trace_vol` 仍是单层
- [ ] **进阶**：完整 BDPT（顶点连接 + 多重重要性权重）或光子映射；或加纹理 / 法线贴图。

## 7. 已知限制与下一步

- **焦散**：分区式 BDPT 已把「光源 → delta → … → 非 delta → 相机」类焦散交给光迹追踪；「相机直接看到 delta 顶点」的路径
  （如镜中映出的抛光金属再反射光源）仍由 PT 的 BSDF 采样估计，靠 `--clamp` 压制 → 完整 BDPT（顶点连接 + MIS）或光子映射
- **相机连接只支持针孔相机**：`--aperture > 0` 时自动关闭光迹追踪
- **splat 重建滤波**：tent 半径 2 像素，焦散边缘约有 1 像素模糊（归一化，无偏）
- **光迹缓冲按线程分配** `W×H` 双精度缓冲：80 线程 × 800×600 约 0.9 GB，更大分辨率需要分块或原子累加
- **电介质掠射角能量损失**：白色电介质 roughness 0.3 在 75° 为 0.946（导体已补偿，电介质未做）
- **只支持一个矩形面积光**、无纹理 / 法线贴图、无球形光源（v0.5 已加方向光「太阳」）
- **体积介质**：渲染器 `trace_vol` 只支持单层平板 / 长方体；多层组织（tissue3 / skin2）目前只有探针实现（v0.5.1）；
  介质模式关闭光迹追踪；密度场只支持球状团块；异质介质只做 delta tracking（未做 equiangular / 解析分层采样）
- **环境贴图是等距柱状投影**，未做重要性采样重映射（太阳占约 40% 的采样概率，够用但不极致）
- **光谱渲染、GPU compute shader**（长期）

## 8. 与 OTRC 主线的关系

- 路径追踪是**物理正确的图像生成器**：XYZ-IBD / 合成数据管线里的真实感渲染数据就来自这类积分器；
  理解它才知道 3DGS / 神经渲染在近似什么。
- **可微渲染**是路径追踪求导（路径重参数化 / 伴随法），本项目把"采样 + 方差 + MIS"讲清楚后，
  `differentiable-rendering` 项目里的软光栅化、轮廓/光度损失会更容易理解。
- 渲染方程的 NEE / MIS 思想在 3DGS 的光栅化混合权重、体渲染积分中都有对应。
- HDR 环境贴图 + 重要性采样是工业级离线渲染（Arnold / RenderMan / Cycles）的标准配置，
  也是「从学习项目到真正离线渲染器」的分水岭之一。
- v0.5 的参与介质输运与 `../tissue-optics-mc`（生物组织光学 Monte Carlo）共用同一套 MCML 基准：
  组织光学里的散射介质输运、透过率与边界 Fresnel 处理，在渲染器里以另一种数值方法（analog 路径追踪 + NEE）
  实现并交叉验证——这是 NTU BMDS 方向「医学物理 / 生物医学成像中的光传输建模」的直接练手。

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
- PBRT 第 16 章 *Bidirectional Light Transport*（`BDPTIntegrator` / `ConnectBDPT`，本项目的「光迹子路径 + 相机连接」对应其中的 t = 1 连接）
- Eric Veach, *Robust Monte Carlo Methods for Light Transport Simulation* 第 10 章（双向路径追踪的路径空间与 MIS 权重）
- Lihong Wang, Steven Jacques, Liqiong Zheng, *MCML — Monte Carlo modeling of light transport in multi-layered tissues*, Computer Methods and Programs in Biomedicine 47 (1995) 131–146（v0.5 探针与验证基准的来源）
- Jan Novák, Iliyan Georgiev, Johannes Hanika, Wojciech Jarosz, *Monte Carlo Methods for Volumetric Light Transport Simulation*, Eurographics STAR 2018（delta tracking / ratio tracking / 体积 NEE 综述）
- Louis G. Henyey, Jesse L. Greenstein, *Diffuse radiation in the Galaxy*, ApJ 93 (1941) 70–83（HG 相函数）
- PBRT 第 11 章 *Volume Rendering*（`VolPathIntegrator`、delta tracking、体积 NEE，本项目的 `trace_vol` 对应其单层简化版）
- 配套项目 `../tissue-optics-mc`（分层组织 Monte Carlo，同一套 MCML 基准与官方代码对照）
