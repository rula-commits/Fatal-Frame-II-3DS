#!/bin/bash
# libctru, the file-system glue and the two libraries, all against $INC
. "$(dirname "${BASH_SOURCE[0]}")/env.sh"
L=$CTRU; G=$P/gen
B=$P/obj/ctru2; mkdir -p $B; rm -f $P/obj/libctru2.a
F="$ARCH -O2 -mword-relocations -ffunction-sections -fdata-sections -D__3DS__ -w -isystem $INC -I$L/include -I$L/source -I$G -DPATH_MAX=1024 -D_POSIX_TIMERS=1 -D_POSIX_MONOTONIC_CLOCK=200112L"
fail=0
for f in $L/source/*.c $L/source/*.s $L/source/gpu/*.c $L/source/services/*.c $L/source/applets/*.c $L/source/util/*/*.c $L/source/allocator/*.cpp $L/source/allocator/*.c $L/source/system/*.c $L/source/system/*.s $L/source/ndsp/*.c $G/*.c; do
  [ -f $f ] || continue
  o=$B/$(echo ${f#$L/source/} | tr / _).o
  case $f in *.cpp) arm-none-eabi-g++ $F -fno-exceptions -fno-rtti -c $f -o $o;; *.s) arm-none-eabi-gcc $F -x assembler-with-cpp -c $f -o $o;; *) arm-none-eabi-gcc $F -c $f -o $o;; esac 2>>$P/obj/ctru2.err || { echo FAIL $f; fail=$((fail+1)); }
done
arm-none-eabi-ar rcs $P/obj/libctru2.a $B/*.o; echo libctru objects $(ls $B/*.o | wc -l) failed $fail
S=$P/newlib/libgloss/libsysbase; O=$P/obj/sysbase2; mkdir -p $O; : > $O/config.h
for f in $S/*.c; do n=$(basename $f .c); case $n in dummy|pthread) continue;; esac
  arm-none-eabi-gcc $CFL -O2 -w -I$O -I$S -DREENTRANT_SYSCALLS_PROVIDED -D__DYNAMIC_REENT__ -D_BUILDING_LIBSYSBASE -c $f -o $O/$n.o || echo FAIL $n
done
echo sysbase objects $(ls $O/*.o | wc -l)
for lib in SDL cglm; do
  cmake -S $P/src/$lib -B $P/obj/cmake$([ $lib = SDL ] && echo 4 || echo 3)/$lib -DCMAKE_TOOLCHAIN_FILE=$P/port/n3ds-toolchain.cmake -DCMAKE_BUILD_TYPE=$([ $lib = SDL ] && echo MinSizeRel || echo Release) \
    -DSDL_CAMERA=OFF -DSDL_EXAMPLES=OFF -DSDL_GPU=OFF -DSDL_RENDER=OFF -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF \
    -DCGLM_SHARED=OFF -DCGLM_STATIC=ON -DCGLM_USE_TEST=OFF > $P/obj/cmake3.$lib.log 2>&1 &&
  cmake --build $P/obj/cmake$([ $lib = SDL ] && echo 4 || echo 3)/$lib -j2 >> $P/obj/cmake3.$lib.log 2>&1; echo $lib exit $?
done
# citro3d, all but the queue that port/renderqueue_3ds.c stands in for at link time
O=$P/obj/citro3d; mkdir -p $O
for f in $P/src/citro3d/source/*.c $P/src/citro3d/source/maths/*.c; do
  arm-none-eabi-gcc $CFL -std=gnu11 -O2 -w -I$P/src/citro3d/include -c $f -o $O/$(basename $f .c).o || echo FAIL $f
done
rm -f $P/obj/libcitro3d.a; arm-none-eabi-ar rcs $P/obj/libcitro3d.a $O/*.o; echo citro3d objects $(ls $O/*.o | wc -l)
