#!/bin/bash
. "$(dirname "${BASH_SOURCE[0]}")/env.sh"
O=$P/obj/game2_lto
arm-none-eabi-gcc $ARCH -x assembler-with-cpp -c $P/port/crt0_3ds.s -o $P/obj/crt0.o
arm-none-eabi-gcc $ARCH -c $P/port/hi_copy.s -o $P/obj/hi_copy.o
W="-Wl,--wrap=MioPan_InputButtonHeld,--wrap=MioPan_InputButtonPressure,--wrap=MioPan_InputStickValue,--wrap=SDL_CreateThreadRuntime,--wrap=SDL_IOFromFile,--wrap=memcmp,--wrap=linearAlloc,--wrap=linearMemAlign,--wrap=linearFree,--wrap=linearSpaceFree,--wrap=threadCreate"
# port/3ds_hi.ld keeps the PS2 addresses free; port/pack3dsx.py makes the .3dsx.
# The sysbase objects go in directly so they beat newlib's
arm-none-eabi-g++ $ARCH -O2 -flto=2 -falign-functions=32 -fdata-sections -ffunction-sections -fno-delete-null-pointer-checks -fno-short-enums -fno-strict-aliasing -fsigned-char -fwrapv -mword-relocations  -nostartfiles -T $P/port/3ds_hi.ld -Wl,-d,--orphan-handling=warn,--use-blx,--gc-sections,--no-enum-size-warning,-Map=$P/obj/ff2_lto.map $W \
  $P/obj/crt0.o $P/obj/hi_copy.o $(arm-none-eabi-gcc $ARCH -print-file-name=crti.o) $(arm-none-eabi-gcc $ARCH -print-file-name=crtbegin.o) \
  $O/*.o $P/obj/sysbase2/*.o -Wl,--start-group $P/obj/cmake4/SDL/libSDL3.a $P/obj/cmake3/cglm/libcglm.a $P/obj/ffmpeg/prefix/lib/libavcodec.a $P/obj/ffmpeg/prefix/lib/libavutil.a $P/obj/libcitro3d.a $CTRLIB/../libctru2.a -lstdc++ -lm -lc -lgcc -Wl,--end-group \
  $(arm-none-eabi-gcc $ARCH -print-file-name=crtend.o) $(arm-none-eabi-gcc $ARCH -print-file-name=crtn.o) -o $P/obj/ff2_lto.elf
