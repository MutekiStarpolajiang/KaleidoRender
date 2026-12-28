#!/usr/bin/env bash
# 编译 + 渲染全部示例场景并转 PNG
# 输出：showcase / showcase_dof / cornell / studio_wrench / mis_on / mis_off
set -euo pipefail
cd "$(dirname "$0")/.."
PY=${PYTHON:-python3}
MESH=${MESH:-../assets/wrench_lowpoly.obj}
bash scripts/build.sh

# 材质展台：GGX 微表面 + 天空环境光 + 面光源（800×600，2025 spp）
./build/pt --scene showcase --width 800 --height 600 --spp 2025 --out results/showcase.ppm
$PY scripts/ppm_to_png.py results/showcase.ppm results/showcase.png

# 同一场景开薄透镜景深（光圈 0.14，对焦 5.65）
./build/pt --scene showcase --width 800 --height 600 --spp 2025 --aperture 0.14 --focus 5.65 --out results/showcase_dof.ppm
$PY scripts/ppm_to_png.py results/showcase_dof.ppm results/showcase_dof.png

# Cornell box（MIS 版）
./build/pt --scene cornell --width 640 --height 480 --spp 2025 --out results/cornell.ppm
$PY scripts/ppm_to_png.py results/cornell.ppm results/cornell.png

# 工作室（低模扳手）
if [ -f "$MESH" ]; then
  ./build/pt --scene studio --mesh "$MESH" --width 640 --height 480 --spp 2025 --out results/studio_wrench.ppm
  $PY scripts/ppm_to_png.py results/studio_wrench.ppm results/studio_wrench.png
fi

# MIS 开/关对比（同 spp，clamp 0 以便比较无偏估计器本身）
./build/pt --scene showcase --width 400 --height 300 --spp 256 --clamp 0 --out results/mis_on.ppm
./build/pt --scene showcase --width 400 --height 300 --spp 256 --clamp 0 --no-mis --out results/mis_off.ppm
$PY scripts/ppm_to_png.py results/mis_on.ppm results/mis_on.png
$PY scripts/ppm_to_png.py results/mis_off.ppm results/mis_off.png
