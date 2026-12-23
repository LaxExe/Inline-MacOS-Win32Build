; Per-user installer: no administrator prompt, installs to %LOCALAPPDATA%\Programs\Inline.
#ifndef AppVersion
  #define AppVersion "1.13.0"
#endif
[Setup]
AppId={{6B1F5C1E-7D0B-4B7E-9C0F-1A5D3E6F8A21}
AppName=Inline
AppVersion={#AppVersion}
AppPublisher=LaxExe
AppPublisherURL=https://github.com/LaxExe/Inline-MacOS-Win32Build
DefaultDirName={localappdata}\Programs\Inline
DisableProgramGroupPage=yes
DisableDirPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.19041
OutputDir={#OutDir}
OutputBaseFilename=Inline-v{#AppVersion}-Windows-Setup
SetupIconFile={#RepoDir}\resources\windows\AppIcon.ico
UninstallDisplayIcon={app}\Inline.exe
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
CloseApplications=force
RestartApplications=no

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion

[Icons]
Name: "{autoprograms}\Inline"; Filename: "{app}\Inline.exe"

[Run]
Filename: "{app}\Inline.exe"; Description: "Start Inline"; Flags: nowait postinstall skipifsilent

[UninstallRun]
Filename: "{sys}\taskkill.exe"; Parameters: "/im Inline.exe /f"; Flags: runhidden; RunOnceId: "StopInline"
Filename: "{sys}\taskkill.exe"; Parameters: "/im InlinePredictor.exe /f"; Flags: runhidden; RunOnceId: "StopPredictor"

[Registry]
; Written by the app itself when "Launch at login" is on; removed with it.
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: none; ValueName: "Inline"; Flags: uninsdeletevalue
