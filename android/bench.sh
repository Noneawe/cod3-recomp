#!/usr/bin/env bash
# bench.sh <name> <map> [KEY=VALUE...]: on the phone, menus -> New Game in mission <map> (0-13, see run-test.sh), then stands still
# STILL seconds and walks and fires; prints fps per 10 s, the busiest threads with their cores, and errors.
# Plays with its own saves (test-saves/) and its own copy of default.xbe; the player's are never touched.
cd "$(dirname "$0")/.."; N=$1; M=$2; shift 2; R=build/run/android-$N; L=$R/log.txt; mkdir -p $R
export PATH=${ANDROID_HOME:-$HOME/Android/sdk}/platform-tools:$PATH
A=local.cod3; F=/sdcard/Android/data/$A/files; P=$F/test-pad.txt
adb shell pidof $A >/dev/null && { echo "the game is already running on the phone"; exit 1; }
python3 -I - "$M" $R/test.xbe <<'PY' || exit
import struct,sys
d=bytearray(open('game_files/default.xbe','rb').read()); base,=struct.unpack_from('<I',d,0x104); n,h=struct.unpack_from('<II',d,0x11c); va=0x86CCBC
o,=[r+va-v for _,v,_,r,rs in (struct.unpack_from('<5I',d,h-base+k*56) for k in range(n)) if v<=va<v+rs]
m=o+4*int(sys.argv[1]); a,b=d[o:o+4],d[m:m+4]; d[m:m+4]=a; d[o:o+4]=b; open(sys.argv[2],'wb').write(d)
PY
adb push $R/test.xbe $F/test.xbe >/dev/null 2>&1; rm $R/test.xbe
adb shell "rm -rf $F/test-saves; mkdir $F/test-saves; : > $P; rm -f $F/game.log"
for d in build/test/saves/*/; do adb push "$d" $F/test-saves/ >/dev/null 2>&1; done     # run-test.sh's saves: a profile and a checkpoint
printf '%s\n' RECOMP_SAVE_DIR=$F/test-saves RECOMP_TEST_XBE=$F/test.xbe RECOMP_PAD_LIVE=$P "$@" > $R/env.txt; adb push $R/env.txt $F/test-env.txt >/dev/null 2>&1
adb shell am start -n $A/.GameActivity >/dev/null; : > $L
log() { adb exec-out cat $F/game.log > $L 2>/dev/null; adb shell pidof $A >/dev/null || { echo "the game ended"; tail -5 $L; exit 1; }; }
press() { for b; do case $b in [0-9]*) sleep $b;; *) adb shell "echo $b >> $P"; sleep 1;; esac; done; }
shot() { adb exec-out screencap -p > $R/$1.png; }
sleep "${BOOT:-12}"; log
press start:150 1 start:150 1 start:150 1 start:150 3 start:150 3 a:150 3 a:150 2 ${MENU:-up:150 1} a:150 3 a:150 3 a:150; shot menu; log
sleep "${LOAD:-60}"; press start:150 1 a:150; sleep 6; log; shot start
B=$(grep -ac . $L); sleep "${STILL:-20}"; log
adb shell 'p=$(pidof '$A'); for t in /proc/$p/task/*; do echo "$(sed "s/.*) //" $t/stat | cut -d" " -f12,13,37) $(cat $t/comm)"; done' 2>/dev/null \
  | awk '{print $1+$2, "cpu"$3, $4}' | sort -rn | head -7
press lup:4000 rt:500 rright:1200 lup:4000 rt:500 1 a:150 lup:4000 rleft:900 rt:900; log; shot walk
grep -a . $L | tail -n +$B | grep -aoE 'counters 10 s[^:]*: flips [0-9]+ \([0-9.]+/s\)|executor [0-9.]+ ms busy \+ [0-9.]+ ms waiting'
grep -aE 'FAULT|\[ICALL\] (Failed|target)|\[SCRIPT|big cores:|VK_ERROR|DEVICE_LOST' $L | sort | uniq -c | cut -c1-200 | head
[ -n "${STAY:-}" ] || adb shell am force-stop $A
