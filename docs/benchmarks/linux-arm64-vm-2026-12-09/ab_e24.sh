set -e
git config --global --add safe.directory "*"
for n in base cand; do git clone -q /src /w-$n; cd /w-$n; [ $n = cand ] && git apply /x/e24.patch
  cmake -S . -B b -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc >/dev/null && ninja -C b bench_render test_render >/dev/null
  cat > /r_$n.py <<PY
import subprocess,sys,re
o=subprocess.run(["/w-$n/b/src/app/bench_render",sys.argv[1],"300","2.0"],capture_output=True,text=True).stdout
print("MiB/s=%.3f"%(1000/float(re.search(r"warm_ms_per_frame=([0-9.]+)",o).group(1))))
PY
  printf '#!/bin/sh\nexec python3 /r_%s.py "$@"\n' $n > /r_$n.sh; chmod +x /r_$n.sh; cd /; done
/w-cand/b/src/render/test_render
for w in ascii mixed unicode sgr; do printf "$w "; for n in base cand; do /w-$n/b/src/app/bench_render /suite/$w 50 2.0 | grep -o "checksum=[0-9a-f]*" | tr '\n' ' '; done; echo; done
cd /w-cand && python3 -I tools/bench/ab.py /r_base.sh /r_cand.sh /out/ab-e24-linux-arm64.json /suite/ascii /suite/mixed /suite/unicode /suite/sgr --runs 15 2>&1 | tail -5
