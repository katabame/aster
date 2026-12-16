; Inno Setup script of the Aster installer for Windows.
; Built by build-installer.sh:
;   iscc /DAppVersion=1.2.3 /DSourceDir=<stage> /DOutputDir=<dir> aster.iss

#ifndef AppVersion
  #define AppVersion "0.0.0"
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
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
PrivilegesRequired=admin
LicenseFile={#SourceDir}\licenses\Aster-LICENSE.txt
SetupIconFile={#SourceDir}\aster.ico
UninstallDisplayIcon={app}\aster-server.exe
UninstallDisplayName=Aster (Japanese input method)
OutputDir={#OutputDir}
OutputBaseFilename=aster-{#AppVersion}-windows-x64-setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
; The DLL is loaded into running applications; it is replaced on restart
; when in use, so there is nothing to close.
CloseApplications=no
RestartIfNeededByRun=no

[Languages]
Name: "japanese"; MessagesFile: "compiler:Languages\Japanese.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
japanese.EnableKeyboard=Aster をキーボードの一覧に追加しています...
english.EnableKeyboard=Adding Aster to your keyboards...
japanese.SettingsName=Aster の設定
english.SettingsName=Aster Settings

[Files]
Source: "{#SourceDir}\aster.dll"; DestDir: "{app}"; Flags: ignoreversion regserver 64bit restartreplace uninsrestartdelete
Source: "{#SourceDir}\x86\aster.dll"; DestDir: "{app}\x86"; Flags: ignoreversion regserver 32bit restartreplace uninsrestartdelete
Source: "{#SourceDir}\aster-server.exe"; DestDir: "{app}"; Flags: ignoreversion restartreplace uninsrestartdelete
Source: "{#SourceDir}\aster-settings.exe"; DestDir: "{app}"; Flags: ignoreversion restartreplace uninsrestartdelete
Source: "{#SourceDir}\data\*"; DestDir: "{app}\data"; Flags: ignoreversion
Source: "{#SourceDir}\licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion
Source: "{#SourceDir}\README.md"; DestDir: "{app}"; Flags: ignoreversion

[InstallDelete]
; The model of 0.12 and before.
Type: files; Name: "{app}\data\zenz-v3.1-small.gguf"

[Icons]
Name: "{autoprograms}\{cm:SettingsName}"; Filename: "{app}\aster-settings.exe"

[Registry]
; The conversion server starts at logon (the text service also starts it on demand).
Root: HKLM; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "AsterServer"; ValueData: """{app}\aster-server.exe"""; Flags: uninsdeletevalue

[Run]
Filename: "{app}\aster-server.exe"; Parameters: "--enable"; Flags: runasoriginaluser waituntilterminated; StatusMsg: "{cm:EnableKeyboard}"
Filename: "{app}\aster-server.exe"; Flags: runasoriginaluser nowait

[UninstallRun]
Filename: "{app}\aster-server.exe"; Parameters: "--disable"; RunOnceId: "AsterDisable"; Flags: waituntilterminated
Filename: "{app}\aster-server.exe"; Parameters: "--shutdown"; RunOnceId: "AsterShutdown"; Flags: waituntilterminated

[Code]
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
