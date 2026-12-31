#!/bin/bash
. "$(dirname "${BASH_SOURCE[0]}")/env.sh"
O=$P/obj/game2
mkdir -p $O
set -e # an old file must not be linked in place of one that failed
arm-none-eabi-gcc $CFL -std=gnu11 -O3 -g -c $P/port/present_3ds.c -o $O/port_present_3ds.o
arm-none-eabi-gcc $CFL -std=gnu11 -O3 -g -c $P/port/fast_3ds.c -o $O/port_fast_3ds.o
arm-none-eabi-gcc $CFL -std=gnu11 -O2 -g -Wall -c $P/port/draw_core_3ds.c -o $O/port_draw_core_3ds.o
arm-none-eabi-gcc $CFL -std=gnu11 -O2 -g -Wall -c $P/port/semwait_3ds.c -o $O/port_semwait_3ds.o
arm-none-eabi-gcc $CFL -std=gnu11 -O2 -g -Wall -c $P/port/shape_core_3ds.c -o $O/port_shape_core_3ds.o
arm-none-eabi-gcc $CFL -std=gnu11 -O2 -g -Wall -c $P/port/linlock_3ds.c -o $O/port_linlock_3ds.o
arm-none-eabi-gcc $CFL -std=gnu11 -O2 -g -I$P/src/citro3d/include -I$P/src/citro3d/source -I$P/port -c $P/port/renderqueue_3ds.c -o $O/port_renderqueue_3ds.o
arm-none-eabi-g++ $CFL -std=gnu++20 -O2 -g -Wall -I$P/src/SDL/include -I$P/obj/cmake4/SDL/include-revision -c $P/port/main_3ds.cpp -o $O/port_main_3ds.o
arm-none-eabi-g++ @$O/flags.rsp -x c++ -c $P/port/stubs_3ds.cpp -o $O/port_stubs_3ds.o
arm-none-eabi-g++ $CFL -std=gnu++20 -O2 -g -Wall -I$P/src/SDL/include -I$P/obj/cmake4/SDL/include-revision -c $P/port/bigfile_3ds.cpp -o $O/port_bigfile_3ds.o
arm-none-eabi-g++ $CFL -std=gnu++20 -O2 -g -Wall -I$P/src/SDL/include -I$P/obj/cmake4/SDL/include-revision -c $P/port/cardcheck_3ds.cpp -o $O/port_cardcheck_3ds.o
arm-none-eabi-g++ $CFL -std=gnu++20 -O2 -g -Wall -I$P/src/citro3d/include -c $P/port/gfx_3ds.cpp -o $O/port_gfx_3ds.o
arm-none-eabi-g++ $CFL -std=gnu++20 -O2 -g -Wall -I$P/src/citro3d/include -c $P/port/movie_3ds.cpp -o $O/port_movie_3ds.o
arm-none-eabi-g++ $CFL -std=gnu++20 -O2 -g -Wall -I$P/src/SDL/include -I$P/obj/cmake4/SDL/include-revision -c $P/port/dirlist_3ds.cpp -o $O/port_dirlist_3ds.o
arm-none-eabi-g++ $CFL -std=gnu++20 -O2 -g -Wall -c $P/port/panel_3ds.cpp -o $O/port_panel_3ds.o
