#!/bin/sh
# sig.sh hash... : one-line arg/ret summary per native handler
S="C:/Users/caiop/AppData/Local/Temp/claude/s/648846577451/scratchpad"
for h in "$@"; do
 R=$(grep -i "^0*$(echo $h|sed 's/^0*//')	" $S/re/natives.tsv | cut -f2); [ -z "$R" ] && { echo "$h: none"; continue; }
 A=$((0x140000000 + 0x$R))
 objdump -d -M intel --no-show-raw-insn --start-address=$A --stop-address=$((A+0xc0)) "D:/Games/Grand Theft Auto VI/game/game_scarlett_master.exe" | tail -n +8 | sed '/movabs/,$d' | awk -v h=$h '
  /PTR \[rsi\]$/ && /mov +r/ {split($0,a,"mov    "); split(a[2],b,","); ar=b[1]}
  /PTR \[rsi\+0x8\]$/ {split($0,a,"mov    "); split(a[2],b,","); rr=b[1]}
  { if (ar!="" && index($0,"["ar"]")||index($0,"["ar"+")) { x=$0; sub(/^[^:]*:\t/,"",x); gsub(/  +/," ",x); if (index(x,"["rr) == 0 || rr=="") args=args" | "x } 
    if (rr!="" && (index($0,"["rr"]")||index($0,"["rr"+")) && $0 !~ /PTR \[rsi/) { x=$0; sub(/^[^:]*:\t/,"",x); gsub(/  +/," ",x); ret=ret" | "x } 
    if ($0 ~ /call +0x/) { c++; if (c==2) {x=$0; sub(/^.*call +/,"",x); first=x} } }
  END { print h": ARGS" args "  RET" ret "  inner " first }' | cut -c1-260
done
