#!/usr/bin/env bash
# Analyze the original Arria V RX wrapper from a fixed public source revision.
# Only an integration harness is generated; upstream RTL is not modified/copied.
# Usage: intel-rx-corpus.sh <bin-dir> <work-dir> [existing-pinned-checkout]
set -euo pipefail
BIN=$(cd "$1" && pwd)
mkdir -p "$2"
WORK=$(cd "$2" && pwd)
PIN=2c777220ab53227404901dbd30660f15436917ef
if [ "$#" -ge 3 ]; then
    REPO=$(cd "$3" && pwd)
else
    REPO="$WORK/nexo-wib"
    if [ ! -d "$REPO/.git" ]; then
        git init -q "$REPO"
        git -C "$REPO" remote add origin https://github.com/eraguzin-bnl/nEXO-WIB_Emulator
    fi
    git -C "$REPO" fetch -q --depth 1 --filter=blob:none origin "$PIN"
    git -C "$REPO" checkout -q FETCH_HEAD
fi
[ "$(git -C "$REPO" rev-parse HEAD)" = "$PIN" ] || { echo 'Unexpected RX source revision' >&2; exit 1; }
cat > "$WORK/top.v" <<'RTL'
module top(input refclk, input [3:0] serial, output reg [63:0] q);
wire [3:0] recovered;
wire [63:0] data;
GXB_RX phy(.rx_analogreset(4'b0), .rx_digitalreset(4'b0), .rx_cdr_refclk(refclk),
.rx_serial_data(serial), .rx_std_coreclkin(recovered), .rx_std_clkout(recovered), .rx_parallel_data(data));
always @(posedge refclk) q <= data;
endmodule
RTL
printf 'create_clock -name refclk -period 15.625 [get_ports refclk]\n' > "$WORK/ref.sdc"
python3 - "$WORK" "$REPO" <<'PY'
import json, sys
from pathlib import Path
work, repo = map(Path, sys.argv[1:])
p = {'format':'opencdc-project', 'version':1, 'top':'top',
     'sources':[str(work/'top.v'), str(repo/'GXB_RX.vhd')], 'constraints':[str(work/'ref.sdc')]}
(work/'rx.ocdc.json').write_text(json.dumps(p))
PY
code=0
"$BIN/opencdc" analyze "$WORK/rx.ocdc.json" --json "$WORK/result.json" > "$WORK/analysis.log" 2>&1 || code=$?
[ "$code" -eq 0 ] || [ "$code" -eq 3 ] || { cat "$WORK/analysis.log"; exit "$code"; }
python3 - "$WORK/result.json" <<'PY'
import json, sys
from pathlib import Path
r = json.loads(Path(sys.argv[1]).read_text())
assert r['cdcAnalysisAvailable'], 'RX analysis unavailable'
assert not [d for d in r['diagnostics'] if d['severity'] in ('warning','error')], 'Unexpected RX diagnostic'
paths = r['cdc']['paths']
assert len(paths) == 4 and r['cdc']['stats']['unknownRelation'] == 4, 'Four independent recovered domains required'
assert len({p['sourceClock'] for p in paths}) == 4, 'RX channels incorrectly merged'
# GXB_RX packs data bytes at bits 0..7 and 32..39 of each 64-bit PCS word.
# The report width is their source-bit hull, not the 16-bit payload population.
assert all(p['destinationClock'] == 'refclk' and p['width'] == 40 for p in paths), 'Wrong RX packing/domain'
assert r['cdc']['stats']['synchronized'] == 0, 'RX data must not be presumed synchronized to reference'
print('ok   Intel Arria V RX: four independent 16-bit channel crossings into reference domain')
PY
