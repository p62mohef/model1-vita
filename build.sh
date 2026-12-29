#!/bin/bash
# In WSL: build.sh pc | vita | rec swa|vr|vf|wingwar|netmerc | norec (rec: from roms/<game>.zip; then build vita). Work goes on in ~/model1-vita-build (tests/prep.sh makes its src).
R=$(cd "$(dirname "$0")" && pwd); B=$HOME/model1-vita-build; S=$B/src; J=${J:-6}; what=${1:-vita}
if [ $what = norec ]; then rm -f $B/gen/rec*.cpp $B/gen/tgp_*.inc; exit; fi
if [ $what = rec ]; then
 set -e; g=${2:-swa}; cd $S; mkdir -p $B/bin $B/gen $B/regions
 [ -x $B/bin/v60recomp ] || g++ -std=c++20 -O2 -w -Isrc/core/shim_include tools/recomp/v60recomp.cpp src/rt/analyse.cpp third_party/mame/v60/v60d.cpp -o $B/bin/v60recomp
 if [ $g = selftest ]; then D=$B/regions/selftest; mkdir -p $D; H=$D/hints.txt; echo "entry fffff0" > $H
  python3 -c "d=bytearray(b'\xff'*0x2000000); d[0xfffff0:0xfffff2]=b'\x6a\0'; d[0x1fffff0:0x1fffff2]=b'\x6a\0'; open('$D/maincpu.bin','wb').write(d)"
 else D=$B/regions/$g; H=assets/games/$g/${g}_map.txt; mkdir -p roms; cp "$R"/roms/*.zip roms/; rm -f $D/maincpu.bin; python3 tools/romset.py --game $g roms/$g.zip $D || [ -s $D/maincpu.bin ]     # (without an I/O board: its stand-in)
  if [ -f src/games/$g/native_entries.txt ]; then cat $H src/games/$g/native_entries.txt > $D/hints.txt; H=$D/hints.txt; fi; fi
 $B/bin/v60recomp $D/maincpu.bin $H $D/listing.txt $D/map.txt
 python3 "$R/vita/emit_fast.py" tools/recomp $D/maincpu.bin $D/listing.txt $B/gen/rec.tmp $g
 [ ! -f $D/tgp_program.bin ] || python3 "$R/vita/tgp_rec.py" $D/tgp_program.bin $B/gen $g
 python3 "$R/tests/split_rec.py" $B/gen/rec.tmp $g 12 $B/gen; rm $B/gen/rec.tmp; exit
fi
O=$B/obj-$what; mkdir -p $O $S/vita
exec 9>$B/copy.lock; flock 9; for f in "$R"/vita/*.cpp "$R"/vita/*.h; do cmp -s "$f" "$S/vita/$(basename "$f")" || cp "$f" $S/vita/; done; cmp -s "$R/tests/gpu_soft.h" $S/tests/gpu_soft.h || cp "$R/tests/gpu_soft.h" $S/tests/; for t in port_test game_test; do cmp -s "$R/tests/$t.cpp" $S/tests/$t.cpp || cp "$R/tests/$t.cpp" $S/tests/; done; flock -u 9; exec 9>&-
cd $S
if [ $what = vita ]; then
 export VITASDK=$HOME/vitasdk-outrun; T=$VITASDK/bin/arm-vita-eabi-; CC=${T}gcc; CXX=${T}g++
 A="-mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -O2 -ffunction-sections -fdata-sections -fno-math-errno -Wno-psabi"
else CC=gcc; CXX=g++; A="-O2 -g1"; fi
if [ -n "$TSAN" ]; then A="-O1 -g1 -fsanitize=thread"; O=$B/obj-tsan; mkdir -p $O; fi   # TSAN=1 build.sh pc: bin/game_tsan, for its interp and picint modes
mkdir -p $B/musashi; [ -f $B/musashi/m68kops.c ] || { gcc -O1 -w third_party/musashi/m68kmake.c -o $B/m68kmake && $B/m68kmake $B/musashi third_party/musashi/m68k_in.c >/dev/null; }
export CC CXX O B CF="$A -w -Ithird_party/musashi -I$B/musashi -DSLJIT_CONFIG_AUTO=1" XF="$A -std=gnu++20 -DM1_ZONES -w -Ithird_party/glm -Isrc/core/shim_include -Isrc/rt -I$B"
one(){ o=$O/$(echo ${1#$B/} | tr / _).o; d=$o.d
 if [ -f $o ] && [ -f $d ] && ! [ -n "$(sed 's/^[^:]*://; s/\\$//' $d | tr -s ' ' '\n' | grep . | xargs -r -I{} find {} -newer $o 2>/dev/null | head -1)" ]; then exit 0; fi
 case $1 in */model1_tgp_lle.cpp) $CXX $XF -frounding-math -MMD -MF $d -c $1 -o $o;; $B/gen/*) $CXX $XF -DNDEBUG -O1 -MMD -MF $d -c $1 -o $o;; *.cpp) $CXX $XF -MMD -MF $d -c $1 -o $o;; *) $CC $CF -MMD -MF $d -c $1 -o $o;; esac || { rm -f $o; echo "FAIL $1"; exit 1; }; }
export -f one
CORE="$(ls src/core/*.cpp src/machine/*.cpp src/games/game.cpp src/games/*/*.cpp | grep -vE '/host.cpp|vr/replay.cpp') src/rt/rec_rt.cpp src/rt/coro.cpp third_party/ymfm/ymfm_opn.cpp third_party/ymfm/ymfm_adpcm.cpp third_party/ymfm/ymfm_ssg.cpp third_party/musashi/m68kcpu.c $B/musashi/m68kops.c third_party/musashi/m68kdasm.c third_party/musashi/softfloat/softfloat.c third_party/z80/z80.c"
if [ $what = vita ]; then CORE="$CORE src/rt/coro_arm32.S vita/main.cpp tests/port_test.cpp"
else CORE="$CORE src/rt/coro_x86_64.S tests/port_test.cpp tests/game_test.cpp tests/m1audio_idle_skip_test.cpp tests/model1_video_test.cpp src/rt/analyse.cpp src/rt/native.cpp third_party/mame/v60/v60d.cpp third_party/sljit/sljitLir.c tests/mb86233_test.cpp"; fi
if [ -z "$TSAN" ] && [ -f $B/gen/rec_games.cpp ]; then CORE="$(ls $B/gen/rec_*.cpp) $CORE"; fi; CORE="$CORE src/rt/rec_table_none.cpp"
printf '%s\n' $CORE | xargs -P $J -I{} bash -c 'one {}' || exit 1
obj(){ for f in $CORE; do echo $O/$(echo ${f#$B/} | tr / _).o; done; }
if [ $what = pc ]; then
 L=$(obj | grep -v 'tests_'); mkdir -p $B/bin
 [ -z "$TSAN" ] || { $CXX -fsanitize=thread $O/tests_game_test.cpp.o $L -lz -lpthread -o $B/bin/game_tsan && echo "tsan: built"; exit; }
 for t in port_test game_test m1audio_idle_skip_test model1_video_test mb86233_test; do $CXX $O/tests_$t.cpp.o $L -lz -lpthread -o $B/bin/$t || exit 1; done; echo "pc: built"
else
 P=$VITASDK/bin
 # (vita-elf-create needs 2 KB free between the code and the data, and there may not be: then, with some padding)
 for pad in 4 4096 16384 40000 none; do
  [ $pad != none ] || { echo "FAIL vita-elf-create"; exit 1; }
  printf '.section .rodata.m1_pad,"a"\n.global m1_pad\nm1_pad: .space %d\n' $pad | ${T}as -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -o $O/pad.o - || exit 1
  $CXX -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -Wl,-q -Wl,--gc-sections -Wl,--wrap=pthread_create $(obj) $O/pad.o -Wl,-u,m1_pad -o $B/m1.elf -lz -Wl,--whole-archive -lpthread -Wl,--no-whole-archive -lSceDisplay_stub -lSceGxm_stub -lSceKernelDmacMgr_stub -lSceCtrl_stub -lSceAudio_stub -lScePower_stub -lSceSysmem_stub -lSceKernelThreadMgr_stub -lSceProcessmgr_stub -lm || exit 1
  (ulimit -c 0; $P/vita-elf-create $B/m1.elf $B/m1.velf) >/dev/null 2>&1 && break
 done
 $P/vita-make-fself -c $B/m1.velf $B/eboot.bin && $P/vita-mksfoex -s TITLE_ID=M1BENCH01 -d ATTRIBUTE2=12 "MODEL1" $B/param.sfo && (cd "$R/vita/ui" && files=(); for f in *.z *.f sce_sys/icon0.png sce_sys/livearea/contents/*; do case $f in sce_sys/*) files+=(-a $f=$f);; *) files+=(-a $f=ui/$f);; esac; done; $P/vita-pack-vpk -s $B/param.sfo -b $B/eboot.bin "${files[@]}" $B/model1-vita.vpk) && cp $B/model1-vita.vpk "$R/" && ls -l "$R/model1-vita.vpk"
fi
