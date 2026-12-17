"""Offline HUD build/ABI checks. Does not load the game, renderer, or installed ASIs."""
from pathlib import Path
import argparse, datetime, hashlib, json, os, re, struct, subprocess, sys
HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE.parent/'tools'))
from paths import GAME,ZIG
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--zig',type=Path)
parser.add_argument('--game',type=Path)
args=parser.parse_args()
zig=args.zig or ZIG
game=args.game or (GAME/'nfs5.exe' if (GAME/'nfs5.exe').exists() else None)

def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def run(name,argv,retry=False):
    logs=[]
    for _ in range(8 if retry else 1):
        p=subprocess.run([str(x) for x in argv],cwd=HERE,capture_output=True,text=True,encoding='utf-8',errors='replace')
        logs.append(p.stdout+p.stderr)
        if p.returncode==0 or not(retry and 'fixture allocation failed:' in p.stdout):break
    (HERE/(name+'.txt')).write_text('\n'.join(logs),encoding='utf-8')
    print(name,p.returncode,p.stdout[-1500:],p.stderr[-1500:],flush=True)
    if p.returncode:raise SystemExit(p.returncode)
    return {'exit':p.returncode,'attempts':len(logs),'log_sha256':sha(HERE/(name+'.txt'))}

source=(HERE/'desktop_hud.c').read_text(encoding='utf-8')
sites=(HERE/'hud_sites.h').read_text(encoding='utf-8')
required=source[source.index('static const Signature required[]='):source.index('static Patch patches')]
preflight=[]
if game:
    raw=game.read_bytes()
    assert hashlib.sha256(raw).hexdigest()=='c318af393d4c2b7071a820ca3d69e956bbd94769b6e5c2e3e49f498ecbc94906'
    nt=struct.unpack_from('<I',raw,0x3c)[0]
    sections=struct.unpack_from('<H',raw,nt+6)[0]
    optsize=struct.unpack_from('<H',raw,nt+20)[0]
    secbase=nt+24+optsize
    def at(va,n):
        rva=va-0x400000
        for i in range(sections):
            s=secbase+i*40
            vsize,vaddr,rsize,roff=struct.unpack_from('<4I',raw,s+8)
            if vaddr<=rva<vaddr+max(vsize,rsize):
                off=roff+rva-vaddr
                return raw[off:off+n]
        raise AssertionError(hex(va))
    for a,n,v in re.findall(r'\{(0x[0-9a-f]+),(\d+),\{([^}]+)\}\}',required):
        expected=bytes(int(x.strip(),0) for x in v.split(','))
        assert at(int(a,0),int(n))==expected,a
        preflight.append({'site':a,'kind':'required','match':True})
    for a,v,n,operand,axis in re.findall(r'\{(0x[0-9A-Fa-f]+),\{([^}]+)\},(\d+),(\d+),(\d+)\}',sites):
        expected=bytes(int(x.strip(),0) for x in v.split(','))
        assert at(int(a,0),int(n))==expected,a
        preflight.append({'site':a,'kind':'HUD size','match':True})
    assert len(preflight)==96

common=[zig,'cc','-target','x86-windows-gnu','-O2','-mstackrealign','-msse2','-Wall','-Wextra','-Werror']
output=HERE/'DesktopHUD_rc3.asi'
results={}
results['build_hud']=run('build_hud',common+['-shared','desktop_hud.c','-lbcrypt','-o',output])
results['build_test']=run('build_hud_test',common+['-Wno-unused-function','hud_test.c','-lbcrypt',
                '-Wl,--image-base,0x10000000','-Wl,--stack,1048576','-o','hud_test.exe'])
results['hud_test']=run('hud_test_results',[HERE/'hud_test.exe'],True)
raw=output.read_bytes();nt=struct.unpack_from('<I',raw,0x3c)[0]
assert raw[nt:nt+4]==b'PE\0\0' and struct.unpack_from('<H',raw,nt+4)[0]==0x14c
assert struct.unpack_from('<H',raw,nt+24)[0]==0x10b and struct.unpack_from('<H',raw,nt+22)[0]&0x2000
manifest={'time_utc':datetime.datetime.now(datetime.timezone.utc).isoformat(),
          'binary':output.name,'sha256':sha(output),'license':'GPL-3.0-or-later',
          'runtime_tested_by_this_script':False,'installed_by_this_script':False,
          'real_exe_preflight':preflight,'results':results,
          'files':{p.name:sha(p) for p in HERE.iterdir() if p.is_file() and p.suffix in ('.c','.h','.py','.hpp','.ini')},
          'marker':{'file':'DesktopHUD.release','first_line':'NFS5-DX11-Desktop-v1'},
          'renderer_allowlist':'DesktopHUD.renderer.sha256','status':'DesktopHUD.status.json'}
(HERE/'hud_build_manifest.json').write_text(json.dumps(manifest,indent=2),encoding='utf-8')
print('Validated',output.name,manifest['sha256'],'current-EXE byte sites',len(preflight))
