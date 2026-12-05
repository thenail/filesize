# Restores NuGet packages, builds everything and runs the tests.
#
#   .\build.ps1                      Debug, x64
#   .\build.ps1 -Configuration Release -Platform ARM64
#   .\build.ps1 -Installer           Release, plus the per-user setup exe
#   .\build.ps1 -Zip                 Release, plus a zip of the app to run without installing
#   .\build.ps1 -Store               Release, plus an MSIX package for the Microsoft Store
#
# Output: build\<Platform>\<Configuration>\FileSize\FileSize.exe
#         build\installer\FileSize-setup-<version>.exe (x64), FileSize-setup-ARM64-<version>.exe
#         build\zip\FileSize-zip-<version>.zip (x64), FileSize-zip-ARM64-<version>.zip
#         build\store\FileSize-store-<version>.msix (x64), FileSize-store-ARM64-<version>.msix
#
# Needs Visual Studio 2026 with the C++ desktop workload and the Windows App
# SDK C++ component (Microsoft.VisualStudio.Component.WindowsAppSdkSupport.Cpp).
param(
    [ValidateSet('Debug', 'Release')] [string] $Configuration = 'Debug',
    [ValidateSet('x64', 'ARM64')] [string] $Platform = 'x64',
    [switch] $SkipTests,
    [switch] $Installer,
    [switch] $Zip,
    [switch] $Store,
    [switch] $SkipBuild
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

# A Debug build needs the debug CRT, which only developer machines have.
if ($Installer -or $Zip -or $Store) { $Configuration = 'Release' }

if (-not $SkipBuild) {
    # C++ projects restore packages.config with nuget.exe; fetch it on first use.
    $nuget = Join-Path $root 'tools\nuget.exe'
    if (-not (Test-Path $nuget)) {
        New-Item -ItemType Directory -Force (Split-Path $nuget) | Out-Null
        Invoke-WebRequest 'https://dist.nuget.org/win-x86-commandline/latest/nuget.exe' -OutFile $nuget
    }
    & $nuget restore (Join-Path $root 'src\FileSize\packages.config') `
        -PackagesDirectory (Join-Path $root 'packages') -NonInteractive -Verbosity quiet

    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $msbuild = & $vswhere -latest -prerelease -requires Microsoft.Component.MSBuild `
        -find 'MSBuild\**\Bin\amd64\MSBuild.exe' | Select-Object -First 1

    & $msbuild (Join-Path $root 'FileSize.slnx') `
        -p:Configuration=$Configuration -p:Platform=$Platform -nologo -v:minimal -m
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    # The tests exercise the Core library, which is the same on every platform;
    # they can only run where the build's platform matches the machine's.
    if (-not $SkipTests -and $Platform -eq 'x64') {
        & (Join-Path $root "build\$Platform\$Configuration\FileSize.Tests.exe")
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    }
}

if ($Installer) {
    # Inno Setup, pinned, installed portably into tools\ on first use: no admin,
    # nothing registered on the machine.
    $innoVersion = '7.1.0'
    $inno = Join-Path $root 'tools\InnoSetup'
    $iscc = Join-Path $inno 'ISCC.exe'
    if (-not (Test-Path $iscc) -or (Get-Item $iscc).VersionInfo.ProductVersion -notlike "$innoVersion*") {
        $setup = Join-Path $env:TEMP "innosetup-$innoVersion-x64.exe"
        Invoke-WebRequest ("https://github.com/jrsoftware/issrc/releases/download/is-$($innoVersion -replace '\.', '_')/" +
            "innosetup-$innoVersion-x64.exe") -OutFile $setup
        $process = Start-Process $setup -Wait -PassThru -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES',
            '/NORESTART', '/CURRENTUSER', '/PORTABLE=1', "/DIR=`"$inno`""
        Remove-Item $setup
        if ($process.ExitCode -ne 0) { throw "Inno Setup install failed ($($process.ExitCode))" }
    }

    & $iscc /Q "/DPlatform=$Platform" `
        "/DSourceDir=$(Join-Path $root "build\$Platform\$Configuration\FileSize")" `
        "/DOutputDir=$(Join-Path $root 'build\installer')" `
        (Join-Path $root 'installer\FileSize.iss')
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

$app = Join-Path $root "build\$Platform\$Configuration\FileSize"

# The files the installer takes (installer\FileSize.iss): the build folder,
# less the linker's by-products.
function Get-AppFiles {
    Get-ChildItem $app -Recurse -File |
        Where-Object { $_.Extension -notin '.pdb', '.lib', '.exp' }
}

if ($Zip) {
    # The same files the installer takes, in a FileSize folder, so
    # extracting gives one folder and not 150 files.
    $version = (Get-Item (Join-Path $app 'FileSize.exe')).VersionInfo.FileVersion
    $name = if ($Platform -eq 'ARM64') { "FileSize-zip-ARM64-$version.zip" } else { "FileSize-zip-$version.zip" }
    $outDir = Join-Path $root 'build\zip'
    New-Item -ItemType Directory -Force $outDir | Out-Null
    $zipPath = Join-Path $outDir $name
    Remove-Item $zipPath -ErrorAction SilentlyContinue

    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $archive = [System.IO.Compression.ZipFile]::Open($zipPath, 'Create')
    try {
        Get-AppFiles | ForEach-Object {
            $entry = 'FileSize/' + $_.FullName.Substring($app.Length + 1).Replace('\', '/')
            [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
                $archive, $_.FullName, $entry, 'Optimal')
        }
    }
    finally { $archive.Dispose() }
}

if ($Store) {
    # The same files again, with the package manifest and its logos, packed as
    # an MSIX (see packaging\store\README.md). It is the very build the
    # installer takes: the app finds out when it runs that it is packaged.
    $version = (Get-Item (Join-Path $app 'FileSize.exe')).VersionInfo.FileVersion
    $name = if ($Platform -eq 'ARM64') { "FileSize-store-ARM64-$version.msix" } else { "FileSize-store-$version.msix" }
    $outDir = Join-Path $root 'build\store'
    $layout = Join-Path $outDir "layout\$Platform"
    Remove-Item $layout -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force $layout | Out-Null

    Get-AppFiles | ForEach-Object {
        $target = Join-Path $layout $_.FullName.Substring($app.Length + 1)
        New-Item -ItemType Directory -Force (Split-Path $target) | Out-Null
        Copy-Item $_.FullName $target
    }
    Copy-Item (Join-Path $root 'packaging\store\Images') $layout -Recurse

    # The taskbar, Start and Alt+Tab draw the small logo at the size they
    # need, without a backplate, when the package has those sizes ("target
    # size", unplated): made here from the large logo, listed in the
    # package's resources.pri below.
    Add-Type -AssemblyName System.Drawing
    $logo = [System.Drawing.Image]::FromFile((Join-Path $root 'packaging\store\Images\Square150x150Logo.png'))
    try {
        foreach ($size in 16, 20, 24, 30, 32, 36, 40, 48, 60, 64, 72, 80, 96) {
            $bitmap = New-Object System.Drawing.Bitmap $size, $size
            $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
            $graphics.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
            $graphics.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
            $graphics.DrawImage($logo, 0, 0, $size, $size)
            $graphics.Dispose()
            foreach ($form in '', '_altform-unplated', '_altform-lightunplated') {
                $bitmap.Save((Join-Path $layout "Images\Square44x44Logo.targetsize-$size$form.png"), [System.Drawing.Imaging.ImageFormat]::Png)
            }
            $bitmap.Dispose()
        }
    }
    finally { $logo.Dispose() }

    # The MCP server's bundle manifest, for Windows' agent registry: the
    # server writes it itself, so it always matches the tools it has.
    $mcp = Join-Path $layout 'mcp'
    New-Item -ItemType Directory -Force $mcp | Out-Null
    # It says the same on every platform, so an ARM64 package built on an x64
    # PC (as CI does) takes it from the x64 build, which has to come first.
    $server = Join-Path $app 'filesize-mcp.exe'
    if ($Platform -eq 'ARM64' -and $env:PROCESSOR_ARCHITECTURE -ne 'ARM64') {
        $server = Join-Path $root 'build\x64\Release\FileSize\filesize-mcp.exe'
        if (-not (Test-Path $server)) { throw 'An ARM64 Store package built on x64 needs the x64 Release build first: .\build.ps1 -Platform x64 -Store' }
    }
    $manifest = & $server --manifest
    if ($LASTEXITCODE -ne 0) { throw 'filesize-mcp --manifest failed' }
    [System.IO.File]::WriteAllText((Join-Path $mcp 'manifest.json'), ($manifest -join "`n"), (New-Object System.Text.UTF8Encoding $false))
    Copy-Item (Join-Path $root 'packaging\store\Images\Square150x150Logo.png') (Join-Path $mcp 'icon.png')

    # The Store wants a four-part version ending in 0, which ours always is.
    (Get-Content (Join-Path $root 'packaging\store\Package.appxmanifest') -Raw).
        Replace('$Version$', $version).Replace('$Architecture$', $Platform.ToLowerInvariant()) |
        Set-Content (Join-Path $layout 'AppxManifest.xml') -Encoding utf8 -NoNewline

    # makeappx and makepri come with the Windows SDK build tools package the build restores.
    $tools = Get-ChildItem (Join-Path $root 'packages') -Recurse -Include makeappx.exe, makepri.exe |
        Where-Object { $_.Directory.Name -eq 'x64' }
    $makeappx = $tools | Where-Object Name -eq 'makeappx.exe' | Select-Object -First 1 -ExpandProperty FullName
    $makepri = $tools | Where-Object Name -eq 'makepri.exe' | Select-Object -First 1 -ExpandProperty FullName

    # One resources.pri for the package, as a Visual Studio MSIX build makes:
    # every file in it, the logo sizes, and the app's own and the Windows App
    # SDK's .pri files taken in. Packaged, both Windows and the app's XAML
    # look things up there first.
    $priConfig = Join-Path $outDir "priconfig-$Platform.xml"
    $output = & $makepri createconfig /cf $priConfig /dq en-US /pv 10.0.0 /o
    if ($LASTEXITCODE -ne 0) { $output; exit $LASTEXITCODE }
    # One package, not a bundle: every language and size in the one file,
    # where the default config would split them into resource packages.
    $config = [xml](Get-Content $priConfig -Raw)
    $packaging = $config.resources.SelectSingleNode('packaging')
    if ($packaging) { [void]$config.resources.RemoveChild($packaging) }
    $config.Save($priConfig)
    # FileSize.pri is the build's own index of the same files: taken in as
    # well, every file would be there twice. Kept aside meanwhile. The app's
    # strings come from Strings\<language>\Resources.resw, which is no file
    # of the package: there only while they are indexed.
    $ownPri = Join-Path $layout 'FileSize.pri'
    $aside = Join-Path $outDir "FileSize-$Platform.pri"
    $strings = Join-Path $layout 'Strings'
    Move-Item $ownPri $aside -Force
    Copy-Item (Join-Path $root 'src\FileSize\Strings') $strings -Recurse
    try {
        $output = & $makepri new /pr $layout /cf $priConfig /mn (Join-Path $layout 'AppxManifest.xml') /of (Join-Path $layout 'resources.pri') /o
    }
    finally {
        Move-Item $aside $ownPri -Force
        Remove-Item $strings -Recurse -Force
    }
    if ($LASTEXITCODE -ne 0) { $output; exit $LASTEXITCODE }
    # It names every file it packs: its output is worth showing only on failure.
    $output = & $makeappx pack /o /d $layout /p (Join-Path $outDir $name)
    if ($LASTEXITCODE -ne 0) { $output; exit $LASTEXITCODE }
}
