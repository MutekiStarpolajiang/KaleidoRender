# path-tracing — Monte Carlo 路径追踪学习项目

- 路径：`path-tracing/`（C++17 + OpenMP，无第三方依赖，`g++` 直接编译）
- 定位：从 Whitted 光线追踪升级到**物理正确的全局光照**——理解**渲染方程、Monte Carlo 积分、直接光采样（NEE）、余弦半球采样、俄罗斯轮盘、方差与火萤**
- 状态：已编译并渲染两张 640×480、2025 spp（45×45 分层）示例图，Cornell 54 s、工作室 80 s（80 核 OpenMP）

![cornell](results/cornell.png)

![studio](results/studio_wrench.png)

## 1. 目录结构

```
path-tracing/
  src/
    vec3.h      三维向量、反射/折射公式
    rng.h       随机数、余弦加权半球采样、ONB 局部坐标系
    ray.h       光线
    hittable.h  球 / 平面 / 四边形面片 / 三角形网格（OBJ + BVH）
    scene.h     相机、面积光源、材质、迭代式路径追踪积分器、两个示例场景
    main.cpp    CLI、分层采样、火萤钳制、曝光与色调映射、PPM 输出
  scripts/
    build.sh           编译（g++ -O3 -std=c++17 -fopenmp）
    render_examples.sh 编译 + 渲染 cornell 与 studio 两个场景并转 PNG
    ppm_to_png.py      PPM→PNG（需要 Pillow）
  results/             渲染结果（.ppm 原始输出 + .png）
  build/pt             可执行文件
```

## 2. 运行

```bash
cd path-tracing
bash scripts/render_examples.sh          # 编译 + 渲染两张 640×480 示例图（约 2–3 分钟）

# 快速试渲（低采样，几秒出图）
./build/pt --scene cornell --width 320 --height 240 --spp 64 --out /tmp/c.ppm
./build/pt --scene studio --mesh ../assets/wrench_lowpoly.obj \
           --width 320 --height 240 --spp 64 --out /tmp/s.ppm
python3 scripts/ppm_to_png.py /tmp/c.ppm /tmp/c.png
```

参数：`--scene cornell|studio`、`--mesh <obj>`、`--width`、`--height`、`--spp`（自动取 n×n 分层）、`--max-depth`（默认 8）、`--clamp`（单样本亮度上限，默认 10，`0` 关闭）、`--threads`、`--out`。

## 3. 实现要点

- **渲染方程**：`L(p,ω) = L_e + ∫ f_r · L_i · cosθ dω`，用路径采样（每顶点 1 条样本）做 Monte Carlo 估计。
- **迭代式路径追踪**：`throughput` 累积透过率，循环而非递归；深度上限 8。
- **直接光采样（NEE）**：每个漫反射顶点在矩形面积光上均匀取一点 → 阴影射线 → 面积 pdf 转立体角 pdf：
  `pdf_solid = (1/area) · dist² / cos_light`，贡献 `throughput · albedo · emit · (ndl/π) / pdf_solid`。
- **间接光**：余弦加权半球采样（`cosine_hemisphere()` + ONB），`throughput *= albedo`（`(albedo/π)·cosθ / (cosθ/π) = albedo`）。
- **避免重复计数**：用 `last_specular` 标记上一跳是否为镜面/玻璃；漫反射顶点已经做过 NEE，BSDF 采样再打到光源要跳过，只有相机直射（`bounce == 0`）或镜面弹射后打到灯才计入 `emit`。
- **俄罗斯轮盘**：第 3 次弹射后以 `q = clamp(max(throughput), 0.05, 0.95)` 的概率继续并除以 q，保证无偏。
- **火萤钳制**：单样本亮度过高时按比例压到 `--clamp`（默认 10），保持色相；这是有偏但极大降方差的工程折中（见 §4）。
- **光源面片不参与遮挡**：`occluded()` 跳过 `MAT_LIGHT` 面片（见 §4）。
- **抗锯齿**：每像素 n×n 分层抖动采样（`spp = n²`）。
- **色调映射**：曝光 ×1.4 → Reinhard → gamma 2.2，PPM(P6) 输出。

## 4. 调试记录（两个值得记住的坑）

1. **光源自遮挡 → 直接光恒为 0**
   NEE 阴影射线原点为 `p + n·eps`，到达灯平面时 `t = dist − eps/l.y`，而 `tmax = dist − eps`。
   因为 `l.y < 1`，总有 `t < tmax`，**光源四边形自己把阴影射线挡住了**，于是所有漫反射面 NEE 贡献为 0，
   画面只剩间接光：偏暗、颗粒极重（地面像素 99% 的样本值约 0.001，而直接光应为 ~0.2）。
   修复：`occluded()` 里跳过 `MAT_LIGHT` 面片。修复后地面噪声 std 从 0.018 降到 0.002（1024 spp 实测）。

2. **焦散火萤（diffuse → metal/glass → light）**
   漫反射顶点余弦采样打到金属/玻璃，镜面反射又正好打到光源，单样本贡献 `emit × throughput ≈ 30–40`
   （工作室 emit=50）。固定像素 4 万样本诊断：0.04% 的样本在 26–32，其余集中在 0.9——这 0.04% 贡献了几乎全部方差（std 0.60）。
   处理：按亮度比例钳制（`--clamp`，默认 10）。被钳掉的是真实但极难采样的焦散路径，偏差 <1%；想彻底解决要上双向路径追踪 / 光子映射。

> 诊断方法：写一个只采样单个像素几万次的小程序（见 git 之外的 `/tmp/diag.cpp` 思路），打印分位数和超阈值样本比例，比盯图猜原因快得多。

## 5. 学习任务（按顺序做）

- [ ] **跑通并观察**：用 `--spp 16/64/256` 渲染 cornell，观察噪声随采样数的下降（应大致按 1/√spp）；用 `--max-depth 1/2/4/8` 看色彩溢散（左墙红色、右墙绿色）如何随弹射次数出现。
- [ ] **关掉 NEE 对比**：把 `scene.h` 里 NEE 那一段注释掉、只留余弦采样（并让漫反射后打到灯也计入 emit），对比同 spp 下的噪声——直观理解为什么需要直接光采样。
- [ ] **关掉火萤钳制**：`--clamp 0` 渲染 studio，观察地面与玻璃球周围的亮斑，思考钳制的偏差与方差。
- [ ] **加景深**：给 `Camera::ray` 加薄透镜模型（光圈半径 + 焦距平面，随机采样镜头上的点），渲染出浅景深效果。
- [ ] **加 MIS（多重重要性采样）**：把光源采样和 BSDF 采样用平衡启发式 `w = p²/(p²+q²)` 合并，对比方差。
- [ ] **加一个可被遮挡的光源**：把光源做成场景里的普通四边形（`hit()` 里已经能打到），让 NEE 仍正常工作；再放一个挡板看阴影。
- [ ] **方差定量测量**：选一块均匀区域（如地面暗砖内部），统计像素 std，画 std–spp 曲线，验证 1/√N 收敛。
- [ ] **进阶**：实现一个简单的双向路径追踪（BDPT）或光子映射，消除 §4 的焦散火萤。

## 6. 与 OTRC 主线的关系

- 路径追踪是**物理正确的图像生成器**：XYZ-IBD / 合成数据（synthetic data）管线里，真实感渲染数据就来自这类积分器；理解它才知道 3DGS / 神经渲染在近似什么。
- **可微渲染**是路径追踪求导（路径重参数化 / 伴随法），本项目把"采样 + 方差"讲清楚后，`differentiable-rendering` 项目里的软光栅化、轮廓/光度损失会更容易理解。
- 渲染方程的 NEE / MIS 思想在 3DGS 的光栅化混合权重、体渲染积分中都有对应。

## 7. 延伸阅读

- *Physically Based Rendering: From Theory to Implementation*（PBRT）第 8 章（采样与重构）、第 13 章（Monte Carlo 积分）、第 14 章（光传输）
- Kevin Beason, *smallpt*（99 行路径追踪器，结构与本项目接近）
- Eric Veach, *Robust Monte Carlo Methods for Light Transport Simulation*（博士论文，MIS / BDPT 的源头）
- Peter Shirley, *Ray Tracing: The Rest of Your Life*（Monte Carlo 与重要性采样入门）
