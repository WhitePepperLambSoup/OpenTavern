#!/bin/bash
# Runs the real Switch program on this PC: real libnx, real graphics driver, stand-in for the console's kernel and graphics chip (nothing is drawn).
# ARGS="fault=game" in front: arguments for the program itself. KEEP=1: leave the files on the card as they are. NAME=x: where the logs go.
#   docker run --rm -v "<project>:/src" devkitpro/devkita64:latest bash /src/tools/armhost/run.sh <seconds> [armhost options]
SECS=${1:-120}; shift
GCC=/opt/devkitpro/devkitA64/bin/aarch64-none-elf-gcc
$GCC -O2 -g -w -ffreestanding -fno-stack-protector -fno-builtin -fno-tree-loop-distribute-patterns -I/opt/devkitpro/libnx/include -fno-pic -no-pie -nostdlib -nostartfiles -static \
  -Wl,-Ttext=0x10000000 -Wl,-e,_start -Wl,--build-id=none /src/tools/armhost/armhost.c -o /tmp/armhost || exit 1
chmod +x /tmp/armhost
A=/tmp/sd/switch/tavern; mkdir -p $A
[ -n "$KEEP" ] || { ln -sf ${RULES:-/src/work/tavern.rules} $A/tavern.rules; [ ! -f /src/work/brain.net ] || cp /src/work/brain.net $A/; [ -f $A/tavern.pak ] || cp /src/work/tavern.pak $A/tavern.pak; }                            # the shared folder is far slower than an SD card
ulimit -c 0
timeout -s USR2 -k 20 $SECS /tmp/armhost --root /tmp/sd --gpu "$@" ${OUT:-/src/work/nx}/tavern.elf sdmc:/switch/tavern/tavern.nro $ARGS > /tmp/out 2>&1
echo "armhost exit $?"
head -c 6000 /tmp/out; echo; echo ...; tail -c 5000 /tmp/out
echo "== log.txt"; cat $A/log.txt; ls -la $A/save 2>/dev/null
cp $A/log.txt /src/work/nx/armhost_log$NAME.txt; cp /tmp/out /src/work/nx/armhost_out$NAME.txt
