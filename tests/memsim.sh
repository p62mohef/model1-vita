#!/bin/bash
# What a picture costs in memory on the console (its caches imitated: memsim.cpp), which neither the PC's times nor
# Vita3K's show. After build.sh pc:  memsim.sh build | memsim.sh <game> <from>-<to> [VAR=x...]
R=$(cd "$(dirname "$0")/.." && pwd); B=$HOME/model1-vita-build; O=$B/obj-mem; cd $B/src || exit
F="src/machine/model1.cpp src/machine/model1_video.cpp $(ls src/games/*/*.cpp | grep -v 'host.cpp\|vr/replay.cpp')"      # (what is watched)
X="$(ls src/machine/*.cpp src/core/*.cpp | grep -v 'machine/model1.cpp\|model1_video.cpp') src/games/game.cpp tests/game_test.cpp src/rt/rec_rt.cpp"
if [ "$1" = build ]; then
 mkdir -p $O; export O XF="-O2 -g1 -fno-inline-functions-called-once -std=gnu++20 -DM1_ZONES -w -Ithird_party/glm -Isrc/core/shim_include -Isrc/rt -I$B"
 one(){ g++ $XF $2 -c $1 -o $O/$(echo $1 | tr / _).o || echo "FAIL $1"; }; export -f one
 { printf '%s -fsanitize=thread\n' $F; printf '%s\n' $X; } | xargs -P ${J:-6} -L1 bash -c 'one $0 $1'
 g++ -O2 -std=gnu++20 -w -c "$R/tests/memsim.cpp" -o $O/memsim.o || exit
 g++ $(for f in $F $X; do echo $O/$(echo $f | tr / _).o; done) $(for f in $B/gen/rec_*.cpp; do echo $B/obj-pc/gen_$(basename $f).o; done) \
  $(ls $B/obj-pc/third_party*.o $B/obj-pc/musashi*.o $B/obj-pc/src_rt_*.o | grep -v src_rt_rec_rt.cpp) $O/memsim.o \
  -Wl,--wrap=memcpy,--wrap=memset,--wrap=memmove,--wrap=memcmp,--wrap=_ZN6model19run_frameEv -lz -lpthread -o $B/bin/game_mem; exit
fi
g=$1; r=$2; shift 2; d=$B/mem/${g}_$r; mkdir -p $d; e=${r#*-}; n=${DROP:-4}
env "$@" MEM=$r MEMOUT=$d/mem FIT=1 ROWS=1 DROP=$n DETAIL=0 M1_IO_STANDIN=1 M1_THREADS=3 $B/bin/game_mem $g "$R/roms" pic $((e+1)) $d > $d/out 2>&1 || echo "exit $?"
p=$(awk -v a=${r%-*} -v b=$e -v n=$n 'BEGIN{for(f=a;f<b;f++) if((int(f/7)+f)%n==0) k++; print k}')
echo "$g, frames $r, $p pictures (what draw_noted_all's last lines copy is the test's own screen)"; python3 "$R/tests/memsim.py" $B/bin/game_mem $d/mem $p ${TOP:-20}
