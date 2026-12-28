# assets

- `wrench_lowpoly.obj`：578 面低模扳手（256 顶点），由 XYZ-IBD（BOP-Industrial）CAD 模型 `obj_000006`
  经顶点聚类简化（res=10）得到，仅用于演示与快速冒烟测试。
  完整 CAD 模型（7461 顶点 / 14872 面）请从 XYZ-IBD / BOP-Industrial 数据集获取，并遵守其许可条款。

- `sky_sunset.hdr`：程序化生成的日落天空环境贴图（Radiance RGBE，1024×512，约 150 KB）。
  地平线暖橙 → 天顶深蓝渐变 + 太阳圆盘（峰值辐亮度 400）+ 太阳光晕，太阳方向 `(-0.30, 0.06, -0.95)`。
  由 `path-tracing/scripts/make_env_hdr.py` 生成，可随时重新生成或修改参数。
