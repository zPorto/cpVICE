#!/bin/sh
# usage: fx.sh <funcva> -> funcs.txt narrative
S="C:/Users/caiop/AppData/Local/Temp/claude/s/648846577451/scratchpad"
awk -v f="FUNC $1" '$0==f{p=1;print;next} p&&/^FUNC /{exit} p' $S/re/funcs.txt
