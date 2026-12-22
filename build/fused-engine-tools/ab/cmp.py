import json,sys
a,b=[json.load(open(f'build/ab/{x}.json')) for x in (sys.argv[1],sys.argv[2])]
bud=a['survey'][0]['budget_us']; print('budget',bud)
def f(r,n,k):
    v=r[f'n{n}_{k}']; return (sum(v)/len(v) if k=='mean_us' else max(v)) if isinstance(v,list) else v
B={r['slot']:r for r in b['survey']}
for r in a['survey']:
    s=B[r['slot']]
    print(f"{r['name']:14}", '  '.join(f"{n} keys: mean {f(r,n,'mean_us'):.0f}->{f(s,n,'mean_us'):.0f} ({100*(f(s,n,'mean_us')/f(r,n,'mean_us')-1):+.1f}%) peak {f(r,n,'us'):.0f}->{f(s,n,'us'):.0f}" for n in (0,1,8)))
pa,pb=a['modtime']['patches'],b['modtime']['patches']
for n in pa:
    x,y=pa[n]['modules_ns'],pb[n]['modules_ns']; sx=sum(map(sum,x));sy=sum(map(sum,y))
    print(f"{n:14} module work both cores {sx/1000:.0f}->{sy/1000:.0f} us ({100*(sy/sx-1):+.1f}%)  interrupt {pa[n]['isr_us']:.0f}->{pb[n]['isr_us']:.0f}")
if len(sys.argv)>3:
    x,y=pa[sys.argv[3]]['modules_ns'],pb[sys.argv[3]]['modules_ns']
    for d,i,p,q in sorted(((sum(q)-sum(p),i,sum(p),sum(q)) for i,(p,q) in enumerate(zip(x,y))))[:14]+sorted(((sum(q)-sum(p),i,sum(p),sum(q)) for i,(p,q) in enumerate(zip(x,y))),reverse=True)[:8]: print(f"  module {i+1:3} {p/1000:7.1f} -> {q/1000:7.1f} us  {d/1000:+.1f}")
