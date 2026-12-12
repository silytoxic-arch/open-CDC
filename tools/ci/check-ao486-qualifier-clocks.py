"""Pinned ao486 paths must not use an unrelated scaler clock as a data qualifier."""
import json
from pathlib import Path
import subprocess
import sys


EXPECTED = [('sys_top.FB_EN', 'sys_top.ascal.Scalaire.off_v', 'data', 'CDC-003'),
 ('sys_top.FB_FMT', 'sys_top.ascal.Scalaire.off_v', 'data', 'CDC-003'),
 ('sys_top.scaler_out', 'sys_top.ascal.o_pev', 'enable', 'CDC-001'),
 ('sys_top.scaler_out', 'sys_top.ascal.o_vss', 'enable', 'CDC-001'),
 ('sys_top.scaler_out', 'sys_top.ascal.o_radl0', 'enable', 'CDC-001'),
 ('sys_top.scaler_out', 'sys_top.ascal.o_radl1', 'enable', 'CDC-001'),
 ('sys_top.scaler_out', 'sys_top.ascal.o_radl2', 'enable', 'CDC-001'),
 ('sys_top.scaler_out', 'sys_top.ascal.o_radl3', 'enable', 'CDC-001'),
 ('sys_top.scaler_out', 'sys_top.ascal.o_vpix_outer', 'enable', 'CDC-001'),
 ('sys_top.scaler_out', 'sys_top.ascal.o_vpix_inner{24+:144}', 'enable', 'CDC-001'),
 ('sys_top.scaler_out', 'sys_top.ascal.o_vpixq_pre', 'enable', 'CDC-001')]
QUALIFIER_CLOCK = "sys_top.emu.pll.pll_inst.altera_pll_i.outclk[4]"
CAPTURE_CLOCK = "sys_top.pll_hdmi.pll_hdmi_inst.altera_pll_i.outclk[0]"


def run(exe, project, work):
    work.mkdir(parents=True, exist_ok=True)
    report = work / "report.json"
    result = subprocess.run([str(exe), "analyze", str(project), "--quiet", "--require-clean", "--json", str(report)],
                            capture_output=True, text=True, timeout=180)
    (work / "run.log").write_text(result.stdout + result.stderr)
    assert result.returncode == 3, (result.returncode, result.stdout, result.stderr)
    document = json.loads(report.read_text())
    paths = document["cdc"]["paths"]
    assert len(paths) == 1579
    relation = next(r for r in document["clockAnalysis"]["relations"]
                    if {r["a"], r["b"]} == {QUALIFIER_CLOCK, CAPTURE_CLOCK})
    assert relation["relation"] == "asynchronous", relation
    records = []
    for source, destination, pin, rule in EXPECTED:
        matches = [p for p in paths if p["sourceRegister"] == source and
                   p["destinationRegister"] == destination and p["pin"] == pin]
        assert len(matches) == 1, (source, destination, len(matches))
        path = matches[0]
        assert path["destinationClock"] == CAPTURE_CLOCK and path["synchronizerType"] == "none", path
        assert path["status"] == "violation" and not path["waived"], path
        assert any(h["rule"] == rule and h["severity"] == "error" and h["waiver"] is None
                   for h in path["ruleHits"]), path
        assert not path["synchronizerRegisters"], path
        records.append(dict(id=path["id"], source=source, destination=destination, pin=pin, rule=rule))
    (work / "verified.json").write_text(json.dumps(dict(paths=len(records), relation=relation, cases=records), indent=2) + "\n")
    print(f"Verified {len(records)} ao486 data/control violations: an unrelated scaler clock cannot qualify HDMI capture")


if __name__ == "__main__":
    run(*(Path(arg) for arg in sys.argv[1:]))
