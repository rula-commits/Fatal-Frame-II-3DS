#!/bin/bash
# FFmpeg's MPEG-2 video decoder (LGPL-2.1+, tag n7.1) for the movies, one thread,
# with its ARMv6 routines.  FFMPEG_SRC: the source tree.
. "$(dirname "${BASH_SOURCE[0]}")/env.sh"
SRC=${FFMPEG_SRC:-$P/src/ffmpeg}; B=$P/obj/ffmpeg; mkdir -p $B; cd $B || exit 1
[ -f ffbuild/config.mak ] || $SRC/configure --prefix=$B/prefix --enable-cross-compile --target-os=none --arch=arm \
  --cross-prefix=arm-none-eabi- --extra-ldflags="--specs=nosys.specs $ARCH" --extra-cflags="$ARCH -mword-relocations -fno-short-enums -fsigned-char -ffunction-sections -fdata-sections -O3 -fno-strict-aliasing -D__3DS__ -isystem $INC -DPATH_MAX=1024 -include $P/port/shim/ff_fmt.h" \
  --disable-neon --enable-vfp --enable-armv5te --enable-armv6 --disable-armv6t2 --disable-thumb --disable-pthreads \
  --disable-shared --enable-static --disable-programs --disable-doc --disable-debug --disable-autodetect --disable-everything --disable-network \
  --disable-avdevice --disable-avformat --disable-avfilter --disable-swresample --disable-swscale --disable-runtime-cpudetect \
  --enable-avcodec --enable-avutil --enable-decoder=mpeg2video --enable-parser=mpegvideo || { tail -30 ffbuild/config.log; exit 1; }
make -j4 2>&1 | grep -E "error|Error" | head -20
make install >/dev/null 2>&1; ls -la prefix/lib
