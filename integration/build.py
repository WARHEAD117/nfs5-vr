from pathlib import Path
import hashlib,json,subprocess,sys
H=Path(__file__).resolve().parent
V=H/'vendor/candidate_v2/capture'
O=V/'frozen_dependencies'
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from paths import ZIG
Z=ZIG
D=H.parent/'backend/dx11z_live_native.dll'
digest=hashlib.sha256(D.read_bytes()).hexdigest() if D.exists() else '0'*64
guard=(V/'capture_source/lab_guard.hpp').read_text().replace('f88a245c72199860f86a35a23bae6d09eda2cbda356acb4a0d6d76fdb719d959',digest).replace('indexed_geometry.enabled','preview.enabled').replace('indexed_geometry.arm','preview.arm')
(H/'live_guard.hpp').write_text(guard)
subprocess.run([sys.executable,'-B',str(H/'make_observer.py')],check=True)
(H/'runs').mkdir(exist_ok=True)
args=[str(Z),'c++','-target','x86-windows-gnu','-std=c++23','-O2','-mstackrealign','-msse2','-Wall','-Wextra','-Werror','-Wno-unused-function','-DNFS5_FAST_READ',
 '-I'+str(H),'-I'+str(V/'capture_source'),'-I'+str(V/'material_contract'),'-I'+str(O/'indexed_capture'),'-I'+str(O/'native_capture'),'-I'+str(O/'source_camera'),'-I'+str(O/'scene_audit'),'-I'+str(O/'diagnostics'),
 '-shared',str(H/'observer.cpp'),str(H/'fast_read.cpp'),str(H/'vr_input.cpp'),str(H/'dinput_fix.cpp'),str(V/'capture_source/patch_transaction.cpp'),'-lbcrypt','-luser32','-o',str(H/'LiveNative.asi')]
p=subprocess.run(args,cwd=H,capture_output=True,text=True,encoding='utf-8',errors='replace')
(H/'build_log.txt').write_text(p.stdout+p.stderr)
print(p.stdout+p.stderr,flush=True)
if p.returncode:raise SystemExit(p.returncode)
inputs={str(p.relative_to(H.parent)):hashlib.sha256(p.read_bytes()).hexdigest()for folder in [H,H.parent/'producer',H.parent/'lifecycle',H.parent/'presentation',H.parent/'backend/include']for p in folder.rglob('*')if p.is_file()and p.suffix in('.cpp','.hpp','.h','.inc')}
(H/'build_receipt.json').write_text(json.dumps({'driver':str(D),'pending_driver':not D.exists(),'driver_sha256':digest,'asi_sha256':hashlib.sha256((H/'LiveNative.asi').read_bytes()).hexdigest(),'inputs':inputs,'command':args},indent=2)+'\n')
print('live observer built',flush=True)
