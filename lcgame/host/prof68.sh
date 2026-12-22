#!/bin/sh
# Instruction profile of the 68020 build under the emulator: per function, per frame.
# usage (inside the m68ktest container, in host/): sh prof68.sh <level> [extra bench args]
L=${1:-1}; shift
m68k-linux-gnu-gcc -g -O3 -fomit-frame-pointer -m68020 -mtune=68020 -static -Wl,-Ttext-segment=0x100000 -o bench68 bench.c ../src/engine.c || exit 1
Q="qemu-m68k -B 0x100000000 -R 0x20000000 -cpu m68020"
$Q ./bench68 $L 14 "$@"
$Q -singlestep -d exec,nochain -D /tmp/l1 ./bench68 $L 4 "$@" >/dev/null
$Q -singlestep -d exec,nochain -D /tmp/l2 ./bench68 $L 14 "$@" >/dev/null
awk -F'[][/]' '{c[$3]--} END {for (a in c) print a, c[a]}' /tmp/l1 > /tmp/a1
awk -F'[][/]' '{c[$3]++} END {for (a in c) print a, c[a]}' /tmp/l2 > /tmp/a2
cat /tmp/a1 /tmp/a2 | awk '{c[$1]+=$2} END {for (a in c) if (c[a]>0) print a, c[a]}' > /tmp/d
m68k-linux-gnu-nm -n bench68 | grep -i ' [tT] ' | awk '{print $1, $3}' > prof.syms
cp /tmp/d prof.counts
