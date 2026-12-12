"""Reset recognition has its own bounded scope; configured minimum stays 1..8."""
import json
from pathlib import Path
import subprocess
import sys


def design(language, form, depth, minimum, kind):
    packed = form == 'packed'
    ref = lambda i: (f's[{i}]' if language == 'verilog' else f's({i})') if packed else f'r{i}'
    tap = min(9, depth)
    early = ref(max(0,minimum-2)) if kind == 'early' else ("1'b0" if language == 'verilog' else "'0'")
    if language == 'verilog':
        text = 'module top(input clk,clk_c,rst_n,ctrl,d,output y,early,output '+('reg' if kind == 'foreign' else 'wire')+' q);\n'
        text += f'reg [{depth-1}:0] s;\n' if packed else 'reg '+','.join(ref(i) for i in range(depth))+';\n'
        if packed and kind != 'load':
            text += f"always @(posedge clk or negedge rst_n)if(!rst_n)s<=0;else s<={{s[{depth-2}:0],1'b1}};\n"
        else:
            for i in range(depth):
                text += f'always @(posedge clk or negedge rst_n)if(!rst_n){ref(i)}<=0;else '
                if kind == 'load' and i+1 == depth:
                    text += f'if(ctrl){ref(i)}<=1;else '
                text += ref(i)+'<='+(ref(i-1) if i else "1'b1")+';\n'
        text += f'assign y={ref(depth-1)};assign early={early};\n'
        text += f'always @(posedge clk_c or negedge {ref(tap-1)})if(!{ref(tap-1)})q<=0;else q<=d;\n' if kind == 'foreign' else 'assign q=0;\n'
        return text+'endmodule\n'
    text = 'library ieee;use ieee.std_logic_1164.all;entity top is port(clk,clk_c,rst_n,ctrl,d:in std_logic;y,early,q:out std_logic);end;\narchitecture rtl of top is\n'
    text += f'signal s:std_logic_vector({depth-1} downto 0);begin\n' if packed else 'signal '+','.join(ref(i) for i in range(depth))+':std_logic;begin\n'
    if packed and kind != 'load':
        text += f"process(clk,rst_n)begin if rst_n='0' then s<=(others=>'0');elsif rising_edge(clk)then s<=s({depth-2} downto 0)&'1';end if;end process;\n"
    else:
        for i in range(depth):
            text += f"process(clk,rst_n)begin if rst_n='0' then {ref(i)}<='0';elsif rising_edge(clk)then "
            if kind == 'load' and i+1 == depth:
                text += f"if ctrl='1' then {ref(i)}<='1';else "
            text += ref(i)+'<='+(ref(i-1) if i else "'1'")+';'
            if kind == 'load' and i+1 == depth:
                text += 'end if;'
            text += 'end if;end process;\n'
    text += f'y<={ref(depth-1)};early<={early};\n'
    text += f"process(clk_c,{ref(tap-1)})begin if {ref(tap-1)}='0' then q<='0';elsif rising_edge(clk_c)then q<=d;end if;end process;\n" if kind == 'foreign' else "q<='0';\n"
    return text+'end;\n'


def run(exe, work):
    work.mkdir(parents=True, exist_ok=True)
    cases = []
    for language, suffix in [('verilog','v'),('vhdl','vhd')]:
        for form in ['words','packed']:
            for depth in [7,8,9,16,64,65]:
                for minimum in [1,2,8]:
                    for kind in ['normal','early','load','foreign']:
                        name = f'{language}_{form}_{depth}_{minimum}_{kind}'
                        folder = work/name
                        folder.mkdir(exist_ok=True)
                        (folder/f'top.{suffix}').write_text(design(language,form,depth,minimum,kind))
                        (folder/'clocks.sdc').write_text('create_clock -name B -period 13 [get_ports clk]\ncreate_clock -name C -period 17 [get_ports clk_c]\nset_clock_groups -asynchronous -group B -group C\nset_input_delay -clock B 0 [get_ports ctrl]\nset_input_delay -clock C 0 [get_ports d]\n')
                        project = folder/'project.ocdc.json'
                        project.write_text(json.dumps(dict(format='opencdc-project',version=1,top='top',sources=[f'top.{suffix}'],constraints=['clocks.sdc'],options=dict(minSyncStages=minimum))))
                        known = depth < minimum or kind == 'foreign' or (kind == 'early' and minimum>1) or (kind == 'load' and depth<=64)
                        limited = depth>64
                        ordinary = 3 if known else 0
                        strict = ordinary if known else 5 if limited or (kind=='early' and minimum==1) else 0
                        root_failed = depth < minimum or (kind == 'early' and minimum>1) or (kind == 'load' and depth<=64) or (kind == 'foreign' and min(9,depth)<min(depth,64))
                        root_status = 'violation' if root_failed else 'review' if limited else 'safe'
                        for strict_mode in [False,True]:
                            mode = 'strict' if strict_mode else 'ordinary'
                            report = folder/(mode+'.json')
                            args = [str(exe),'analyze',str(project),'--quiet','--json',str(report)]
                            if strict_mode:
                                args += ['--require-clean','--html',str(folder/'strict.html')]
                            p = subprocess.run(args,capture_output=True,text=True,timeout=30)
                            expected = strict if strict_mode else ordinary
                            assert p.returncode == expected,(name,mode,p.returncode,expected,p.stdout,p.stderr)
                            data = json.loads(report.read_text())
                            assert data['rtl']['stats']['registerBits']==depth+(1 if kind=='foreign' else 0),(name,'physical bit count')
                            roots = [p for p in data['cdc']['paths'] if p['sourceRegister']=='top.rst_n']
                            recognized = [p for p in roots if p['synchronizerStages']>0]
                            assert len(recognized)==1,(name,roots)
                            assert len(roots)==1 or limited,(name,roots)
                            root = recognized[0]
                            assert root['synchronizerStages']==min(depth,64),(name,root)
                            assert len(root['synchronizerRegisters'])==min(depth,64)
                            if root_status == 'review':
                                assert root['status'] in ('potential-risk','needs-review'),(name,root)
                            else:
                                assert root['status']==root_status,(name,root)
                            limits = [s for s in root['unverifiedConditions'] if '64-stage limit' in s and 'was not checked' in s]
                            assert bool(limits)==limited,(name,root)
                            if strict_mode:
                                assert data['acceptance']['policyVersion']==291
                                assert data['acceptance']['passed']==(strict==0)
                                html = (folder/'strict.html').read_text()
                                assert ('Recognition limit: 64 reset stages' in html)==limited,(name,'missing limit in HTML/SVG')
                                if kind == 'normal' and not limited:
                                    assert f'{depth} samples' in html,(name,'actual observed output depth lost')
                        cases.append(dict(name=name,depth=depth,minimum=minimum,kind=kind,form=form,language=language,ordinary=ordinary,strict=strict,status=root_status))
    (work/'verified.json').write_text(json.dumps(dict(projects=len(cases),runs=2*len(cases),cases=cases),indent=2)+'\n')
    print(f'Verified {len(cases)} deep reset projects: full depth, early outputs, synchronous bypass, foreign domains, honest 64-stage scope and strict codes')


if __name__ == '__main__':
    run(Path(sys.argv[1]),Path(sys.argv[2]))
