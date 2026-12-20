; Windows installer for cuffc, cuffsh, cufffmt and the IDE (Inno Setup 6.3 or later). Build the four programs first, then run
;   iscc installer\cuffscript.iss
; See docs/contributing/building.md, "The Windows installer".

; The version is the one line of VERSION.txt at the root of the repository, such as 6.11.0.
#ifndef AppVersion
    #define VersionFile FileOpen(AddBackslash(SourcePath) + "..\VERSION.txt")
    #if !VersionFile
        #error Could not open VERSION.txt
    #endif
    #define VersionLine Trim(FileRead(VersionFile))
    #expr FileClose(VersionFile)
    #if Len(VersionLine) < 5 || Pos(" ", VersionLine) > 0 || Pos('"', VersionLine) > 0
        #error VERSION.txt does not hold MAJOR.MINOR.PATCH
    #endif
    #define AppVersion VersionLine
#endif

[Setup]
AppId={{E967D938-972D-4A60-91D4-8ED9499486F4}
AppName=CuffScript
AppVersion={#AppVersion}
AppVerName=CuffScript {#AppVersion}
AppPublisher=CuffScript
AppPublisherURL=https://github.com/cuffscript/cuffscript
AppSupportURL=https://github.com/cuffscript/cuffscript/issues
AppUpdatesURL=https://github.com/cuffscript/cuffscript/releases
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
AddToPath=Add cuffc, cuffsh and cufffmt to the PATH
Associate=Open .cuff files with the CuffScript IDE
SourceFile=CuffScript source
ShellName=CuffScript Shell
Examples=CuffScript Examples
Documentation=CuffScript Documentation
ForThisUser=for this user
ForAllUsers=for all users
RemoveFirst=Remove first:
RemoveEntry=CuffScript %1, installed %2 in %3
RemovingCaption=Removing the installed CuffScript
RemovingDescription=Setup removes the CuffScript that is already installed before it installs this one.
Removing=Removing CuffScript %1, installed %2...
StillRunning=%1 is running from %2, which is about to be removed.%n%nClose it, then choose Retry. Cancel stops here, and nothing is changed.
StoppedRunning=Setup was stopped because %1 is still running from %2. Close it and run the setup again.
RemoveFailed=The CuffScript installed in %1 could not be removed. Remove it in Installed apps, then run the setup again.
NewerInstalled=CuffScript %1, which is newer than this setup's %2, is installed %3.%n%nReplace it with %2?

[Tasks]
Name: "addtopath"; Description: "{cm:AddToPath}"
Name: "associate"; Description: "{cm:Associate}"
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "..\cuffc.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\cli\cuffsh.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\formatter\cufffmt.exe"; DestDir: "{app}"; Flags: ignoreversion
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
Name: "{group}\{cm:Documentation}"; Filename: "https://cuffscript.pages.dev/"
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

{ ---- A CuffScript that is already installed ---------------------------------------------------------------------------
    It is removed with its own uninstaller as a step of this setup, after "Install" is chosen and before any file is copied:
    a file that this version no longer has does not stay behind, and an install in the other mode (for this user or for all
    users) does not stay beside this one. The "Ready to Install" page lists what will be removed. }

const
    UninstallKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{E967D938-972D-4A60-91D4-8ED9499486F4}_is1';

{ Where an install can be recorded: for this user, and for all users in either view of the registry. }
function InstallRoot(Index: Integer): Integer;
begin
    case Index of
        0: Result := HKEY_CURRENT_USER;
        1: Result := HKLM64;
    else
        Result := HKLM32;
    end;
end;

function InstallRootCount: Integer;
begin
    if IsWin64 then
        Result := 3
    else
        Result := 1;
end;

function InstalledValue(Root: Integer; const Name: String): String;
begin
    if not RegQueryStringValue(Root, UninstallKey, Name, Result) then
        Result := '';
end;

function InstalledUninstaller(Root: Integer): String;
begin
    Result := RemoveQuotes(InstalledValue(Root, 'UninstallString'));
    if (Result <> '') and not FileExists(Result) then
        Result := '';
end;

function InstalledDir(Root: Integer): String;
begin
    Result := RemoveBackslashUnlessRoot(InstalledValue(Root, 'InstallLocation'));
    if Result = '' then
        Result := ExtractFileDir(InstalledUninstaller(Root));
end;

function InstallKind(Root: Integer): String;
begin
    if Root = HKEY_CURRENT_USER then
        Result := CustomMessage('ForThisUser')
    else
        Result := CustomMessage('ForAllUsers');
end;

{ The CuffScript programs running from Dir, such as "CuffScript IDE, cuffsh", or '' (also when Windows cannot say). }
function RunningFrom(const Dir: String): String;
var
    Locator, Service, Found, Item, Path: Variant;
    I: Integer;
    Prefix, Name: String;
begin
    Result := '';
    Prefix := Lowercase(AddBackslash(Dir));
    try
        Locator := CreateOleObject('WbemScripting.SWbemLocator');
        Service := Locator.ConnectServer('.', 'root\CIMV2');
        Found := Service.ExecQuery('SELECT Name, ExecutablePath FROM Win32_Process WHERE Name = ''CuffScriptIDE.exe'' ' +
            'OR Name = ''cuffsh.exe'' OR Name = ''cuffc.exe'' OR Name = ''cufffmt.exe''');
        for I := 0 to Found.Count - 1 do
        begin
            Item := Found.ItemIndex(I);
            Path := Item.ExecutablePath;
            if VarIsNull(Path) then
                continue;
            if Pos(Prefix, Lowercase(Path)) <> 1 then
                continue;
            Name := Item.Name;
            if CompareText(Name, 'CuffScriptIDE.exe') = 0 then
                Name := 'CuffScript IDE'
            else
                Name := ChangeFileExt(Lowercase(Name), '');
            if Pos(Name, Result) = 0 then
            begin
                if Result <> '' then
                    Result := Result + ', ';
                Result := Result + Name;
            end;
        end;
    except
        Log('Could not ask Windows which programs are running: ' + GetExceptionMessage);
        Result := '';
    end;
end;

function RunsSilently: Boolean;
begin
    if IsUninstaller then
        Result := UninstallSilent
    else
        Result := WizardSilent;
end;

{ Waits while a CuffScript program runs from Dir: '' when none does, or a message when the user stops. A silent setup or
    uninstall, which nobody can answer, stops at once: going on would leave the running files behind and then wait for ever
    on the program that keeps them open. }
function WaitUntilClosed(const Dir: String): String;
var
    Running: String;
begin
    Result := '';
    repeat
        Running := RunningFrom(Dir);
        if Running = '' then
            exit;
        Log('Running from ' + Dir + ': ' + Running);
        if RunsSilently or (MsgBox(FmtMessage(CustomMessage('StillRunning'), [Running, Dir]), mbError, MB_RETRYCANCEL) <> IDRETRY) then
        begin
            Result := FmtMessage(CustomMessage('StoppedRunning'), [Running, Dir]);
            exit;
        end;
    until False;
end;

function RemoveInstalled(Root: Integer; Page: TOutputProgressWizardPage): String;
var
    Uninstaller, Dir: String;
    Code, Waited: Integer;
begin
    Result := '';
    Uninstaller := InstalledUninstaller(Root);
    if Uninstaller = '' then
        exit;
    Dir := InstalledDir(Root);
    Result := WaitUntilClosed(Dir);
    if Result <> '' then
        exit;
    Page.SetText(FmtMessage(CustomMessage('Removing'), [InstalledValue(Root, 'DisplayVersion'), InstallKind(Root)]), Dir);
    Log('Removing the installed CuffScript with ' + Uninstaller);
    { An install for all users asks for administrator rights to be removed. }
    if not ShellExec('', Uninstaller, '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART', '', SW_HIDE, ewWaitUntilTerminated, Code) or
          (Code <> 0) or (InstalledUninstaller(Root) <> '') then
        Result := FmtMessage(CustomMessage('RemoveFailed'), [Dir])
    else
    begin
        { The uninstaller deletes its own file a moment after it ends; waiting for that lets this install reuse its name. }
        Waited := 0;
        while FileExists(Uninstaller) and (Waited < 100) do
        begin
            Sleep(100);
            Waited := Waited + 1;
        end;
    end;
end;

{ A version such as 6.10.0 as a number that compares in order; 0 when it cannot be read. }
function PackedVersion(const Version: String): Int64;
begin
    if not StrToVersion(Version, Result) then
        Result := 0;
end;

{ Asks before an install that is newer than this setup is replaced by it. A silent setup replaces it: whoever runs one
    chose the version. }
function InitializeSetup: Boolean;
var
    I: Integer;
    Installed: String;
begin
    Result := True;
    for I := 0 to InstallRootCount - 1 do
    begin
        if InstalledUninstaller(InstallRoot(I)) = '' then
            continue;
        Installed := InstalledValue(InstallRoot(I), 'DisplayVersion');
        if ComparePackedVersion(PackedVersion(Installed), PackedVersion('{#AppVersion}')) <= 0 then
            continue;
        Log('A newer CuffScript is installed: ' + Installed);
        if not WizardSilent and (MsgBox(FmtMessage(CustomMessage('NewerInstalled'), [Installed, '{#AppVersion}',
              InstallKind(InstallRoot(I))]), mbConfirmation, MB_YESNO or MB_DEFBUTTON2) <> IDYES) then
        begin
            Result := False;
            exit;
        end;
    end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
    Page: TOutputProgressWizardPage;
    I: Integer;
begin
    Result := '';
    Page := CreateOutputProgressPage(CustomMessage('RemovingCaption'), CustomMessage('RemovingDescription'));
    try
        for I := 0 to InstallRootCount - 1 do
            if (Result = '') and (InstalledUninstaller(InstallRoot(I)) <> '') then
            begin
                Page.Show;
                Result := RemoveInstalled(InstallRoot(I), Page);
            end;
    finally
        Page.Hide;
    end;
end;

{ The usual summary, and below it what will be removed first. }
function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo, MemoTypeInfo, MemoComponentsInfo, MemoGroupInfo,
    MemoTasksInfo: String): String;
var
    I: Integer;
    Removals: String;
begin
    Result := '';
    if MemoDirInfo <> '' then
        Result := Result + MemoDirInfo + NewLine + NewLine;
    if MemoGroupInfo <> '' then
        Result := Result + MemoGroupInfo + NewLine + NewLine;
    if MemoTasksInfo <> '' then
        Result := Result + MemoTasksInfo + NewLine + NewLine;
    Removals := '';
    for I := 0 to InstallRootCount - 1 do
        if InstalledUninstaller(InstallRoot(I)) <> '' then
            Removals := Removals + Space + FmtMessage(CustomMessage('RemoveEntry'), [InstalledValue(InstallRoot(I), 'DisplayVersion'),
                InstallKind(InstallRoot(I)), InstalledDir(InstallRoot(I))]) + NewLine;
    if Removals <> '' then
        Result := Result + CustomMessage('RemoveFirst') + NewLine + Removals;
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

{ The files of a program that is running cannot be removed, so the uninstaller asks for it to be closed first. }
function InitializeUninstall: Boolean;
begin
    Result := WaitUntilClosed(RemoveBackslashUnlessRoot(ExpandConstant('{app}'))) = '';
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
