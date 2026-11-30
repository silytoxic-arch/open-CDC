#!/usr/bin/env bash
# Usage: gowin-cam2dvi-netlists.sh <bin-dir> <work-dir> <pinned-checkout>
set -euo pipefail
BIN=$(cd "$1" && pwd)
mkdir -p "$2"
WORK=$(cd "$2" && pwd)
UPSTREAM=$(cd "$3" && pwd)
PIN=d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16
BOARD=cam2hdmi_alt/cam2dvi
[ "$(git -C "$UPSTREAM" rev-parse HEAD)" = "$PIN" ] || { echo 'Unexpected Cam2DVI source revision' >&2; exit 1; }
git -C "$UPSTREAM" diff --quiet HEAD -- "$BOARD"

PROJECT="$UPSTREAM/$BOARD/cam2dvi.gprj"
NETLISTS=(
    --gowin-netlist src/video_frame_buffer/Video_Frame_Buffer_Top.vo
    --gowin-netlist src/ddr3_memory_interface/DDR3MI_400M.vo
)
"$BIN/opencdc" import "$PROJECT" "${NETLISTS[@]}" --force -o "$WORK/cam2dvi-netlists.ocdc.json" > "$WORK/import.log" 2>&1

analyze_board() {
    local report=$1
    shift
    local code=0
    "$BIN/opencdc" analyze "$@" --require-clean --json "$WORK/$report.json" -q > "$WORK/$report.log" 2>&1 || code=$?
    [ "$code" -eq 5 ] || { tail -n 60 "$WORK/$report.log"; exit 1; }
}
analyze_board result "$PROJECT" "${NETLISTS[@]}"
analyze_board reloaded "$WORK/cam2dvi-netlists.ocdc.json"
python3 - "$WORK/result.json" <<'PY'
import json
from pathlib import Path
import sys

path = Path(sys.argv[1])
result = json.loads(path.read_text())
project = json.loads(path.with_name('cam2dvi-netlists.ocdc.json').read_text())
assert project['top'] == 'top' and project['options']['gowinPrimitives']
assert [Path(p).name for p in project['constraints']] == ['TMDS_60HZ.sdc']
names = {Path(p).name for p in project['sources']}
assert {'Video_Frame_Buffer_Top.vo', 'DDR3MI_400M.vo'} <= names
assert not names & {'Video_Frame_Buffer_Top.v', 'DDR3MI_400M.v'}
assert sum(d['code'] == 'PRJ-GPRJ-NETLIST' for d in result['diagnostics']) == 2
reloaded = json.loads(path.with_name('reloaded.json').read_text())
for field in ('elaboration', 'clockAnalysis', 'cdc', 'acceptance'):
    assert result[field] == reloaded[field], field
assert result['cdcAnalysisAvailable'] and result['summary']['errors'] == 0
assert not [d for d in result['diagnostics'] if d['code'] in {'FE-UNKNOWN-MODULE', 'FE-UNRESOLVED-INSTANCE'}]
clock_analysis = result['clockAnalysis']
assert clock_analysis['registersResolved'] == 7006 and clock_analysis['registersUnresolved'] == 0
clocks = {c['name']: c for c in clock_analysis['clocks']}
assert len(clocks) == 20
assert clocks['clk_x1']['periodNs'] == 10.0 and clocks['clk_x1']['master'] == 'mem_clk'
assert clocks['clk_x1']['source'].endswith('fclkdiv .CLKOUT'), clocks['clk_x1']
relations = {frozenset((r['a'], r['b'])): r['relation'] for r in clock_analysis['relations']}
assert relations[frozenset(('mem_clk', 'clk_74_25'))] == 'synchronous'
assert relations[frozenset(('cmos_pclk', 'clk_74_25'))] == 'unknown'
capture = [c for c in clocks.values() if c['name'].endswith('.DQSR90')]
launch = [c for c in clocks.values() if c['name'].endswith('.DQSW270')]
assert {c['master'] for c in capture} == {f'ddr_dqs[{i}]' for i in range(4)} and len(capture) == 4
assert all(c['negedgeRegisters'] and c['posedgeRegisters'] for c in capture)
assert len(launch) == 4 and all(c['master'] == 'mem_clk' for c in launch)
assert any(p['pin'] == 'data' and '.DQSR90' in p['sourceClock'] and p['destinationClock'] == 'clk_x1'
           for p in result['cdc']['paths']), 'Missing DDR receive-data crossing to DMA'
assert sum(d['code'] == 'FE-GOWIN-DDR-TIMING' and d['severity'] == 'warning' for d in result['diagnostics']) == 1
continuation = [d for d in result['diagnostics'] if d['code'] == 'CON-CLOCK-GROUP-CONTINUATION']
assert len(continuation) == 1 and continuation[0]['severity'] == 'warning'
assert continuation[0]['location']['file'].endswith('TMDS_60HZ.sdc') and continuation[0]['location']['line'] == 20
assert not [d for d in result['diagnostics'] if d['code'] == 'CON-GROUP-SINGLE']
blockers = {b['code'] for b in result['acceptance']['blockers']}
assert {'analysis-warnings', 'unknown-clock-crossings', 'unverified-protocol-paths'} <= blockers
assert 'unsupported-rtl' not in blockers and not result['acceptance']['passed']
print('ok   Cam2DVI board: 20 clocks, 7006 resolved registers, four external receive strobes')
PY
