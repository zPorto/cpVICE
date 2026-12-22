#!/bin/sh
# usage: dis.sh <hexaddr> [lines]
A=$(printf "%x" 0x$1); N=${2:-80}
F="C:/Users/caiop/AppData/Local/Temp/claude/s/648846577451/scratchpad/re/dll.asm"
L=$(grep -n -m1 "^ *$A:" "$F" | cut -d: -f1)
[ -z "$L" ] && { echo "addr not found"; exit 1; }
sed -n "${L},$((L+N-1))p" "$F"
