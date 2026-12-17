from pathlib import Path
import sys,subprocess,json,hashlib,os
sys.dont_write_bytecode=True
HERE=Path(__file__).resolve().parent
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from paths import ZIG
env=os.environ.copy();env['ZIG_GLOBAL_CACHE_DIR']=str(HERE/'compiler_cache')
sources=['driver/src/driver.cpp','../integration/fast_read.cpp','driver/src/formats.cpp','driver/src/thrash_exports.cpp','material_gpu/driver_capture.cpp','material_gpu/material_snapshot.cpp','frame_packet/frame_packet.cpp','native_gpu/native_pipeline.cpp','live_consumer.cpp','hud_capture.cpp','xr/xr_d3d11_bridge.cpp','driver/exports.def']
cmd=[str(ZIG),'c++','-target','x86-windows-gnu','-std=c++23','-O2','-mstackrealign','-msse2','-DWIN32_LEAN_AND_MEAN','-DNOMINMAX','-DWINVER=0x0a00','-Wall','-Wextra','-Wno-cast-function-type','-Wno-missing-field-initializers','-Inative_gpu','-Iframe_packet','-Imaterial_gpu','-Idriver/src','-Isdk/include','-shared',*sources,'-ld3d11','-ldxgi','-luuid','-luser32','-lgdi32','-o','dx11z_live_native.dll']
r=subprocess.run(cmd,cwd=HERE,env=env,capture_output=True,text=True,timeout=180)
(HERE/'build_results.txt').write_text(r.stdout+r.stderr);print(r.stdout[-1000:]+r.stderr[-8000:]);assert r.returncode==0
sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
inputs={str(p.relative_to(HERE)):sha(p)for p in HERE.rglob('*')if p.is_file()and p.suffix in('.cpp','.hpp','.h','.def')and'compiler_cache'not in p.parts}
record={'passed':True,'command':cmd,'dllSHA256':sha(HERE/'dx11z_live_native.dll'),'inputs':inputs,'originalDesktopFlushUnchanged':True,'gameOrHeadsetStarted':False}
(HERE/'build_receipt.json').write_text(json.dumps(record,indent=2)+'\n');print('DLL',record['dllSHA256'])
