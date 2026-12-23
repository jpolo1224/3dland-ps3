"""How the game's program looks to a translator: python3 tools/analyze_count.py <the PC port's tools/nl/recomp>"""
import sys,json,pathlib,collections
T=pathlib.Path(sys.argv[1]).resolve(); sys.path.insert(0,str(T)); import analyze
code=open('disc/out/code.bin','rb').read(); an=analyze.Analyzer(code,json.load(open('disc/out/layout.json'))); an.extra_files=[str(T/'extra_entries.txt')] if False else []
an.run(); print('stats',dict(an.stats) if hasattr(an.stats,'items') else an.stats)
W=lambda a:int.from_bytes(code[a-0x100000:a-0xFFFFC],'little'); s=collections.Counter(); c=collections.Counter(); regs=collections.Counter(); thumb=0
ks=list(an.insns); print(type(an.insns).__name__, ks[:2])
for k in ks:
    a=k if isinstance(k,int) else k[0]
    if a&1 or (not isinstance(k,int) and k[1]): thumb+=1; continue
    w=W(a); cond=w>>28; op=w>>25&7
    c['conditional, not a branch']+= cond<14 and op!=5; c['sets flags']+= op<2 and bool(w>>20&1); c['writes pc (switch, return)']+= (op in (0,1) and w>>12&15==15 and not 8<=(w>>21&15)<=11) or (op==2 and w>>20&1 and w>>12&15==15)
    if op in(6,7) and (w>>8&15) in(10,11) and not(op==7 and w>>24&1):
        dbl=(w>>8&15)==11; c['double' if dbl else 'single']+=1
        if op==7 and not w>>4&1 and not dbl:
            d=(w>>12&15)*2+(w>>22&1); n=(w>>16&15)*2+(w>>7&1); m=(w&15)*2+(w>>5&1); regs[d]+=1; regs[n]+=1; regs[m]+=1
            p=(w>>23&1)<<3|(w>>20&3)<<1|(w>>6&1); c['multiply-add family']+= p<4; c['int/float conversion']+= p>=14 and (w>>16&15) in (8,12,13)
        if op==7 and w>>4&1: c['core/float register move']+=1
    c['swi']+= op==7 and w>>24&1; c['exclusive']+= (w&0x0F800FF0)==0x01800F90
    if op in(2,3) and not(op==3 and w>>4&1) and not w>>22&1 and (w>>16&15)!=15 and op==2 and w&3: c['word access at an odd offset']+=1
print('thumb',thumb); [print(f'{k:36}{v:8}') for k,v in c.most_common()]; print('float registers, most to least used',[f's{r}:{n}' for r,n in regs.most_common()])
