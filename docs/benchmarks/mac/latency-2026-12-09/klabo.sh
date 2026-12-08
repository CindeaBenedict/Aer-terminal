#!/bin/zsh
# usage: klabo.sh variant seed [poster]: launches through LaunchServices (nice 0, like a user)
S=/tmp/claude-501/s/293727576448/scratchpad; P=${3:-keysh}
rm -f $S/ets-$1-$2.txt
open -n $S/bin/$1.app --stderr $S/kl-$1-$2.log --env AER_TRACE_STARTUP=1 --env AER_DIAG=1 --args -e $S/echots $S/ets-$1-$2.txt
sleep 2; p=$(pgrep -f "bin/$1.app/Contents/MacOS/aer" | tail -1)
osascript -e "tell application \"System Events\" to set frontmost of (first process whose unix id is $p) to true" >/dev/null 2>&1; sleep 0.4
$S/$P 300 $2; sleep 0.5; kill -TERM $p; sleep 0.5
grep "key->commit" $S/kl-$1-$2.log | sed "s/^/$1 seed=$2 /"
