# Minimal INI editing for the NFS5 copy (keeps other lines, CRLF, ASCII).
function Set-IniValue([string]$Path, [string]$Section, [string]$Key, [string]$Value) {
  $lines = [System.Collections.Generic.List[string]]::new()
  if (Test-Path $Path) { foreach ($l in [System.IO.File]::ReadAllLines($Path)) { $lines.Add($l) } }
  $inSection = $false; $sectionEnd = -1; $header = -1
  for ($i = 0; $i -lt $lines.Count; $i++) {
    $t = $lines[$i].Trim()
    if ($t -match '^\[(.+)\]$') {
      if ($inSection) { $sectionEnd = $i; break }
      $inSection = ($Matches[1] -ieq $Section); if ($inSection) { $header = $i }
      continue
    }
    if ($inSection -and $t -match "^$([regex]::Escape($Key))\s*=") { $lines[$i] = "$Key=$Value"; [System.IO.File]::WriteAllLines($Path, $lines); return }
  }
  if ($header -lt 0) { if ($lines.Count -and $lines[$lines.Count - 1].Trim()) { $lines.Add('') }; $lines.Add("[$Section]"); $lines.Add("$Key=$Value") }
  else {
    $at = if ($sectionEnd -ge 0) { $sectionEnd } else { $lines.Count }
    while ($at -gt $header + 1 -and -not $lines[$at - 1].Trim()) { $at-- }
    $lines.Insert($at, "$Key=$Value")
  }
  [System.IO.File]::WriteAllLines($Path, $lines)
}
