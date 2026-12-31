#!/usr/bin/env bash
# Everything that changed, side by side, then the APK.   tools/all.sh [install]   logs in .cache/logs/build-*.log
set -uo pipefail
cd "$(dirname "$0")/.." || exit; mkdir -p .cache/logs; bad=0; declare -A p
for t in "box64 --keep" shim native; do n=${t%% *}; a=${t#"$n"}; "tools/build-$n.sh" $a > ".cache/logs/build-$n.log" 2>&1 & p[$n]=$!; done
for n in "${!p[@]}"; do wait "${p[$n]}" || { echo "$n failed:"; grep -E "error|warning" ".cache/logs/build-$n.log" | head -15; bad=1; }; done
[ $bad = 0 ] || exit 1
tools/apk.sh | tail -3 && { [ "${1:-}" != install ] || tools/phone.sh install | tail -1; }
