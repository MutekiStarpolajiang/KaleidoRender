#!/usr/bin/env bash
# 运行两个可微渲染示例：位姿优化（6-DoF）+ 形状优化（顶点位移）
set -euo pipefail
cd "$(dirname "$0")/.."
PY=${PYTHON:-python3}
$PY train_pose.py --out results
$PY train_shape.py --out results
echo "done: results/pose_compare.png, results/shape_compare.png, results/*_metrics.json"
