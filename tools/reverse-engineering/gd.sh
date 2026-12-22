#!/bin/sh
# usage: gd.sh <rva hex> [bytes]  -> disassemble game code at image RVA
S="C:/Users/caiop/AppData/Local/Temp/claude/s/648846577451/scratchpad"
VA=$(printf "%x" $((0x140000000 + 0x$1))); N=${2:-200}
objdump -d -M intel --no-show-raw-insn --start-address=0x$VA --stop-address=$(printf "0x%x" $((0x$VA + N))) "D:/Games/Grand Theft Auto VI/game/game_scarlett_master.exe" | tail -n +8 | sed 's/  */ /g'
