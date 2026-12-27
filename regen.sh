#!/usr/bin/env bash
# Call of Duty 3 (USA, Europe): default.xbe -> C, in src/recomp/gen. Usage: ./regen.sh [--disasm]
set -euo pipefail
H="$(cd "$(dirname "$0")" && pwd)"; X="$H/game_files/default.xbe"; O="$H/build/xr"; C="$H/config"; PY="${PYTHON:-python3}"
mkdir -p "$O" "$H/src/recomp/gen"; cd "$H/xboxrecomp"
SEEDS=(); [ -f "$C/seed_functions.json" ] && SEEDS=(--seed-functions "$C/seed_functions.json")
SPIN=(); [ -f "$C/spin_waits.json" ] && SPIN=(--spin-waits "$C/spin_waits.json")
if [ "${1:-}" = --disasm ] || [ ! -f "$O/disasm/functions.json" ]; then
  "$PY" -m tools.xbe_parser "$X" --json "$O/analysis.json" --quiet
  "$PY" -m tools.disasm "$X" --analysis-json "$O/analysis.json" "${SEEDS[@]}" -o "$O/disasm" -v > "$O/disasm.log" 2>&1
fi
"$PY" -m tools.func_id "$X" --functions "$O/disasm/functions.json" --strings "$O/disasm/strings.json" --xrefs "$O/disasm/xrefs.json" -o "$O/func_id" | tail -n 1
"$PY" -m tools.abi_analysis "$X" --functions "$O/disasm/functions.json" --identified "$O/func_id/identified_functions.json" --output-dir "$O/abi" | tail -n 1
"$PY" -m tools.recomp "$X" --all --split 250 --disasm-dir "$O/disasm" --func-id-dir "$O/func_id" --abi-dir "$O/abi" \
  --exclude-manual "$H/src/recomp_manual.c" "${SPIN[@]}" --gen-dir "$H/src/recomp/gen" -o "$O/recomp" > "$O/recomp.log" 2>&1 || { tail -n 25 "$O/recomp.log"; exit 1; }
grep -aE "unresolved|functions \(|Complete" "$O/recomp.log" || true
# Data read as code: "mov cr1, ..." has no C form.
grep -lE '\b[cd]r[0-7]\b' "$H/src/recomp/gen"/recomp_0[0-9][0-9][0-9].c | xargs -r sed -i 's#^\(    .*\b\)\([cd]r[0-7]\)\b\(.*\)$#    RECOMP_UNIMPL("mov \2", 0u); /* data read as code */#'
# The two found by hand (src/recomp_manual.c) are not to be stubbed as well.
sed -i '/^void sub_00019870(void)\|^void sub_004139F2(void)/d' "$H/src/recomp/gen/recomp_stubs_unresolved.c"
# Com_Frame's busy wait sleeps (com_frame_wait in src/recomp_manual.c).
F=$(grep -l 'goto loc_0005C0F4; /\* jl' "$H/src/recomp/gen"/recomp_0*.c)
sed -i 's#^    if (CMP_L(_fas, _fbs)) goto loc_0005C0F4;.*#    { int com_frame_wait(uint32_t, uint32_t); if (com_frame_wait(esi, edi)) goto loc_0005C0F4; }#' "$F"
# Functions found after the last full run.
[ -f "$C/extra_functions.json" ] && "$PY" "$C/extra_functions.py" "$X" "$O" "$C/extra_functions.json" "$H/src/recomp/gen/recomp_extra.c"
