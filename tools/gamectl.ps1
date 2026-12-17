# Drive the NFS5 copy for unattended tests: screenshot, focus, and scan-code key presses.
#   gamectl.ps1 shot <out.png> [width]        capture the primary screen, downscaled
#   gamectl.ps1 focus                         bring the nfs5 window to the front
#   gamectl.ps1 key <name> [count] [holdMs]   press a key (enter, esc, up, down, left, right, space, f5..f9, a-z)
#   gamectl.ps1 hold <name> <ms>              hold a key down for ms
#   gamectl.ps1 click <x> <y> [scale]         left click at screenshot coordinates (scale = full width / shot width, default 4);
#                                             only into the game: refused (exit 1) when its window cannot be brought to the front
#   gamectl.ps1 clickn <x> <y> <count> [ms]   the same click count times, ms apart (default 120), the game checked before each
#   gamectl.ps1 rel " dx,dy"                  relative mouse move in 20 steps (the game's own cursor reads mouse motion,
#                                             not the desktop position: in-race menus)
#   gamectl.ps1 lclick                        left click where the mouse is, without moving it
# Every action that sends input goes only into the game: refused (exit 1) unless its window is in front (brought there
# first); 'release' (key up) always runs.
param([string]$Action, [string]$Arg1, [string]$Arg2, [string]$Arg3)

Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @"
using System; using System.Runtime.InteropServices; using System.Drawing; using System.Drawing.Imaging;
public static class GameCtl {
  [StructLayout(LayoutKind.Sequential)] struct KEYBDINPUT { public ushort wVk; public ushort wScan; public uint dwFlags; public uint time; public IntPtr dwExtraInfo; }
  [StructLayout(LayoutKind.Sequential)] struct MOUSEINPUT { public int dx; public int dy; public uint mouseData; public uint dwFlags; public uint time; public IntPtr dwExtraInfo; }
  [StructLayout(LayoutKind.Explicit)] struct INPUT { [FieldOffset(0)] public uint type; [FieldOffset(8)] public KEYBDINPUT ki; [FieldOffset(8)] public MOUSEINPUT mi; [FieldOffset(8)] public long pad0; [FieldOffset(16)] public long pad1; [FieldOffset(24)] public long pad2; }
  [DllImport("user32.dll")] static extern uint SendInput(uint n, INPUT[] inputs, int size);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] static extern int GetSystemMetrics(int i);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  const uint SCANCODE = 0x0008, KEYUP = 0x0002, EXTENDED = 0x0001;
  static void Send(ushort scan, bool extended, bool up) {
    var i = new INPUT[1]; i[0].type = 1; i[0].ki.wScan = scan;
    i[0].ki.dwFlags = SCANCODE | (extended ? EXTENDED : 0) | (up ? KEYUP : 0);
    SendInput(1, i, Marshal.SizeOf(typeof(INPUT)));
  }
  static void Mouse(int x, int y, uint flags) {
    SetProcessDPIAware(); int w = GetSystemMetrics(0), h = GetSystemMetrics(1);
    var i = new INPUT[1]; i[0].type = 0; i[0].mi.dx = (int)((x * 65535L) / (w - 1)); i[0].mi.dy = (int)((y * 65535L) / (h - 1));
    i[0].mi.dwFlags = flags | 0x8000 | 0x0001; SendInput(1, i, Marshal.SizeOf(typeof(INPUT)));
  }
  public static void RelMove(int dx, int dy) { for (int s = 0; s < 20; ++s) { Rel(dx / 20, dy / 20, 0x0001); System.Threading.Thread.Sleep(15); } }
  public static void LeftClickHere() { Rel(0, 0, 0x0002); System.Threading.Thread.Sleep(90); Rel(0, 0, 0x0004); }
  public static void Click(int x, int y) { Mouse(x, y, 0); System.Threading.Thread.Sleep(120); Mouse(x, y, 0x0002); System.Threading.Thread.Sleep(90); Mouse(x, y, 0x0004); }
  static void Rel(int dx, int dy, uint flags) { var i = new INPUT[1]; i[0].type = 0; i[0].mi.dx = dx; i[0].mi.dy = dy; i[0].mi.dwFlags = flags; SendInput(1, i, Marshal.SizeOf(typeof(INPUT))); }
  // Right-button drag by (dx, dy) pixels in steps (mouse look in the desktop check mode); shift held with `shift`.
  public static void RightDrag(int dx, int dy, bool shift, bool ctrl) {
    if (ctrl) Send(0x1D, false, false);
    if (shift) Send(0x2A, false, false);
    Rel(0, 0, 0x0008); System.Threading.Thread.Sleep(120);
    for (int s = 0; s < 20; ++s) { Rel(dx / 20, dy / 20, 0x0001); System.Threading.Thread.Sleep(30); }
    System.Threading.Thread.Sleep(120); Rel(0, 0, 0x0010);
    if (shift) Send(0x2A, false, true);
    if (ctrl) Send(0x1D, false, true);
  }
  public static void Down(ushort scan, bool ext) { Send(scan, ext, false); }
  public static void Up(ushort scan, bool ext) { Send(scan, ext, true); }
  public static void Shot(string path, int width) {
    SetProcessDPIAware();
    int w = GetSystemMetrics(0), h = GetSystemMetrics(1);
    using (var full = new Bitmap(w, h)) {
      using (var g = Graphics.FromImage(full)) g.CopyFromScreen(0, 0, 0, 0, new Size(w, h));
      int ow = width, oh = (int)((long)h * width / w);
      using (var small = new Bitmap(full, new Size(ow, oh))) small.Save(path, ImageFormat.Png);
    }
  }
}
"@

# Set-1 scan codes; arrows/nav keys use the extended prefix.
$keys = @{
  'esc'=@(0x01,$false); 'enter'=@(0x1C,$false); 'space'=@(0x39,$false); 'tab'=@(0x0F,$false);
  'up'=@(0x48,$true); 'down'=@(0x50,$true); 'left'=@(0x4B,$true); 'right'=@(0x4D,$true);
  'f5'=@(0x3F,$false); 'f6'=@(0x40,$false); 'f7'=@(0x41,$false); 'f8'=@(0x42,$false); 'f9'=@(0x43,$false); 'f10'=@(0x44,$false); 'f11'=@(0x57,$false); 'f12'=@(0x58,$false); 'insert'=@(0x52,$true);
  'q'=@(0x10,$false); 'w'=@(0x11,$false); 'e'=@(0x12,$false); 'r'=@(0x13,$false); 't'=@(0x14,$false); 'y'=@(0x15,$false); 'u'=@(0x16,$false); 'i'=@(0x17,$false); 'o'=@(0x18,$false); 'p'=@(0x19,$false); 'a'=@(0x1E,$false); 's'=@(0x1F,$false); 'd'=@(0x20,$false); 'f'=@(0x21,$false); 'g'=@(0x22,$false); 'h'=@(0x23,$false); 'j'=@(0x24,$false); 'k'=@(0x25,$false); 'l'=@(0x26,$false); 'z'=@(0x2C,$false); 'x'=@(0x2D,$false); 'c'=@(0x2E,$false); 'v'=@(0x2F,$false); 'b'=@(0x30,$false); 'n'=@(0x31,$false); 'm'=@(0x32,$false)
}

function Focus-Game {
  $p = Get-Process -Name nfs5 -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
  if (-not $p) { Write-Output "no nfs5 window"; return $false }
  [GameCtl]::ShowWindow($p.MainWindowHandle, 9) | Out-Null
  [GameCtl]::SetForegroundWindow($p.MainWindowHandle) | Out-Null
  Start-Sleep -Milliseconds 300
  return ([GameCtl]::GetForegroundWindow() -eq $p.MainWindowHandle)
}

# Clicks go only into the game: its window must be in front (brought there if not) right before each one.
function Game-InFront {
  $p = Get-Process -Name nfs5 -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
  if ($p -and [GameCtl]::GetForegroundWindow() -eq $p.MainWindowHandle) { return $true }
  return [bool](Focus-Game | Select-Object -Last 1)
}

# Keys and mouse moves go to whatever is in front as well: every input action is refused (exit 1) unless the game is.
# Only 'release' is not: a key held down must always come up.
if ($Action -in 'key', 'holdmany', 'hold', 'press', 'rel', 'lclick', 'rdrag' -and -not (Game-InFront)) { Write-Output "refused: the game is not in front"; exit 1 }

switch ($Action) {
  'shot'  { $w = if ($Arg2) { [int]$Arg2 } else { 960 }; [GameCtl]::Shot($Arg1, $w); Write-Output "saved $Arg1" }
  'focus' { Write-Output "focused=$(Focus-Game)" }
  'key' {
    $k = $keys[$Arg1.ToLower()]; if (-not $k) { throw "unknown key $Arg1" }
    $count = if ($Arg2) { [int]$Arg2 } else { 1 }; $hold = if ($Arg3) { [int]$Arg3 } else { 80 }
    for ($i = 0; $i -lt $count; $i++) {
      if ($i -and -not (Game-InFront)) { Write-Output "refused after $i presses: the game is not in front"; exit 1 }
      [GameCtl]::Down([uint16]$k[0], $k[1]); Start-Sleep -Milliseconds $hold
      [GameCtl]::Up([uint16]$k[0], $k[1]); Start-Sleep -Milliseconds 350
    }
    Write-Output "pressed $Arg1 x$count"
  }
  'holdmany' {   # holdmany down,left 6000: hold several keys together
    $ks = @($Arg1.Split(',') | ForEach-Object { ,$keys[$_.ToLower()] }); foreach ($k in $ks) { [GameCtl]::Down([uint16]$k[0], $k[1]) }
    Start-Sleep -Milliseconds ([int]$Arg2); foreach ($k in $ks) { [GameCtl]::Up([uint16]$k[0], $k[1]) }; Write-Output "held $Arg1 $Arg2 ms"
  }
  'hold' {
    $k = $keys[$Arg1.ToLower()]; if (-not $k) { throw "unknown key $Arg1" }
    [GameCtl]::Down([uint16]$k[0], $k[1]); Start-Sleep -Milliseconds ([int]$Arg2); [GameCtl]::Up([uint16]$k[0], $k[1])
    Write-Output "held $Arg1 $Arg2 ms"
  }
  'click' { if (-not (Game-InFront)) { Write-Output "refused: the game is not in front"; exit 1 }
    $scale = if ($Arg3) { [double]$Arg3 } else { 4.0 }; [GameCtl]::Click([int]([double]$Arg1 * $scale), [int]([double]$Arg2 * $scale)); Write-Output "clicked $Arg1,$Arg2" }
  'clickn' { $n = [int]$Arg3
    $d = if ($args.Count) { [int]$args[0] } else { 120 }
    for ($i = 0; $i -lt $n; $i++) { if (-not (Game-InFront)) { Write-Output "refused after $($i) clicks: the game is not in front"; exit 1 }; [GameCtl]::Click([int]([double]$Arg1 * 4), [int]([double]$Arg2 * 4)); Start-Sleep -Milliseconds $d }
    Write-Output "clicked $Arg1,$Arg2 x$n" }
  'press' { $k = $keys[$Arg1.ToLower()]; [GameCtl]::Down([uint16]$k[0], $k[1]); Write-Output "down $Arg1" }      # key down only
  'release' { $k = $keys[$Arg1.ToLower()]; [GameCtl]::Up([uint16]$k[0], $k[1]); Write-Output "up $Arg1" }      # key up only
  'rel' { $d = $Arg1.Trim().Split(','); [GameCtl]::RelMove([int]$d[0], [int]$d[1]); Write-Output "moved $Arg1" }
  'lclick' { [GameCtl]::LeftClickHere(); Write-Output "clicked" }
  'rdrag' { $d = $Arg1.Split(','); [GameCtl]::RightDrag([int]$d[0], [int]$d[1], $Arg2 -like '*shift', $Arg2 -like 'ctrl*'); Write-Output "right-dragged $Arg1 $Arg2" }   # rdrag dx,dy [shift|ctrlshift] (one argument with a leading space: a leading - would read as a parameter name)
  default { throw "usage: shot|focus|key|hold|click|rdrag" }
}
