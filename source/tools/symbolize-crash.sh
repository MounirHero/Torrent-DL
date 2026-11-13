#!/usr/bin/env bash
# PS Play v7.8 - traduce gli OFFSET di logs/crash_last.log in funzione + file:riga.
# Uso: tools/symbolize-crash.sh crash_last.log [build/llvm-pie.elf]
# L'ELF deve essere QUELLO della stessa build (non strippato): build/llvm-pie.elf.
set -euo pipefail
log=${1:?uso: $0 crash_last.log [elf]}
elf=${2:-build/llvm-pie.elf}
[[ -f $elf ]] || { echo "ELF non trovato: $elf (serve la build che ha prodotto il crash)" >&2; exit 2; }
tool=$(command -v llvm-addr2line-18 || command -v llvm-addr2line || command -v addr2line || true)
[[ -n $tool ]] || { echo "serve llvm-addr2line o addr2line" >&2; exit 2; }
grep -oE "OFFSET 0x[0-9a-f]+" "$log" | awk '{print $2}' | awk '!seen[$0]++' | while read -r off; do
    printf '%-12s ' "$off"
    "$tool" -f -C -i -e "$elf" "$off" | paste -sd ' ' -
done
