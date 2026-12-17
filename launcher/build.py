"""Build NFS5 VR Launcher.exe (src/launcher) with zig: python launcher/build.py"""
from pathlib import Path
import subprocess, sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from paths import ZIG
OUT = HERE / 'NFS5 VR Launcher.exe'
cmd = [str(ZIG), 'c++', '-target', 'x86_64-windows-gnu', '-O2', '-std=c++17', '-fno-exceptions', '-s',
       str(HERE / 'launcher.cpp'), str(HERE / 'launcher.rc'), '-o', str(OUT),
       '-luser32', '-lgdi32', '-lcomctl32', '-lshell32', '-ladvapi32', '-Wl,--subsystem,windows']
r = subprocess.run(cmd, cwd=HERE, capture_output=True, text=True, encoding='utf-8', errors='replace')
sys.stdout.write(r.stdout + r.stderr)
if r.returncode: sys.exit(r.returncode)
print('built', OUT)
