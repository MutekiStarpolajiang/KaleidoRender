# OTRC：这个仓库如何接到工业检测研究

## 背景

工业场景里，从单目 / 多视角图像恢复物体的 **6D 位姿**与**形状**是核心问题（BOP 系列挑战赛，如 BOP-Industrial / XYZ-IBD 数据集：
15 个工业物体，9 个对称，每帧 10–59 个同类物体堆叠在料箱里）。
一条常见路线是"生成式 / 可微渲染"：用物体的 CAD 模型渲染出图像，通过可微渲染的梯度反过来优化位姿与形状。

## 与本仓库三个项目的对应

| 本仓库 | 在 OTRC 管线里的角色 |
|---|---|
| `ray-tracing/`（三角形投影、BVH、法线） | CAD 模型投影成轮廓的几何基础（逐三角形光栅化 / 距离变换） |
| `path-tracing/`（物理正确的图像生成） | 合成数据生成器：为工业缺陷 / 位姿任务渲染带真实光照与材质的数据 |
| `differentiable-rendering/`（可微软光栅化 + 位姿/形状优化） | 粗位姿 → 可微渲染精修；CAD 与实物偏差的在线形状校正 |

## 计划（v0.5）

1. **CAD 轮廓可微优化（距离变换版，已完成）**：把 CAD 投影成轮廓，对距离变换做梯度下降，微调 3DGS 高斯；
   留出验证显示 α 几何对齐（IoU、边界 Chamfer）可泛化。
2. **可微渲染版（本仓库）**：轮廓直接作为顶点坐标的光滑函数，梯度流到位姿 / 顶点；
   同一网格上对比两种损失（距离变换 L1 vs soft IoU）的收敛与速度。
3. **真实数据位姿精修**：粗位姿（检测器输出）→ 可微渲染精修 → 接 BOP-Industrial 评测（AP）。

## 相关工作

- BOP: Benchmark for 6D Object Pose Estimation（BOP-Industrial / XYZ-IBD）
- 3DGS: 3D Gaussian Splatting for Real-Time Radiance Field Rendering, SIGGRAPH 2023
- SoftRas: Liu et al., ICCV 2019；nvdiffrast: Laine et al., 2020
- FoundationPose: Unified 6D Object Pose Estimation and Tracking, 2024
