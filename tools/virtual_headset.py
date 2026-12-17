"""SteamVR with its own virtual headset (the "null" driver), apart from the user's SteamVR, for tests of the headset mode.

Usage: virtual_headset.py start [--hz 120] [--width 3400 --height 3468] | stop | state

A separate instance: its settings, logs and path registry lie in <work>/toolchain/virtual_headset (VR_CONFIG_PATH,
VR_LOG_PATH, VR_PATHREG_OVERRIDE), no driver of the user's is loaded (no PSVR2, no Virtual Desktop), and the user's
steamvr.vrsettings and openvrpaths.vrpath are not touched. It runs on the hidden desktop of the tests (background.py),
its windows with it. start refuses while a SteamVR runs already: only one can. The programs it started are written down
(pids.json) and stop ends only those. environment() is what the game needs to find it.
"""
import argparse, json, os, subprocess, sys, time
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
import background  # noqa: E402

# SteamVR's folder: the environment variable NFS5VR_STEAMVR, or the usual place on C: or D:
STEAMVR = Path(os.environ.get('NFS5VR_STEAMVR') or next((p for p in (Path(d + r':\Program Files (x86)\Steam\steamapps\common\SteamVR') for d in 'CD') if p.exists()),
                                                        r'C:\Program Files (x86)\Steam\steamapps\common\SteamVR'))
HOME = TOOLS.parents[1] / 'toolchain' / 'virtual_headset'
NAMES = ('vrserver.exe', 'vrcompositor.exe', 'vrmonitor.exe', 'vrwebhelper.exe', 'vrdashboard.exe', 'vrserverhelper.exe', 'vrstartup.exe')


def running():
    """{pid: name} of every SteamVR program now."""
    out = subprocess.run(['tasklist', '/fo', 'csv', '/nh'], capture_output=True, text=True, errors='replace').stdout
    rows = [l.strip('"').split('","') for l in out.splitlines() if l.startswith('"')]
    return {int(r[1]): r[0].lower() for r in rows if r[0].lower() in NAMES}


def environment(head='level'):
    """head: 'level' (upright, still), 'sway' (looks about), '' (as the headset says: upside down)."""
    return {'NFS5_XR_TEST_HEAD': head, 'VR_CONFIG_PATH': str(HOME / 'config'), 'VR_LOG_PATH': str(HOME / 'logs'), 'VR_PATHREG_OVERRIDE': str(HOME / 'openvrpaths.vrpath'),
            'XR_RUNTIME_JSON': str(STEAMVR / 'steamxr_win32.json'), 'NFS5_XR_FORCE_RENDER': '1'}


def start(hz=120, width=3400, height=3468):
    if running():
        raise SystemExit(f'SteamVR is running already: {running()}')
    for d in ('config', 'logs'):
        (HOME / d).mkdir(parents=True, exist_ok=True)
    (HOME / 'config' / 'steamvr.vrsettings').write_text(json.dumps({
        'steamvr': {'requireHmd': True, 'forcedDriver': 'null', 'activateMultipleDrivers': False, 'enableHomeApp': False, 'showMirrorView': False, 'motionSmoothing': False,
                    'supersampleManualOverride': True, 'supersampleScale': 1.0, 'startDashboardFromAppLaunch': False, 'startOverlayAppsFromDashboard': False, 'blockUsbRuntimePowerManagement': False},
        'driver_null': {'enable': True, 'loadPriority': 1000, 'serialNumber': 'NFS5 virtual headset', 'modelNumber': 'NFS5 virtual headset', 'windowX': 0, 'windowY': 0, 'windowWidth': 1600, 'windowHeight': 816,
                        'renderWidth': width, 'renderHeight': height, 'secondsFromVsyncToPhotons': 0.011, 'displayFrequency': float(hz)},
        'audio': {'setOsDefaultPlaybackDevice': False, 'setOsDefaultRecordingDevice': False, 'enablePlaybackMirror': False},
        'dashboard': {'enableDashboard': False}, 'power': {'pauseCompositorOnStandby': False, 'turnOffScreensTimeout': 0}}, indent=1))
    (HOME / 'openvrpaths.vrpath').write_text(json.dumps({'config': [str(HOME / 'config')], 'external_drivers': [], 'jsonid': 'vrpathreg', 'log': [str(HOME / 'logs')], 'runtime': [str(STEAMVR)], 'version': 1}, indent=1))
    old = {k: os.environ.get(k) for k in environment()}
    os.environ.update({k: v for k, v in environment().items() if k.startswith('VR_')})
    try:
        p = background.Process(STEAMVR / 'bin' / 'win64' / 'vrserver.exe', STEAMVR / 'bin' / 'win64', '--keepalive', stay=True)
    finally:
        for k, v in old.items():
            os.environ.pop(k, None) if v is None else os.environ.__setitem__(k, v)
    t0 = time.time()
    while time.time() - t0 < 20 and p.poll() is None and 'vrserver.exe' not in running().values():
        time.sleep(.3)
    time.sleep(3)
    note()
    return p


def note():
    """Everything of SteamVR that runs now is this instance's (start made sure none did before)."""
    (HOME / 'pids.json').write_text(json.dumps(running()))


def stop():
    f = HOME / 'pids.json'
    mine = {int(k): v for k, v in json.loads(f.read_text()).items()} if f.exists() else {}
    now = running()
    if mine and any(now.get(p) == n for p, n in mine.items() if n == 'vrserver.exe'):   # its server still runs: what runs is its
        mine.update(now)
    for pid, name in mine.items():
        if now.get(pid) == name:
            subprocess.run(['taskkill', '/PID', str(pid), '/F'], capture_output=True)
    time.sleep(1)
    f.unlink(missing_ok=True)
    return running()


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('what', choices=('start', 'stop', 'state'))
    ap.add_argument('--hz', type=int, default=120), ap.add_argument('--width', type=int, default=3400), ap.add_argument('--height', type=int, default=3468)
    a = ap.parse_args()
    if a.what == 'start':
        start(a.hz, a.width, a.height)
    elif a.what == 'stop':
        stop()
    print(running())
