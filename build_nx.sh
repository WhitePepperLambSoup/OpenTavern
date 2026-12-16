#!/bin/bash
# Runs inside devkitpro/devkita64 with the project at /src. Output: /src/work/nx/tavern.nro   TITLE, AUTHOR and ICON (256x256 jpg) can be set from outside.
export DEVKITPRO=/opt/devkitpro PATH=/opt/devkitpro/devkitA64/bin:/opt/devkitpro/tools/bin:$PATH
P=$DEVKITPRO/portlibs/switch; O=${OUT:-/src/work/nx}; mkdir -p $O; cd /src/src
ARCH="-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE"
F="-std=gnu++17 -O2 -g -w -fsigned-char -fno-omit-frame-pointer -ffunction-sections -fdata-sections $ARCH -D__SWITCH__ -I$DEVKITPRO/libnx/include -I$P/include -I$P/include/freetype2 -I$P/include/harfbuzz"
fail=0
rm -f $O/main_nx.o                                            # its time of build names the program in the log, tools/crash.ps1 looks for it
for f in galaxy host host_data battle battle_fx brain scene render ui sound game heap_nx main_nx; do
  if [ ! -f $O/$f.o ] || [ -n "$(find . -maxdepth 1 \( -name "$f.cpp" -o -name '*.h' -o -name '*.inc' \) -newer $O/$f.o)" ]; then
    ( aarch64-none-elf-g++ $F -c $f.cpp -o $O/$f.o || { rm -f $O/$f.o; echo "FAILED $f"; } ) &
  fi
done
wait
for f in galaxy host host_data battle battle_fx brain scene render ui sound game heap_nx main_nx; do [ -f $O/$f.o ] || fail=1; done
[ $fail = 0 ] || exit 1
aarch64-none-elf-g++ -specs=$DEVKITPRO/libnx/switch.specs -g $ARCH -Wl,--gc-sections -Wl,--wrap=memalign,--wrap=free -Wl,-Map,$O/tavern.map $O/{galaxy,host,host_data,battle,battle_fx,brain,scene,render,ui,sound,game,heap_nx,main_nx}.o -o /tmp/tavern.elf \
  -L$P/lib -L$DEVKITPRO/libnx/lib -lfreetype -lharfbuzz -lfreetype -lpng -lbz2 -lz -lEGL -lglapi -ldrm_nouveau -lnx -lm || exit 1
cp /tmp/tavern.elf $O/tavern.elf
nacptool --create "${TITLE:-OpenTavern}" "${AUTHOR:-OpenTavern}" "0.1.0" $O/tavern.nacp
elf2nro /tmp/tavern.elf $O/tavern.nro --icon=${ICON:-$DEVKITPRO/libnx/default_icon.jpg} --nacp=$O/tavern.nacp || exit 1
ls -l $O/tavern.nro
