#!/bin/sh
# usage: nat.sh <hash> [bytes]  -> disassemble game native handler
S="C:/Users/caiop/AppData/Local/Temp/claude/s/648846577451/scratchpad"
H=$(echo $1 | sed 's/^0x//; s/^0*//')
R=$(grep -i "^0*$H	" $S/re/natives.tsv | cut -f2)
[ -z "$R" ] && { echo "no native $1"; exit 1; }
A=$((0x140000000 + 0x$R)); N=${2:-0x100}
echo "== native $H @ rva $R"
objdump -d -M intel --no-show-raw-insn --start-address=$A --stop-address=$((A + N)) "D:/Games/Grand Theft Auto VI/game/game_scarlett_master.exe" | tail -n +8 | sed '/int3/,$d'
