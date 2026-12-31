#!/bin/bash
# run.sh <CitroGX folder> [out folder]: needs gcc-multilib and fetch.sh run before.
cd "$(dirname "$0")/../.." || exit 1; C=$1/host; O=${2:-obj/pica_test}; B=obj/pica_test; mkdir -p "$O" $B
F="-m32 -msse2 -mfpmath=sse -O1 -w -D__3DS__ -Isrc/libctru/libctru/include -Isrc/citro3d/include -Isrc/citro3d/source -Iport -Itools/pica_test/inc"
cc() { [ $B/$(basename "$1").o -nt "$1" ] || $2 $F $3 -c "$1" -o $B/$(basename "$1").o || exit 1; }
for f in src/citro3d/source/*.c src/citro3d/source/maths/*.c; do case $f in */renderqueue.c|*/tex3ds.c) ;; *) cc $f gcc -std=gnu11;; esac; done
for f in gpu shaderProgram shbin; do cc src/libctru/libctru/source/gpu/$f.c gcc -std=gnu11; done
cc port/renderqueue_3ds.c gcc -std=gnu11
for f in pica pica_vertex pica_pixel; do cc "$C/$f.cpp" g++ "-std=c++20 -fno-strict-aliasing"; done
rm -f $B/gfx_3ds.cpp.o; cc port/gfx_3ds.cpp g++ -std=gnu++20
g++ $F -std=gnu++20 -I"$C" -c tools/pica_test/bench.cpp -o $B/bench.o && g++ -m32 $B/*.o -o $B/bench && $B/bench "$O"
