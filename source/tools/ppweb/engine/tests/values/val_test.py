import json, subprocess, re, os
D=os.path.dirname(os.path.abspath(__file__))
ref=json.load(open(D+'/ref.json')); ex=[l for l in open(D+'/exprs.txt').read().split('\n') if l]
out=subprocess.run([D+'/val_run'],input='\n'.join(ex)+'\n',capture_output=True,text=True).stdout.split('\n')
def close(a,b):   # float32 storage in the reference: equal within 1e-5 relative
    na=re.findall(r'-?[\d.]+',a); nb=re.findall(r'-?[\d.]+',b)
    if re.sub(r'-?[\d.]+','#',a)!=re.sub(r'-?[\d.]+','#',b) or len(na)!=len(nb): return False
    return all(abs(float(x)-float(y))<=1e-5*max(1,abs(float(x))) for x,y in zip(na,nb))
ok=0; fmetric=0
for e,o in zip(ex,out):
    r=ref.get(e)
    if r==o or close(r,o): ok+=1
    elif re.search(r'\d(ex|ch|cap|ic)\b',e): fmetric+=1; print(f'  (font metrics) {e:20} ref {r:20} ours {o}')
    else: print(f'  {e:34} ref {r:28} ours {o}')
print(f'values vs reference: {ok}/{len(ex)}' + (f'  (+{fmetric} need real font metrics: ex / ch / cap / ic)' if fmetric else ''))
