#!/bin/sh
# cs.sh <hash> [maxsites] : show argument setup before each reference call to the native
S="C:/Users/caiop/AppData/Local/Temp/claude/s/648846577451/scratchpad/re"
for site in $(awk -F'\t' -v h="$1" '$1==h{print $5}' $S/sites.tsv | head -${2:-2}); do
 L=$(grep -n -m1 "^ *$site:" $S/dll.asm | cut -d: -f1); echo "-- $site"
 sed -n "$((L-18)),$((L))p" $S/dll.asm | grep -E "mov +(e?dx|dl|r8d?),|xor +edx|movss|movaps +xmm[123]|xorps|call +0x18023(87|86|83|89)" | sed 's/^ *//' | cut -c1-70
done
