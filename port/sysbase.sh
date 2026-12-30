. "$(dirname "${BASH_SOURCE[0]}")/env.sh"
S=$P/newlib/libgloss/libsysbase; O=$P/obj/sysbase; rm -f $O/*; : > $O/config.h; fail=0
for f in $S/*.c; do n=$(basename $f .c); case $n in dummy) continue;; esac
  arm-none-eabi-gcc $CFL -O2 -w -I$O -I$S -DREENTRANT_SYSCALLS_PROVIDED -D__DYNAMIC_REENT__ -D_BUILDING_LIBSYSBASE -c $f -o $O/$n.o 2>$O/$n.err && rm $O/$n.err || { echo FAIL $n; grep -m2 error $O/$n.err; fail=$((fail+1)); }
done
rm -f $P/obj/libsysbase.a; arm-none-eabi-ar rcs $P/obj/libsysbase.a $O/*.o; echo objects $(ls $O/*.o | wc -l) failed $fail
