; Per-user installer for File Size: installs into %LOCALAPPDATA%\Programs
; and registers its uninstaller under HKCU, so it needs no admin rights.
;
; Built by build.ps1 -Installer, which passes:
;   /DPlatform=x64|ARM64
;   /DSourceDir=<the build's FileSize folder>
;   /DOutputDir=<where the setup exe goes>
;
; Nothing here needs admin at install time: the app is self-contained (the
; Windows App SDK runtime is in its folder) and uses the hybrid CRT (see
; Directory.Build.props), so there are no redistributables to install.
; WebView2, which WinUI uses, is part of Windows 11 and of current Windows 10.

#ifndef Platform
  #define Platform "x64"
#endif
#ifndef SourceDir
  #define SourceDir "..\build\" + Platform + "\Release\FileSize"
#endif
#ifndef OutputDir
  #define OutputDir "..\build\installer"
#endif

#define AppName "File Size"
#define AppExe "FileSize.exe"
; Identifies the app to Windows across versions: never change it.
#define AppGuid "2D7B4E91-6A3C-4F85-9B1E-7C4A2D8F0E53"
; One version, from FileSize.rc via the built exe.
#define AppVersion GetVersionNumbersString(SourceDir + "\" + AppExe)

#if Platform == "ARM64"
  #define Arch "arm64"
#else
  #define Arch "x64compatible"
#endif

[Setup]
AppId={{{#AppGuid}}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
VersionInfoVersion={#AppVersion}
UninstallDisplayName={#AppName}
UninstallDisplayIcon={app}\{#AppExe}

PrivilegesRequired=lowest
; With lowest privileges {autopf} is %LOCALAPPDATA%\Programs.
DefaultDirName={autopf}\{#AppName}
DisableProgramGroupPage=yes
DisableDirPage=auto
DisableReadyPage=yes

ArchitecturesAllowed={#Arch}
ArchitecturesInstallIn64BitMode={#Arch}
; The same floor as the app (WindowsTargetPlatformMinVersion).
MinVersion=10.0.17763

; The app may be open during an upgrade. StopApp below ends it at once;
; Restart Manager is the fallback.
CloseApplications=force
RestartApplications=no

WizardStyle=modern dynamic
SetupIconFile=..\src\FileSize\Assets\FileSize.ico
ShowLanguageDialog=auto
LanguageDetectionMethod=uilanguage

OutputDir={#OutputDir}
; x64 is the plain name, the one most people want.
#if Platform == "ARM64"
OutputBaseFilename=FileSize-setup-ARM64-{#AppVersion}
#else
OutputBaseFilename=FileSize-setup-{#AppVersion}
#endif
Compression=lzma2/max
SolidCompression=yes

; The same languages as the app (src\FileSize\Strings).
[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "da"; MessagesFile: "compiler:Languages\Danish.isl"
Name: "de"; MessagesFile: "compiler:Languages\German.isl"
Name: "es"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "fi"; MessagesFile: "compiler:Languages\Finnish.isl"
Name: "fr"; MessagesFile: "compiler:Languages\French.isl"
Name: "it"; MessagesFile: "compiler:Languages\Italian.isl"
Name: "ja"; MessagesFile: "compiler:Languages\Japanese.isl"
Name: "ko"; MessagesFile: "compiler:Languages\Korean.isl"
Name: "nb"; MessagesFile: "compiler:Languages\Norwegian.isl"
Name: "nl"; MessagesFile: "compiler:Languages\Dutch.isl"
Name: "pl"; MessagesFile: "compiler:Languages\Polish.isl"
Name: "ptBR"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl"
Name: "ptPT"; MessagesFile: "compiler:Languages\Portuguese.isl"
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl"
Name: "sv"; MessagesFile: "compiler:Languages\Swedish.isl"
Name: "tr"; MessagesFile: "compiler:Languages\Turkish.isl"
Name: "zhHans"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"
Name: "zhHant"; MessagesFile: "compiler:Languages\ChineseTraditional.isl"

; "Open in File Size", in each language.
#include "MenuTitles.iss"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "explorermenu"; Description: "{cm:OpenInFileSize}"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
; The whole build folder, less the linker's by-products.
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs; \
  Excludes: "*.pdb,*.lib,*.exp"

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

; "Open in File Size" on Explorer's right-click menu for a folder, the
; inside of one, and a drive. Under HKEY_CURRENT_USER, so no administrator is
; needed; on Windows 11 it is under "Show more options". (The Store package
; puts it on the menu itself, through src\FileSize.Shell.) %V is the folder;
; a drive's "C:\" ends the argument in \", which the app reads back as C:\.
[Registry]
Root: HKCU; Subkey: "Software\Classes\Directory\shell\FileSize"; ValueType: string; ValueName: ""; ValueData: "{cm:OpenInFileSize}"; Flags: uninsdeletekey; Tasks: explorermenu
Root: HKCU; Subkey: "Software\Classes\Directory\shell\FileSize"; ValueType: string; ValueName: "Icon"; ValueData: """{app}\{#AppExe}"",0"; Tasks: explorermenu
Root: HKCU; Subkey: "Software\Classes\Directory\shell\FileSize\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExe}"" ""--open=%V"""; Tasks: explorermenu
Root: HKCU; Subkey: "Software\Classes\Directory\Background\shell\FileSize"; ValueType: string; ValueName: ""; ValueData: "{cm:OpenInFileSize}"; Flags: uninsdeletekey; Tasks: explorermenu
Root: HKCU; Subkey: "Software\Classes\Directory\Background\shell\FileSize"; ValueType: string; ValueName: "Icon"; ValueData: """{app}\{#AppExe}"",0"; Tasks: explorermenu
Root: HKCU; Subkey: "Software\Classes\Directory\Background\shell\FileSize\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExe}"" ""--open=%V"""; Tasks: explorermenu
Root: HKCU; Subkey: "Software\Classes\Drive\shell\FileSize"; ValueType: string; ValueName: ""; ValueData: "{cm:OpenInFileSize}"; Flags: uninsdeletekey; Tasks: explorermenu
Root: HKCU; Subkey: "Software\Classes\Drive\shell\FileSize"; ValueType: string; ValueName: "Icon"; ValueData: """{app}\{#AppExe}"",0"; Tasks: explorermenu
Root: HKCU; Subkey: "Software\Classes\Drive\shell\FileSize\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExe}"" ""--open=%V"""; Tasks: explorermenu

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent

[Code]
// Ends the installed copy, if running, so its files can be replaced or
// removed. Matched by path, not name, so a development build running from
// elsewhere is left alone.
procedure StopApp;
var
  Exe: String;
  ResultCode: Integer;
begin
  Exe := ExpandConstant('{app}\{#AppExe}');
  StringChangeEx(Exe, '''', '''''', True);
  // Setup is 32-bit, and a 32-bit PowerShell cannot see a 64-bit process's
  // path: {sysnative} runs the native one.
  Exec(ExpandConstant('{sysnative}\WindowsPowerShell\v1.0\powershell.exe'),
    '-NoProfile -NonInteractive -Command "Get-Process FileSize -ErrorAction Ignore | ' +
    'Where-Object Path -eq ''' + Exe + ''' | Stop-Process -Force; ' +
    'Get-Process FileSize -ErrorAction Ignore | Where-Object Path -eq ''' + Exe + ''' | Wait-Process"',
    '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  StopApp;
  Result := '';
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
    StopApp;
end;
