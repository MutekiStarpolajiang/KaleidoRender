# ray-tracing — Whitted 光线追踪学习项目

- 路径：`ray-tracing/`（C++17 + OpenMP，无第三方依赖，`g++` 直接编译）
- 定位：图形学入门第一站——理解**光线求交、局部光照、阴影、反射/折射、BVH 加速**，为后续 path-tracing 与 OTRC 的 CAD 投影打基础
- 状态：已编译并渲染出示例图（800×600，16 spp，0.5–0.8 s / 张，80 核 OpenMP）

![classic](results/classic.png)

![mesh](results/mesh_wrench.png)

## 1. 目录结构

```
ray-tracing/
  src/
    vec3.h      三维向量、反射/折射公式
    rng.h       随机数、单位球面/圆盘采样
    ray.h       光线
    hittable.h  球 / 平面 / 三角形网格（OBJ 加载）+ BVH
    scene.h     相机、面光源、材质、Whitted 积分器、两个示例场景
    main.cpp    CLI、分层采样抗锯齿、色调映射、PPM 输出
  scripts/
    build.sh           编译（g++ -O3 -std=c++17 -fopenmp）
    render_examples.sh 编译 + 渲染 classic 与 mesh 两个场景并转 PNG
    ppm_to_png.py      PPM→PNG（需要 Pillow）
  results/             渲染结果（.ppm 原始输出 + .png）
  build/rt             可执行文件
```

## 2. 运行

```bash
cd ray-tracing
bash scripts/render_examples.sh          # 编译 + 渲染两张示例图

# 单独渲染
./build/rt --scene classic --width 800 --height 600 --spp 16 --out results/classic.ppm
./build/rt --scene mesh --mesh ../assets/wrench_lowpoly.obj \
           --width 800 --height 600 --spp 16 --out results/mesh_wrench.ppm
python3 scripts/ppm_to_png.py results/classic.ppm results/classic.png
```

参数：`--scene classic|mesh`、`--mesh <obj>`、`--width`、`--height`、`--spp`（每像素采样数，自动取 n×n 分层）、`--threads`、`--out`。

## 3. 实现要点

- **相机**：针孔相机（lookfrom/lookat/vup + vfov），`Camera::ray(s,t)` 把像素坐标映射成光线。
- **求交**：
  - 球：二次方程；
  - 平面：解析求交（棋盘格材质按交点坐标交替取色）；
  - 三角形网格：Möller–Trumbore，OBJ 自动居中缩放，面积加权顶点法线做平滑着色；
  - **BVH**：按最长轴中位数划分、叶子 ≤4 个三角形，AABB slab 测试，显式栈迭代遍历。注意：**对网格做旋转/平移后必须重建 BVH**（包围盒依赖顶点位置，本项目踩过这个坑）。
- **Whitted 积分**：
  - 直接光：每像素每个采样在**圆盘面光源**上取一个随机点 → 阴影光线 → 软阴影（采样数越多越平滑）；
  - 材质：Lambert 漫反射、Phong（漫反射 + 高光 + 可调镜面反射比例）、金属（反射 + fuzz 粗糙度）、玻璃（Snell 折射 + Schlick Fresnel + 全内反射）、自发光；
  - 递归深度上限 8。
- **抗锯齿**：每像素 n×n 分层抖动采样（`spp = n²`）。
- **色调映射**：Reinhard + gamma 2.2，PPM(P6) 输出。

## 4. 学习任务（按顺序做）

- [ ] **跑通并观察**：分别用 `--spp 4/16/64` 渲染 classic，观察软阴影与玻璃噪声随采样数的变化；用 `--width 1600 --height 1200` 看耗时随像素数线性增长。
- [ ] **改材质**：把 Phong 的 `shininess` 从 16 调到 512 看高光变化；把金属 `fuzz` 从 0 调到 0.3；把玻璃 `ior` 改成 1.33（水）/2.4（钻石）看折射差异（`scene.h` 的 `build_classic()`）。
- [ ] **理解 BVH**：把 `hittable.h` 里 `Mesh::build()` 的叶子阈值 `<= 4` 改成 `<= 1`（或直接线性遍历所有三角形），对比 mesh 场景渲染耗时；思考 BVH 为什么快。
- [ ] **加新几何**：实现一个轴对齐盒子（6 个平面或 12 个三角形），在 classic 场景里加一个旋转的方块。
- [ ] **加新材质**：实现一个程序化条纹/网格纹理，或给球加一个基于法线的渐变颜色。
- [ ] **加相机效果**：给 `Camera::ray` 加景深（薄透镜采样，参考 path-tracing 项目的实现）。
- [ ] **对比思考**：为什么 Whitted 的反射/阴影"看起来对"但能量不守恒？下一步去 path-tracing 用 Monte Carlo 解决。

## 5. 与 OTRC 主线的关系

- 本项目里的**三角形网格投影 + BVH + 法线**是 `xyzibd-3dgs` 中 CAD 轮廓投影（`cv2.fillPoly` 逐三角形填充、轮廓带距离变换）的几何基础；
- `differentiable-rendering` 项目会把这里的"硬光栅化"换成"可微软光栅化"，直接对应 CAD 轮廓邻域可微优化的问题设定；
- 建议在完成本项目和 path-tracing 后再回头读 3DGS / 可微渲染论文，会顺畅很多。

## 6. 延伸阅读

- Peter Shirley, *Ray Tracing in One Weekend* 系列（本项目结构与之类似，但用面光源 + 显式 BVH）
- *Physically Based Rendering: From Theory to Implementation*（PBRT）第 3–4 章（光线求交、BVH）
- Möller & Trumbore (1997) *Fast, Minimum Storage Ray/Triangle Intersection*
