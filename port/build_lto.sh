#!/bin/bash
# After build.sh and build_port.sh: the game compiled as one program (idea from
# kairi99/fatalframe-3ds, PORT_LTO), into obj/ff2_lto.elf.  The two drawing files
# stay ordinary objects: inside it the drawing core's share got slower.
. "$(dirname "${BASH_SOURCE[0]}")/env.sh"
A=$P/obj/game2; O=$P/obj/game2_lto; mkdir -p $O
sed 's# *$# -flto -fno-fat-lto-objects -falign-functions=32#' $A/flags.rsp > $O/flags.rsp
sed 's#obj/game2#obj/game2_lto#g' $A/cc1.sh > $O/cc1.sh; chmod +x $O/cc1.sh
grep -vE "/miopan_graph3d\.cpp$|/renderer_3ds\.cpp$" $A/files.txt > $O/files.txt
xargs -a $O/files.txt -P"${JOBS:-2}" -n1 $O/cc1.sh
cp $A/*miopan_graph3d_cpp.o $A/*renderer_3ds_cpp.o $A/port_*.o $O/
echo "failed $(ls $O/*.log 2>/dev/null | wc -l)"
bash $P/port/link_lto.sh
