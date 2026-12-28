#!/usr/bin/env bash
# v0.5 体积路径追踪验证套件
#   1) 探针（MCML 风格光子包，复用 volume.h 的介质/相函数/Fresnel/delta tracking 代码）
#      - slab_matched（layer 采样 vs delta tracking）
#      - semi_inf n=1.5（layer vs delta）
#      - 异质密度团块（delta tracking 能量守恒）
#   2) 渲染器（analog 体积路径追踪）
#      - 背景=1 平板测试：matched 得 1−A；semi-inf n=1.5 得 Rsp+Rd；白炉（σa=0）得 1
#      - 太阳入射角度测试：相机天顶角 0°/30°/60° 的辐射亮度对照探针角度分布 L_r(μ)
# 输出：results/v05_*_probe_{summary,mu}.csv、results/v05_render_*.ppm、results/v05_validate.log
set -euo pipefail
cd "$(dirname "$0")/.."
PY=${PYTHON:-python3}
THREADS=${THREADS:-$(nproc)}
NPH=${NPH:-10000000}          # 每次探针运行的光子数
SPP=${SPP:-4096}              # 渲染器测试的 spp
bash scripts/build.sh

{
  echo "== v0.5 validation: threads=$THREADS photons=$NPH spp=$SPP =="
  echo "-- probe: slab_matched (layer) --"
  ./build/pt --probe --slab-d 0.02 --sigma-a 10 --sigma-s 90 --g 0.75 --ior 1.0 --n-mu 100 --photons "$NPH" --threads "$THREADS" --out results/v05_probe_slab_matched
  echo "-- probe: slab_matched (delta) --"
  ./build/pt --probe --slab-d 0.02 --sigma-a 10 --sigma-s 90 --g 0.75 --ior 1.0 --vol-delta --n-mu 100 --photons "$NPH" --threads "$THREADS" --out results/v05_probe_slab_matched_delta
  echo "-- probe: semi_inf n=1.5 (layer) --"
  ./build/pt --probe --slab-d 0.5 --sigma-a 10 --sigma-s 90 --g 0 --ior 1.5 --photons "$NPH" --threads "$THREADS" --out results/v05_probe_semi_inf
  echo "-- probe: semi_inf n=1.5 (delta) --"
  ./build/pt --probe --slab-d 0.5 --sigma-a 10 --sigma-s 90 --g 0 --ior 1.5 --vol-delta --photons "$NPH" --threads "$THREADS" --out results/v05_probe_semi_inf_delta
  echo "-- probe: heterogeneous blob (delta) --"
  ./build/pt --probe --slab-d 0.02 --sigma-a 10 --sigma-s 90 --g 0.75 --ior 1.0 --vol-blob "0.0,-0.01,0.0,0.012,6" --photons "$NPH" --threads "$THREADS" --out results/v05_probe_blob
  echo "-- renderer: bg=1 matched slab (expect 1-A = 0.75838) --"
  ./build/pt --scene slab --slab-d 0.02 --sigma-a 10 --sigma-s 90 --g 0.75 --ior 1.0 --no-sun --bg 1 --width 160 --height 120 --spp "$SPP" --max-depth 200 --threads "$THREADS" --stats --out results/v05_render_bg1_matched.ppm
  echo "-- renderer: bg=1 semi_inf n=1.5 (expect Rsp+Rd = 0.2601) --"
  ./build/pt --scene slab --slab-d 0.5 --sigma-a 10 --sigma-s 90 --g 0 --ior 1.5 --no-sun --bg 1 --width 160 --height 120 --spp "$SPP" --max-depth 200 --threads "$THREADS" --stats --out results/v05_render_bg1_semi_inf.ppm
  echo "-- renderer: bg=1 white furnace (expect 1.0) --"
  ./build/pt --scene slab --slab-d 0.02 --sigma-a 0 --sigma-s 90 --g 0.75 --ior 1.0 --no-sun --bg 1 --width 160 --height 120 --spp "$SPP" --max-depth 200 --threads "$THREADS" --stats --out results/v05_render_bg1_furnace.ppm
  echo "-- renderer: sun angular test (0/30/60 deg) --"
  for ang in 0 30 60; do
    ./build/pt --scene slab --slab-d 0.02 --sigma-a 10 --sigma-s 90 --g 0.75 --ior 1.0 --cam-angle "$ang" --width 160 --height 120 --spp "$SPP" --max-depth 200 --threads "$THREADS" --stats --out "results/v05_render_sun_${ang}.ppm"
  done
} 2>&1 | tee results/v05_validate.log

$PY scripts/analyze_volume.py
