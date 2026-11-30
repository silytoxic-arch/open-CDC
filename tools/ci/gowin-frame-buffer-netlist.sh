#!/usr/bin/env bash
# Usage: gowin-frame-buffer-netlist.sh <bin-dir> <work-dir> <pinned-checkout>
set -euo pipefail
BIN=$(cd "$1" && pwd)
mkdir -p "$2"
WORK=$(cd "$2" && pwd)
UPSTREAM=$(cd "$3" && pwd)
PIN=d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16
NETLIST=cam2hdmi_alt/cam2dvi/src/video_frame_buffer/Video_Frame_Buffer_Top.vo
[ "$(git -C "$UPSTREAM" rev-parse HEAD)" = "$PIN" ] || { echo 'Unexpected Cam2DVI source revision' >&2; exit 1; }
git -C "$UPSTREAM" diff --quiet HEAD -- "$NETLIST"

cat > "$WORK/clocks.sdc" <<'SDC'
create_clock -name camera -period 20 [get_ports I_vin0_clk]
create_clock -name dma -period 10 [get_ports I_dma_clk]
create_clock -name video -period 15 [get_ports I_vout0_clk]
set_clock_groups -asynchronous -group camera -group dma -group video
set_input_delay -clock camera 0 [get_ports {I_vin0_de I_vin0_data[*] I_vin0_vs_n}]
set_input_delay -clock video 0 [get_ports {I_vout0_de I_vout0_vs_n}]
set_input_delay -clock dma 0 [get_ports {I_wr_halt I_rd_halt I_cmd_ready I_wr_data_rdy I_rd_data_valid I_rd_data_end I_rd_data[*] I_init_calib_complete}]
SDC
python3 - "$WORK" "$UPSTREAM/$NETLIST" <<'PY'
import json
from pathlib import Path
import sys

work, source = map(Path, sys.argv[1:])
project = {'format': 'opencdc-project', 'version': 1, 'top': 'Video_Frame_Buffer_Top',
           'sources': [str(source)], 'constraints': ['clocks.sdc'],
           'options': {'gowinPrimitives': True}}
(work / 'frame.ocdc.json').write_text(json.dumps(project))
PY
code=0
"$BIN/opencdc" analyze "$WORK/frame.ocdc.json" --require-clean --json "$WORK/result.json" -q > "$WORK/analysis.log" 2>&1 || code=$?
[ "$code" -eq 5 ] || { cat "$WORK/analysis.log"; exit 1; }
python3 - "$WORK/result.json" <<'PY'
import json
from pathlib import Path
import sys

report = json.loads(Path(sys.argv[1]).read_text())
assert report['cdcAnalysisAvailable']
assert report['summary']['errors'] == report['summary']['warnings'] == 0
clocks = report['clockAnalysis']
assert {c['name'] for c in clocks['clocks']} == {'camera', 'dma', 'video'}
assert (clocks['registersResolved'], clocks['registersUnresolved']) == (641, 0)
paths = report['cdc']['paths']
for source, destination, fifo, widths in [('camera', 'dma', 'fifo_write_inst', [2] * 128),
                                          ('dma', 'video', 'fifo_read_inst', [8] * 32)]:
    memory = [p for p in paths if fifo in p['sourceRegister'] and p['sourceRegister'].endswith('.mem')
              and p['destinationRegister'].endswith('.q')]
    assert sorted(p['width'] for p in memory) == widths, (fifo, len(memory))
    assert all((p['sourceClock'], p['destinationClock']) == (source, destination)
               and p['synchronizerType'] == 'qualified-data' for p in memory), fifo
omitted = [d['message'] for d in report['diagnostics'] if d['code'] == 'FE-PRIMITIVE-PORT']
assert len(omitted) == 1 and "port 'GSRI'" in omitted[0], omitted
blockers = {b['code']: b['count'] for b in report['acceptance']['blockers']}
assert blockers['ignored-primitive-ports'] == 1 and blockers['unverified-protocol-paths'] == 160, blockers
assert not report['acceptance']['passed']
print('ok   Cam2DVI frame buffer: camera -> DMA and DMA -> video storage crossings')
PY
