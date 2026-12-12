#!/usr/bin/env bash
# Analyze the original Cam2DVI FIFO with its registered read output.
# Usage: gowin-fifo-registered.sh <bin-dir> <work-dir> [existing-pinned-checkout]
set -euo pipefail
BIN=$(cd "$1" && pwd)
mkdir -p "$2"
WORK=$(cd "$2" && pwd)
PIN=d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16
FIFO=cam2hdmi_alt/cam2dvi/src/fifo_top
if [ "$#" -ge 3 ]; then
    REPO=$(cd "$3" && pwd)
else
    REPO="$WORK/TangMega-138KPro-example"
    if [ ! -d "$REPO/.git" ]; then
        git init -q "$REPO"
        git -C "$REPO" remote add origin https://github.com/sipeed/TangMega-138KPro-example
    fi
    git -C "$REPO" sparse-checkout set "$FIFO"
    git -C "$REPO" fetch -q --depth 1 --filter=blob:none origin "$PIN"
    git -C "$REPO" checkout -q --detach FETCH_HEAD
fi
[ "$(git -C "$REPO" rev-parse HEAD)" = "$PIN" ] || { echo 'Unexpected Cam2DVI source revision' >&2; exit 1; }
git -C "$REPO" diff --quiet HEAD -- "$FIFO"

cat > "$WORK/top.v" <<'RTL'
module top(input write_clk, read_clk, reset, input [15:0] data, input write_en, read_en,
           output reg [15:0] observed_data, output reg [12:0] observed_count);
wire [15:0] fifo_data;
wire [12:0] count;
video_fifo fifo(.Data(data), .Reset(reset), .WrClk(write_clk), .RdClk(read_clk),
                .WrEn(write_en), .RdEn(read_en), .Rnum(count), .Q(fifo_data), .Empty(), .Full());
always @(posedge write_clk) begin
    observed_data <= fifo_data;
    observed_count <= count;
end
endmodule
RTL
cat > "$WORK/clocks.sdc" <<'SDC'
create_clock -name write_clk -period 10 [get_ports write_clk]
create_clock -name read_clk -period 15 [get_ports read_clk]
set_clock_groups -asynchronous -group write_clk -group read_clk
set_input_delay -clock write_clk 0 [get_ports {data[*] write_en}]
set_input_delay -clock read_clk 0 [get_ports read_en]
SDC
python3 - "$WORK" "$REPO/$FIFO/video_fifo.v" <<'PY'
import json
import sys
from pathlib import Path

work, fifo = map(Path, sys.argv[1:])
project = {'format': 'opencdc-project', 'version': 1, 'top': 'top',
           'sources': ['top.v', str(fifo)], 'constraints': ['clocks.sdc'],
           'options': {'gowinPrimitives': True}}
(work / 'registered.ocdc.json').write_text(json.dumps(project))
PY
code=0
"$BIN/opencdc" analyze "$WORK/registered.ocdc.json" --require-clean --json "$WORK/result.json" > "$WORK/analysis.log" 2>&1 || code=$?
[ "$code" -eq 3 ] || { cat "$WORK/analysis.log"; exit 1; }
python3 - "$WORK/result.json" <<'PY'
import json
import sys
from pathlib import Path

r = json.loads(Path(sys.argv[1]).read_text())
assert r['cdcAnalysisAvailable'], 'FIFO analysis unavailable'
assert not [d for d in r['diagnostics'] if d['severity'] in ('warning', 'error')], 'Unexpected FIFO diagnostic'
assert any(d['code'] == 'FE-GOWIN-IP-MODEL' and 'depth 4096' in d['message'] for d in r['diagnostics'])
paths = r['cdc']['paths']
for source, destination, width in [('oc_registered_q', 'observed_data', 16),
                                   ('oc_status_Rnum', 'observed_count', 13)]:
    matched = [p for p in paths if p['sourceRegister'] == 'top.fifo.' + source
               and p['destinationRegister'] == 'top.' + destination]
    assert len(matched) == 1, (source, matched)
    p = matched[0]
    assert (p['sourceClock'], p['destinationClock'], p['width']) == ('read_clk', 'write_clk', width), p
    assert p['status'] == 'violation', p
assert any(p['sourceRegister'] == 'top.fifo.oc_mem' and p['destinationRegister'] == 'top.fifo.oc_rdata'
           and p['synchronizerType'] == 'async-fifo' for p in paths), 'Expected internal FIFO read crossing'
assert not r['acceptance']['passed']
print('ok   Gowin registered FIFO: 16-bit Q and 13-bit Rnum in the read clock domain')
PY
