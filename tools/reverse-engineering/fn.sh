#!/bin/sh
# fn.sh "<string substring>" [maxlines] : natives+strings of functions referencing the string
S="C:/Users/caiop/AppData/Local/Temp/claude/s/648846577451/scratchpad/re"
for F in $(awk -v q="$1" '/^FUNC/{f=$2} index($0,q)&&/ str /{print f}' $S/funcs.txt | sort -u | head -3); do
 echo "== $F"; awk -v f="FUNC $F" '$0==f{p=1;next} /^FUNC/{p=0} p&&/ (native|str|call) /' $S/funcs.txt | sed 's/^  [0-9a-f]* //' | cut -c1-110 | head -${2:-40}
done
