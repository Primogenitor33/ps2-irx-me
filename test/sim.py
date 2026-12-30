#!/usr/bin/env python3
"""
Co-simulation of the EE (R5900 subset) and IOP (R3000) good enough to run the
real loader pnach, irxme.irx and plugins without a BIOS or the game.

What it models: both CPUs, thread priorities, DelayThread/semaphores, vblank
interrupts, IRX relocation + import linking, host: files, and an EE
instruction cache that goes stale unless FlushCache is called. Kernel calls
and game functions trash every caller-saved register. IOP RAM is only visible
to the EE in kernel mode.
What it does not model: the real kernels, SIF timing, PCSX2 itself.
"""
import struct, os, re, sys
M32=0xffffffff; M64=(1<<64)-1
def s32(x): x&=M32; return x-(1<<32) if x>>31 else x
def s64(x): x&=M64; return x-(1<<64) if x>>63 else x
def sx(x): return s32(x)&M64
def simm(w): w&=0xffff; return w-65536 if w&0x8000 else w
class Fault(Exception): pass

class Ctx:
    def __init__(s,pc=0,sp=0,prio=64,tid=0):
        s.r=[0]*32; s.h=[0]*32; s.f=[0]*32; s.pc=pc; s.npc=pc+4
        s.lo=s.hi=s.lo1=s.hi1=0; s.fcr=0; s.cc=False; s.r[29]=sp
        s.prio=prio; s.tid=tid; s.state='ready'; s.wait=None; s.wake=0; s.entry=pc; s.frames=[]
        s.order=0

class Cpu:
    unaligned=set()
    loose=False  # the original patch stores 8 bytes unaligned; PCSX2 allows it
    def __init__(s,ee,mem,name):
        s.ee=ee; s.mem=mem; s.name=name; s.ic={}; s.status=0x70010011|0x10 if ee else 0
        s.bus=None; s.count=0; s.hle=None; s.unaligned=set()
    def addr(s,a,n):
        a&=M32
        if a%n and not s.loose: raise Fault(f'{s.name}: unaligned {n}-byte access at {a:08x}')
        if s.ee:
            if a>>29 in (4,5):
                if s.status&0x18: raise Fault(f'EE: kernel address {a:08x} from user mode')
                p=a&0x1fffffff
                if 0x1c000000<=p<0x1c200000: return s.bus,p-0x1c000000
                raise Fault(f'EE: bad kseg {a:08x}')
            if a>=0x70000000: return s.spr,a-0x70000000
            if 0x20000000<=a<0x22000000: a-=0x20000000
            if not 0x80000<=a<0x2000000: raise Fault(f'EE: TLB miss {a:08x}')
            return s.mem,a
        a&=0x1fffffff
        if not 0x10000<=a<0x200000: raise Fault(f'IOP: bad address {a:08x}')
        return s.mem,a
    def ld(s,a,n):
        m,a=s.addr(a,n); return int.from_bytes(m[a:a+n],'little')
    lossy=None
    def st(s,a,n,v):
        m,a=s.addr(a,n)
        if m is s.bus and s.lossy and s.lossy(): return   # PCSX2 drops EE writes while the IOP's cache is isolated
        m[a:a+n]=(v&((1<<8*n)-1)).to_bytes(n,'little')
    def cstr(s,a):
        a&=0x1fffffff; e=s.mem.index(0,a); return s.mem[a:e].decode('latin1')
    def fetch(s,pc):
        if s.ee:
            w=s.ic.get(pc)
            if w is None:
                if pc%4 or not 0x80000<=pc<0x2000000: raise Fault(f'EE: fetch {pc:08x}')
                line=pc&~63
                for i in range(line,line+64,4): s.ic[i]=int.from_bytes(s.mem[i:i+4],'little')
                w=s.ic[pc]
            return w
        a=pc&0x1fffffff
        if a%4 or not 0x10000<=a<0x200000: raise Fault(f'IOP: fetch {pc:08x}')
        return int.from_bytes(s.mem[a:a+4],'little')
    def step(s,c):
        pc=c.pc; w=s.fetch(pc); s.count+=8
        if s.ee and c.r[29]&15: s.unaligned.add(pc)   # a thread switch here would damage $gp
        r=c.r; op=w>>26; rs=(w>>21)&31; rt=(w>>16)&31; rd=(w>>11)&31; sa=(w>>6)&31; fn=w&63
        nn=c.npc+4; c.pc=c.npc
        X=sx if s.ee else (lambda x:x&M32)
        S=s64 if s.ee else s32
        def W(d,v):
            if d: r[d]=v
        im=simm(w)
        likely=False
        if op==0:
            if fn==0: W(rd,X(r[rt]<<sa))
            elif fn==2: W(rd,X((r[rt]&M32)>>sa))
            elif fn==3: W(rd,X(s32(r[rt])>>sa))
            elif fn==4: W(rd,X(r[rt]<<(r[rs]&31)))
            elif fn==6: W(rd,X((r[rt]&M32)>>(r[rs]&31)))
            elif fn==7: W(rd,X(s32(r[rt])>>(r[rs]&31)))
            elif fn==8: nn=r[rs]&M32
            elif fn==9: t=r[rs]&M32; W(rd,X(pc+8)); nn=t
            elif fn==10 and s.ee:
                if r[rt]==0: W(rd,r[rs])
            elif fn==11 and s.ee:
                if r[rt]!=0: W(rd,r[rs])
            elif fn==12: c.npc=nn; s.syscall(c); return
            elif fn==15: pass
            elif fn==16: W(rd,c.hi)
            elif fn==17: c.hi=r[rs]
            elif fn==18: W(rd,c.lo)
            elif fn==19: c.lo=r[rs]
            elif fn in (24,25):
                p=(s32(r[rs])*s32(r[rt])) if fn==24 else (r[rs]&M32)*(r[rt]&M32)
                c.lo=X(p); c.hi=X(p>>32)
                if s.ee: W(rd,c.lo)
            elif fn in (26,27):
                a,b=(s32(r[rs]),s32(r[rt])) if fn==26 else (r[rs]&M32,r[rt]&M32)
                if b: q=abs(a)//abs(b); q=-q if (a<0)!=(b<0) else q; c.lo=X(q); c.hi=X(a-q*b)
            elif fn in (32,33): W(rd,X(r[rs]+r[rt]))
            elif fn in (34,35): W(rd,X(r[rs]-r[rt]))
            elif fn==36: W(rd,r[rs]&r[rt])
            elif fn==37: W(rd,r[rs]|r[rt])
            elif fn==38: W(rd,r[rs]^r[rt])
            elif fn==39: W(rd,~(r[rs]|r[rt])&(M64 if s.ee else M32))
            elif fn==42: W(rd,int(S(r[rs])<S(r[rt])))
            elif fn==43: W(rd,int(r[rs]<r[rt]))
            elif s.ee and fn in (44,45): W(rd,(r[rs]+r[rt])&M64)
            elif s.ee and fn in (46,47): W(rd,(r[rs]-r[rt])&M64)
            elif s.ee and fn==20: W(rd,(r[rt]<<(r[rs]&63))&M64)
            elif s.ee and fn==22: W(rd,r[rt]>>(r[rs]&63))
            elif s.ee and fn==23: W(rd,(s64(r[rt])>>(r[rs]&63))&M64)
            elif s.ee and fn==56: W(rd,(r[rt]<<sa)&M64)
            elif s.ee and fn==58: W(rd,r[rt]>>sa)
            elif s.ee and fn==59: W(rd,(s64(r[rt])>>sa)&M64)
            elif s.ee and fn==60: W(rd,(r[rt]<<(sa+32))&M64)
            elif s.ee and fn==62: W(rd,r[rt]>>(sa+32))
            elif s.ee and fn==63: W(rd,(s64(r[rt])>>(sa+32))&M64)
            else: raise Fault(f'{s.name}: opcode {w:08x} at {pc:08x}')
        elif op==1:
            v=S(r[rs]); t=v<0 if rt&1==0 else v>=0
            if rt not in (0,1,2,3,16,17): raise Fault(f'{s.name}: opcode {w:08x} at {pc:08x}')
            if rt>=16: W(31,X(pc+8))
            if t: nn=(pc+4+im*4)&M32
            elif rt in(2,3): likely=True
        elif op==2: nn=(pc&0xf0000000)|((w&0x3ffffff)<<2)
        elif op==3: W(31,X(pc+8)); nn=(pc&0xf0000000)|((w&0x3ffffff)<<2)
        elif op in(4,5,6,7,20,21,22,23) and (s.ee or op<8):
            k=op&3; t=[r[rs]==r[rt],r[rs]!=r[rt],S(r[rs])<=0,S(r[rs])>0][k]
            if t: nn=(pc+4+im*4)&M32
            elif op>=20: likely=True
        elif op in(8,9): W(rt,X(r[rs]+im))
        elif op==10: W(rt,int(S(r[rs])<im))
        elif op==11: W(rt,int(r[rs]<(im&(M64 if s.ee else M32))))
        elif op==12: W(rt,r[rs]&(w&0xffff))
        elif op==13: W(rt,r[rs]|(w&0xffff))
        elif op==14: W(rt,r[rs]^(w&0xffff))
        elif op==15: W(rt,X((w&0xffff)<<16))
        elif s.ee and op in(24,25): W(rt,(r[rs]+im)&M64)
        elif op==16:
            if rs==0: W(rt,sx(s.status if rd==12 else s.count if rd==9 else 0))
            elif rs==4 and rd==12: s.status=r[rt]&M32
            elif rs==16 and fn==0x39: s.status&=~0x10000
            elif rs==16 and fn==0x38: s.status|=0x10000
            else: raise Fault(f'{s.name}: cop0 {w:08x} at {pc:08x}')
        elif s.ee and op==17:
            if rs==2: W(rt,sx(c.fcr))
            elif rs==6: c.fcr=r[rt]&M32
            elif rs==0: W(rt,sx(c.f[rd]))
            elif rs==4: c.f[rd]=r[rt]&M32
            elif rs==16 and fn==6: c.f[sa]=c.f[rd]
            elif rs==16 and fn in(0,1,2,3,5,7,0x32,0x34,0x36):
                F=lambda x:struct.unpack('<f',struct.pack('<I',x))[0]; I=lambda x:struct.unpack('<I',struct.pack('<f',x))[0]
                a,b=F(c.f[rd]),F(c.f[rt])   # PS2 floats are not quite IEEE; good enough for plain numbers
                if fn<4: c.f[sa]=I([a+b,a-b,a*b,a/b if b else 0][fn])
                elif fn==5: c.f[sa]=c.f[rd]&0x7fffffff
                elif fn==7: c.f[sa]=c.f[rd]^0x80000000
                else: c.cc=[a==b,a<b,a<=b][(fn-0x32)//2]
            elif rs==16 and fn==0x24: c.f[sa]=int(struct.unpack('<f',struct.pack('<I',c.f[rd]))[0])&M32
            elif rs==20 and fn==0x20: c.f[sa]=struct.unpack('<I',struct.pack('<f',float(s32(c.f[rd]))))[0]
            elif rs==8 and rt<4:
                if bool(rt&1)==c.cc: nn=(pc+4+im*4)&M32
                elif rt&2: likely=True
            else: raise Fault(f'EE: cop1 {w:08x} at {pc:08x}')
        elif s.ee and op==28 and fn in(0,1):
            p=(s32(r[rs])*s32(r[rt])) if fn==0 else (r[rs]&M32)*(r[rt]&M32)
            p+=(c.hi&M32)<<32|c.lo&M32; c.lo=X(p); c.hi=X(p>>32); W(rd,c.lo)
        elif s.ee and op==28 and fn in(16,17,18,19):
            if fn==16: W(rd,c.hi1)
            elif fn==17: c.hi1=r[rs]
            elif fn==18: W(rd,c.lo1)
            else: c.lo1=r[rs]
        elif s.ee and op==28 and fn in(8,9,0x28,0x29):   # MMI, only used by the reference patch
            A=r[rs]|c.h[rs]<<64; B=r[rt]|c.h[rt]<<64; k=(fn,sa); L=M64
            if k==(9,14): v=(B&L)|(A&L)<<64
            elif k==(0x29,14): v=(A>>64)|(B>>64)<<64
            elif k==(0x29,27): h=lambda x:(x&0xffff)*0x0001000100010001; v=h(B)|h(B>>64)<<64
            elif k==(9,18): v=A&B
            elif k==(9,19): v=A^B
            elif k==(0x29,18): v=A|B
            elif k==(0x29,19): v=~(A|B)&((1<<128)-1)
            elif k==(8,9): v=int.from_bytes(bytes((x-y)&255 for x,y in zip(A.to_bytes(16,'little'),B.to_bytes(16,'little'))),'little')
            else: raise Fault(f'EE: MMI {w:08x} at {pc:08x}')
            if rd: r[rd]=v&L; c.h[rd]=v>>64
        else:
            a=(r[rs]+im)&M32
            if op==32: v=s.ld(a,1); W(rt,X(v-256 if v>127 else v) if not s.ee else (v-256 if v>127 else v)&M64)
            elif op==33: v=s.ld(a,2); W(rt,X(v-65536 if v>32767 else v) if not s.ee else (v-65536 if v>32767 else v)&M64)
            elif op==35: W(rt,X(s.ld(a,4)))
            elif op==36: W(rt,s.ld(a,1))
            elif op==37: W(rt,s.ld(a,2))
            elif op==39 and s.ee: W(rt,s.ld(a,4))
            elif op==40: s.st(a,1,r[rt])
            elif op==41: s.st(a,2,r[rt])
            elif op==43: s.st(a,4,r[rt])
            elif op in(34,38):   # lwl/lwr
                b=a&~3; v=s.ld(b,4); k=a&3; o=r[rt]&M32
                if op==34: v=((v<<(8*(3-k)))|(o&((1<<(8*(3-k)))-1)))&M32
                else: v=(v>>(8*k))|(o&~(M32>>(8*k))&M32)
                W(rt,X(v))
            elif op in(42,46):   # swl/swr
                b=a&~3; o=s.ld(b,4); k=a&3; v=r[rt]&M32
                if op==42: v=(v>>(8*(3-k)))|(o&~(M32>>(8*(3-k)))&M32)
                else: v=((v<<(8*k))&M32)|(o&((1<<(8*k))-1))
                s.st(b,4,v)
            elif s.ee and op==55: W(rt,s.ld(a,8))
            elif s.ee and op==63: s.st(a,8,r[rt])
            elif s.ee and op==30: v=s.ld(a&~15,16); W(rt,v&M64); c.h[rt]=v>>64 if rt else 0
            elif s.ee and op==31: s.st(a&~15,16,r[rt]|c.h[rt]<<64); assert a%16==0, hex(a)
            elif s.ee and op==49: c.f[rt]=s.ld(a,4)
            elif s.ee and op==57: s.st(a,4,c.f[rt])
            elif s.ee and op==47: pass
            else: raise Fault(f'{s.name}: opcode {w:08x} at {pc:08x}')
        if likely: c.pc=c.npc+4; c.npc=c.pc+4
        else: c.npc=nn

TRASH=0xDEADDEADDEADDEAD
class Machine:
    def __init__(s,host,quiet=True):
        s.host=host; s.eemem=bytearray(0x2000000); s.iopmem=bytearray(0x200000)
        s.ee=Cpu(True,s.eemem,'EE'); s.iop=Cpu(False,s.iopmem,'IOP'); s.ee.bus=s.iopmem; s.ee.spr=bytearray(0x4000)
        s.ee.syscall=s.ee_syscall; s.iop.syscall=None
        s.log=[]; s.quiet=quiet; s.now=0
        s.et=[]; s.it=[]; s.sem=[None]; s.isem=[None]; s.intc=[]; s.intc_on=0
        s.libs={}; s.imp={}; s.fds={}; s.brk=0x30000; s.mods=0; s.game={}; s.calls=[]; s.vb=0; s.vblank_every=400000
        s.seq=0; s.rebooted=False
    def out(s,t):
        s.log.append(t)
        if not s.quiet: sys.stdout.write(t)
    # ---- host: files
    def hostpath(s,p):
        p=p[5:].replace('\\','/').lstrip('/'); return os.path.join(s.host,p)
    # ---- IRX loading
    def ialloc(s,n,al=256):
        a=(s.brk+al-1)&~(al-1); s.brk=a+n; assert s.brk<0x1f0000; return a
    def load_irx(s,data):
        eh=struct.unpack_from('<IIIIIHHHHHH',data,20)
        entry,phoff,shoff=eh[1],eh[2],eh[3]; phn,shes,shn=eh[7],eh[8],eh[9]
        ph=[struct.unpack_from('<8I',data,phoff+32*i) for i in range(phn)]
        lo=[p for p in ph if p[0]==1][0]
        base=s.ialloc(lo[5]); m=s.iopmem
        m[base:base+lo[5]]=bytes(lo[5]); m[base:base+lo[4]]=data[lo[1]:lo[1]+lo[4]]
        for i in range(shn):
            sh=struct.unpack_from('<10I',data,shoff+shes*i)
            if sh[1]!=9: continue
            rel=[struct.unpack_from('<II',data,sh[4]+8*k) for k in range(sh[5]//8)]
            hi=None
            for off,info in rel:
                a=base+off; w=struct.unpack_from('<I',m,a)[0]; t=info&255
                if t==2: w=(w+base)&M32
                elif t==4: w=(w&~0x3ffffff)|((w+(base>>2))&0x3ffffff)
                elif t==5: assert hi is None; hi=(a,w); continue
                elif t==6:
                    ha,hw=hi; hi=None
                    v=((hw&0xffff)<<16)+simm(w)+base; v&=M32
                    struct.pack_into('<I',m,ha,(hw&~0xffff)|(((v+0x8000)>>16)&0xffff)); w=(w&~0xffff)|(v&0xffff)
                else: raise Fault(f'reloc {t}')
                struct.pack_into('<I',m,a,w)
            assert hi is None
        for a in range(base,base+lo[4],4):
            if struct.unpack_from('<I',m,a)[0]!=0x41e00000: continue
            name=bytes(m[a+12:a+20]).rstrip(b'\0').decode(); p=a+20
            while struct.unpack_from('<I',m,p)[0]:
                j,o=struct.unpack_from('<II',m,p); assert j==0x3e00008 and o>>16==0x2400; o&=0xffff
                if name in s.libs:
                    t=struct.unpack_from('<I',m,s.libs[name]+20+4*o)[0]
                    struct.pack_into('<I',m,p,0x08000000|(t>>2))
                else: s.imp[p]=(name,o)
                p+=8
        return base+entry
    # ---- IOP kernel
    def inew(s,pc,stack,prio):
        t=Ctx(pc,s.ialloc(stack,16)+stack-32,prio,len(s.it)+1); t.state='dormant'; t.stk=t.r[29]-stack+32; t.size=stack; s.it.append(t); return t
    def iready(s,t): t.state='ready'; s.seq+=1; t.order=s.seq
    RET=0x1fff00
    def icall_module(s,t,path,args,done):
        try: data=open(s.hostpath(path),'rb').read()
        except OSError: return -203
        e=s.load_irx(data); s.mods+=1; mid=s.mods
        argv=[path.encode()]+[x for x in args.split(b'\0') if x]
        ps=[]
        for x in argv: p=s.ialloc(len(x)+1,4); s.iopmem[p:p+len(x)+1]=x+b'\0'; ps.append(p)
        ap=s.ialloc(4*len(ps)+4,4); struct.pack_into(f'<{len(ps)}I',s.iopmem,ap,*ps)
        t.frames.append((list(t.r),t.pc,t.npc,mid,done))
        t.r[4]=len(argv); t.r[5]=ap; t.r[31]=s.RET; t.pc=e; t.npc=e+4
        return None
    def istep(s,t):
        if t.pc==s.RET:
            if t.frames:
                v=t.r[2]; t.r,t.pc,t.npc,mid,done=t.frames.pop(); done(mid,v); return
            t.state='dormant'; return
        im=s.imp.get(t.pc)
        if im is None: s.iop.step(t); return
        name,o=im; r=t.r; a=r[4:8]; m=s.iop; ret=0; pc=t.pc
        t.pc=r[31]; t.npc=t.pc+4
        args=list(a)
        for i in list(range(1,16))+[24,25]: r[i]=0xDEAD0000|i
        k=(name,o)
        if k==('loadcore',6):
            assert m.ld(args[0],4)==0x41c00000; s.libs[bytes(m.mem[args[0]+12:args[0]+20]).rstrip(b'\0').decode()]=args[0]
        elif k==('thbase',4):
            at,opt,fn,st,pr=struct.unpack_from('<5I',m.mem,args[0]); assert at==0x2000000 and 1<=pr<=126,(at,pr)
            ret=s.inew(fn,st,pr).tid
        elif k==('thbase',6):
            n=s.it[args[0]-1]; assert n.state=='dormant'; n.pc=n.entry; n.npc=n.pc+4; n.r[4]=args[1]; n.r[31]=s.RET; s.iready(n)
        elif k==('thbase',9): t.state='dead'
        elif k==('thbase',20): ret=t.tid
        elif k==('thbase',24):
            if t.wake: t.wake-=1
            else: t.state='sleep'
        elif k==('thbase',25):
            n=s.it[args[0]-1]
            if n.state=='sleep': s.iready(n)
            else: n.wake+=1
        elif k==('thbase',33): t.state='delay'; t.wait=s.now+max(100,args[0])*295
        elif k==('thsemap',4): at,op,i,mx=struct.unpack_from('<4I',m.mem,args[0]); s.isem.append([i,mx]); ret=len(s.isem)-1
        elif k==('thsemap',6):
            q=[x for x in s.it if x.state=='sema' and x.wait==args[0]]
            if q: s.iready(q[0])
            else: s.isem[args[0]][0]+=1; assert s.isem[args[0]][0]<=s.isem[args[0]][1]
        elif k==('thsemap',8):
            if s.isem[args[0]][0]>0: s.isem[args[0]][0]-=1
            else: t.state='sema'; t.wait=args[0]
        elif name=='intrman': pass
        elif k==('sifman',29): ret=1
        elif k==('sifman',7):
            src,dst,sz,at=struct.unpack_from('<4I',m.mem,args[0]); assert src%4==0 and dst%16==0 and sz%16==0
            s.eemem[dst:dst+sz]=s.iopmem[src:src+sz]; ret=1
        elif k==('sifman',8): ret=M32
        elif k==('modload',7):
            path=m.cstr(args[0]); ab=bytes(m.mem[args[2]:args[2]+args[1]]) if args[1] else b''
            def done(mid,v,t=t,p=args[3]): m.st(p,4,v); t.r[2]=mid
            e=s.icall_module(t,path,ab,done)
            if e is None: return
            ret=e
        elif k==('ioman',4):
            p=m.cstr(args[0]); assert p.startswith('host:'),p; h=s.hostpath(p)
            if os.path.isfile(h): ret=len(s.fds)+3; s.fds[ret]=open(h,'rb')
            else: ret=-2
        elif k==('ioman',5): s.fds[args[0]].close()
        elif k==('ioman',6): d=s.fds[args[0]].read(args[2]); m.mem[args[1]:args[1]+len(d)]=d; ret=len(d)
        elif k==('stdio',4):
            sp=r[29]; ar=args[1:]+[m.ld(sp+16+4*i,4) for i in range(6)]
            s.out(s.fmt(m,m.cstr(args[0]),ar))
        elif name=='sysclib':
            cs=lambda x:bytes(m.mem[x:m.mem.index(0,x)])
            if o==14: m.mem[args[0]:args[0]+args[2]]=bytes([args[1]&255])*args[2]; ret=args[0]
            elif o==12: m.mem[args[0]:args[0]+args[2]]=m.mem[args[1]:args[1]+args[2]]; ret=args[0]
            elif o==11: x,y=m.mem[args[0]:args[0]+args[2]],m.mem[args[1]:args[1]+args[2]]; ret=(x>y)-(x<y)
            elif o==20: x=args[0]+len(cs(args[0])); y=cs(args[1])+b'\0'; m.mem[x:x+len(y)]=y; ret=args[0]
            elif o==21: x=cs(args[0]).find(bytes([args[1]&255])); ret=args[0]+x if x>=0 else 0
            elif o==22: x,y=cs(args[0]),cs(args[1]); ret=(x>y)-(x<y)
            elif o==23: y=cs(args[1])+b'\0'; m.mem[args[0]:args[0]+len(y)]=y; ret=args[0]
            elif o==27: ret=len(cs(args[0]))
            elif o==29: x,y=cs(args[0])[:args[2]],cs(args[1])[:args[2]]; ret=(x>y)-(x<y)
            else: raise Fault(f'sysclib {o}')
        else: raise Fault(f'import {k} at {pc:x}')
        r[2]=ret&M32
    @staticmethod
    def fmt(m,f,ar):
        ar=iter(ar)
        def g(x):
            if x[0]=='%%': return '%'
            v=next(ar)&M32
            if x[3]=='s': return m.cstr(v) if v else '(null)'
            return ('%'+x[1]+x[2]+x[3])%(s32(v) if x[3]=='d' else v)
        return re.sub(r'%([0-]?)(\d*)([a-zA-Z%])',lambda q:g((q[0],q[1],q[2],q[3])),f)
    # ---- EE kernel and fake game functions
    def enew(s,pc,sp,prio):
        t=Ctx(pc,sp,prio,len(s.et)+1); s.et.append(t); return t
    def ee_syscall(s,c):
        r=c.r; n=s32(r[3]); a=r[4:12]; a32=[x&M32 for x in a]; m=s.ee; f=list(c.f); ret=0
        for i in [1,2,3]+list(range(4,16))+[24,25]: r[i]=TRASH; c.h[i]=TRASH
        c.lo=c.hi=c.lo1=c.hi1=TRASH
        if n==0x64:
            if a32[0] in(2,): m.ic.clear()
        elif n==0x20:
            st,fn,stk,sz,gp,pr=struct.unpack_from('<6I',m.mem,a32[0]); assert stk%16==0
            t=s.enew(fn,stk+sz-64,pr); t.r[28]=gp; t.state='dormant'; ret=t.tid
        elif n==0x22: t=s.et[a32[0]-1]; t.r[4]=a[1]; t.state='ready'
        elif n==0x40: ct,mx,i=struct.unpack_from('<3i',m.mem,a32[0]); s.sem.append([i,mx]); ret=len(s.sem)-1
        elif n in(0x42,-0x43):
            q=[x for x in s.et if x.state=='sema' and x.wait==a32[0]]
            if q: q[0].state='ready'
            elif s.sem[a32[0]][0]<s.sem[a32[0]][1]: s.sem[a32[0]][0]+=1
        elif n==0x44:
            if s.sem[a32[0]][0]>0: s.sem[a32[0]][0]-=1
            else: c.state='sema'; c.wait=a32[0]
            ret=a32[0]
        elif n==0x10: s.intc.append((a32[0],a32[1])); ret=1
        elif n==0x14: s.intc_on|=1<<a32[0]
        elif n==0x7fff: s.done=True; c.state='dead'
        elif n>=0x4000:
            for i in range(20): c.f[i]=0x7fdead00|i
            ret=s.game_fn(c,n-0x4000,a,a32,f)
            if ret is None: return
        elif s.ref: ret=0x1f00000 if n in(0x3d,0x3e) else 0   # the original patch's C runtime (heap end)
        else: raise Fault(f'EE syscall {n:#x} from {c.pc:08x}')
        r[2]=sx(ret)
    ref=False
    def game_fn(s,c,i,a,a32,f):
        name=s.names[i]; m=s.ee
        if name=='load_module':
            name='sceSifLoadModule'
            if s.internal and not s.ref: m.st(a32[3],4,0); assert a32[4]==0,'bad load mode'   # the original patch loses these two arguments
            p=m.cstr(a32[0]); ab=bytes(m.mem[a32[2]:a32[2]+a32[1]]) if a32[1] else b''; assert len(ab)<=252
            s.calls.append((name,p,ab.rstrip(b'\0').decode()))
            if not p.startswith('host:irxme'): return 77
            t=s.inew(0,0x1000,8); c.state='rpc'
            def done(mid,v): c.r[2]=mid; c.state='ready'; t.state='dead'
            s.iready(t); t.pc=t.npc=s.RET
            e=s.icall_module(t,p,ab,done)
            if e is not None: c.state='ready'; t.state='dead'; return e
            return None
        if name=='printf': s.out('EE:'+s.fmt(m,m.cstr(a32[0]),a32[1:])); return 0
        if name=='exists': return int(os.path.isfile(s.hostpath(m.cstr(a32[0]))))
        if name in s.strfn: s.calls.append((name,m.cstr(a32[0]),*a32[1:3])); return 0x100+len(s.calls)
        if name=='check': s.calls.append(('check',m.cstr(a32[0]),a32[1])); return 0
        s.calls.append((name,*a32[:3])); return 0x100+len(s.calls)
    strfn={'inner'}; internal=True
    # ---- main loop
    def interrupt(s,c):
        for cause,fn in s.intc:
            if cause!=2: continue
            t=Ctx(fn,0x1ff0000,-1); t.r[4]=2; t.r[31]=0x1fffff0 ; k=0
            st=s.ee.status; s.ee.status&=~0x10000; s.ee.status&=~0x18
            while t.pc!=0x1fffff0:
                s.ee.step(t); k+=1; assert k<500
            s.ee.status=st
    def run(s,limit=60_000_000,until=None):
        s.done=False; n=0; nextvb=s.vblank_every
        while not s.done:
            rd=[t for t in s.et if t.state=='ready']
            t=min(rd,key=lambda x:x.prio) if rd else None
            for _ in range(48):
                if t and t.state=='ready': s.ee.step(t)
                else: s.ee.count+=8
            s.now=s.ee.count
            if s.now>=nextvb and s.ee.status&0x10000:
                nextvb=s.now+s.vblank_every
                if s.intc_on&4: s.interrupt(t)
            for x in s.it:
                if x.state=='delay' and x.wait<=s.now: s.iready(x)
            for _ in range(48):
                rd=[x for x in s.it if x.state=='ready']
                if not rd: break
                x=min(rd,key=lambda x:(x.prio,x.order))
                for _ in range(8):
                    if x.state!='ready': break
                    s.istep(x)
            n+=48
            if n>limit: raise Fault('simulation did not finish; EE pcs '+' '.join(f'{t.pc:08x}:{t.state}' for t in s.et)+' IOP '+' '.join(f'{x.pc:x}:{x.state}' for x in s.it))
            if until and until(s): return
    def load_elf(s,path):
        d=open(path,'rb').read(); entry,phoff=struct.unpack_from('<II',d,24); phn=struct.unpack_from('<H',d,44)[0]
        for i in range(phn):
            p=struct.unpack_from('<8I',d,phoff+32*i)
            if p[0]==1: s.eemem[p[2]:p[2]+p[4]]=d[p[1]:p[1]+p[4]]
        return entry
    def pnach(s,path):
        for l in open(path):
            q=re.match(r'\s*patch=0,EE,([0-9A-Fa-f]{8}),word,([0-9A-Fa-f]{8})\s*$',l)
            if q: struct.pack_into('<I',s.eemem,int(q[1],16),int(q[2],16))

# ======================================================================
HERE=os.path.dirname(os.path.abspath(__file__)); ROOT=os.path.dirname(HERE)
sys.path[:0]=[HERE,ROOT+'/tools']
import game, gen_ld

class Tests:
    """Shared by the generic tests below and games/<id>/test/checks.py."""
    def __init__(t,gid,ref=None,verbose=False):
        t.id=gid; t.g=game.load(f'{ROOT}/games/{gid}/game.toml'); t.ref=ref; t.v=verbose; t.bad=0; t.strfn=set()
        t.B=f'{ROOT}/build/{gid}'; t.dist=f'{ROOT}/dist/{gid}'; t.D='irxme/'+gid
        t.EARLY=f"{t.dist}/patches/{t.g['crc']}.IrxLoader.pnach"
        t.LATE=f"{t.dist}/patches/{t.g['crc']}.IrxLoaderLate.pnach" if t.g['late_trigger'] is not None else None
    def ok(t,name,c,info=''):
        print(('PASS ' if c else 'FAIL ')+name+(f'\n     {info}' if not c else '')); t.bad+=not c
    def machine(t,host,scenario,pnach,ref=False):
        m=Machine(host,not t.v); m.names={i:n for n,_,i in gen_ld.functions(t.id)}|{0:'load_module'}
        m.strfn=Machine.strfn|t.strfn; m.ref=m.ee.loose=ref; m.internal=t.g['load_module']!=t.g['load_module_hook']
        e=m.load_elf(f'{t.B}/test/game_{scenario}.elf')
        for a,old,_,_ in t.g['patches']: struct.pack_into('<I',m.eemem,a,old)
        if pnach: m.pnach(pnach)
        c=m.enew(e,0x1fe0000,1); c.r[28]=0x7f0000; c.r[4]=1
        return m
    def tree(t,plugins,files=()):
        """A folder as it would be next to the game."""
        import tempfile,shutil
        d=tempfile.mkdtemp(); shutil.copytree(t.dist+'/next_to_game/irxme',d+'/irxme')
        for p in ('testplug','anyplug'): shutil.copy(f'{t.B}/test/{p}/{p}.irx',f'{d}/{t.D}')
        shutil.copy(t.B+'/test/wrong/template.irx',f'{d}/{t.D}/wrong.irx')
        open(f'{d}/{t.D}/plugins.txt','w',newline='').write(plugins)
        for f in files:
            os.makedirs(os.path.dirname(d+'/'+f),exist_ok=True); open(d+'/'+f,'w').write('x')
        return d
    @staticmethod
    def norm(calls):
        """Calls the game made, without the loader's own and with paths in one spelling."""
        o=[]
        for c in calls:
            if c[0]=='sceSifLoadModule' and c[1].startswith('host:irxme'): continue
            o.append(tuple(x.replace('\\','/').replace('host:./','host:').replace('host://','host:/').replace('host:/','host:') if isinstance(x,str) else x for x in c))
        return o
    @staticmethod
    def boots(calls): return [c for c in calls if c[0]=='sceSifLoadModule' and c[1].startswith('host:irxme')]
    @staticmethod
    def reboot_after(n):
        def f(m):
            if len(m.calls)<n: return False
            m.it.clear(); m.iopmem[:]=bytes(len(m.iopmem)); return True
        return f

def generic(t):
    ok,norm=t.ok,t.norm; F=['IRX/SOUND.IRX','mods/x/IRX/MISSING.IRX']
    args=lambda cs:[c[:2] if c[0]!='sceSifLoadModule' else c for c in cs]   # drop registers the caller never set
    d=t.tree('# comment\r\n\r\nhostfs.irx -v\r\n',F)
    plain=t.machine(d,'basic',None); plain.run(); P=args(norm(plain.calls))
    m=t.machine(d,'basic',t.EARLY); m.run(); N=args(norm(m.calls)); log=''.join(m.log)
    for c in N: print('    ',c)
    ok('loader ran exactly once, from this game\'s own folder',[c[1] for c in t.boots(m.calls)]==[f'host:{t.D}/irxme.irx'],t.boots(m.calls))
    w=struct.unpack_from('<I',m.eemem,0x300060)[0],struct.unpack_from('<I',plain.eemem,0x300060)[0]
    ok('displaced entry instructions still run',w[0]==w[1],w)
    ok('memory patches applied',all(struct.unpack_from('<I',m.eemem,a)[0]==n for a,_,n,_ in t.g['patches']))
    ok('module replacement',N==[('sceSifLoadModule','host:IRX/SOUND.IRX',c[2]) if c[0]=='sceSifLoadModule' and c[1].startswith('cdrom0') and 'SOUND' in c[1] else c for c in P] and N!=P,N)
    ok('callee-saved registers kept (128 bit)',m.calls.count(('check','kept',1))==1)
    m=t.machine(t.tree('hostfs.irx root=mods/x\n',F),'basic',t.EARLY); m.run()
    ok('root= looks in another folder',[c[1] for c in norm(m.calls) if c[0]=='sceSifLoadModule']==['cdrom0:/IRX/SOUND.IRX;1','host:mods/x/IRX/MISSING.IRX','cdrom0:/IRX/SOUND.IRX;1','host0:IRX/SOUND.IRX','cdrom0:/IRX/SOUND.IRX;1'],norm(m.calls))
    m=t.machine(t.tree('nope.irx\nanyplug.irx\n'),'basic',t.EARLY); m.run(); log=''.join(m.log)
    ok('missing plugin: skipped, the next one loads',args(norm(m.calls))==P and 'load failed' in log and '[any] works' in log,log)
    m=t.machine(t.tree('wrong.irx\nanyplug.irx\n'),'basic',t.EARLY); m.run(); log=''.join(m.log)
    ok('plugin for another game is refused',args(norm(m.calls))==P and 'wrong.irx: not loaded, it was built for' in log and '[template]' not in log and '[any] works' in log,log)
    print('     '+next((l for l in log.splitlines() if 'not loaded' in l),''))
    d=t.tree('anyplug.irx\n'); e=f'{d}/{t.D}/irxme.irx'
    import glob; o=[p for p in glob.glob(ROOT+'/dist/*/next_to_game/irxme/*/irxme.irx') if f'/{t.id}/' not in p]
    if o:
        open(e,'wb').write(open(o[0],'rb').read()); m=t.machine(d,'basic',t.EARLY); before=bytes(m.eemem); m.run(); log=''.join(m.log)
        ok('core of another game: refuses, game runs unmodified',args(norm(m.calls))==P and 'wrong game' in log and '[any]' not in log,log)
    else: print('SKIP core of another game (build a second game first: make all-games)')
    os.remove(e); m=t.machine(d,'basic',t.EARLY); m.run()
    ok('missing core (host fs off): game runs unmodified',args(norm(m.calls))==P)
    # SDK
    d=t.tree('testplug.irx one two'); m=t.machine(d,'sdk',t.EARLY); m.run()
    ck={c[1]:s32(c[2]) for c in m.calls if c[0]=='check'}; log=''.join(m.log)
    want=dict(sum9=385,sum9again=145,pickf=0x41000000,nested=40,mid=101,skip=0x1234,kept=1,native=0x7777,thread=1,frames=1)
    ok('SDK self-test: memory, alloc, call, hooks, threads, frames',all(ck.get(k)==x for k,x in want.items()) and 'FAIL' not in log and 'late:' in log,(ck,log))
    print('     '+' | '.join(l for l in log.splitlines() if 'checks' in l))
    ok('stack always 16-byte aligned, also in plugins\' C code',not m.ee.unaligned,[hex(x) for x in sorted(m.ee.unaligned)][:12])
    ok('native hook reached original with changed argument',any(c[0]=='tb' and c[1]==43 for c in m.calls))
    ok('nested callback saw inner function',any(c[0]=='inner' and c[1]=='in-nested' for c in m.calls))
    import random
    fails=[]
    for seed in range(6):
        m=t.machine(t.tree('testplug.irx one two'),'sdk',t.EARLY); rnd=random.Random(seed); st=[0,False]
        def lossy(st=st,rnd=rnd,m=m):
            if m.ee.count>=st[0]: st[1]=not st[1]; st[0]=m.ee.count+rnd.randrange(200,30000 if not st[1] else 6000)
            return st[1]
        m.ee.lossy=lossy
        try: m.run(limit=25_000_000)
        except Exception as x: fails.append((seed,str(x)[:80])); continue
        if 'late:' not in ''.join(m.log) or 'FAIL' in ''.join(m.log): fails.append(seed)
    ok('survives dropped EE->IOP writes (module loading in PCSX2)',not fails,fails)
    m=t.machine(t.tree('hostfs.irx\ntemplate.irx\nee_payload.irx\n',F),'basic',t.EARLY); m.run(); log=''.join(m.log)
    ok('hostfs + template + ee_payload on the same function',args(norm(m.calls))==N and '[template] 4 argument bytes' in log and t.g['name'] in log,log)
    m=t.machine(t.tree('hostfs.irx\n',F),'basic',t.EARLY); m.run(until=t.reboot_after(8)); m.run()
    ok('IOP reboot: game carries on without mods',m.calls[-1][1]=='end',m.calls[-3:])

def main():
    import argparse, importlib.util
    a=argparse.ArgumentParser(); a.add_argument('game'); a.add_argument('--ref'); a.add_argument('-v',action='store_true'); a=a.parse_args()
    t=Tests(a.game,a.ref,a.v); print(f'=== {t.g["name"]}'); generic(t)
    f=f'{ROOT}/games/{a.game}/test/checks.py'
    if os.path.exists(f):
        sp=importlib.util.spec_from_file_location('checks',f); mod=importlib.util.module_from_spec(sp); sp.loader.exec_module(mod); mod.run(t)
    print(f'\n{t.id}: all passed' if not t.bad else f'\n{t.id}: {t.bad} FAILED'); sys.exit(bool(t.bad))
if __name__=='__main__': main()
