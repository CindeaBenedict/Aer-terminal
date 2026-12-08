#!/bin/zsh -f
# usage: cmp.sh FILE RESULT ; times cat FILE inside the terminal it runs in
zmodload zsh/datetime
t0=$EPOCHREALTIME; cat "$1"; t1=$EPOCHREALTIME
printf "%d\n" $(( (t1 - t0) * 1e9 )) > "$2"
