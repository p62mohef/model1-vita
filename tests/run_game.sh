#!/bin/bash
# The game with the interpreter, the recompiled code, and that with the sound on its thread: run_game.sh <game> <frames>
R=$(cd "$(dirname "$0")/.." && pwd); B=$HOME/model1-vita-build; g=${1:-swa}; n=${2:-9000}; O=$B/out; mkdir -p $O; rm -f $O/*.png $O/*.txt
cd $B/src
for m in interp rec recsnd pic; do timeout 100 $B/bin/game_test $g "$R/roms" $m $n $O $([ $m = rec ] && echo 500) 2> $O/$m.err || echo "$m exit $?" >> $O/$m.err & done; wait
for m in interp rec recsnd pic; do tail -2 $O/$m.err; done
wc -l $O/*.txt | head -3
cmp $O/interp.txt $O/rec.txt && echo "SAME: every frame's picture, registers and sound"
paste -d' ' <(cut -d' ' -f1-3 $O/rec.txt) <(cut -d' ' -f2-3 $O/recsnd.txt) | awk '$2!=$4||$3!=$5{n++; if(!f)f=$1} END{print "sound on its thread: "n+0" pictures differ (first: frame "f+0")"}'
awk '{p[int($1/500)]=($2>p[int($1/500)])?$2:p[int($1/500)]} END{for(i=0;i<40;i++) if(i in p) printf "%d:%d ",i*500,p[i]; print ""}' $O/rec.txt
cmp $O/recsnd.txt $O/pic.txt && echo "SAME: the picture on its own threads"
