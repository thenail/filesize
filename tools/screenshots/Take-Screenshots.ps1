# The Store screenshots, made in Windows Sandbox with dummy files: a clean
# PC, nothing of yours in them, and no input sent to this one.
#
#   .\build.ps1 -Configuration Release -Platform x64
#   .\tools\screenshots\Take-Screenshots.ps1
#
# InSandbox.ps1 runs inside: it fills C: with made-up files, starts the
# Release build, waits for the scan and saves the shots to Out (made here),
# then shuts the sandbox down. Copy the ones wanted to packaging\store\Screenshots.
# Windows runs one sandbox at a time.
param([string[]] $Languages)
$ErrorActionPreference = 'Stop'
$root = Resolve-Path (Join-Path $PSScriptRoot '..\..')
$app = Join-Path $root 'build\x64\Release\FileSize'
if (-not (Test-Path (Join-Path $app 'FileSize.exe'))) { throw 'Build x64 Release first.' }
$out = Join-Path $PSScriptRoot 'Out'
New-Item -ItemType Directory -Force $out | Out-Null

# The script is mapped as a folder of its own, read-only.
$scripts = Join-Path $env:TEMP 'FileSizeShots'
New-Item -ItemType Directory -Force $scripts | Out-Null
Copy-Item (Join-Path $PSScriptRoot 'InSandbox.ps1') (Join-Path $scripts 'setup.ps1') -Force

# Each language's names for what the script presses, from the app's own
# strings; English first. -Languages picks some.
$strings = Get-Content (Join-Path $root 'tools\strings.json') -Raw -Encoding UTF8 | ConvertFrom-Json
$langs = foreach ($p in $strings.PSObject.Properties) {
    if ($Languages -and $p.Name -notin $Languages) { continue }
    [pscustomobject]@{ lang = $p.Name; select = $p.Value.WorthSelect; scanAgain = $p.Value.ScanAgain; clear = $p.Value.ClearShort; cleanup = $p.Value.SuggestCleanup; duplicates = $p.Value.SuggestDuplicates }
}
ConvertTo-Json @($langs) | Set-Content (Join-Path $scripts 'langs.json') -Encoding UTF8

$wsb = Join-Path $scripts 'shots.wsb'
@"
<Configuration>
  <Networking>Disable</Networking>
  <MemoryInMB>8192</MemoryInMB>
  <MappedFolders>
    <MappedFolder><HostFolder>$app</HostFolder><SandboxFolder>C:\App</SandboxFolder><ReadOnly>true</ReadOnly></MappedFolder>
    <MappedFolder><HostFolder>$scripts</HostFolder><SandboxFolder>C:\Script</SandboxFolder><ReadOnly>true</ReadOnly></MappedFolder>
    <MappedFolder><HostFolder>$out</HostFolder><SandboxFolder>C:\Out</SandboxFolder><ReadOnly>false</ReadOnly></MappedFolder>
  </MappedFolders>
  <LogonCommand><Command>powershell.exe -ExecutionPolicy Bypass -File C:\Script\setup.ps1</Command></LogonCommand>
</Configuration>
"@ | Set-Content $wsb -Encoding UTF8
Start-Process $wsb
"Sandbox started for $(@($langs).Count) languages; shots arrive in $out\<language>, about seven minutes each."
