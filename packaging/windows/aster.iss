; Inno Setup script of the Aster installer for Windows.
; Built by build-installer.sh:
;   iscc /DAppVersion=1.2.3 /DArch=x64 /DSourceDir=<stage> /DOutputDir=<dir> aster.iss

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
; x64, or arm64 (whose DLL is for x64 applications, too).
#ifndef Arch
  #define Arch "x64"
#endif
#ifndef SourceDir
  #error SourceDir (the staged files) is required
#endif
#ifndef OutputDir
  #define OutputDir "."
#endif

[Setup]
AppId={{6D5B09FA-2CFD-44E6-8561-8D5D699634C1}
AppName=Aster
AppVersion={#AppVersion}
AppVerName=Aster {#AppVersion}
AppPublisher=katabame
AppPublisherURL=https://github.com/katabame/aster
AppSupportURL=https://github.com/katabame/aster/issues
DefaultDirName={autopf}\Aster
DisableProgramGroupPage=yes
#if Arch == "arm64"
ArchitecturesAllowed=arm64
ArchitecturesInstallIn64BitMode=arm64
#else
; (x64compatible, with ARM, so that InitializeSetup can tell of the other one.)
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
#endif
MinVersion=10.0
PrivilegesRequired=admin
LicenseFile={#SourceDir}\licenses\Aster-LICENSE.txt
SetupIconFile={#SourceDir}\aster.ico
UninstallDisplayIcon={app}\aster-server.exe
UninstallDisplayName=Aster (Japanese input method)
OutputDir={#OutputDir}
OutputBaseFilename=aster-{#AppVersion}-windows-{#Arch}-setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
; The DLL is loaded into running applications. The one in use is moved aside
; (MoveAside), so there is nothing to close and no need to restart.
CloseApplications=no
RestartIfNeededByRun=no

[Languages]
Name: "japanese"; MessagesFile: "compiler:Languages\Japanese.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
japanese.EnableKeyboard=Aster をキーボードの一覧に追加しています...
english.EnableKeyboard=Adding Aster to your keyboards...
japanese.WrongArch=このインストーラは Intel と AMD のパソコン用です。ARM 版の Windows では、ファイル名に windows-arm64 と付いたインストーラを使ってください。
english.WrongArch=This installer is for PCs with an Intel or AMD processor. On Windows on ARM, use the one with windows-arm64 in its name.
japanese.SettingsName=Aster の設定
english.SettingsName=Aster Settings

[Files]
Source: "{#SourceDir}\aster.dll"; DestDir: "{app}"; BeforeInstall: MoveAside; Flags: ignoreversion regserver 64bit restartreplace uninsrestartdelete
Source: "{#SourceDir}\x86\aster.dll"; DestDir: "{app}\x86"; BeforeInstall: MoveAside; Flags: ignoreversion regserver 32bit restartreplace uninsrestartdelete
Source: "{#SourceDir}\aster-server.exe"; DestDir: "{app}"; BeforeInstall: MoveAside; Flags: ignoreversion restartreplace uninsrestartdelete
Source: "{#SourceDir}\aster-settings.exe"; DestDir: "{app}"; BeforeInstall: MoveAside; Flags: ignoreversion restartreplace uninsrestartdelete
Source: "{#SourceDir}\data\*"; DestDir: "{app}\data"; BeforeInstall: MoveAside; Flags: ignoreversion
Source: "{#SourceDir}\licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion
Source: "{#SourceDir}\README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\docs\*"; DestDir: "{app}\docs"; Flags: ignoreversion

[InstallDelete]
; The model of 0.12 and before.
Type: files; Name: "{app}\data\zenz-v3.1-small.gguf"
; Emoji by reading until 0.19 (now in mozc-extras.tsv).
Type: files; Name: "{app}\data\emoji.tsv"
; What earlier updates moved aside.
Type: files; Name: "{app}\*.old"
Type: files; Name: "{app}\x86\*.old"
Type: files; Name: "{app}\data\*.old"

[UninstallDelete]
Type: files; Name: "{app}\*.old"
Type: files; Name: "{app}\x86\*.old"
Type: files; Name: "{app}\data\*.old"

[Icons]
Name: "{autoprograms}\{cm:SettingsName}"; Filename: "{app}\aster-settings.exe"

[Registry]
; The conversion server starts at logon (the text service also starts it on demand).
Root: HKLM; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "AsterServer"; ValueData: """{app}\aster-server.exe"""; Flags: uninsdeletevalue

[Run]
Filename: "{app}\aster-server.exe"; Parameters: "--enable"; Flags: runasoriginaluser waituntilterminated; StatusMsg: "{cm:EnableKeyboard}"
; An application may have started the old server again in the meantime; the new
; one exits when another is running.
Filename: "{app}\aster-server.exe"; Parameters: "--shutdown"; Flags: runasoriginaluser waituntilterminated
Filename: "{app}\aster-server.exe"; Flags: runasoriginaluser nowait

[UninstallRun]
Filename: "{app}\aster-server.exe"; Parameters: "--disable"; RunOnceId: "AsterDisable"; Flags: waituntilterminated
Filename: "{app}\aster-server.exe"; Parameters: "--shutdown"; RunOnceId: "AsterShutdown"; Flags: waituntilterminated

[Code]
#if Arch != "arm64"
{ The DLL for x64 alone would not work in applications for ARM. }
function InitializeSetup(): Boolean;
begin
  Result := not IsArm64;
  if not Result then
    SuppressibleMsgBox(CustomMessage('WrongArch'), mbError, MB_OK, IDOK);
end;
#endif

{ Windows does not let a file in use be replaced, but does let it be renamed:
  programs that have it go on with it, and those started from now on get the
  new one. When that fails, restartreplace replaces the file on restart. }
procedure MoveAside();
var
  Path, Old: String;
  I: Integer;
begin
  Path := ExpandConstant(CurrentFileName);
  if not FileExists(Path) then
    exit;
  I := 1;
  while FileExists(Path + '.' + IntToStr(I) + '.old') do
    I := I + 1;
  Old := Path + '.' + IntToStr(I) + '.old';
  if not RenameFile(Path, Old) then begin
    Log('Cannot move aside ' + Path);
    exit;
  end;
  { One in use is left for the next update ([InstallDelete]). Deleting it on
    restart (RestartReplace) would make Setup refuse to run until then. }
  if not DeleteFile(Old) then
    Log('In use, moved aside: ' + Old);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Server: String;
  ResultCode: Integer;
begin
  { Stop the running server before replacing it (updates). }
  Server := ExpandConstant('{app}\aster-server.exe');
  if FileExists(Server) then
    ExecAsOriginalUser(Server, '--shutdown', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  Result := '';
end;
