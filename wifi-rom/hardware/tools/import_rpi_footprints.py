#!/usr/bin/env python3
"""Copy footprints out of Raspberry Pi's MIT-licensed Minimal RP2350B design (RP-010329-CA)
into a .pretty library, as plain text. Usage: import_rpi_footprints.py <board.kicad_pcb> <out.pretty>"""
import re,sys,os
src,dst=sys.argv[1:3]; t=open(src,encoding='utf-8').read()
def block(t,i):
    d=0;j=i;s=False
    while True:
        c=t[j]
        if s:
            if c=='\\': j+=1
            elif c=='"': s=False
        elif c=='"': s=True
        elif c=='(': d+=1
        elif c==')':
            d-=1
            if d==0: return t[i:j+1]
        j+=1
seen={}
for m in re.finditer(r'\(footprint\s+"([^"]+)"',t):
    b=block(t,m.start()); lib,_,nm=m.group(1).rpartition(':')
    if nm in seen: continue
    if not re.search(r'\(layer "F\.Cu"\)',b[:400]): continue
    seen[nm]=1
    # Footprints copied out of a board have no version header; without one KiCad 10 falls back
    # to the legacy parser, which rejects 3-point (mid ...) arcs and fails the whole library.
    b=b.replace(m.group(0),'(footprint "%s" (version 20241229) (generator "pcbnew")'%nm,1)
    b=re.sub(r'\(net "[^"]*"\)','',b); b=re.sub(r'\(net \d+ "[^"]*"\)','',b)
    b=re.sub(r'\(pinfunction "[^"]*"\)|\(pintype "[^"]*"\)','',b)
    b=re.sub(r'\(path "[^"]*"\)|\(sheetname "[^"]*"\)|\(sheetfile "[^"]*"\)','',b)
    b=re.sub(r'\(layer "F\.Cu"\)\s*\(uuid "[^"]*"\)\s*\(at [-\d. ]+\)','(layer "F.Cu")',b,1)
    b=re.sub(r'\(attr ([^)]*?) ?dnp\)',r'(attr \1)',b)  # DNP belongs to the source board's instance, not the footprint
    b=re.sub(r'\(property "Datasheet" "file:[^"]*"',r'(property "Datasheet" ""',b)  # local paths on RPi's machine
    b=re.sub(r'\(property "Description" "[^"]*"',r'(property "Description" ""',b)  # describes RPi's part, not ours
    b=re.sub(r'\(tstamp "[^"]*"\)|\(uuid "[^"]*"\)','',b)
    open(os.path.join(dst,nm+'.kicad_mod'),'w',encoding='utf-8').write(b+'\n'); print(nm)
