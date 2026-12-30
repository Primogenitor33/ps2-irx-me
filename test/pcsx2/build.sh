#!/bin/bash
# build.sh [game id]: makes build/<id>/pcsx2/<scenario>/game.elf, real PS2 programs
# that stand in for the game. Run "make test GAME=<id>" first. A trailing word gives them the game's CRC, so PCSX2
# applies the shipped pnach.
set -e
cd "$(dirname "$0")"; G=${1:-p3fes}; T=../../games/$G/test; GEN=../../build/$G/gen; B=../../build/$G/pcsx2; mkdir -p $B
CRC=$(sed -n "s/^GAME_CRC := //p" $GEN/game.mk)
CC=mips64r5900el-ps2-elf-gcc
C="-march=r5900 -O2 -G0 -D_EE -I$PS2SDK/ee/include -I$PS2SDK/common/include -I$GEN -I$T -I.. -w"
python3 - ../../build/$G/test/game.ld <<'P' > $B/link.ld
import re,os,sys
base=open(os.environ['PS2SDK']+'/ee/startup/linkfile').read()
fixed='\n'.join(re.sub(r'\}$','} :text',l) for l in open(sys.argv[1]).read().splitlines() if re.match(r'\t\.(g|t\d)',l))
print(base.replace('.text 0x00100000:',fixed+'\n\t.text 0x00790000:').replace('PROVIDE(_end','(_end'))
P
$CC $C -c impl.c -o $B/impl.o; $CC $C -c kept.S -o $B/kept.o; $CC $C -c ../mid.S -o $B/mid.o; $CC $C -c real.S -o $B/real.o
for f in ../scenario_*.c $T/scenario_*.c; do
	s=$(basename $f .c); s=${s#scenario_}
	mkdir -p $B/$s
	# game code uses the EABI calling convention; the libraries are n32
	$CC -std=gnu11 -mabi=eabi -mlong32 -march=r5900 -O2 -G0 -mno-abicalls -fno-pic -ffreestanding -fno-builtin -w -I../../include -I$GEN -I$T -I.. -S $f -o - | grep -vE '\.section\s+\.mdebug|\.previous|\.gnu_attribute|\.module' > $B/$s.s
	$CC $C -c $B/$s.s -o $B/$s.o
	$CC -march=r5900 -G0 -T$B/link.ld -L$PS2SDK/ee/lib -Wl,-zmax-page-size=128 -o $B/$s/raw.elf $B/real.o $B/kept.o $B/mid.o $B/impl.o $B/$s.o -ldebug
	mips64r5900el-ps2-elf-strip $B/$s/raw.elf
	python3 - $B/$s $CRC <<'P'
import sys,struct
d=open(sys.argv[1]+'/raw.elf','rb').read(); d+=b'\0'*(-len(d)%4); c=0
for w in struct.unpack(f'<{len(d)//4}I',d): c^=w
open(sys.argv[1]+'/game.elf','wb').write(d+struct.pack('<I',c^int(sys.argv[2],16)))
P
	rm $B/$s/raw.elf
done
