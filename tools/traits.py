"""Which traits helped: all at once by least squares, places within a match. usage: traits.py <matches.jsonl ...>"""
import sys, json, numpy as np
rows=[]
for f in sys.argv[1:]:
    for l in open(f,encoding='utf-8'):
        try: seed,tr,lines=json.loads(l)
        except Exception: continue
        pl={}
        for q in lines:
            a=q.rstrip('\r').split('\t')
            if a[0]=='place': pl[int(a[2])]=int(a[1])
        if len(pl)==8: rows.append((tr,pl))
ks=[k for k in rows[0][0]['1'] if len({r[0][p][k] for r in rows for p in r[0]})>1]
cols=[(k,v) for k in ks for v in sorted({r[0][p][k] for r in rows for p in r[0]})]
at={c:i for i,c in enumerate(cols)}
X=np.zeros((len(rows)*8,len(cols))); y=np.zeros(len(rows)*8)
for m,(tr,pl) in enumerate(rows):
    for p in range(1,9):
        i=m*8+p-1; y[i]=pl[p]-4.5
        for k in ks: X[i,at[(k,tr[str(p)][k])]]=1
    X[m*8:m*8+8]-=X[m*8:m*8+8].mean(0)
A=X.T@X+np.eye(len(cols))*8; inv=np.linalg.inv(A); b=inv@X.T@y; r=y-X@b
se=np.sqrt(np.diag(inv)*r.var())
print(len(rows),'matches; places gained by value (negative is good)')
for k in ks: print('  %-11s'%k,'  '.join('%s: %+.2f'%(v,b[at[(k,v)]]) for (q,v) in cols if q==k),'   +-%.2f'%np.mean([se[at[c]] for c in cols if c[0]==k]))
