#!/usr/bin/env bash
# v0.5.1 多层介质探针验证（tissue3 三层组织 / skin2 两层皮肤）
#   - 每例 layer 采样与 delta tracking 各跑一次（默认 1000 万光子，μ 分箱 100）
#   - 参考值：官方 MCML 1.0 代码（../tissue-optics-mc/reference/mcml_official/）、
#     MCML 手册表 6.6/6.7、tissue-optics-mc 的 10M 光子结果
# 输出：results/v051_probe_{tissue3,skin2}_{layer,delta}_probe_{summary,mu,layers}.csv
#       results/v051_validate.log、results/v051_layered_summary.csv、results/v051_layered_mu.png
set -euo pipefail
cd "$(dirname "$0")/.."
PY=${PYTHON:-python3}
THREADS=${THREADS:-$(nproc)}
NPH=${NPH:-10000000}
bash scripts/build.sh

{
  echo "== v0.5.1 layered probe validation: threads=$THREADS photons=$NPH =="
  for preset in tissue3 skin2; do
    echo "-- probe: $preset (layer) --"
    ./build/pt --probe --preset "$preset" --n-mu 100 --photons "$NPH" --threads "$THREADS" --out "results/v051_probe_${preset}_layer"
    echo "-- probe: $preset (delta) --"
    ./build/pt --probe --preset "$preset" --vol-delta --n-mu 100 --photons "$NPH" --threads "$THREADS" --out "results/v051_probe_${preset}_delta"
  done
} 2>&1 | tee results/v051_validate.log

$PY scripts/analyze_layered.py
