#!/usr/bin/env bash
# Runs psp_recomp for every job in <work>/jobs.tsv (from prepare_recomp.js).
# Usage: run_codegen.sh <psp_recomp.exe> <BOOT.BIN> <work dir> <generated dir> [name-filter-regex]
set -euo pipefail
RECOMP=$1 BOOT=$2 WORK=$3 GEN=$4 FILTER=${5:-.}
n=0
while IFS=$'\t' read -r name elf lo hi seeds out prefix extra; do
  [[ $name == name ]] && continue
  [[ $name =~ $FILTER ]] || continue
  args=("$elf" --auto "$GEN/$out" 0x08804000 --code-range "${lo#0x}:${hi#0x}" --seeds "$seeds")
  [[ $prefix == - ]] && prefix=  # "-" stops IFS=tab from collapsing an empty column
  [[ -n $prefix ]] && args+=(--prefix "$prefix" --context "$BOOT")
  # Extra code ranges (comma-separated 0xLO:0xHI), e.g. main's ctors in .data.
  IFS=',' read -ra ranges <<< "${extra:-}"
  for r in "${ranges[@]}"; do r=${r//0x/}; args+=(--code-range "$r"); done
  "$RECOMP" "${args[@]}" > "$WORK/codegen_$name.log" 2>&1 || { echo "FAILED: $name (see $WORK/codegen_$name.log)"; exit 1; }
  n=$((n + 1))
done < "$WORK/jobs.tsv"
cp "$WORK/overlay_table.inc" "$GEN/overlay_table.inc"
echo "codegen ok: $n images -> $GEN"
