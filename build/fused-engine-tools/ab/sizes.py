import subprocess,sys,re
def syms(p):
    out=subprocess.run(['/opt/homebrew/opt/llvm/bin/llvm-readelf','-sW',p],capture_output=True,text=True).stdout; d={}
    for l in out.splitlines():
        f=l.split()
        if len(f)>=8 and f[3]=='FUNC': d[re.sub(r'\.\d+$','',f[7])]=d.get(re.sub(r'\.\d+$','',f[7]),0)+int(f[2],0)
    return d
a,b=syms(sys.argv[1]),syms(sys.argv[2]); r=sorted(((b.get(k,0)-a.get(k,0),k,a.get(k,0),b.get(k,0)) for k in set(a)|set(b)),reverse=True)
print('total',sum(a.values()),sum(b.values()),sum(b.values())-sum(a.values()))
for d,k,x,y in r[:16]+[z for z in r[-8:] if z[0]<0]: print(f"{d:+6} {k} {x}->{y}")
