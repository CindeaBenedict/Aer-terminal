#!/bin/sh
# Screenshot helper: run aer with scripted input (AER_DEBUG_KEYS) and save its last frame as PNG.
# usage: tools/aer-shot.sh NAME "KEYS" [CROP_W CROP_H]; env: AER (binary), CMD (child command), T (timeout s).
# Output: build/scratch/NAME.png. Use a scratch XDG_CONFIG_HOME when the keys change settings.
mkdir -p build/scratch; X=build/scratch; n=$1; k=$2; cw=${3:-0}; chh=${4:-0}
AER_SCREENSHOT=$X/$n.ppm AER_DEBUG_KEYS="$k" timeout ${T:-5} ${AER:-build/aer-debug-gcc/src/app/aer} -e sh -c "${CMD:-printf '\033]0;FIRST\007'; ls --color=always /usr; sleep 10}"
python3 -I - "$X/$n.ppm" "$X/$n.png" $cw $chh <<'PY'
import sys,zlib,struct
src,dst,cw,chh=sys.argv[1],sys.argv[2],int(sys.argv[3]),int(sys.argv[4])
d=open(src,'rb').read(); h=d.split(b'\n',3); w,hh=map(int,h[1].split()); px=h[3]
cw=cw or w; chh=chh or hh
raw=b''.join(b'\x00'+px[y*w*3:y*w*3+cw*3] for y in range(chh))
def ch(t,b): return struct.pack('>I',len(b))+t+b+struct.pack('>I',zlib.crc32(t+b)&0xffffffff)
open(dst,'wb').write(b'\x89PNG\r\n\x1a\n'+ch(b'IHDR',struct.pack('>IIBBBBB',cw,chh,8,2,0,0,0))+ch(b'IDAT',zlib.compress(raw))+ch(b'IEND',b''))
PY
