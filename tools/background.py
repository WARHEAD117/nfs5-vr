"""Start the test copy where nobody sees it: on a Windows desktop of its own (CreateDesktop), next to the user's.

The game's window, its focus and its message boxes live on that desktop: nothing appears on the user's screen, nothing
takes the focus or the mouse, whatever they are doing. Keys and mouse go to the game's window as the window messages it
reads them from (key(), mouse()), never to Windows' own input, so they cannot end up in another program. Screen grabs
would show the user's screen, not the game: pictures come from the observer (--snaps, --snap-dense, the HUD layer).
"""
import ctypes
import ctypes.wintypes as W
import subprocess
import threading
import time

NAME = 'NFS5Test'
K = ctypes.WinDLL('kernel32', use_last_error=True)
U = ctypes.WinDLL('user32', use_last_error=True)
U.CreateDesktopW.restype = W.HANDLE
U.SetThreadDesktop.argtypes = [W.HANDLE]
U.SetForegroundWindow.argtypes = [W.HWND]
U.PostMessageW.argtypes = [W.HWND, W.UINT, W.WPARAM, W.LPARAM]
U.CreateDesktopW.argtypes = [W.LPCWSTR, W.LPCWSTR, ctypes.c_void_p, W.DWORD, W.DWORD, ctypes.c_void_p]
K.WaitForSingleObject.argtypes = [W.HANDLE, W.DWORD]
K.GetExitCodeProcess.argtypes = [W.HANDLE, ctypes.POINTER(W.DWORD)]
K.TerminateProcess.argtypes = [W.HANDLE, W.UINT]
GENERIC_ALL = 0x10000000


class STARTUPINFO(ctypes.Structure):
    _fields_ = [('cb', W.DWORD), ('lpReserved', W.LPWSTR), ('lpDesktop', W.LPWSTR), ('lpTitle', W.LPWSTR)] + \
               [(n, W.DWORD) for n in ('dwX', 'dwY', 'dwXSize', 'dwYSize', 'dwXCountChars', 'dwYCountChars', 'dwFillAttribute', 'dwFlags')] + \
               [('wShowWindow', W.WORD), ('cbReserved2', W.WORD), ('lpReserved2', ctypes.c_void_p),
                ('hStdInput', W.HANDLE), ('hStdOutput', W.HANDLE), ('hStdError', W.HANDLE)]


class PROCESS_INFORMATION(ctypes.Structure):
    _fields_ = [('hProcess', W.HANDLE), ('hThread', W.HANDLE), ('dwProcessId', W.DWORD), ('dwThreadId', W.DWORD)]


class Process:
    """The little of subprocess.Popen the tests use."""

    def __init__(self, exe, cwd, arguments='', stay=False):
        """stay: the program outlives this one; otherwise it ends with it, however that ends (a job object)."""
        self.desktop = U.CreateDesktopW(NAME, None, None, 0, GENERIC_ALL, None)   # kept open while the game runs
        if not self.desktop:
            raise ctypes.WinError(ctypes.get_last_error())
        si, pi = STARTUPINFO(), PROCESS_INFORMATION()
        si.cb, si.lpDesktop = ctypes.sizeof(si), 'WinSta0\\' + NAME
        line = ctypes.create_unicode_buffer(f'"{exe}" {arguments}'.rstrip())
        if not K.CreateProcessW(str(exe), line, None, None, False, 0, None, str(cwd), ctypes.byref(si), ctypes.byref(pi)):
            raise ctypes.WinError(ctypes.get_last_error())
        K.CloseHandle(W.HANDLE(pi.hThread))
        self.handle, self.pid = W.HANDLE(pi.hProcess), pi.dwProcessId
        if not stay:
            K.CreateJobObjectW.restype = W.HANDLE
            self.job = W.HANDLE(K.CreateJobObjectW(None, None))           # closed with this program's last breath
            limits = (ctypes.c_ubyte * (144 if ctypes.sizeof(ctypes.c_void_p) == 8 else 112))()
            ctypes.c_uint32.from_buffer(limits, 16).value = 0x2000       # LimitFlags: kill on job close
            if not (K.SetInformationJobObject(self.job, 9, limits, len(limits)) and K.AssignProcessToJobObject(self.job, self.handle)):
                print('note: the game would outlive this test', ctypes.get_last_error())

    def poll(self):
        code = W.DWORD()
        if K.WaitForSingleObject(self.handle, 0) != 0:
            return None
        K.GetExitCodeProcess(self.handle, ctypes.byref(code))
        return code.value

    @property
    def returncode(self):
        return self.poll()

    def wait(self, timeout=None):
        if K.WaitForSingleObject(self.handle, 0xFFFFFFFF if timeout is None else int(timeout * 1000)) != 0:
            raise subprocess.TimeoutExpired('nfs5.exe', timeout)
        return self.poll()

    def kill(self):
        K.TerminateProcess(self.handle, 1)

    def activate(self):
        """Tell the game its window is in front: on a desktop that never gets input Windows does not, and the game reads
        its keyboard only then."""
        def work():
            U.SetThreadDesktop(W.HANDLE(self.desktop))
            for hwnd, title, cls in self.windows(handles=True):
                if cls != 'Porsche':
                    continue
                U.SetForegroundWindow(hwnd)
                for message, w in ((0x001C, 1), (0x0006, 1), (0x0007, 0)):   # WM_ACTIVATEAPP, WM_ACTIVATE, WM_SETFOCUS
                    U.PostMessageW(hwnd, message, w, 0)
                self.activated = (hwnd, title, cls)
        t = threading.Thread(target=work)
        t.start()
        t.join(5)
        return getattr(self, 'activated', None)

    def _there(self, work):
        """work(hwnd of the game's window) in a thread that lives on the game's desktop."""
        def body():
            U.SetThreadDesktop(W.HANDLE(self.desktop))
            for hwnd, _, cls in self.windows(handles=True):
                if cls == 'Porsche':
                    work(hwnd)
                    break
        t = threading.Thread(target=body)
        t.start()
        t.join(20)

    def key(self, vk, scan, hold=.12, extended=False):
        """A key as the window messages the game reads its keyboard from."""
        low = 1 | scan << 16 | (1 << 24 if extended else 0)

        def work(hwnd):
            U.PostMessageW(hwnd, 0x0100, vk, low)
            time.sleep(hold)
            U.PostMessageW(hwnd, 0x0101, vk, low | 0xC0000000 - (1 << 32))
        self._there(work)

    def mouse(self, x, y, click=False):
        """The mouse at x, y of the game's window (its own pixels, as gamecursor.py counts them); click: the left button."""
        at = int(y) << 16 | int(x) & 0xFFFF

        def work(hwnd):
            U.PostMessageW(hwnd, 0x0200, 0, at)
            if click:
                time.sleep(.15)
                U.PostMessageW(hwnd, 0x0201, 1, at)
                time.sleep(.12)
                U.PostMessageW(hwnd, 0x0202, 0, at)
        self._there(work)

    def size(self):
        """The inside of the game's window, its pixels."""
        box = W.RECT()
        self._there(lambda hwnd: U.GetClientRect(hwnd, ctypes.byref(box)))
        return box.right, box.bottom

    def windows(self, handles=False):
        """Titles and classes of the game's visible windows there (an error box stops a run: this shows it)."""
        out = []
        proto = ctypes.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)

        def each(hwnd, _):
            pid = W.DWORD()
            U.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
            if pid.value == self.pid and U.IsWindowVisible(hwnd):
                title, cls = ctypes.create_unicode_buffer(200), ctypes.create_unicode_buffer(80)
                U.GetWindowTextW(hwnd, title, 200)
                U.GetClassNameW(hwnd, cls, 80)
                out.append((hwnd, title.value, cls.value) if handles else (title.value, cls.value))
            return True
        U.EnumDesktopWindows(W.HANDLE(self.desktop), proto(each), 0)
        return out
