; Per-user installer: no administrator prompt, installs to %LOCALAPPDATA%\Programs\Inline.
#ifndef AppVersion
  #define AppVersion "1.15.0"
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

[Code]
// Upgrading while Inline runs: it lives in the tray, so ask Windows to stop it before files are replaced.
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Code: Integer;
begin
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/im Inline.exe /f', '', SW_HIDE, ewWaitUntilTerminated, Code);
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/im InlinePredictor.exe /f', '', SW_HIDE, ewWaitUntilTerminated, Code);
  Sleep(300);
  Result := '';
end;

// Uninstalling keeps the user's words and settings unless they say otherwise. The question is asked when they
// uninstall from Windows Settings; Inline's own button passes the answer with /DELETEDATA=1.
var
  DeleteUserData: Boolean;

function InitializeUninstall(): Boolean;
begin
  DeleteUserData := ExpandConstant('{param:DELETEDATA|0}') = '1';
  if (not DeleteUserData) and (not UninstallSilent()) then
    DeleteUserData := MsgBox('Also delete your saved words, text shortcuts, settings and statistics?' + #13#10 + #13#10 +
      'Choose No to keep them in case you install Inline again.', mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES;
  Result := True;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if (CurUninstallStep = usPostUninstall) and DeleteUserData then
  begin
    DeleteFile(ExpandConstant('{userappdata}\Inline\config.json'));
    DeleteFile(ExpandConstant('{userappdata}\Inline\config.json.tmp'));
    DeleteFile(ExpandConstant('{userappdata}\Inline\stats.txt'));
    RemoveDir(ExpandConstant('{userappdata}\Inline'));
    DeleteFile(ExpandConstant('{localappdata}\Inline\Logs\app.log'));
    DeleteFile(ExpandConstant('{localappdata}\Inline\Logs\diagnostic.log'));
    RemoveDir(ExpandConstant('{localappdata}\Inline\Logs'));
    RemoveDir(ExpandConstant('{localappdata}\Inline'));
  end;
end;
