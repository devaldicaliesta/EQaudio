#ifndef AppVersion
  #define AppVersion "1.1.0"
#endif
#ifndef BinFolder
  #define BinFolder "..\build\Release"
#endif

[Setup]
AppId={{B3D5A7F1-6C0E-4E57-9C43-2A8B61D0E9F4}
AppName=EQaudio
AppVersion={#AppVersion}
AppVerName=EQaudio {#AppVersion}
AppPublisher=ImDev
AppPublisherURL=https://github.com/devaldicaliesta/EQaudio
AppSupportURL=https://github.com/devaldicaliesta/EQaudio/issues
AppUpdatesURL=https://github.com/devaldicaliesta/EQaudio/releases
VersionInfoVersion={#AppVersion}
DefaultDirName={autopf}\EQaudio
DisableProgramGroupPage=yes
DisableDirPage=yes
LicenseFile=..\LICENSE
PrivilegesRequired=admin
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0.17763
OutputBaseFilename=EQaudio-{#AppVersion}-setup
SetupIconFile=..\app\icon.ico
UninstallDisplayIcon={app}\EQaudio.exe
WizardStyle=modern
Compression=lzma2/max
SolidCompression=yes
CloseApplications=force
RestartApplications=no

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"

[Files]
Source: "{#BinFolder}\EQaudio.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BinFolder}\EQaudioAPO.dll"; DestDir: "{app}"; Flags: ignoreversion restartreplace
Source: "{#BinFolder}\eqaudio-ctl.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\ui\*"; DestDir: "{app}\ui"; Excludes: "preview.js"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion

[InstallDelete]
Type: filesandordirs; Name: "{app}\ui"

[Icons]
Name: "{autoprograms}\EQaudio"; Filename: "{app}\EQaudio.exe"
Name: "{autodesktop}\EQaudio"; Filename: "{app}\EQaudio.exe"; Tasks: desktop

[Tasks]
Name: "desktop"; Description: "Create a desktop shortcut"; Flags: unchecked

[Run]
Filename: "{app}\EQaudio.exe"; Description: "Open EQaudio"; Flags: nowait postinstall skipifsilent runasoriginaluser

[Code]
var
  AudioStopped: Boolean;

function Control(const Arguments: String): Integer;
var
  Code: Integer;
begin
  Result := -1;
  if FileExists(ExpandConstant('{app}\eqaudio-ctl.exe')) then
    if Exec(ExpandConstant('{app}\eqaudio-ctl.exe'), Arguments, '', SW_HIDE, ewWaitUntilTerminated, Code) then
      Result := Code;
end;

procedure StartAudio();
var
  Code: Integer;
begin
  Exec(ExpandConstant('{sys}\net.exe'), 'start Audiosrv', '', SW_HIDE, ewWaitUntilTerminated, Code);
  AudioStopped := False;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  if FileExists(ExpandConstant('{app}\EQaudioAPO.dll')) then
  begin
    AudioStopped := True;
    Control('stop-audio');
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
  begin
    if Control('install') <> 0 then
      SuppressibleMsgBox('The audio engine could not be registered. Run the installer again as an administrator.', mbError, MB_OK, IDOK);
    if AudioStopped then
      StartAudio();
  end;
end;

procedure DeinitializeSetup();
begin
  if AudioStopped then
    StartAudio();
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
  begin
    Control('uninstall');
    Control('stop-audio');
    Sleep(500);
  end;
  if CurUninstallStep = usPostUninstall then
  begin
    StartAudio();
    if not UninstallSilent() then
      if MsgBox('Delete your saved presets and device settings too?', mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then
        DelTree(ExpandConstant('{commonappdata}\EQaudio'), True, True, True);
  end;
end;
