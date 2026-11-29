#!/usr/bin/env python3
"""Classify what precedes each speed-cause `stuck` event in [AcNav] logs. Usage: alleycat_stall_classify.py log... """
import sys, re, collections
COLS = "t,rt,x,z,dir,spd,whl,slip,yaw,dd,ax,az,off,diff,pred,bias,pad,tgt,wp,cmp,clr,surf,fm,ahd,stk,rec,ph,sw,ww,cnt".split(',')
def parse(path):
    rows, evs = [], []
    for l in open(path, errors='replace'):
        l = l.strip()
        if l.startswith('[AcNav] ') and not l.startswith('[AcNav] cols'):
            f = l[8:].split(',')
            if len(f) == len(COLS):
                try: rows.append(dict(zip(COLS, [int(v) for v in f])))
                except ValueError: pass
        elif l.startswith('[AcNavEvt]'):
            d = dict(re.findall(r'(\w+)=(\S+)', l))
            if 'type' in d:
                try: d['t'] = int(d['t'])
                except Exception: continue
                evs.append(d)
    return rows, evs
def classify(city, rows, evs):
    out = []
    for e in evs:
        if e['type'] != 'stuck' or e.get('b') != '0': continue
        t = e['t']; rt = int(e.get('rt', 0))
        win = [r for r in rows if t-48 <= r['t'] <= t and r['rt'] == rt]
        if not win: continue
        cont = [c for c in evs if c['type'] == 'contact' and t-90 <= c['t'] <= t and int(c.get('rt', 0)) == rt]
        cw = [c for c in cont if c.get('b') == '0']; cc = [c for c in cont if c.get('b') == '1']
        fm = 0
        for r in win: fm |= r['fm']
        ahd = any(r['ahd'] >= 0 for r in win)
        lowtgt = sum(1 for r in win if r['tgt'] < 15) >= len(win)//2
        diff = max(abs(r['diff']) for r in win)
        inc = any(r['cmp'] == 0 for r in win)
        last = win[-1]
        if lowtgt: cls = 'speed target < 15 (traffic/light/arrival logic)'
        elif cc: cls = 'contact with a car'
        elif ahd and not cw: cls = 'car ahead (traffic probe), no contact'
        elif cw and (fm & 16): cls = 'world contact, nose feeler saw it'
        elif cw: cls = 'world contact, feelers did NOT see it'
        elif fm & 16: cls = 'nose blocked by scenery, no contact'
        elif diff > 600: cls = 'aim far off the nose (turning)'
        elif inc: cls = 'plan incomplete'
        else: cls = 'other (no contact, clear feelers)'
        out.append((cls, city, rt, t, last['x'], last['z'], last['dir'], last['diff'], last['clr'], fm))
    return out
if __name__ == '__main__':
    allr = []
    for p in sys.argv[1:]:
        city = re.sub(r'.*_(\w+)\.acnav$', r'\1', p)
        rows, evs = parse(p); allr += classify(city, rows, evs)
    cnt = collections.Counter(r[0] for r in allr)
    print('speed-cause stuck events:', len(allr))
    for k, v in cnt.most_common(): print('%4d  %s' % (v, k))
    print('\nexamples (city rt tick x z dir diff clr feelmask):')
    seen = collections.Counter()
    for r in allr:
        if seen[r[0]] < 2:
            seen[r[0]] += 1; print(' ', r[0], '|', *r[1:])
