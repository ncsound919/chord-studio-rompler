#!/usr/bin/env python3
"""Repeatable MIDI chord/progression benchmark.
Usage: py -3 tools/chord_benchmark.py <ref-dir> <engine-dir>
Compares chord richness, voice leading, velocity/duration articulation.
"""
import os, sys, glob, json, math
from collections import defaultdict

def read_varlen(data, i):
    v = 0
    for _ in range(4):
        b = data[i]; i += 1
        v = (v << 7) | (b & 0x7F)
        if not (b & 0x80): break
    return v, i

def parse_midi(path):
    with open(path,'rb') as f: d=f.read()
    if d[:4] != b'MThd': return None
    ntr = int.from_bytes(d[10:12],'big'); tpq = int.from_bytes(d[12:14],'big') or 480
    i = 14; notes=[]; tempo=500000
    for _ in range(ntr):
        if i+8 > len(d) or d[i:i+4] != b'MTrk': break
        ln = int.from_bytes(d[i+4:i+8],'big'); i += 8; end=min(len(d), i+ln)
        t=0; rs=None; on={}
        while i < end:
            dt,i = read_varlen(d,i); t += dt
            if i>=end: break
            b=d[i]
            if b==0xFF:
                if i+2>end: break
                typ=d[i+1]; l,i2=read_varlen(d,i+2); data=d[i2:i2+l]; i=i2+l
                if typ==0x51 and l==3: tempo=int.from_bytes(data,'big')
                continue
            if b in (0xF0,0xF7): l,i2=read_varlen(d,i+1); i=i2+l; rs=None; continue
            if b&0x80:
                st=b&0xF0; ch=b&0x0F; i+=1
                if st in (0xC0,0xD0): i+=1; rs=b; continue
                if i+1>=end: break
                d1=d[i]; d2=d[i+1]; i+=2; rs=b
            else:
                if rs is None: i+=1; continue
                st=rs&0xF0; ch=rs&0x0F; d1=b
                if i>=end: break
                d2=d[i]; i+=1
            if st==0x90 and d2>0: on[(ch,d1)]=(t,d2)
            elif st==0x80 or (st==0x90 and d2==0):
                k=(ch,d1)
                if k in on: stt,vel=on.pop(k); notes.append((stt,t,d1,vel,ch))
        i=end
    return {'tpq':tpq,'tempo':tempo,'notes':notes}

def analyze(path):
    m=parse_midi(path)
    if not m or not m['notes']: return None
    notes=m['notes']; tpq=m['tpq']; grid=max(1,tpq//4)
    groups=defaultdict(list)
    for st,en,n,v,ch in notes: groups[round(st/grid)*grid].append((st,en,n,v,ch))
    chords=[]
    for t in sorted(groups):
        ns=sorted(set(n for _,_,n,_,_ in groups[t])); vels=[v for _,_,_,v,_ in groups[t]]; durs=[(en-st)/tpq for st,en,_,_,_ in groups[t]]
        starts=[(st-t) for st,_,_,_,_ in groups[t]]
        if ns: chords.append({'notes':ns,'vels':vels,'durs':durs,'starts':starts})
    if not chords: return None
    sizes=[len(c['notes']) for c in chords]
    avg_size=sum(sizes)/len(sizes)
    ext=sum(1 for s in sizes if s>=4)/len(chords)
    pcs=[len(set(n%12 for n in c['notes'])) for c in chords]
    vl=[]
    for a,b in zip(chords,chords[1:]):
        used=set(); dist=0; cnt=0
        for x in a['notes']:
            best=None; bd=999
            for j,y in enumerate(b['notes']):
                if j in used: continue
                d=abs(x-y)
                if d<bd: bd=d; best=j
            if best is not None: used.add(best); dist+=bd; cnt+=1
        if cnt: vl.append(dist/cnt)
    allv=[v for c in chords for v in c['vels']]
    avg_v=sum(allv)/len(allv); vstd=(sum((v-avg_v)**2 for v in allv)/len(allv))**0.5
    alld=[d for c in chords for d in c['durs']]
    onset_spread=[(max(c['starts'])-min(c['starts']))/tpq for c in chords if len(c['starts'])>1]
    bass=[min(c['notes']) for c in chords]
    bass_moves=[abs(b-a) for a,b in zip(bass,bass[1:])]
    return {
        'file': os.path.basename(path), 'chords': len(chords),
        'avg_notes': round(avg_size,3), 'ext_ratio': round(ext,3), 'avg_pcs': round(sum(pcs)/len(pcs),3),
        'avg_voice_leading': round(sum(vl)/len(vl),3) if vl else 0,
        'vel_std': round(vstd,3), 'avg_dur_beats': round(sum(alld)/len(alld),3),
        'avg_bass_motion': round(sum(bass_moves)/len(bass_moves),3) if bass_moves else 0,
        'avg_strum_beats': round(sum(onset_spread)/len(onset_spread),4) if onset_spread else 0,
    }

def scan(dirpath):
    rows=[]
    for f in sorted(glob.glob(os.path.join(dirpath,'**','*.mid'), recursive=True)):
        r=analyze(f)
        if r: rows.append(r)
    return rows

def summarize(rows):
    if not rows: return {}
    keys=['avg_notes','ext_ratio','avg_pcs','avg_voice_leading','vel_std','avg_dur_beats','avg_bass_motion','avg_strum_beats']
    return {k: round(sum(r[k] for r in rows)/len(rows),4) for k in keys} | {'files':len(rows)}

if __name__=='__main__':
    if len(sys.argv)<3:
        print('usage: chord_benchmark.py <ref-dir> <engine-dir>'); sys.exit(2)
    ref=scan(sys.argv[1]); eng=scan(sys.argv[2])
    out={'reference': summarize(ref), 'engine': summarize(eng), 'reference_files':[r['file'] for r in ref], 'engine_files':[r['file'] for r in eng]}
    print(json.dumps(out, indent=2))