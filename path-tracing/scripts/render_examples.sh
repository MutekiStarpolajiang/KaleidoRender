#!/usr/bin/env bash
# 渲染 Cornell box 与工作室示例并转 PNG
set -euo pipefail
cd "$(dirname "$0")/.."
PY=${PYTHON:-python3}
MESH=${MESH:-../assets/wrench_lowpoly.obj}
bash scripts/build.sh
./build/pt --scene cornell --width 640 --height 480 --spp 2048 --clamp 10 --out results/cornell.ppm
$PY scripts/ppm_to_png.py results/cornell.ppm results/cornell.png
if [ -f "$MESH" ]; then
  ./build/pt --scene studio --mesh "$MESH" --width 640 --height 480 --spp 2048 --clamp 10 --out results/studio_wrench.ppm
  $PY scripts/ppm_to_png.py results/studio_wrench.ppm results/studio_wrench.png
fi
