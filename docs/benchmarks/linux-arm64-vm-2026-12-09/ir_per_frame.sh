set -e
git config --global --add safe.directory "*"
for v in base:4b4b45a cand:HEAD; do n=${v%%:*}; c=${v#*:}; git clone -q /src /w-$n; cd /w-$n; git checkout -q $c
  cmake -S . -B b -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc >/dev/null && ninja -C b bench_render >/dev/null; cd /; done
ir() { valgrind --tool=callgrind --callgrind-out-file=/dev/null "$@" 2>&1 | grep -o "refs: *[0-9,]*" | tr -d ', ' | cut -d: -f2; }
printf "%-8s %14s %14s %7s\n" workload base_Ir/frame cand_Ir/frame ratio
for w in ascii mixed unicode sgr; do
  for n in base cand; do a=$(ir /w-$n/b/src/app/bench_render /suite/$w 20 2.0); b=$(ir /w-$n/b/src/app/bench_render /suite/$w 120 2.0); eval "r_$n=$(( (b - a) / 100 ))"; done
  awk -v w=$w -v x=$r_base -v y=$r_cand 'BEGIN{printf "%-8s %14d %14d %7.3f\n", w, x, y, y/x}'
done
