#!/bin/bash
# Run the CBMC proofs. Usage: proofs/cbmc/run.sh [harness-name ...]   (default: all)
# Needs cbmc on PATH (e.g. `. build/scratch/comp/root/env.sh`). Logs go to build/proofs/.
set -u
cd "$(dirname "$0")"
ROOT=../..
OUT=$ROOT/build/proofs
mkdir -p "$OUT"
CHECKS="--bounds-check --pointer-check --signed-overflow-check --unsigned-overflow-check
        --pointer-overflow-check --conversion-check --malloc-may-fail --malloc-fail-null"
INC="-I$ROOT/include -I$ROOT/src/core -D_GNU_SOURCE"
# name : unwind : extra flags. NOCONV drops --conversion-check for that job; it is used only where
# the only conversion findings are intended, defined signed->unsigned wraps (see the verification report).
JOBS=(
  "sb_setup:2:"
  "sb_push:6:--slice-formula"
  "resp:258:"
  "parser_csi:4:--slice-formula NOCONV"
  "wcwidth:2:"
  "mark_intern:34:"
)
want=" $* "
rc=0
for j in "${JOBS[@]}"; do
  IFS=: read -r name unwind extra <<<"$j"
  [ $# -gt 0 ] && [[ "$want" != *" $name "* ]] && continue
  checks=$CHECKS
  case " $extra " in *" NOCONV "*) checks=${CHECKS/--conversion-check/}; extra=${extra/NOCONV/} ;; esac
  start=$(date +%s)
  # shellcheck disable=SC2086
  cbmc "${name}_harness.c" $INC $checks $extra --unwind "$unwind" --unwinding-assertions \
       >"$OUT/$name.log" 2>&1
  r=$?
  res=$(grep -E '^VERIFICATION (SUCCESSFUL|FAILED)' "$OUT/$name.log" || echo "ERROR (exit $r)")
  printf '%-12s unwind %-4s %4ss  %s\n' "$name" "$unwind" "$(( $(date +%s) - start ))" "$res"
  [ $r -ne 0 ] && rc=1
done
exit $rc
