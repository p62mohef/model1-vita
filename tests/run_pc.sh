#!/bin/bash
# The port's tests and the upstream ones that need no ROMs, all at once
B=$HOME/model1-vita-build; cd $B/src; T=$(mktemp -d)
t(){ n=$1; shift; s=$(date +%s%N); timeout 90 "$@" > $T/$n.log 2>&1; r=$?; echo "$([ $r = 0 ] && echo PASS || echo "FAIL($r)") $n $(( ($(date +%s%N)-s)/1000000 )) ms | $(tail -1 $T/$n.log | cut -c1-150)"; }
t port $B/bin/port_test & t idle_skip $B/bin/m1audio_idle_skip_test & t mb86233 $B/bin/mb86233_test & t video $B/bin/model1_video_test &
for o in --raytrace-switch --object-part-order --road-marking-depth; do t video$o $B/bin/model1_video_test $o & done
wait
