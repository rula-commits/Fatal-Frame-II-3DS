#!/bin/bash
# build.sh [name]: out/<name>.cia, the release, and out/<name>.3dsx, for testing only (little memory).  Run fetch.sh once before.
cd "$(dirname "$0")"; NAME=${1:-fatalframe2}
[ -f obj/libcitro3d.a ] || bash port/libs.sh || exit 1
[ -f obj/ffmpeg/prefix/lib/libavcodec.a ] || bash port/build_ffmpeg.sh || exit 1
rm -f obj/ff2_lto.elf
bash port/build.sh && bash port/build_port.sh && bash port/build_lto.sh
[ -f obj/ff2_lto.elf ] || { echo "The build failed: see obj/game2/*.log"; exit 1; }
python3 -I port/pack3dsx.py obj/ff2_lto.elf "out/$NAME.3dsx"
python3 -I cia/make_cia.py obj/ff2_lto.elf "out/$NAME.cia" "$PWD/src/Project_CTR/makerom/bin/makerom"
ls -la out
