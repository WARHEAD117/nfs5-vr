from pathlib import Path
import subprocess, json, hashlib, os, re, sys
sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from paths import ZIG
env = os.environ.copy()
env['ZIG_GLOBAL_CACHE_DIR'] = str(HERE / 'compiler_cache')
base = [str(ZIG), 'c++', '-std=c++23', '-O2', '-DWIN32_LEAN_AND_MEAN', '-DNOMINMAX', '-Isdk/include', '-Inative_gpu', '-Iframe_packet', '-Imaterial_gpu']
tests = {'xr_lifecycle': ['xr/xr_lifecycle_test.cpp', 'xr/xr_d3d11_bridge.cpp'], 'gpu_retirement': ['test_retirement.cpp'], 'mirror_glass': ['test_mirror_glass.cpp'], 'dash_gauges': ['test_dash_gauges.cpp'], 'xr_consumer': ['test_xr_consumer.cpp', 'live_consumer.cpp', 'hud_capture.cpp', 'xr/xr_d3d11_bridge.cpp', 'material_gpu/material_snapshot.cpp', 'frame_packet/frame_packet.cpp', 'native_gpu/native_pipeline.cpp']}
records = []
for arch in ['x86', 'x86_64']:
    for name, sources in tests.items():
        out = f'{name}_{arch}.exe'
        cmd = base + ['-target', arch + '-windows-gnu'] + (['-mstackrealign', '-msse2'] if arch == 'x86' else []) + sources + ['-ld3d11', '-ldxgi', '-luuid', '-luser32', '-o', out]
        r = subprocess.run(cmd, cwd=HERE, env=env, capture_output=True, text=True, timeout=120)
        (HERE / f'{name}_{arch}_build.txt').write_text(r.stdout + r.stderr)
        assert r.returncode == 0, r.stderr
        r = subprocess.run([str(HERE / out)], cwd=HERE, capture_output=True, text=True, timeout=30)
        (HERE / f'{name}_{arch}_results.txt').write_text(r.stdout + r.stderr)
        assert r.returncode == 0, r.stdout
        records.append({'arch': arch, 'test': name, 'result': re.search('RESULT.*', r.stdout)[0], 'command': cmd, 'exeSHA256': hashlib.sha256((HERE/out).read_bytes()).hexdigest()})
        print(records[-1]['result'])
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()
inputs = set(sum(tests.values(), [])) | {'include/live_protocol.hpp', 'xr/xr_d3d11_bridge.h', 'head_pose/seated_pose.hpp', 'hud_capture.hpp', 'gpu_retirement.hpp', 'frame_packet/frame_packet.hpp', 'native_gpu/native_pipeline.hpp', 'driver/src/mirror_glass.hpp', 'driver/src/mirror_glass_table.hpp', 'driver/src/hand_triangles.hpp', 'driver/src/hand_table.hpp', 'driver/src/dash_gauges.hpp', 'driver/src/dash_gauges_table.hpp', 'dash_gauges_fixture.hpp', 'driver/src/hud_layout.hpp', 'hud_panels_layer.hpp'}
record = {'passed': True, 'injectedRuntimeOnly': True, 'realHardwareGPU': True, 'actualHMDorRuntimeStarted': False, 'records': records, 'sourceHashes': {n: sha(HERE/n) for n in sorted(inputs)}, 'currentDLLSHA256': sha(HERE/'dx11z_live_native.dll')}
(HERE/'xr_fixture_receipt.json').write_text(json.dumps(record, indent=2) + '\n')
