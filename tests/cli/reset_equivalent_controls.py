"""Whole-word equivalence must not hide independent control/data readers."""
import json
from pathlib import Path
import subprocess
import sys
from reset_stage_controls import verilog, vhdl


def run(exe, work):
    work.mkdir(parents=True, exist_ok=True)
    cases = []
    for language, generate, suffix in [('verilog', verilog, 'v'), ('vhdl', vhdl, 'vhd')]:
        for depth, tap in [(2, 2), (3, 2), (3, 3)]:
            for asserted in (0, 1):
                for width in (1, 3, 128):
                    for kind in ['direct','equivalent','composite','independent','opposite','partial','reader','foreign']:
                        if width == 128 and not (language == 'verilog' and depth == 2 and tap == 2 and asserted == 0 and kind in ('equivalent','partial')):
                            continue
                        if kind == 'partial' and width == 1:
                            continue
                        name = f'{language}_{depth}_{tap}_{asserted}_{width}_{kind}'
                        folder = work / name
                        folder.mkdir(exist_ok=True)
                        text = generate(depth, tap, asserted, 'normal' if kind == 'direct' else 'release', width)
                        if kind != 'direct':
                            old = str(1-asserted) + str(asserted)*(width-1)
                            new = str(1-asserted)*width
                            if language == 'verilog':
                                text = text.replace(f"s{tap}<={width}'b{old};",f"s{tap}<={width}'b{new};",1)
                            else:
                                text = text.replace(f's{tap}<="{old}";',f's{tap}<="{new}";',1)
                        source = f's{tap-1}'
                        # Equality to the released word implies every bit, while
                        # a selector of just one bit cannot justify sibling bits.
                        if language == 'verilog':
                            guard = f"({source}=={width}'b" + str(1-asserted)*width + ')'
                            if kind == 'composite': guard = f'({guard} & ctrl)'
                            if kind == 'opposite': guard = f'!{guard}'
                            if kind == 'partial': guard = ('!' if asserted else '') + source + '[0]'
                            if kind not in ('direct','independent'):
                                text = text.replace('always @',f'wire control_guard={guard};always @',1).replace('if(ctrl)','if(control_guard)')
                            if kind == 'reader':
                                text = text.replace('output [','output early,output [',1).replace('endmodule',f'assign early=s1[{width-1}];endmodule')
                            if kind == 'foreign':
                                text = text.replace('input clk,','input clk,clk_c,',1).replace('output [','output reg foreign_q,output [',1).replace('endmodule',f'always @(posedge clk_c)foreign_q<=s1[{width-1}];endmodule')
                        else:
                            guard = source+'="'+str(1-asserted)*width+'"'
                            if kind == 'composite': guard = f"({guard}) and ctrl='1'"
                            if kind == 'opposite': guard = f'not ({guard})'
                            if kind == 'partial': guard = f"{source}(0)='{1-asserted}'"
                            if kind not in ('direct','independent'):
                                text = text.replace(';begin\n',f";signal control_guard:std_logic;begin\ncontrol_guard<='1' when {guard} else '0';\n",1).replace("if ctrl='1'","if control_guard='1'")
                            if kind == 'reader':
                                text = text.replace('y:out','early:out std_logic;y:out',1).replace(f'y<=s{depth};end;',f'early<=s1({width-1});y<=s{depth};end;')
                            if kind == 'foreign':
                                text = text.replace('clk,rst_n,ctrl:in','clk,clk_c,rst_n,ctrl:in',1).replace('y:out','foreign_q:out std_logic;y:out',1).replace(f'y<=s{depth};end;',f'process(clk_c)begin if rising_edge(clk_c)then foreign_q<=s1({width-1});end if;end process;y<=s{depth};end;')
                        (folder/f'top.{suffix}').write_text(text)
                        sdc = 'create_clock -name B -period 13 [get_ports clk]\nset_input_delay -clock B 0 [get_ports ctrl]\n'
                        if kind == 'foreign':
                            sdc += 'create_clock -name C -period 17 [get_ports clk_c]\nset_clock_groups -asynchronous -group B -group C\n'
                        (folder/'clocks.sdc').write_text(sdc)
                        project = folder/'project.ocdc.json'
                        project.write_text(json.dumps(dict(format='opencdc-project',version=1,top='top',sources=[f'top.{suffix}'],constraints=['clocks.sdc'])))
                        expected = 0 if kind in ('direct','equivalent','composite') else 3
                        for strict in (False,True):
                            report = folder/('strict.json' if strict else 'ordinary.json')
                            p = subprocess.run([str(exe),'analyze',str(project),'--quiet','--json',str(report)]+(['--require-clean'] if strict else []),capture_output=True,text=True,timeout=30)
                            assert p.returncode == expected, (name,strict,p.returncode,p.stdout,p.stderr)
                            data = json.loads(report.read_text())
                            roots = [p for p in data['cdc']['paths'] if p['sourceRegister']=='top.rst_n']
                            assert len(roots)==1 and roots[0]['synchronizerStages']==depth,(name,roots)
                            if kind in ('equivalent','composite'):
                                root = roots[0]
                                assert root['status']=='safe'
                                assert any('excluding equivalent next-stage synchronous controls' in c['text'] for c in root['conditions'])
                                assert any('equivalent to the next stage' in note for note in root['notes'])
                            if strict:
                                assert data['acceptance']['policyVersion']==291
                                assert data['acceptance']['passed']==(expected==0)
                        cases.append(dict(name=name,expected=expected))
    (work/'verified.json').write_text(json.dumps(dict(projects=len(cases),runs=len(cases)*2,cases=cases),indent=2)+'\n')
    print(f'Verified {len(cases)} equivalent-control projects and {len(cases)*2} ordinary/strict exits')


if __name__ == '__main__':
    run(Path(sys.argv[1]),Path(sys.argv[2]))
