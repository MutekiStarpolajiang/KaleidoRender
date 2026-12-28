#!/usr/bin/env bash
# 渲染示例场景并转成 PNG
set -euo pipefail
cd "$(dirname "$0")/.."
PY=${PYTHON:-python3}
MESH=${MESH:-../assets/wrench_lowpoly.obj}
bash scripts/build.sh
./build/rt --scene classic --width 800 --height 600 --spp 16 --out results/classic.ppm
$PY scripts/ppm_to_png.py results/classic.ppm results/classic.png
if [ -f "$MESH" ]; then
  ./build/rt --scene mesh --mesh "$MESH" --width 800 --height 600 --spp 16 --out results/mesh_wrench.ppm
  $PY scripts/ppm_to_png.py results/mesh_wrench.ppm results/mesh_wrench.png
fi
