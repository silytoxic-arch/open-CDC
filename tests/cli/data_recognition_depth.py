"""Independent data-chain depth, output taps, qualifier and scope controls."""
import json
from pathlib import Path
import subprocess
import sys


def design(language, form, depth, minimum, kind):
    packed = form == 'packed'
    ref = lambda i: (f's[{i}]' if language == 'verilog' else f's({i})') if packed else f'r{i}'
    tap = 0 if kind == 'first' else max(0,minimum-2)
    if language == 'verilog':
        early = ref(tap) if kind in ['first','early'] else ref(0)+" & 1'b0" if kind == 'constant' else "1'b0"
        text = 'module top(input clk_a,clk_b,d,payload,output y,early,output '+('reg' if kind=='qualified' else 'wire')+' captured);reg a;\n'
        text += f'reg [{depth-1}:0] s;\n' if packed else 'reg '+','.join(ref(i) for i in range(depth))+';\n'
        text += 'always @(posedge clk_a)a<=d;\n'
        if packed:
            text += f'always @(posedge clk_b)s<={{s[{depth-2}:0],a}};\n'
        else:
            text += 'always @(posedge clk_b)begin '+''.join(ref(i)+'<='+(ref(i-1) if i else 'a')+';'for i in range(depth))+'end\n'
        text += f'assign y={ref(depth-1)};assign early={early};\n'
        text += f'always @(posedge clk_b)if({ref(depth-1)})captured<=payload;\n' if kind=='qualified' else 'assign captured=0;\n'
        return text+'endmodule\n'
    early = ref(tap) if kind in ['first','early'] else ref(0)+" and '0'" if kind=='constant' else "'0'"
    text='library ieee;use ieee.std_logic_1164.all;entity top is port(clk_a,clk_b,d,payload:in std_logic;y,early,captured:out std_logic);end;architecture rtl of top is signal a:std_logic;\n'
    text += f'signal s:std_logic_vector({depth-1} downto 0);begin\n' if packed else 'signal '+','.join(ref(i)for i in range(depth))+':std_logic;begin\n'
    text += 'process(clk_a)begin if rising_edge(clk_a)then a<=d;end if;end process;\n'
    text += 'process(clk_b)begin if rising_edge(clk_b)then '
    text += f's<=s({depth-2} downto 0)&a;' if packed else ''.join(ref(i)+'<='+(ref(i-1)if i else'a')+';'for i in range(depth))
    text += f'end if;end process;y<={ref(depth-1)};early<={early};\n'
    text += f"process(clk_b)begin if rising_edge(clk_b)then if {ref(depth-1)}='1'then captured<=payload;end if;end if;end process;\n" if kind=='qualified' else "captured<='0';\n"
    return text+'end;\n'


def run(exe, work):
    work.mkdir(parents=True,exist_ok=True)
    cases=[]
    for language,suffix in [('verilog','v'),('vhdl','vhd')]:
        for form in ['words','packed']:
            for depth in [7,8,9,16,64,65]:
                for minimum in [1,2,8]:
                    for kind in ['normal','first','early','constant','qualified']:
                        name=f'{language}_{form}_{depth}_{minimum}_{kind}'
                        folder=work/name;folder.mkdir(exist_ok=True)
                        (folder/f'top.{suffix}').write_text(design(language,form,depth,minimum,kind))
                        (folder/'clocks.sdc').write_text('create_clock -name A -period 10 [get_ports clk_a]\ncreate_clock -name B -period 13 [get_ports clk_b]\nset_clock_groups -asynchronous -group A -group B\nset_input_delay -clock A 0 [get_ports d payload]\n')
                        project=folder/'project.ocdc.json'
                        project.write_text(json.dumps(dict(format='opencdc-project',version=1,top='top',sources=[f'top.{suffix}'],constraints=['clocks.sdc'],options=dict(minSyncStages=minimum))))
                        limited=depth>64
                        tapped=kind in ['first','early']
                        observed=(1 if kind=='first' else max(1,minimum-1)) if tapped else depth
                        failed=depth<minimum or (tapped and minimum>1)
                        strict=5 if failed or limited or tapped or kind=='qualified' else 0
                        for mode in ['ordinary','strict']:
                            report=folder/(mode+'.json')
                            args=[str(exe),'analyze',str(project),'--quiet','--json',str(report)]
                            if mode=='strict':args+=['--require-clean','--html',str(folder/'strict.html')]
                            p=subprocess.run(args,capture_output=True,text=True,timeout=30)
                            assert p.returncode==(strict if mode=='strict' else 0),(name,mode,p.returncode,p.stdout,p.stderr)
                            data=json.loads(report.read_text())
                            assert data['rtl']['stats']['registerBits']==depth+1+(kind=='qualified'),(name,data['rtl']['stats'])
                            roots=[p for p in data['cdc']['paths']if p['sourceRegister']=='top.a']
                            assert len(roots)==1,(name,roots)
                            root=roots[0]
                            assert root['synchronizerStages']==min(depth,64),(name,root)
                            assert len(root['synchronizerRegisters'])==min(depth,64),(name,root)
                            assert (root['status']=='violation')==failed,(name,root)
                            assert (root['synchronizerStatus']=='protocol-unverified')==(limited and not failed),(name,root)
                            assert any('64-stage limit' in text and 'was not checked' in text for text in root['unverifiedConditions'])==limited,(name,root)
                            if kind=='qualified' and depth<=64 and depth>=minimum:
                                payload=next(p for p in data['cdc']['paths']if p['sourceRegister']=='top.payload')
                                assert payload['synchronizerType']=='qualified-data' and payload['synchronizerStatus']=='protocol-unverified',(name,payload)
                            if mode=='strict':
                                assert data['acceptance']['policyVersion']==291
                                assert data['acceptance']['passed']==(strict==0)
                                html=(folder/'strict.html').read_text()
                                assert ('Recognition limit: 64 data stages' in html)==limited,(name,'scope')
                                if observed<=64:
                                    assert f'{observed} sample' in html,(name,'observed depth')
                        cases.append(dict(name=name,depth=depth,minimum=minimum,kind=kind,observed=observed,strict=strict))
    (work/'verified.json').write_text(json.dumps(dict(projects=len(cases),runs=2*len(cases),cases=cases),indent=2)+'\n')
    print(f'Verified {len(cases)} deep data projects: actual depth, early output, constant control, qualified data, scope and strict codes')


if __name__=='__main__':
    run(Path(sys.argv[1]),Path(sys.argv[2]))
