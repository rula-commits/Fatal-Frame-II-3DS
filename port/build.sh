#!/bin/bash
. "$(dirname "${BASH_SOURCE[0]}")/env.sh"
G=$P/game; S=$G/zero_rom/zero2np/src; O=$P/obj/game2; mkdir -p $O
INCS="-I$P/port/shim -I$P/port"
for d in . sdk main common outgame debug album/prg save_load/prg system/os system/eeiop system/iop ingame/loading ingame/menu ingame/photo graphics/graph2d graphics/graph3d graphics/graph3d/ctl graphics/movie; do INCS="$INCS -I$S/$d"; done
INCS="$INCS -I$P/src/cglm/include -I$G/vita/platform -I$P/src/SDL/include -I$P/obj/cmake4/SDL/include-revision"
GF="$PACKV $CFL -std=gnu++20 -O2 -fno-short-enums -fsigned-char -fno-strict-aliasing -fwrapv -fno-delete-null-pointer-checks -fpermissive -w -g -D__vita__ -D__u_long_defined -D__u_int_defined -U__UINT32_TYPE__ '-D__UINT32_TYPE__=unsigned int' -U__INT32_TYPE__ -D__INT32_TYPE__=int -DMIOPAN_VITA_FFMPEG=1 -I$P/obj/ffmpeg/prefix/include -DCGLM_ALL_UNALIGNED -DCGLM_STATIC -D_GNU_SOURCE $INCS -include $P/port/shim/n3ds_std.h -include $S/sdk/pc_prefix.h"
printf '%s\n' "$GF" > $O/flags.rsp
{ find $S \( -name '*.c' -o -name '*.cpp' \) -not -path '*/src/miopan/*' -not -name libmpeg_video.cpp
  sed -n '/set(PORT_SOURCES/,/list(TRANSFORM/p' $G/vita/CMakeLists.txt | grep -oE '[a-z_0-9]+(/[a-z_0-9]+)*\.cpp' | sed "s|^|$S/miopan/|"
  echo $P/port/renderer_3ds.cpp; echo $P/port/map_3ds.cpp; echo $G/vita/stubs/ui_stubs.cpp; echo $G/vita/media/media_options.cpp; echo $G/vita/media/movie_vita.cpp; } > $O/files.txt
cat > $O/cc1.sh <<EOC
#!/bin/sh
f="\$1"; o=$O/\$(echo "\${f#$P/}" | tr '/.' '__').o
if [ -f "\$o" ] && [ "\$o" -nt "\$f" ]; then exit 0; fi
case "\$f" in
  */miopan_graph3d.cpp|*/renderer_3ds.cpp|*/graph3d/gra3d*.c|*/graph3d/g3d*.c|*/MapSky.c|*/miopan_gs.cpp|*/vu0_lib.cpp) more=-O3 ;;
  */iop_voice.cpp|*/miopan_file.cpp|*/miopan_moviestream.cpp) more= ;;
  # menus and the like: small rather than quick, or the program outgrows its room
  */ingame/menu/*|*/ingame/clear/*|*/album/*|*/outgame/*|*/save_load/*|*/system/mc/*|*/miopan/io/*|*/miopan/save/*|*/libmc.cpp) more=-Os ;;
  *) more= ;;
esac
rm -f "\$o" # an old file must not be linked in place of one that failed
arm-none-eabi-g++ @$O/flags.rsp \$more -x c++ -c "\$f" -o "\$o" 2>"\$o.log" && rm "\$o.log"
EOC
chmod +x $O/cc1.sh
xargs -a $O/files.txt -P"${JOBS:-2}" -n1 $O/cc1.sh
echo "objects $(ls $O/*.o | wc -l) of $(wc -l < $O/files.txt), failed $(ls $O/*.log 2>/dev/null | wc -l)"
if ls $O/*.o.log >/dev/null 2>&1; then grep -h "error:" $O/*.o.log; exit 1; fi
