"""Compare complete two/three-stage reset chains with synchronous stage loads."""
import json
from pathlib import Path
import subprocess
import sys


def verilog(depth, tap, asserted, kind, width):
    value = lambda bit: f"{width}'b" + str(bit) * width
    body = f"module top(input clk,rst_n,ctrl,output [{width-1}:0] y);reg [{width-1}:0] "
    body += ",".join(f"s{i}" for i in range(1, depth+1)) + ";\n"
    for i in range(1, depth+1):
        body += f"always @(posedge clk or negedge rst_n)if(!rst_n)s{i}<={value(asserted)};else "
        if i == tap and kind != 'normal':
            # In the packed negative only the highest physical bit bypasses;
            # lower passing bits must not hide it in the representative chain.
            loaded = str(asserted) * width
            if kind in ('release', 'nonbinary'):
                loaded = ('x' if kind == 'nonbinary' else str(1-asserted)) + loaded[1:]
            body += f"if(ctrl)s{i}<={width}'b{loaded};else "
        body += f"s{i}<=" + (value(1-asserted) if i == 1 else f"s{i-1}") + ";\n"
    return body + f"assign y=s{depth};endmodule\n"


def vhdl(depth, tap, asserted, kind, width):
    value = lambda bit: '"' + str(bit) * width + '"'
    body = f"""library ieee;use ieee.std_logic_1164.all;
entity top is port(clk,rst_n,ctrl:in std_logic;y:out std_logic_vector({width-1} downto 0));end;
architecture rtl of top is
signal """ + ",".join(f"s{i}" for i in range(1, depth+1)) + f":std_logic_vector({width-1} downto 0);begin\n"
    for i in range(1, depth+1):
        body += f"process(clk,rst_n)begin if rst_n='0' then s{i}<={value(asserted)};elsif rising_edge(clk) then "
        if i == tap and kind != 'normal':
            loaded = str(asserted) * width
            if kind in ('release', 'nonbinary'):
                loaded = ('X' if kind == 'nonbinary' else str(1-asserted)) + loaded[1:]
            body += f"if ctrl='1' then s{i}<=\"{loaded}\";else "
        body += f"s{i}<=" + (value(1-asserted) if i == 1 else f"s{i-1}") + ";"
        if i == tap and kind != 'normal':
            body += 'end if;'
        body += 'end if;end process;\n'
    return body + f"y<=s{depth};end;\n"


def run(exe, work):
    work.mkdir(parents=True, exist_ok=True)
    cases = []
    for language, generate, suffix in [('verilog', verilog, 'v'), ('vhdl', vhdl, 'vhd')]:
        for depth, tap in [(2, 2), (3, 2), (3, 3)]:
            for asserted in (0, 1):
                for kind in ('normal', 'assert', 'release', 'nonbinary'):
                    for width in (1, 3):
                        name = f'{language}_{depth}_{tap}_{asserted}_{kind}_{width}'
                        folder = work / name
                        folder.mkdir(exist_ok=True)
                        (folder / f'top.{suffix}').write_text(generate(depth, tap, asserted, kind, width))
                        (folder / 'clocks.sdc').write_text('create_clock -name B -period 13 [get_ports clk]\nset_input_delay -clock B 0 [get_ports ctrl]\n')
                        project = folder / 'project.ocdc.json'
                        project.write_text(json.dumps(dict(format='opencdc-project',version=1,top='top',sources=[f'top.{suffix}'],constraints=['clocks.sdc'])))
                        expected = 3 if kind == 'release' else 0
                        for strict in (False, True):
                            report = folder / ('strict.json' if strict else 'ordinary.json')
                            result = subprocess.run([str(exe), 'analyze', str(project), '--quiet', '--json', str(report)] + (['--require-clean'] if strict else []), capture_output=True, text=True, timeout=30)
                            mode_expected = 5 if strict and kind == 'nonbinary' else expected
                            assert result.returncode == mode_expected, (name, strict, result.returncode, result.stdout, result.stderr)
                            data = json.loads(report.read_text())
                            roots = [p for p in data['cdc']['paths'] if p['sourceRegister'] == 'top.rst_n']
                            assert len(roots) == 1, (name, roots)
                            root = roots[0]
                            assert root['synchronizerStages'] == depth, (name, root)
                            assert root['status'] == ('needs-review' if kind == 'nonbinary' else 'violation' if expected else 'safe'), (name, root)
                            loads = [c for c in root['conditions'] if c['text'] == 'synchronous stage loads cannot release reset ahead of the data chain']
                            if kind not in ('normal', 'nonbinary'):
                                assert len(loads) == 1 and loads[0]['satisfied'] == (not expected), (name, loads)
                            if strict:
                                assert data['acceptance']['policyVersion'] == 291
                                assert data['acceptance']['passed'] == (not expected and kind != 'nonbinary')
                        cases.append(dict(name=name, expected=expected))
    (work / 'verified.json').write_text(json.dumps(dict(projects=len(cases), runs=2*len(cases), cases=cases), indent=2)+'\n')
    print(f'Verified {len(cases)} synchronous reset-stage control projects and {len(cases)*2} ordinary/strict exits')


if __name__ == '__main__':
    run(Path(sys.argv[1]), Path(sys.argv[2]))
