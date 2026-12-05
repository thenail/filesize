# Runs inside Windows Sandbox: dummy files, File Size, screenshots to C:\Out.
$ErrorActionPreference = 'Continue'
$log = 'C:\Out\log.txt'
function Say($t) { Add-Content $log ("{0:HH:mm:ss} {1}" -f (Get-Date), $t) }
Say 'start'

# ---- a plain computer name for the pane
foreach ($k in 'Hostname', 'NV Hostname') {
    Set-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\Tcpip\Parameters' $k 'Home-PC'
}
Set-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\ComputerName\ActiveComputerName' ComputerName 'HOME-PC'
Set-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\ComputerName\ComputerName' ComputerName 'HOME-PC'

# ---- dummy files: right length, nothing written (reads as zeros)
# A profile with a plain name: Windows' known folders pointed at it, which
# File Size reads when it starts.
$U = 'C:\Users\Alex'
$L = "$U\AppData\Local"
$sid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
Set-ItemProperty "HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\ProfileList\$sid" ProfileImagePath $U
$shell = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\User Shell Folders'
$folders = @{
    'Local AppData' = $L; 'AppData' = "$U\AppData\Roaming"; 'Desktop' = "$U\Desktop"; 'Personal' = "$U\Documents"
    'My Pictures' = "$U\Pictures"; 'My Music' = "$U\Music"; 'My Video' = "$U\Videos"
    '{374DE290-123F-4565-9164-39C4925E467B}' = "$U\Downloads"
}
foreach ($k in $folders.Keys) {
    [IO.Directory]::CreateDirectory($folders[$k]) | Out-Null
    Set-ItemProperty $shell $k $folders[$k]
}
[IO.Directory]::CreateDirectory("$L\Temp") | Out-Null
$plan = New-Object System.Collections.Generic.List[object]
$seq = 0
function F($path, $mb, $when) {
    # Every size different, so only the copies meant as copies match.
    $script:seq++
    $plan.Add([pscustomobject]@{ Path = $path; Bytes = [int64]($mb * 1MB) + $script:seq; When = [datetime]$when })
}
function Many($folder, $count, $minKb, $maxKb, $when, $ext) {
    $r = New-Object Random 7
    for ($i = 0; $i -lt $count; $i++) {
        $sub = if ($count -gt 40 -and $folder -notlike '*\Temp') { '\' + ('abcdefghij'[$i % 10]) } else { '' }
        F "$folder$sub\f$i$ext" ($r.Next($minKb, $maxKb) / 1024) $when
    }
}

$old = '2026-04-10'; $older = '2025-02-14'; $ancient = '2022-07-21'; $recent = '2026-11-28'

# Downloads
F "$U\Downloads\GameLauncherSetup.exe" 214 $old
F "$U\Downloads\PhotoEditor-Installer-3.2.msi" 486 $old
F "$U\Downloads\node-v20.11.0-x64.msi" 26 $old
F "$U\Downloads\ubuntu-24.04-desktop-amd64.iso" 5900 $older
F "$U\Downloads\Holiday photos 2025.zip" 2300 $old
F "$U\Downloads\Course videos.zip" 3100 $old
F "$U\Downloads\Invoice 2026-11.pdf" 0.4 $recent
F "$U\Downloads\Printer driver.exe" 140 $old
# Videos and pictures
F "$U\Videos\Summer in Lisbon 2021.mp4" 4200 $ancient
F "$U\Videos\Wedding - full ceremony.mov" 7300 $ancient
F "$U\Videos\Drone flight over the coast.mp4" 1180 '2026-08-02'
F "$U\Desktop\Drone flight over the coast (copy).mp4" 1180 '2026-08-02'
$plan[$plan.Count - 1].Bytes = $plan[$plan.Count - 2].Bytes
Many "$U\Videos\Screen recordings" 18 60000 240000 '2026-10-01' '.mp4'
Many "$U\Pictures\Camera roll 2025" 420 3500 9000 '2025-09-01' '.jpg'
Many "$U\Pictures\Camera roll 2026" 380 3500 9000 '2026-09-01' '.jpg'
Many "$U\Music\Library" 260 4000 11000 '2024-03-01' '.flac'
Many "$U\Documents\Work" 90 50 4000 '2026-11-01' '.docx'
F "$U\Documents\Backups\Old laptop backup 2020.zip" 9800 $ancient
# Caches and temporary files
Many "$L\Temp" 60 100 40000 '2026-10-15' '.tmp'
Many "$L\npm-cache\_cacache" 900 20 2500 '2026-09-10' ''
Many "$L\pip\Cache\http" 200 20 4000 '2026-06-10' ''
Many "$L\Google\Chrome\User Data\Default\Cache\Cache_Data" 300 10 3000 '2026-11-20' ''
Many "$L\NuGet\v3-cache" 120 50 6000 '2026-07-01' '.dat'
F "$L\CrashDumps\PhotoEditor.exe.4812.dmp" 610 '2026-09-30'
F "$L\CrashDumps\GameLauncher.exe.7720.dmp" 380 '2026-10-12'
# Projects: three left alone, one in use
F "C:\Projects\webshop\package.json" 0.01 $old
Many "C:\Projects\webshop\node_modules" 2400 2 600 $old '.js'
Many "C:\Projects\webshop\build" 60 50 3000 $old '.js'
Many "C:\Projects\webshop\src" 80 2 40 $old '.ts'
F "C:\Projects\mobile-game\ProjectSettings\ProjectVersion.txt" 0.01 $old
Many "C:\Projects\mobile-game\Library" 700 100 12000 $old ''
Many "C:\Projects\mobile-game\Assets" 300 100 9000 $old ''
F "C:\Projects\invoice-api\InvoiceApi.sln" 0.01 $old
F "C:\Projects\invoice-api\InvoiceApi\InvoiceApi.csproj" 0.01 $old
Many "C:\Projects\invoice-api\InvoiceApi\bin" 140 50 9000 $old '.dll'
Many "C:\Projects\invoice-api\InvoiceApi\obj" 160 10 5000 $old ''
F "C:\Projects\website\package.json" 0.01 $recent
Many "C:\Projects\website\node_modules" 900 2 500 $recent '.js'
Many "C:\Projects\website\src" 60 2 40 $recent '.ts'
# Disk images
F "C:\VMs\Windows 11 test.vhdx" 14200 $older
F "C:\VMs\Linux server.vdi" 6100 $older

# Shrink everything alike if the sandbox's disk is small.
$total = ($plan | Measure-Object Bytes -Sum).Sum
$free = (Get-PSDrive C).Free
$factor = [Math]::Min(1.0, $free * 0.6 / $total)
Say ("planned {0:N1} GB, free {1:N1} GB, factor {2:N2}" -f ($total / 1GB), ($free / 1GB), $factor)

foreach ($p in $plan) {
    $dir = Split-Path $p.Path
    [IO.Directory]::CreateDirectory($dir) | Out-Null
    $fs = [IO.File]::Create($p.Path)
    $fs.SetLength([int64](($p.Bytes - $p.Bytes % 4096) * $factor) + $p.Bytes % 4096)
    $fs.Close()
    [IO.File]::SetLastWriteTime($p.Path, $p.When)
    [IO.File]::SetLastAccessTime($p.Path, $p.When)
    [IO.File]::SetCreationTime($p.Path, $p.When)
}
# Folders take the age of what is in them.
foreach ($root in "$U\Downloads", "$U\Videos", "$U\Pictures", "$U\Music", "$U\Documents", "$U\Desktop", 'C:\Projects', 'C:\VMs',
                  "$L\Temp", "$L\npm-cache", "$L\pip", "$L\Google", "$L\NuGet", "$L\CrashDumps") {
    # Deepest first, so a folder's subfolders already have their age.
    Get-ChildItem $root -Recurse -Directory -Force | Sort-Object { $_.FullName.Length } -Descending | ForEach-Object {
        $newest = Get-ChildItem $_.FullName -Force | Sort-Object LastWriteTime -Descending | Select-Object -First 1
        if ($newest) { $_.LastWriteTime = $newest.LastWriteTime; $_.CreationTime = $newest.LastWriteTime }
    }
}
Say ("files made: {0}" -f $plan.Count)

# ---- File Size
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class W {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
  [DllImport("user32.dll")] public static extern int GetSystemMetrics(int i);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int x, int y, uint d, IntPtr e);
}
"@
[W]::SetProcessDPIAware() | Out-Null
Say ("screen {0}x{1}, host name now {2}" -f [W]::GetSystemMetrics(0), [W]::GetSystemMetrics(1), [Net.Dns]::GetHostName())


# One run per language: names come from the app's own strings (langs.json),
# so UI Automation finds the same buttons in every language.
$langs = Get-Content C:\Script\langs.json -Raw -Encoding UTF8 | ConvertFrom-Json
# 1920x1080 at the sandbox's 150%: the layout of a 1080p screen at 100%, twice as sharp.
$w = [Math]::Min(2880, [W]::GetSystemMetrics(0)); $h = [Math]::Min(1620, [W]::GetSystemMetrics(1) - 48)
$A = [Windows.Automation.AutomationElement]

function Shot($name) {
    # A click on the page title, inside this sandbox only: pointer input
    # hides the keyboard focus outline UI Automation leaves behind.
    [W]::SetCursorPos(560, 110) | Out-Null
    [W]::mouse_event(2, 0, 0, 0, [IntPtr]::Zero); [W]::mouse_event(4, 0, 0, 0, [IntPtr]::Zero)
    [W]::SetCursorPos(5, $h - 5) | Out-Null
    Start-Sleep 2
    $r = New-Object W+RECT
    [W]::GetWindowRect($script:hwnd, [ref]$r) | Out-Null
    $bmp = New-Object System.Drawing.Bitmap ($r.R - $r.L), ($r.B - $r.T)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $dc = $g.GetHdc()
    [W]::PrintWindow($script:hwnd, $dc, 2) | Out-Null
    $g.ReleaseHdc($dc)
    $bmp.Save("$script:out\$name.png")
    Say "shot $script:lang $name"
}
function Find($name) {
    $c = New-Object Windows.Automation.PropertyCondition ($A::NameProperty), $name
    $script:root.FindFirst([Windows.Automation.TreeScope]::Descendants, $c)
}
function Press($name) {
    $e = Find $name
    if (-not $e) { Say "not found: $name"; return $false }
    $p = $null
    if ($e.TryGetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern, [ref]$p)) { $p.Select() }
    elseif ($e.TryGetCurrentPattern([Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }
    else { Say "no pattern: $name"; return $false }
    return $true
}

foreach ($l in $langs) {
    $script:lang = $l.lang
    $script:out = "C:\Out\$($l.lang)"
    New-Item -ItemType Directory -Force $script:out | Out-Null
    # The last language's selection, reasons and all, would come back.
    Get-ChildItem C:\Users\*\AppData\Local\FileSize\selection.json -Force -ErrorAction SilentlyContinue |
        ForEach-Object { Remove-Item $_.FullName -Force; Say "removed $($_.FullName)" }
    $app = Start-Process C:\App\FileSize.exe -ArgumentList "--lang=$($l.lang)" -PassThru
    $script:hwnd = [IntPtr]::Zero
    for ($i = 0; $i -lt 60 -and $script:hwnd -eq [IntPtr]::Zero; $i++) { Start-Sleep 1; $app.Refresh(); $script:hwnd = $app.MainWindowHandle }
    Start-Sleep 3
    [W]::ShowWindow($script:hwnd, 9) | Out-Null
    [W]::SetWindowPos($script:hwnd, [IntPtr]::Zero, 0, 0, $w, $h, 0x0004) | Out-Null
    $script:root = $A::FromHandle($script:hwnd)

    # The scan runs again at every start: wait for it to end (Scan again
    # is back) and for the worth bar drawn up from it.
    for ($i = 0; $i -lt 180; $i++) {
        $e = Find $l.select
        if ($e -and -not $e.Current.IsOffscreen -and (Find $l.scanAgain)) { break }
        Start-Sleep 5
    }
    Start-Sleep 10
    Say "$($l.lang): worth bar after $($i * 5) s"
    Start-Sleep 5
    # A selection kept from the language before has that language's reasons.
    if (-not (Find $l.select).Current.IsEnabled) { Say "$($l.lang): clearing a kept selection"; Press $l.clear | Out-Null; Start-Sleep 3 }
    Press $l.select | Out-Null
    Shot 'drive'
    if (Press $l.cleanup) { Start-Sleep 20; Shot 'list' }
    if (Press $l.duplicates) { Start-Sleep 20; Shot 'duplicates' }

    $app.CloseMainWindow() | Out-Null
    if (-not $app.WaitForExit(15000)) { Stop-Process $app -Force }
    Start-Sleep 3
}

Say 'done'
shutdown /s /t 5
