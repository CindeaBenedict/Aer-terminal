#!/bin/zsh
# usage: klab.sh variant seed -> appends key->commit line
S=/tmp/claude-501/s/293727576448/scratchpad
AER_TRACE_STARTUP=1 $S/bin/$1.app/Contents/MacOS/aer -e /bin/sh -c 'stty raw -echo; exec cat' 2>$S/kl-$1-$2.log &
p=$!; sleep 1.5
osascript -e "tell application \"System Events\" to set frontmost of (first process whose unix id is $p) to true" >/dev/null 2>&1; sleep 0.4
$S/keys 300 $2
sleep 0.5; kill -TERM $p; wait $p 2>/dev/null
grep "key->commit" $S/kl-$1-$2.log | sed "s/^/$1 seed=$2 /"
