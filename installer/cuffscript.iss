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

[CustomMessages]
AddToPath=Add cuffc and cuffsh to the PATH
Associate=Open .cuff files with the CuffScript IDE
SourceFile=CuffScript source
ShellName=CuffScript Shell
Examples=CuffScript Examples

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

const
  ProgId = 'CuffScript.Source';
  CuffKey = 'Software\Classes\.cuff';
  { What this installer changed, so that uninstalling undoes only that. }
  StateKey = 'Software\CuffScript';

{ A PATH entry as Windows reads it: no surrounding blanks or quotes, no trailing backslash, any case. }
function NormalizeEntry(const Entry: String): String;
begin
  Result := Trim(Entry);
  if (Length(Result) >= 2) and (Result[1] = '"') and (Result[Length(Result)] = '"') then
    Result := Copy(Result, 2, Length(Result) - 2);
  while (Length(Result) > 3) and (Result[Length(Result)] = '\') do
    Delete(Result, Length(Result), 1);
  Result := Lowercase(Result);
end;

{ Splits off the first ';'-separated entry of Rest; Done once the last one is taken. }
function NextEntry(var Rest: String; var Done: Boolean): String;
var
  P: Integer;
begin
  P := Pos(';', Rest);
  if P = 0 then
  begin
    Result := Rest;
    Rest := '';
    Done := True;
  end
  else
  begin
    Result := Copy(Rest, 1, P - 1);
    Delete(Rest, 1, P);
  end;
end;

function PathHasEntry(const Path, Dir: String): Boolean;
var
  Rest: String;
  Done: Boolean;
begin
  Result := False;
  Rest := Path;
  Done := False;
  while not Done do
    if NormalizeEntry(NextEntry(Rest, Done)) = NormalizeEntry(Dir) then
    begin
      Result := True;
      exit;
    end;
end;

procedure AddToPath(const Dir: String);
var
  Path: String;
begin
  if not RegQueryStringValue(EnvironmentRoot, EnvironmentKey, 'Path', Path) then
    Path := '';
  if PathHasEntry(Path, Dir) then
    exit;
  if (Path <> '') and (Path[Length(Path)] <> ';') then
    Path := Path + ';';
  if RegWriteExpandStringValue(EnvironmentRoot, EnvironmentKey, 'Path', Path + Dir) then
    RegWriteStringValue(EnvironmentRoot, StateKey, 'AddedPathEntry', Dir);
end;

{ Removes every entry naming Dir and keeps the others exactly as they were written. }
procedure RemoveFromPath(const Dir: String);
var
  Path, Rest, Entry, Kept: String;
  Done, First, Removed: Boolean;
begin
  if not RegQueryStringValue(EnvironmentRoot, EnvironmentKey, 'Path', Path) then
    exit;
  Rest := Path;
  Kept := '';
  Done := False;
  First := True;
  Removed := False;
  while not Done do
  begin
    Entry := NextEntry(Rest, Done);
    if NormalizeEntry(Entry) = NormalizeEntry(Dir) then
      Removed := True
    else
    begin
      if not First then
        Kept := Kept + ';';
      Kept := Kept + Entry;
      First := False;
    end;
  end;
  if Removed then
    RegWriteExpandStringValue(EnvironmentRoot, EnvironmentKey, 'Path', Kept);
end;

{ Makes .cuff open with the IDE, keeping the class it opened with before so that uninstalling can put it back. }
procedure Associate;
var
  Previous: String;
begin
  if not RegQueryStringValue(EnvironmentRoot, CuffKey, '', Previous) then
    Previous := '';
  if Previous = ProgId then
    exit;
  RegDeleteValue(EnvironmentRoot, StateKey, 'PreviousCuffClass');
  if Previous <> '' then
    RegWriteStringValue(EnvironmentRoot, StateKey, 'PreviousCuffClass', Previous);
  RegWriteStringValue(EnvironmentRoot, CuffKey, '', ProgId);
end;

{ Undoes Associate only while .cuff still opens with the IDE; a class set since then is left alone. }
procedure Unassociate;
var
  Current, Previous: String;
begin
  if RegQueryStringValue(EnvironmentRoot, CuffKey, '', Current) and (Current = ProgId) then
  begin
    if RegQueryStringValue(EnvironmentRoot, StateKey, 'PreviousCuffClass', Previous) then
      RegWriteStringValue(EnvironmentRoot, CuffKey, '', Previous)
    else
      RegDeleteValue(EnvironmentRoot, CuffKey, '');
  end;
  RegDeleteKeyIfEmpty(EnvironmentRoot, CuffKey);
end;

{ The uninstaller of a CuffScript that is already installed for one of the two install modes, or ''. }
function InstalledUninstaller(Root: Integer): String;
begin
  Result := '';
  if RegQueryStringValue(Root, 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{E967D938-972D-4A60-91D4-8ED9499486F4}_is1',
    'UninstallString', Result) then
    Result := RemoveQuotes(Result);
end;

{ Removes what is installed already, for this user and for all users, before anything is copied: a file that a new version
  no longer has does not stay behind, and an install in the other mode does not stay beside this one. An install for all
  users asks for administrator rights to be removed; refusing them stops the setup. }
function RemoveInstalled(Root: Integer): String;
var
  Uninstaller: String;
  Code: Integer;
begin
  Result := '';
  Uninstaller := InstalledUninstaller(Root);
  if (Uninstaller = '') or not FileExists(Uninstaller) then
    exit;
  if not ShellExec('', Uninstaller, '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART', '', SW_HIDE, ewWaitUntilTerminated, Code) or
     (Code <> 0) or (InstalledUninstaller(Root) <> '') then
    Result := 'The CuffScript that is already installed could not be removed (' + Uninstaller + '). Remove it in Installed apps and run the setup again.';
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := RemoveInstalled(HKEY_CURRENT_USER);
  if (Result = '') and IsWin64 then
    Result := RemoveInstalled(HKLM64);
  if Result = '' then
    Result := RemoveInstalled(HKEY_LOCAL_MACHINE);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep <> ssPostInstall then
    exit;
  if WizardIsTaskSelected('addtopath') then
    AddToPath(ExpandConstant('{app}'));
  if WizardIsTaskSelected('associate') then
    Associate;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Dir: String;
begin
  if CurUninstallStep <> usPostUninstall then
    exit;
  if RegQueryStringValue(EnvironmentRoot, StateKey, 'AddedPathEntry', Dir) then
    RemoveFromPath(Dir);
  Unassociate;
  RegDeleteKeyIncludingSubkeys(EnvironmentRoot, StateKey);
end;
