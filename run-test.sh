#!/usr/bin/env bash
# run-test.sh <name> <seconds> [KEY=VALUE...]: runs the game with frame dumps every 5 s; build/run/<name>/ gets log.txt and sheet.png.
# Tests play on a copy of saves/ (build/test/saves, made once; delete it for a fresh one), never on the real profile.
# MAP=<0-13> ./run-test.sh ...: New Game starts that mission: swaps two entries of the mission table in the test's own copy of default.xbe
# (0 saint_lo 1 island 2 nightdrop 3 mayenne_bridge 4 falaise_road 5 fuelplant 7 forest 9 crossroads 10 hostage 13 chambois).
# A line "btn[:ms]" appended to build/run/<name>/pad.txt presses that button.
cd "$(dirname "$0")"; N=$1; S=$2; shift 2; R=$PWD/build/run/$N; T=build/test
mkdir -p $T/build; [ -d $T/saves ] || { [ -d saves ] && cp -a saves $T/saves || mkdir $T/saves; }; ln -sfn "$PWD/build/bin" $T/build/bin; [ -L $T/game_files ] && rm $T/game_files
mkdir -p $T/game_files; mkdir -p $T/game_files/config; for f in "$PWD"/game_files/*; do [ "${f##*/}" = config ] || ln -sfn "$f" $T/game_files/; done; cp game_files/config/*.cfg $T/game_files/config/
[ -z "${MAP:-}" ] || python3 -I - "$MAP" $T/game_files/default.xbe <<'PY' || exit
import os,struct,sys
d=bytearray(open('game_files/default.xbe','rb').read()); base,=struct.unpack_from('<I',d,0x104); n,h=struct.unpack_from('<II',d,0x11c); va=0x86CCBC
o,=[r+va-v for _,v,_,r,rs in (struct.unpack_from('<5I',d,h-base+k*56) for k in range(n)) if v<=va<v+rs]
m=o+4*int(sys.argv[1]); a,b=d[o:o+4],d[m:m+4]; d[m:m+4]=a; d[o:o+4]=b
open(sys.argv[2]+'.new','wb').write(d); os.replace(sys.argv[2]+'.new',sys.argv[2])   # the link, not the game's file
PY
 rm -rf "$R"; mkdir -p "$R"; : > "$R/pad.txt"
cd $T; env RECOMP_FB_DUMP="$R/f" RECOMP_PB_REPORT_MS=5000 RECOMP_PAD_LIVE="$R/pad.txt" "$@" timeout -s TERM -k 3 "$S" build/bin/cod3 > "$R/log.txt" 2>&1
echo "exit $?"; cd - > /dev/null
python3 - "$R" <<'PY'
import glob,sys
from PIL import Image
r=sys.argv[1]; fs=sorted(glob.glob(r+'/f*.bmp')); w,h=426,320
o=Image.new('RGB',(w*3,h*max(1,(len(fs)+2)//3)))
for i,f in enumerate(fs): o.paste(Image.open(f).convert('RGB').resize((w,h)),(i%3*w,i//3*h))
o.save(r+'/sheet.png'); print(len(fs),'frames')
PY
grep -aE 'FAULT|\[ICALL\] (Failed|target)|\[STUB|not detected' "$R/log.txt" | sort | uniq -c | head -20
grep -a '\[FILE\]' "$R/log.txt" | tail -n 4 | cut -c1-140
