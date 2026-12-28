# Roadmap

版本按"每个版本一个可验证的 feature"推进；完成后在 `docs/DEVLOG.md` 记一条。

## v0.1.0 — 初始版本（2026-12-28）

- [x] ray-tracing：Whitted 光线追踪（BVH、圆盘面光源软阴影、Lambert/Phong/金属/玻璃、分层 AA）
- [x] path-tracing：Monte Carlo 路径追踪（NEE、余弦半球采样、俄罗斯轮盘、火萤钳制）
- [x] differentiable-rendering：可微软光栅化 + 6-DoF 位姿优化 + 顶点形状优化
- [x] CI：C++ 编译 + 冒烟渲染 + Python 训练冒烟

## v0.2 — 采样与相机

- [ ] path-tracing：MIS（光源采样 + BSDF 采样的平衡启发式），对比同 spp 方差
- [ ] path-tracing：薄透镜景深（`Camera::ray` 加光圈半径 + 对焦平面）
- [ ] ray-tracing：景深 + 一个程序化纹理 / 条纹材质
- [ ] 方差定量测量脚本：均匀区域 std–spp 曲线（验证 1/√N）
- 验收：`docs/` 里给出 MIS 开/关的同 spp 对比图

## v0.3 — 更物理的光传输

- [ ] 双向路径追踪 BDPT 或光子映射（消除 diffuse→metal→light 焦散火萤）
- [ ] 体积介质：均匀介质 + 相函数（Henyey–Greenstein）+ delta tracking
- [ ] 光源类型扩展：球形面光源、方向光、HDR 环境光
- 验收：焦散场景在 `--clamp 0` 下无火萤且噪声显著低于 v0.1

## v0.4 — 可微渲染进阶

- [ ] 多视角联合位姿优化（3+ 相机）
- [ ] 深度图监督的形状优化（解决轮廓监督的深度病态性）
- [ ] 可微路径追踪原型（重参数化梯度 / 边缘采样）
- [ ] 梯度校验脚本（`torch.autograd.gradcheck`）
- 验收：`train_shape.py` 平均顶点误差随训练下降

## v0.5 — 接到工业检测（OTRC）

- [ ] 在 XYZ-IBD / BOP-Industrial 真实数据上做位姿精修：粗位姿（检测器输出）→ 可微渲染精修
- [ ] 与 3DGS 新视角合成 / CAD 轮廓带微调（距离变换版）做对比
- [ ] 整理技术报告（对应 `docs/OTRC.md`）
- 验收：XYZ-IBD val 上可复现的位姿精度对比表

## 长期

- 光谱渲染（sRGB → spectrum）
- GPU 版光栅化 / compute shader（参考 DreamRender 的演进路线：CPU → GPU）
- 更多场景与材质（Disney BSDF、GGX、Kulla–Conty）
