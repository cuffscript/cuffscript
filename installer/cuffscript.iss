; Windows installer for cuffc, cuffsh and the IDE (Inno Setup 6.3 or later). Build the three programs first, then run
;   iscc installer\cuffscript.iss
; See docs/contributing/building.md, "The Windows installer".

#ifndef AppVersion
  #define AppVersion ""
  #define VersionFile FileOpen(AddBackslash(SourcePath) + "..\cli\Version.h")
  #if !VersionFile
    #error Could not open cli\Version.h
  #endif
  #sub ReadVersionLine
    #define Line FileRead(VersionFile)
    #if Pos("kVersion", Line) > 0
      #define public AppVersion Copy(Line, Pos('"', Line) + 1, RPos('"', Line) - Pos('"', Line) - 1)
    #endif
  #endsub
  #for {0; !FileEof(VersionFile); 0} ReadVersionLine
  #expr FileClose(VersionFile)
  #if AppVersion == ""
    #error Could not read kVersion from cli\Version.h
  #endif
#endif

[Setup]
AppId={{E967D938-972D-4A60-91D4-8ED9499486F4}
AppName=CuffScript
AppVersion={#AppVersion}
AppVerName=CuffScript {#AppVersion}
AppPublisher=CuffScript
AppPublisherURL=https://github.com/cuffscript/cuffscript
AppSupportURL=https://github.com/cuffscript/cuffscript/issues
VersionInfoVersion={#AppVersion}
DefaultDirName={autopf}\CuffScript
DefaultGroupName=CuffScript
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog commandline
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
ChangesEnvironment=yes
ChangesAssociations=yes
LicenseFile=..\LICENSE
SetupIconFile=..\assets\cuffscript_symbol.ico
UninstallDisplayIcon={app}\CuffScriptIDE.exe
WizardStyle=modern
Compression=lzma2/max
SolidCompression=yes
OutputDir=dist
OutputBaseFilename=cuffscript-{#AppVersion}-windows-x64-setup

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "korean"; MessagesFile: "compiler:Languages\Korean.isl"

[CustomMessages]
english.AddToPath=Add cuffc and cuffsh to the PATH
korean.AddToPath=cuffc와 cuffsh를 PATH에 추가
english.Associate=Open .cuff files with the CuffScript IDE
korean.Associate=.cuff 파일을 CuffScript IDE로 열기
english.SourceFile=CuffScript source
korean.SourceFile=CuffScript 소스
english.ShellName=CuffScript Shell
korean.ShellName=CuffScript 셸
english.Examples=CuffScript Examples
korean.Examples=CuffScript 예제

[Tasks]
Name: "addtopath"; Description: "{cm:AddToPath}"
Name: "associate"; Description: "{cm:Associate}"
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "..\cuffc.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\cli\cuffsh.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\ide\dist\CuffScriptIDE.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\assets\cuffscript_symbol.ico"; DestDir: "{app}"; DestName: "cuffscript.ico"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "..\examples\README.md"; DestDir: "{app}\examples"; Flags: ignoreversion
Source: "..\examples\*.cuff"; DestDir: "{app}\examples"; Flags: ignoreversion
Source: "..\examples\lib\*"; DestDir: "{app}\examples\lib"; Flags: ignoreversion recursesubdirs

[Icons]
Name: "{group}\CuffScript IDE"; Filename: "{app}\CuffScriptIDE.exe"
Name: "{group}\{cm:ShellName}"; Filename: "{app}\cuffsh.exe"; WorkingDir: "{userdocs}"; IconFilename: "{app}\cuffscript.ico"
Name: "{group}\{cm:Examples}"; Filename: "{app}\examples"
Name: "{group}\{cm:UninstallProgram,CuffScript}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\CuffScript IDE"; Filename: "{app}\CuffScriptIDE.exe"; Tasks: desktopicon

[Registry]
Root: HKA; Subkey: "Software\Classes\.cuff"; ValueType: string; ValueName: ""; ValueData: "CuffScript.Source"; Flags: uninsdeletevalue; Tasks: associate
Root: HKA; Subkey: "Software\Classes\.cuff\OpenWithProgids"; ValueType: string; ValueName: "CuffScript.Source"; ValueData: ""; Flags: uninsdeletevalue uninsdeletekeyifempty; Tasks: associate
Root: HKA; Subkey: "Software\Classes\CuffScript.Source"; ValueType: string; ValueName: ""; ValueData: "{cm:SourceFile}"; Flags: uninsdeletekey; Tasks: associate
Root: HKA; Subkey: "Software\Classes\CuffScript.Source\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\cuffscript.ico"; Tasks: associate
Root: HKA; Subkey: "Software\Classes\CuffScript.Source\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\CuffScriptIDE.exe"" ""%1"""; Tasks: associate

[Run]
Filename: "{app}\CuffScriptIDE.exe"; Description: "{cm:LaunchProgram,CuffScript IDE}"; Flags: nowait postinstall skipifsilent

[Code]
function EnvironmentRoot: Integer;
begin
  if IsAdminInstallMode then
    Result := HKEY_LOCAL_MACHINE
  else
    Result := HKEY_CURRENT_USER;
end;

function EnvironmentKey: String;
begin
  if IsAdminInstallMode then
    Result := 'SYSTEM\CurrentControlSet\Control\Session Manager\Environment'
  else
    Result := 'Environment';
end;

{ Position of Dir in the ';'-separated Path, compared without case and a trailing backslash; 0 if absent. }
function PathEntryPos(const Path, Dir: String): Integer;
begin
  Result := Pos(';' + Lowercase(RemoveBackslashUnlessRoot(Dir)) + ';', ';' + Lowercase(Path) + ';');
end;

procedure AddToPath(const Dir: String);
var
  Path: String;
begin
  if not RegQueryStringValue(EnvironmentRoot, EnvironmentKey, 'Path', Path) then
    Path := '';
  if PathEntryPos(Path, Dir) > 0 then
    exit;
  if (Path <> '') and (Path[Length(Path)] <> ';') then
    Path := Path + ';';
  RegWriteExpandStringValue(EnvironmentRoot, EnvironmentKey, 'Path', Path + Dir);
end;

procedure RemoveFromPath(const Dir: String);
var
  Path, Padded: String;
  P: Integer;
begin
  if not RegQueryStringValue(EnvironmentRoot, EnvironmentKey, 'Path', Path) then
    exit;
  Padded := ';' + Path + ';';
  P := PathEntryPos(Path, Dir);
  if P = 0 then
    exit;
  Delete(Padded, P, Length(RemoveBackslashUnlessRoot(Dir)) + 1);
  Path := Copy(Padded, 2, Length(Padded) - 2);
  RegWriteExpandStringValue(EnvironmentRoot, EnvironmentKey, 'Path', Path);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if (CurStep = ssPostInstall) and WizardIsTaskSelected('addtopath') then
    AddToPath(ExpandConstant('{app}'));
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usPostUninstall then
    RemoveFromPath(ExpandConstant('{app}'));
end;
