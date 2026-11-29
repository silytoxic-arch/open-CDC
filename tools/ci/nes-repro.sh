#!/usr/bin/env bash
# Reproduce the fixed NES corpus input on each platform. No expected CDC count
# is guessed here: emit portable statistics/fingerprints for baseline comparison.
# Usage: nes-repro.sh <bin-dir> <output-dir> [existing-pinned-NES-checkout]
set -euo pipefail
BIN=$(cd "$1" && pwd)
mkdir -p "$2"
OUT=$(cd "$2" && pwd)
PIN=49a0a662e244469ca77b2155746a066df704ffae
if [ "$#" -ge 3 ]; then
    NES=$(cd "$3" && pwd)
else
    NES="$OUT/NES_MiSTer"
    if [ ! -d "$NES/.git" ]; then
        git init -q "$NES"
        git -C "$NES" remote add origin https://github.com/MiSTer-devel/NES_MiSTer
        git -C "$NES" sparse-checkout set rtl sys
    fi
    git -C "$NES" fetch -q --depth 1 --filter=blob:none origin "$PIN"
    git -C "$NES" checkout -q FETCH_HEAD
fi
[ "$(git -C "$NES" rev-parse HEAD)" = "$PIN" ] || { echo 'Unexpected NES source revision' >&2; exit 1; }
printf '`define BUILD_DATE "261108"' > "$NES/build_id.v"
code=0
"$BIN/opencdc" analyze "$NES/NES.qpf" -q --json "$OUT/nes.json" --dump-ir "$OUT/nes.ir" > "$OUT/analysis.log" 2>&1 || code=$?
# Exit 3 is the expected rule-violation exit, not an analysis failure.
[ "$code" -eq 0 ] || [ "$code" -eq 3 ] || { cat "$OUT/analysis.log"; exit "$code"; }
python3 - "$OUT/nes.json" "$OUT/summary.json" <<'PY'
import hashlib, json, sys
from pathlib import Path
result = json.loads(Path(sys.argv[1]).read_text())
assert result['cdcAnalysisAvailable'], 'CDC did not run'
assert not any(d['severity'] == 'error' for d in result['diagnostics']), 'HDL/analysis errors'
paths = result['cdc']['paths']
# Path IDs and source locations may depend on traversal and checkout location.
signatures = sorted((p['fingerprint'], p['status'], p['synchronizerStatus']) for p in paths)
summary = {
    'sourceCommit': '49a0a662e244469ca77b2155746a066df704ffae',
    'stats': result['cdc']['stats'],
    'pathVerdictsSha256': hashlib.sha256(json.dumps(signatures, separators=(',', ':')).encode()).hexdigest(),
}
text = json.dumps(summary, indent=2, sort_keys=True)
Path(sys.argv[2]).write_text(text + '\n')
print(text)
PY
