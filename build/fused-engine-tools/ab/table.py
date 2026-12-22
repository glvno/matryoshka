import json,sys
L=[json.load(open(f'build/ab/{x}all.json')) for x in sys.argv[1:]]
f=lambda r,k:(sum(r[k])/len(r[k]) if 'mean' in k else max(r[k])) if isinstance(r[k],list) else r[k]
tot=[0]*len(L)
for i,r in enumerate(L[0]['survey']):
    m=[f(x['survey'][i],'n8_mean_us') for x in L]; p=[max(f(x['survey'][i],f'n{n}_us') for n in(1,4,8)) for x in L]
    tot=[a+b for a,b in zip(tot,m)]
    print(f"{r['name']:14} mean8 "+' '.join(f'{v:6.0f}' for v in m)+'  '+' '.join(f'{100*(v/m[0]-1):+6.1f}%' for v in m[1:])+'   peak '+' '.join(f'{v:5.0f}' for v in p))
print('bank mean',[round(t/21) for t in tot],[f'{100*(t/tot[0]-1):+.1f}%' for t in tot[1:]])
