#!/usr/bin/env bash
# Usage: run.sh <opencdc-bin-dir> <gowin-fifo-registered-work-dir> <simulation-dir>
# The source work directory is produced by tools/ci/gowin-fifo-registered.sh.
set -euo pipefail
FIXTURE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
BIN=$(cd "$1" && pwd)
SOURCE=$(cd "$2" && pwd)
mkdir -p "$3"
SIM=$(cd "$3" && pwd)

python3 - "$BIN/opencdc" "$SOURCE" "$SIM" <<'PY'
import json
import shutil
import subprocess
import sys
from pathlib import Path

cli, source, sim = map(Path, sys.argv[1:])

def model(report):
    result = json.loads(report.read_text())
    matches = [d for d in result['elaboration']['definitions'] if d['name'] == 'video_fifo']
    assert len(matches) == 1
    return Path(matches[0]['location']['file']).read_text()

project = json.loads((source / 'registered.ocdc.json').read_text())
original = Path(project['sources'][1])
ipc = original.with_suffix('.ipc').read_text()
assert 'OUTPUT_REG=true' in ipc and ipc.count('RDEN_CTRL=true') == 1
variant = sim / 'without-rden'
variant.mkdir(exist_ok=True)
shutil.copyfile(original, variant / 'video_fifo.v')
(variant / 'video_fifo.ipc').write_text(ipc.replace('RDEN_CTRL=true', 'RDEN_CTRL=false'))
for name in ('top.v', 'clocks.sdc'):
    shutil.copyfile(source / name, variant / name)
project['sources'][1] = 'video_fifo.v'
config = variant / 'registered.ocdc.json'
config.write_text(json.dumps(project))
report = variant / 'result.json'
with (variant / 'analysis.log').open('w') as log:
    run = subprocess.run([cli, 'analyze', config, '--require-clean', '--json', report],
                         stdout=log, stderr=subprocess.STDOUT)
assert run.returncode == 3, (run.returncode, variant / 'analysis.log')
(sim / 'controlled.v').write_text(model(source / 'result.json'))
ungated = model(report)
assert ungated.count('module video_fifo (') == 1
(sim / 'ungated.v').write_text(ungated.replace('module video_fifo (', 'module video_fifo_ungated ('))
PY
"${IVERILOG:-iverilog}" -g2012 -s registered_read_tb -o "$SIM/registered_read.vvp" \
    "$SIM/controlled.v" "$SIM/ungated.v" "$FIXTURE/registered_read_tb.v"
"${VVP:-vvp}" "$SIM/registered_read.vvp"
