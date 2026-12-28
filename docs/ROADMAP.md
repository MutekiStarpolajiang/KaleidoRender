# Roadmap

版本按"每个版本一个可验证的 feature"推进；完成后在 `docs/DEVLOG.md` 记一条。

## v0.1.0 — 初始版本（2026-12-28）

- [x] ray-tracing：Whitted 光线追踪（BVH、圆盘面光源软阴影、Lambert/Phong/金属/玻璃、分层 AA）
- [x] path-tracing：Monte Carlo 路径追踪（NEE、余弦半球采样、俄罗斯轮盘、火萤钳制）
- [x] differentiable-rendering：可微软光栅化 + 6-DoF 位姿优化 + 顶点形状优化
- [x] CI：C++ 编译 + 冒烟渲染 + Python 训练冒烟

## v0.2 — 采样、材质与相机（2026-12-28）

- [x] path-tracing：MIS（光源采样 + BSDF 采样的平衡启发式），对比同 spp 方差（金球 1.53×、全图 1.19×）
- [x] path-tracing：薄透镜景深（`--aperture` / `--focus`）
- [x] path-tracing：GGX 微表面材质（metallic-roughness、Fresnel 调制漫反射、白炉验证）
- [x] path-tracing：程序化天空环境光、ACES 色调映射、showcase 材质展台场景
- [ ] ray-tracing：景深 + 一个程序化纹理 / 条纹材质
- [x] 方差定量测量脚本：均匀区域 std–spp 曲线（验证 1/√N）（v0.5.1 完成：cornell −0.493 / fog −0.502，见下）
- 验收：`path-tracing/README.md` §4 给出 MIS 开/关的同 spp 对比图与噪声统计

## v0.3 — 更物理的光传输（2026-12-28，核心项完成）

- [x] path-tracing：HDR 环境贴图（Radiance `.hdr` RGBE + RLE 加载、经纬映射、双线性插值）+ 亮度重要性采样（二维 CDF）+ 环境 NEE 与 MIS；`--env-uniform` 对比方差 2.3×
- [x] path-tracing：Kulla–Conty 多次散射能量补偿（方向反照率 LUT 24×32 + `f_ms`）；白色导体白炉 0.99–1.01（v0.2 单散射 r=0.6 为 0.59–0.68）
- [x] path-tracing：`sunset` 场景（日落 HDR 环境光、无面光源）+ `scripts/make_env_hdr.py` 生成 `assets/sky_sunset.hdr`
- [x] 验收：白色粗糙导体白炉反射率 ≈ 1；环境采样对比图 + 噪声统计见 `path-tracing/README.md` §4.4（MIS+IS 方差为均匀采样 1/2.3、NEE-only 1/10.7）
- [ ] （顺延 v0.4）双向路径追踪 BDPT 或光子映射（消除 diffuse→metal→light 焦散火萤）
- [x] （v0.5 完成）体积介质：均匀介质 + 相函数（Henyey–Greenstein）+ delta tracking
- [x] （v0.5 完成）方向光（太阳，`--scene slab` / 体积 NEE）；球形面光源待做
- [ ] （顺延 v0.4）纹理 / 法线贴图

## v0.4 — 光传输补全（BDPT / 体积 / 纹理）与可微渲染进阶（2026-12-28，BDPT 项完成）

- [x] path-tracing：分区式双向路径追踪（PT + 光迹追踪 light tracing）——焦散路径（漫反射 → 镜面/玻璃 → 光源）
  由光源侧子路径采样、非 delta 顶点连到针孔相机（tent splat 滤波）；`caustic` 场景、`--no-lt` / `--lt-only`；
  解析对照 0.3187 vs 0.3186；方差比 镜面焦散斑 59× / 玻璃焦散环 1320×（`path-tracing/README.md` §3.8、§4.5）
- [ ] 完整 BDPT（顶点连接 + MIS 权重）或光子映射（处理「相机直接看到 delta 顶点」类残余火萤）
- [x] 体积介质：均匀介质 + 相函数（Henyey–Greenstein）+ delta tracking（v0.5 完成，见下）
- [x] 方向光（太阳）；球形面光源待做
- [ ] 纹理 / 法线贴图
- [ ] 可微渲染：多视角联合位姿优化（3+ 相机）
- [ ] 深度图监督的形状优化（解决轮廓监督的深度病态性）
- [ ] 可微路径追踪原型（重参数化梯度 / 边缘采样）
- [ ] 梯度校验脚本（`torch.autograd.gradcheck`）
- 验收：`train_shape.py` 平均顶点误差随训练下降

## v0.5 — 体积路径追踪（参与介质）与 MCML 基准验证（2026-12-28）

- [x] path-tracing：参与介质 `VolMedium`（平板 / 长方体 `box_limited`、密度团块）、Henyey–Greenstein 相函数与采样、Fresnel 边界（进入 / 出射折射与全反射）
- [x] path-tracing：体积路径追踪 `trace_vol`——analog 自由程采样、delta tracking（异质介质虚碰撞）、ratio tracking 透过率、体积 NEE（太阳 / 面光源 / HDR + MIS）、表面 NEE 乘透过率
- [x] path-tracing：`slab` 验证平板场景（`--no-sun --bg 1 --cam-angle --stats`）与 `fog` 场景（Cornell + 雾，`--vol-blob` 非均匀雾）
- [x] path-tracing：`--probe` MCML 风格光子包探针（权重法，Rsp/Rd/Tt/A + 角度分布 CSV），与渲染器两条独立估计器交叉验证
- [x] 验收：`scripts/validate_volume.sh` + `results/v05_validation_summary.csv`——探针 slab_matched Rd/Tt 0.09727/0.66105（van de Hulst 0.09739/0.66096），semi_inf n=1.5 Rsp+Rd 0.25995（Giovanelli 0.2600）；渲染器 1−A 0.75830（0.75849）、白炉 1.0002、太阳 0°/30°/60° 角度分布与探针一致（`path-tracing/README.md` §3.9、§4.6）
- [x] 多层介质（分层组织 tissue3 / skin2）—— v0.5.1 探针实现（见下）；渲染器 `trace_vol` 侧多层待做
- [ ] 体积模式下的光迹追踪（god rays）
- [ ] 完整 BDPT（顶点连接 + MIS 权重）或光子映射（处理「相机直接看到 delta 顶点」类残余火萤）
- [ ] 光源类型扩展：球形面光源
- [ ] 纹理 / 法线贴图

## v0.5.1 — 多层组织探针与噪声收敛验证（2026-12-28）

- [x] path-tracing：`LayeredMedium` / `VolLayer`（多层组织，顶面 y=0，层间 Fresnel 全或无折射，外部界面 splitting）、
  `--preset tissue3|skin2`（与 tissue-optics-mc 相同参数）与 `--layers "d,n,mua,mus,g;..."` 自定义分层
- [x] path-tracing：`run_probe_layered`（`probe.h`）逐层吸收 `_probe_layers.csv` + 角度分布；layer 采样与 delta tracking 一致
- [x] path-tracing：`--raw-out <file>`（未曝光线性 float32）+ `--seed <n>`（静态调度、逐位可复现）
- [x] path-tracing：`scripts/noise_convergence.py`（均匀区域独立双渲染 RMS，spp 16→4096，CSV + PNG）
- [x] 验收：`scripts/validate_layered.sh` + `results/v051_layered_summary.csv`——tissue3 Rd/Tt/A 0.23792/0.09606/0.64165
  （MCML 1.0 代码 0.23798/0.09613/0.64152；tissue-optics-mc 0.23772/0.09619/0.64172），skin2 0.41033/0.28998/0.27192
  （tissue-optics-mc 0.41031/0.28991/0.27201），能量守恒 1.000058 / 1.000035；
  噪声收敛斜率 cornell −0.493、fog −0.502（`path-tracing/README.md` §4.6.6、§4.7）

## v0.6 — 接到工业检测（OTRC）

- [ ] 在 XYZ-IBD / BOP-Industrial 真实数据上做位姿精修：粗位姿（检测器输出）→ 可微渲染精修
- [ ] 与 3DGS 新视角合成 / CAD 轮廓带微调（距离变换版）做对比
- [ ] 整理技术报告（对应 `docs/OTRC.md`）
- 验收：XYZ-IBD val 上可复现的位姿精度对比表

## 长期

- 光谱渲染（sRGB → spectrum）
- GPU 版路径追踪 / compute shader（参考 DreamRender 的演进路线：CPU → GPU）
- 更多材质（Disney BSDF、各向异性 GGX、薄片/清漆层）
