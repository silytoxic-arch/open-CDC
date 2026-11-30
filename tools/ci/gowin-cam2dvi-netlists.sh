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

"$BIN/opencdc" import "$UPSTREAM/$BOARD/cam2dvi.gprj" --force -o "$WORK/imported.ocdc.json" > "$WORK/import.log" 2>&1
python3 - "$WORK" <<'PY'
import json
from pathlib import Path
import sys

work = Path(sys.argv[1])
project = json.loads((work / 'imported.ocdc.json').read_text())
assert project['top'] == 'top' and project['options']['gowinPrimitives']
assert [Path(p).name for p in project['constraints']] == ['TMDS_60HZ.sdc']
replacements = {'Video_Frame_Buffer_Top.v', 'DDR3MI_400M.v'}
for index, path in enumerate(project['sources']):
    source = Path(path)
    if source.name in replacements:
        replacements.remove(source.name)
        candidate = source.with_suffix('.vo')
        assert (work / candidate).is_file(), candidate
        project['sources'][index] = candidate.as_posix()
assert not replacements, replacements
(work / 'cam2dvi-netlists.ocdc.json').write_text(json.dumps(project, indent=2))
PY
code=0
"$BIN/opencdc" analyze "$WORK/cam2dvi-netlists.ocdc.json" --require-clean --json "$WORK/result.json" -q > "$WORK/analysis.log" 2>&1 || code=$?
[ "$code" -eq 5 ] || { tail -n 60 "$WORK/analysis.log"; exit 1; }
python3 - "$WORK/result.json" <<'PY'
import json
from pathlib import Path
import sys

result = json.loads(Path(sys.argv[1]).read_text())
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
