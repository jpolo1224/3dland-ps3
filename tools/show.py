import sys,struct,re,json,glob
from capstone import *
e=int(sys.argv[1],16); lo=int(sys.argv[2],16) if len(sys.argv)>2 else 0; code=open('disc/out/code.bin','rb').read(); md=Cs(CS_ARCH_ARM,CS_MODE_ARM)
for f in glob.glob('build/game/*.list'):
    for l in open(f):
        if l.startswith(f'{e:x} '):
            for a in l.split()[1:]:
                a=int(a,16)
                if lo and abs(a-lo)>48: continue
                m=next(md.disasm(code[a-0x100000:a-0xffffc],a),None); print(hex(a),m.mnemonic if m else '?',m.op_str if m else '')
            g=f.replace('.list','.s'); on=False
            if len(sys.argv)>3:
                o=[]
                for s in open(g):
                    s=s.strip()
                    if s==f'F_{e:x}:': on=True
                    elif on and s.startswith('.globl'): break
                    if on: o.append(s)
                print(' | '.join(o))
