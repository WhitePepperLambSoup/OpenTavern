#!/bin/bash
# Everything that can go wrong, on purpose: what the program says on the screen and leaves in its log. Inside the container, like run.sh.
R=/src/tools/armhost/run.sh; A=/tmp/sd/switch/tavern; P=/opt/devkitpro/devkitA64/bin
show() { echo "######## $1"; grep -a 'GetInfo(\|\[gpu\] frame\|error dialog\|armhost exit\|svcExitProcess\|FATAL' /tmp/o | sort -u | head -8; cat $A/log.txt | cut -c1-260; ls $A; }
for f in picture game heap throw abort stuck; do ARGS="fault=$f" NAME=_$f bash $R $([ $f = stuck ] && echo 75 || echo 60) > /tmp/o 2>&1; show "fault=$f"; done
NAME=_x bash $R 20 --mem 442 --touch "4:600,300" > /tmp/o 2>&1; show "started from the album"
mv $A/tavern.pak /tmp/p
KEEP=1 NAME=_x bash $R 10 > /tmp/o 2>&1; show "no pack"
head -c 300000000 /tmp/p > $A/tavern.pak
KEEP=1 NAME=_x bash $R 10 > /tmp/o 2>&1; show "half a pack"
head -c 1000 /dev/urandom > $A/tavern.pak
KEEP=1 NAME=_x bash $R 10 > /tmp/o 2>&1; show "not a pack"
sed 's/MDL9/MDL3/' /tmp/p > $A/tavern.pak                          # the first line of models.tsv
KEEP=1 NAME=_x bash $R 60 > /tmp/o 2>&1; show "pack of another version"
mv /tmp/p $A/tavern.pak; rm $A/tavern.rules; head -c 20000000 /src/work/tavern.rules > $A/tavern.rules
KEEP=1 NAME=_x bash $R 10 > /tmp/o 2>&1; show "half the rules"
(head -c 20000000 /src/work/tavern.rules; head -c 5000 /dev/urandom; tail -c +20005001 /src/work/tavern.rules) > $A/tavern.rules
KEEP=1 NAME=_x bash $R 60 > /tmp/o 2>&1; show "damaged rules"
