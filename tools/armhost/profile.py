import struct,sys,subprocess,bisect,collections
# profile.py <profile> <elf> [from ms] [to ms]: where each thread spent its time
d=open(sys.argv[1],'rb').read(); elf=sys.argv[2]; a=int(sys.argv[3]) if len(sys.argv)>3 else 0; b=int(sys.argv[4]) if len(sys.argv)>4 else 1<<60
nm=subprocess.run(['aarch64-none-elf-nm','-C','-n',elf],capture_output=True,text=True).stdout.splitlines()
at=[];name=[]
for l in nm:
    q=l.split(' ',2)
    if len(q)==3 and q[1] in 'tTwW': at.append(int(q[0],16)); name.append(q[2][:70])
base=0x7100000000
def f(x):
    x-=base
    if x<0 or x>at[-1]+100000: return 'outside'
    return name[bisect.bisect_right(at,x)-1]
p=0; top=collections.defaultdict(collections.Counter); inc=collections.defaultdict(collections.Counter); n=collections.Counter()
while p+16<=len(d):
    ms,th,k,_=struct.unpack_from('<4I',d,p); pc=struct.unpack_from('<%dQ'%k,d,p+16); p+=16+8*k
    if not a<=ms<b: continue
    w=1 if th<2 else 8
    s=[f(x) for x in pc]; n[th]+=w
    i=0
    top[th][s[0] if s[0]!='outside' else 'outside<'+s[1]]+=w
    for x in set(s[:1]+s[2:]): inc[th][x]+=w
for th in sorted(n):
    print('thread',th,n[th],'samples')
    print('  self: '+'; '.join('%.0f%% %s'%(100*c/n[th],x) for x,c in top[th].most_common(14)))
    print('  with callees: '+'; '.join('%.0f%% %s'%(100*c/n[th],x) for x,c in inc[th].most_common(46)))
