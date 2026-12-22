#!/bin/sh
# clean disassembly: addr  mnemonic operands
sh "$(dirname "$0")/dis.sh" "$1" "${2:-80}" | awk -F'\t' 'NF>=3{gsub(/^ +/,"",$1); print $1" "$3} NF<3{print}'
