# Sampling profiler for the running 32-bit nfs5.exe: suspends the busiest thread ~1000x/s,
# records EIP plus an EBP-chain stack, and reports time by module, by nfs5/driver function
# bucket, and (for samples inside system waits) by the first game/driver caller.
#   python sample_profile.py --delay 40 --seconds 15 --out prof.json
import argparse,ctypes as C,ctypes.wintypes as W,json,time,collections,sys
k=C.WinDLL('kernel32',use_last_error=True);psapi=C.WinDLL('psapi',use_last_error=True);winmm=C.WinDLL('winmm')
class FLOATING(C.Structure):_fields_=[('a',C.c_byte*112)]
class WOW64_CONTEXT(C.Structure):
    _fields_=[('ContextFlags',W.DWORD),('Dr',W.DWORD*6),('Float',FLOATING),('SegGs',W.DWORD),('SegFs',W.DWORD),('SegEs',W.DWORD),('SegDs',W.DWORD),
              ('Edi',W.DWORD),('Esi',W.DWORD),('Ebx',W.DWORD),('Edx',W.DWORD),('Ecx',W.DWORD),('Eax',W.DWORD),('Ebp',W.DWORD),('Eip',W.DWORD),('SegCs',W.DWORD),('EFlags',W.DWORD),('Esp',W.DWORD),('SegSs',W.DWORD),('Ext',C.c_byte*512)]
class THREADENTRY32(C.Structure):_fields_=[('dwSize',W.DWORD),('cntUsage',W.DWORD),('th32ThreadID',W.DWORD),('th32OwnerProcessID',W.DWORD),('tpBasePri',W.LONG),('tpDeltaPri',W.LONG),('dwFlags',W.DWORD)]
class PROCESSENTRY32W(C.Structure):_fields_=[('dwSize',W.DWORD),('cntUsage',W.DWORD),('th32ProcessID',W.DWORD),('th32DefaultHeapID',C.c_void_p),('th32ModuleID',W.DWORD),('cntThreads',W.DWORD),('th32ParentProcessID',W.DWORD),('pcPriClassBase',W.LONG),('dwFlags',W.DWORD),('szExeFile',W.WCHAR*260)]
class MODINFO(C.Structure):_fields_=[('base',C.c_void_p),('size',W.DWORD),('entry',C.c_void_p)]
k.OpenProcess.restype=W.HANDLE;k.OpenThread.restype=W.HANDLE;k.CreateToolhelp32Snapshot.restype=W.HANDLE
def find_pid(name='nfs5.exe'):
    s=k.CreateToolhelp32Snapshot(2,0);e=PROCESSENTRY32W();e.dwSize=C.sizeof(e);ok=k.Process32FirstW(s,C.byref(e));pid=0
    while ok:
        if e.szExeFile.lower()==name:pid=e.th32ProcessID
        ok=k.Process32NextW(s,C.byref(e))
    k.CloseHandle(s);return pid
def threads(pid):
    s=k.CreateToolhelp32Snapshot(4,0);e=THREADENTRY32();e.dwSize=C.sizeof(e);ok=k.Thread32First(s,C.byref(e));out=[]
    while ok:
        if e.th32OwnerProcessID==pid:out.append(e.th32ThreadID)
        ok=k.Thread32Next(s,C.byref(e))
    k.CloseHandle(s);return out
def cpu(h):
    a,b,c,d=W.FILETIME(),W.FILETIME(),W.FILETIME(),W.FILETIME();k.GetThreadTimes(h,C.byref(a),C.byref(b),C.byref(c),C.byref(d))
    return (c.dwHighDateTime<<32|c.dwLowDateTime)+(d.dwHighDateTime<<32|d.dwLowDateTime)
def modules(ph):
    arr=(C.c_void_p*1024)();need=W.DWORD();psapi.EnumProcessModulesEx(ph,arr,C.sizeof(arr),C.byref(need),1);out=[]
    for i in range(need.value//C.sizeof(C.c_void_p)):
        n=C.create_unicode_buffer(260);psapi.GetModuleBaseNameW(ph,C.c_void_p(arr[i]),n,260);mi=MODINFO();psapi.GetModuleInformation(ph,C.c_void_p(arr[i]),C.byref(mi),C.sizeof(mi))
        out.append((mi.base or 0,mi.size,n.value.lower()))
    return sorted(out)
def main():
    ap=argparse.ArgumentParser();ap.add_argument('--delay',type=float,default=40);ap.add_argument('--seconds',type=float,default=15);ap.add_argument('--out',required=True);ap.add_argument('--rank',type=int,default=0,help='0 = busiest thread, 1 = second busiest, ...');ap.add_argument('--tid',type=int,default=0,help='thread id to sample (e.g. the observer status "thread": the game render thread)');a=ap.parse_args()
    t0=time.time();pid=0
    while not pid and time.time()-t0<60:pid=find_pid();time.sleep(.5)
    if not pid:sys.exit('nfs5 not running')
    time.sleep(a.delay);ph=k.OpenProcess(0x0410,False,pid);mods=modules(ph)
    hs={t:k.OpenThread(0x0002|0x0008|0x0040,False,t) for t in threads(pid)};c0={t:cpu(h) for t,h in hs.items()};time.sleep(1);use={t:(cpu(h)-c0[t])/1e5 for t,h in hs.items()};ranked=sorted(use,key=use.get,reverse=True);print('threads (CPU % over 1 s):',[(t,round(use[t])) for t in ranked[:6]],file=sys.stderr);busy=a.tid if a.tid in hs else ranked[min(a.rank,len(ranked)-1)]
    h=hs[busy];winmm.timeBeginPeriod(1);ctx=WOW64_CONTEXT();samples=[];end=time.time()+a.seconds;buf=(W.DWORD*2)()
    def rd(addr):
        n=C.c_size_t();return list(buf) if k.ReadProcessMemory(ph,C.c_void_p(addr),buf,8,C.byref(n)) else None
    while time.time()<end:
        if k.Wow64SuspendThread(h)==0xFFFFFFFF:break
        ctx.ContextFlags=0x10001
        if k.Wow64GetThreadContext(h,C.byref(ctx)):
            stack=[ctx.Eip];ebp=ctx.Ebp;top=rd(ctx.Esp);
            if top:stack.append(top[0])  # leaf frames without EBP setup: the return address at ESP
            for _ in range(24):
                v=rd(ebp)
                if not v or v[0]<=ebp:break
                stack.append(v[1]);ebp=v[0]
            samples.append(stack)
        k.ResumeThread(h);time.sleep(.001)
    winmm.timeEndPeriod(1)
    def mod(addr):
        for b,s,n in mods:
            if b<=addr<b+s:return n,addr-b
        return '?',addr
    game={'nfs5.exe','dx7z.dll','livenative.asi','nfs5.dll','desktophud.asi','d3d11.dll','dxgi.dll','openxr_loader.dll'}
    bym=collections.Counter();byf=collections.Counter();wait=collections.Counter();chain=collections.Counter();raw=collections.Counter();incl=collections.Counter();stacks=collections.Counter()
    for st in samples:
        m,o=mod(st[0]);bym[m]+=1;stacks[';'.join('%s+%x'%mod(a3) for a3 in st)]+=1
        if m in game:byf[f'{m}+{o&~0xff:x}']+=1;raw[f'{m}+{o:x}']+=1
        seen2=set()  # every game module address on the frame-pointer chain (callers, where frames are kept)
        for a2 in st:
            m2,o2=mod(a2)
            if m2 in game and (m2,o2) not in seen2:incl[f'{m2}+{o2:x}']+=1;seen2.add((m2,o2))
        else:
            for a2 in st[1:]:
                m2,o2=mod(a2)
                if m2 in game:wait[f'{m}<-{m2}+{o2:x}']+=1;break
            else:wait[f'{m}<-?']+=1
        # inclusive: first nfs5.exe caller anywhere on the stack
        seen=set()
        for a2 in st:
            m2,o2=mod(a2)
            if m2=='nfs5.exe':
                key=f'nfs5+{o2:x}'
                if key not in seen:chain[key]+=1;seen.add(key)
    n=len(samples);pct=lambda c:[(x,round(100*v/n,1)) for x,v in c.most_common(25)]
    r={'pid':pid,'thread':busy,'samples':n,'modules':pct(bym),'functions':pct(byf),'waits':pct(wait),'nfs5Inclusive':pct(chain),'raw':dict(raw),'stackAddresses':dict(incl),'stacks':dict(stacks)}
    json.dump(r,open(a.out,'w'),indent=1);print(json.dumps({k2:r[k2] for k2 in ['samples','modules','waits']},indent=0))
main()
