#!/bin/sh
# Every string capability of the compiled aer entry (except keys, which describe input) is
# expanded with tput and fed to the core; any unsupported sequence fails the test.
# Usage: check.sh PROBE TERMINFO_SRC WORKDIR
set -u
probe=$1 src=$2 work=$3
command -v tic >/dev/null && command -v tput >/dev/null && command -v infocmp >/dev/null || { echo "skip: ncurses tools missing"; exit 77; }
mkdir -p "$work" && tic -x -o "$work" "$src" || exit 1
export TERMINFO="$work"
fail=0 n=0
for cap in $(infocmp -x -1 -A "$work" aer | sed -n 's/^\t\([A-Za-z0-9]*\)=.*/\1/p'); do
  case $cap in k*|u6|u8|PS|PE|xm) continue ;; esac # input/report formats, not output
  case $cap in
    Ms) out=$(tput -T aer Ms c aGk= 2>/dev/null) ;;
    tsl) out="$(tput -T aer tsl)title$(tput -T aer fsl)" ;;
    fsl) continue ;;
    *) out=$(tput -T aer "$cap" 1 2 3 4 5 6 7 8 9 2>/dev/null || tput -T aer "$cap" 2>/dev/null) ;;
  esac
  n=$((n + 1))
  printf '%s' "$out" | "$probe" "$cap" || fail=$((fail + 1))
done
echo "terminfo: $n capabilities checked, $fail unsupported"
[ "$n" -gt 50 ] && [ "$fail" -eq 0 ]
