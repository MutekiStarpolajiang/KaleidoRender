#!/usr/bin/env bash
# 编译 + 渲染全部示例场景并转 PNG
# 输出：showcase / showcase_dof / cornell / studio_wrench / mis_on / mis_off /
#       sunset / env_mis / env_uniform / env_nee_only /
#       caustic / caustic_nolt / caustic_ltonly / caustic_noise_nolt / caustic_noise_lt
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

# 日落 HDR 环境光（环境重要性采样 + MIS；场景无面光源）
# HDR 贴图可用 `python3 scripts/make_env_hdr.py` 重新生成（默认写到 ../assets/sky_sunset.hdr）
./build/pt --scene sunset --width 800 --height 600 --spp 2025 --out results/sunset.ppm
$PY scripts/ppm_to_png.py results/sunset.ppm results/sunset.png

# 环境光采样对比（sunset 400×300，100 spp，clamp 0）：MIS+重要性采样 / MIS+均匀采样 / NEE-only
./build/pt --scene sunset --width 400 --height 300 --spp 100 --clamp 0 --out results/env_mis.ppm
./build/pt --scene sunset --width 400 --height 300 --spp 100 --clamp 0 --env-uniform --out results/env_uniform.ppm
./build/pt --scene sunset --width 400 --height 300 --spp 100 --clamp 0 --no-mis --out results/env_nee_only.ppm
$PY scripts/ppm_to_png.py results/env_mis.ppm results/env_mis.png
$PY scripts/ppm_to_png.py results/env_uniform.ppm results/env_uniform.png
$PY scripts/ppm_to_png.py results/env_nee_only.ppm results/env_nee_only.png

# ---- v0.4：焦散场景（PT + 光迹追踪分区式 BDPT）----
# 默认：PT+LT（800×600，2025 spp，clamp 10）
./build/pt --scene caustic --width 800 --height 600 --spp 2025 --out results/caustic.ppm
$PY scripts/ppm_to_png.py results/caustic.ppm results/caustic.png
# 对照：纯 PT（焦散由 BSDF 采样估计）
./build/pt --scene caustic --width 800 --height 600 --spp 2025 --no-lt --out results/caustic_nolt.ppm
$PY scripts/ppm_to_png.py results/caustic_nolt.ppm results/caustic_nolt.png
# 只显示光迹追踪的焦散贡献
./build/pt --scene caustic --width 800 --height 600 --spp 2025 --lt-only --out results/caustic_ltonly.ppm
$PY scripts/ppm_to_png.py results/caustic_ltonly.ppm results/caustic_ltonly.png
# 噪声对比（400×300，256 spp，clamp 0）：--no-lt vs PT+LT
./build/pt --scene caustic --width 400 --height 300 --spp 256 --clamp 0 --no-lt --out results/caustic_noise_nolt.ppm
./build/pt --scene caustic --width 400 --height 300 --spp 256 --clamp 0 --out results/caustic_noise_lt.ppm
$PY scripts/ppm_to_png.py results/caustic_noise_nolt.ppm results/caustic_noise_nolt.png
$PY scripts/ppm_to_png.py results/caustic_noise_lt.ppm results/caustic_noise_lt.png

# ---- v0.5：体积路径追踪（参与介质 + HG 相函数 + delta tracking）----
# Cornell + 均匀雾（σa=0.002, σs=0.035, g=0.65；雾限定在房间内部）
./build/pt --scene fog --width 800 --height 600 --spp 2025 --max-depth 24 --out results/fog.ppm
$PY scripts/ppm_to_png.py results/fog.ppm results/fog.png
# 非均匀雾（两个密度团块，delta tracking 采样；NEE 透过率用 ratio tracking）
./build/pt --scene fog --width 800 --height 600 --spp 2025 --max-depth 24 \
  --vol-blob "0.0,1.15,-1.0,0.55,30; 0.55,0.45,-0.45,0.40,12" --out results/fog_blobs.ppm
$PY scripts/ppm_to_png.py results/fog_blobs.ppm results/fog_blobs.png
# 物理验证套件（探针 + 渲染器 bg=1 / 太阳角度测试）见 scripts/validate_volume.sh
