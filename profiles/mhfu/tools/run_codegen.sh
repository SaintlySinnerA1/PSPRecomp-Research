#!/usr/bin/env bash
# Runs psp_recomp for every job in <work>/jobs.tsv (from prepare_recomp.js).
# Usage: run_codegen.sh <psp_recomp.exe> <BOOT.BIN> <work dir> <generated dir> [name-filter-regex]
set -euo pipefail
RECOMP=$1 BOOT=$2 WORK=$3 GEN=$4 FILTER=${5:-.}
n=0
while IFS=$'\t' read -r name elf lo hi seeds out prefix; do
  [[ $name == name ]] && continue
  [[ $name =~ $FILTER ]] || continue
  args=("$elf" --auto "$GEN/$out" 0x08804000 --code-range "${lo#0x}:${hi#0x}" --seeds "$seeds")
  [[ -n $prefix ]] && args+=(--prefix "$prefix" --context "$BOOT")
  "$RECOMP" "${args[@]}" > "$WORK/codegen_$name.log" 2>&1 || { echo "FAILED: $name (see $WORK/codegen_$name.log)"; exit 1; }
  n=$((n + 1))
done < "$WORK/jobs.tsv"
echo "codegen ok: $n images -> $GEN"
