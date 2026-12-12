"""Review context remains distinct from raw rule status and strict codes."""
import json
from pathlib import Path
import re
import subprocess
import sys


def run(exe, work, data, reset):
    work.mkdir(parents=True,exist_ok=True)
    records=[]
    for family,fixtures,specs,source in [
        ('data',data,[(65,2,'normal'),(65,1,'first'),(64,8,'normal'),(16,8,'qualified'),(9,8,'first')],'top.a'),
        ('reset',reset,[(65,8,'normal'),(65,1,'early'),(64,8,'normal'),(9,8,'load'),(9,8,'early')],'top.rst_n')]:
        cases={c['name']:c for c in json.loads((fixtures/'verified.json').read_text())['cases']}
        for language in ['verilog','vhdl']:
            for form in ['words','packed']:
                for depth,minimum,kind in specs:
                    name=f'{language}_{form}_{depth}_{minimum}_{kind}';case=cases[name]
                    for mode in ['ordinary','strict']:
                        folder=work/f'{family}_{name}_{mode}';folder.mkdir(exist_ok=True)
                        report=folder/'report.json';html=folder/'report.html'
                        args=[str(exe),'analyze',str(fixtures/name/'project.ocdc.json'),'--json',str(report),'--html',str(html)]
                        if mode=='strict':args+=['--require-clean']
                        p=subprocess.run(args,capture_output=True,text=True,timeout=30)
                        expected=case['strict']if mode=='strict'else case.get('ordinary',0)
                        assert p.returncode==expected,(family,name,mode,p.returncode,expected,p.stdout,p.stderr)
                        (folder/'run.log').write_text(p.stdout+p.stderr)
                        document=json.loads(report.read_text());full_page=html.read_text();page=full_page
                        root=next(p for p in document['cdc']['paths']if p['sourceRegister']==source and p['synchronizerStages']>0)
                        section=re.search(r'^  #'+str(root['id'])+r' \[.*?(?=^  #|\Z)',p.stdout,re.M|re.S).group(0)
                        page=page[page.index(f'id="p{root["id"]}"'):]
                        page=page.split('<div class="path"',1)[0]
                        limited=depth>64
                        single=minimum==1 and kind in ['first','early']
                        reason=f'Only the first 64 {family} stages were checked'
                        assert (reason in section)==limited and (reason in page)==limited,(family,name,'scope reason')
                        if limited:
                            for marker in ['Last checked stage:','First unchecked stage:']:
                                assert marker in section and marker in page,(family,name,marker)
                        if single:
                            marker='Single-stage synchronization requires external timing and reliability review'
                            assert marker in section and marker in page,(family,name,'combined single-stage review')
                        assert 'rule-status=safe' not in section and '<th>Rule status</th>' not in page
                        if limited or single:
                            assert '<th>Review reasons</th>' in page and '<th>Rule checks</th>' in page
                            clear=root['status']=='safe'
                            assert ('No unwaived rule violations' in section)==clear,(family,name,root)
                            assert ('No unwaived rule violations' in page)==clear,(family,name,root)
                        if not limited and not single and kind=='normal':
                            assert '[safe]' in section and 'Rule checks:' not in section
                            assert '<th>Review reasons</th>' not in page
                        if family=='data' and kind=='qualified':
                            payload=next(p for p in document['cdc']['paths']if p['sourceRegister']=='top.payload')
                            payload_section=re.search(r'^  #'+str(payload['id'])+r' \[.*?(?=^  #|\Z)',p.stdout,re.M|re.S).group(0)
                            assert '[needs-review]' in payload_section
                            assert 'Protocol conditions remain unverified' in payload_section
                            assert 'No unwaived rule violations' in payload_section
                            assert 'Protocol conditions remain unverified' in full_page
                        if mode=='strict':assert document['acceptance']['policyVersion']==291
                        records.append(dict(family=family,project=name,mode=mode,exitCode=p.returncode))
    (work/'verified.json').write_text(json.dumps(dict(projects=len(records)//2,runs=len(records),cases=records),indent=2)+'\n')
    print(f'Verified {len(records)//2} review-context projects / {len(records)} CLI runs: explicit scope, combined single-stage review, rule findings and unchanged strict codes')


if __name__=='__main__':
    run(*(Path(arg)for arg in sys.argv[1:]))
