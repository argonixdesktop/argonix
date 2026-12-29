import subprocess,collections,sys
R=[]
for l in open(sys.argv[1]):
    p=l.rstrip('\n').split('|'); t,d=p[0].split(); R.append((float(d),float(t),[x.split() for x in p[1:]]))
ad=sorted({a for *_,s in R for f in s for a in f[1:]}); nm={}
if ad:
    o=subprocess.run(['addr2line','-f','-s','-e',sys.argv[2]+'/lib/libswc.so']+['0x'+a for a in ad],capture_output=True,text=True).stdout.split('\n')
    nm={a:o[2*i]+':'+o[2*i+1].split(':')[-1].split()[0] for i,a in enumerate(ad)}
R.sort(reverse=True); print(f'{len(R)} stalls over 2 ms, {sum(r[0] for r in R):.0f} ms in all, {sum(r[0]>8 for r in R)} over 8 ms, worst',[r[0] for r in R[:8]])
c=collections.Counter()
for d,t,s in R:
    for f in s: c[f[0]+' < '+' < '.join(nm[a] for a in f[1:7])]+=d/len(s)
for k,v in c.most_common(int(sys.argv[3]) if len(sys.argv)>3 else 14): print(f'{v:6.0f} ms  {k}')
