# The folder that holds port/, game/, and src/.
P=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
export FF2_ROOT=$P
CTRU=$P/src/libctru/libctru
CTRLIB=$P/obj/ctru2
INC=$P/inc
ARCH="-march=armv6k+fp -mtune=mpcore -mfloat-abi=hard -mtp=soft"
CFL="$ARCH -mword-relocations -ffunction-sections -fdata-sections -D__3DS__ -isystem $INC -isystem $CTRU/include -D_POSIX_TIMERS=1 -D_POSIX_MONOTONIC_CLOCK=200112L -D_POSIX_THREADS=1 -DPATH_MAX=1024"
