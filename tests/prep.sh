#!/bin/bash
# clean checkout + the port's changes, in the Linux filesystem (much faster than /mnt/c)
set -e
R="$1"; UP="$2"; B=$HOME/model1-vita-build
mkdir -p $B; rm -rf $B/old; [ -d $B/src ] && mv $B/src $B/old
(cd "$UP" && tar cf - .) | (mkdir -p $B/src && cd $B/src && tar xf -)
cp "$R/vita/audio_async.h" "$R/vita/sync.h" "$R/vita/zones.h" "$R/vita/put_row.h" "$R/vita/picture_async.inl" "$R/vita/walk_apart.inl" "$R/vita/tgp_rec.inl" "$R/vita/word_fifo.h" "$R/vita/picture_fit.inl" "$R/vita/gpu_out.h" "$R/vita/gpu_picture.inl" $B/src/src/machine/
cp "$R/vita/coro_arm32.S" "$R/vita/rec_fast.h" "$R/vita/rec_fast.inl" $B/src/src/rt/
cp -r "$R/games/netmerc" $B/src/src/games/      # (the game the repo doesn't have)
mkdir -p $B/src/tools/games/netmerc $B/src/assets/games/netmerc; cp "$R/games/netmerc_romset.py" $B/src/tools/games/netmerc/romset.py
[ ! -f "$R/games/netmerc_map.txt" ] || cp "$R/games/netmerc_map.txt" $B/src/assets/games/netmerc/
mkdir -p $B/src/vita; cp "$R/vita/service.h" "$R/vita/detail.h" $B/src/vita/
python3 "$R/patches/apply.py" $B/src
cd $B/src && { [ ! -d .git ] || git diff --stat | cat; }
cd $B; [ -d old ] && (cd src && find src third_party tests -type f) | while read -r f; do cmp -s "src/$f" "old/$f" && touch -r "old/$f" "src/$f"; done; rm -rf $B/old
