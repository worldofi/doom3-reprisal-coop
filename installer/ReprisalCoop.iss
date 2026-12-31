; Built by tools/Build-Installer.ps1. Ships only the verified clean package, no game data.
#ifndef Stage
  #error Run tools/Build-Installer.ps1
#endif
#define Ver "0.6.1-dev"
#define ReprisalSHA "2575b772f287b60d69340ac528746327954c195113362e30aa3d6b1ed19a491e"
#define HellraiserSHA "f306374e345ae2bff77e7bbab0a2a72eaebcbc5f9da0bc3132c61fff106844b9"

[Setup]
AppId={{6E0B2B53-5D0B-4B0C-9C0E-2F6C7D9A41C6}
AppName=Doom 3 Reprisal COOP
AppVersion={#Ver}
AppPublisher=Doom 3 Reprisal COOP (unofficial fan project)
VersionInfoVersion=0.6.1.0
; A path without the user name: the engine is not tested with accented folders.
DefaultDirName={sd}\Games\Doom 3 Reprisal COOP
DisableDirPage=no
DisableProgramGroupPage=yes
DefaultGroupName=Doom 3 Reprisal COOP
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
ExtraDiskSpaceRequired=4000000000
InfoBeforeFile=Info.txt
OutputDir={#Out}
OutputBaseFilename=Doom3ReprisalCoop-{#Ver}-Setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
SetupLogging=yes
UninstallDisplayName=Doom 3 Reprisal COOP {#Ver}

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"

[Files]
Source: "{#Stage}\*"; DestDir: "{app}"; Flags: recursesubdirs createallsubdirs ignoreversion

[Icons]
Name: "{group}\Doom 3 Reprisal COOP"; Filename: "{app}\Reprisal.exe"; WorkingDir: "{app}"
Name: "{group}\Prepare game data"; Filename: "{app}\Setup.cmd"; WorkingDir: "{app}"
Name: "{group}\Install Hellraiser"; Filename: "{app}\Hellraiser.cmd"; WorkingDir: "{app}"
Name: "{group}\Manual"; Filename: "{app}\README.md"
Name: "{group}\Uninstall"; Filename: "{uninstallexe}"
Name: "{userdesktop}\Doom 3 Reprisal COOP"; Filename: "{app}\Reprisal.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\Reprisal.exe"; Description: "Launch Doom 3 Reprisal COOP"; WorkingDir: "{app}"; Flags: postinstall nowait skipifsilent; Check: HasData

[UninstallDelete]
; Runtime files that data preparation copies out of the player's Reprisal archive.
Type: files; Name: "{app}\bin\msvcp140.dll"
Type: files; Name: "{app}\bin\vcruntime140.dll"
Type: files; Name: "{app}\bin\vcruntime140_1.dll"
Type: dirifempty; Name: "{app}\bin"

[Code]
function SetEnvironmentVariable(Name: String; Value: NativeInt): Boolean;
  external 'SetEnvironmentVariableW@kernel32.dll stdcall';

var
  GamePage: TInputDirWizardPage;
  ModPage: TInputFileWizardPage;
  Failure, LastLine: String;

{ Only data made from Reprisal 2.1.0 counts; older data is prepared again. }
function HasData: Boolean;
var Size: Int64;
begin
  Result := FileExists(ExpandConstant('{app}\.local\game\Doom3Reprisal\reprisal_local.pk4')) and
    FileSize64(ExpandConstant('{app}\.local\game\Doom3Reprisal\reprisal.pk4'), Size) and (Size = 114830808);
end;

function IsClassicDoom(Dir: String): Boolean;
var I: Integer;
begin
  Result := Dir <> '';
  for I := 0 to 8 do
    Result := Result and FileExists(AddBackslash(Dir) + 'base\pak00' + IntToStr(I) + '.pk4');
end;

procedure Consider(Dir: String; var Found: String);
begin
  if (Found = '') and IsClassicDoom(Dir) then Found := RemoveBackslashUnlessRoot(Dir);
end;

function SteamLibraries(Steam: String; var Found: String): Boolean;
var Lines: TArrayOfString; I, P: Integer; S: String;
begin
  Result := True;
  Consider(Steam + '\steamapps\common\Doom 3', Found);
  if not LoadStringsFromFile(Steam + '\steamapps\libraryfolders.vdf', Lines) then Exit;
  for I := 0 to GetArrayLength(Lines) - 1 do begin
    P := Pos('"path"', Lines[I]);
    if P = 0 then Continue;
    S := Copy(Lines[I], P + 6, MaxInt);
    S := Copy(S, Pos('"', S) + 1, MaxInt);
    S := Copy(S, 1, Pos('"', S) - 1);
    StringChangeEx(S, '\\', '\', True);
    Consider(S + '\steamapps\common\Doom 3', Found);
  end;
end;

function FindDoom: String;
var S: String;
begin
  Result := '';
  Consider(ExpandConstant('{param:DOOM3DIR}'), Result);
  if RegQueryStringValue(HKLM32, 'SOFTWARE\GOG.com\Games\1492054092', 'path', S) then Consider(S, Result);
  if RegQueryStringValue(HKLM32, 'SOFTWARE\id\Doom 3', 'InstallPath', S) then Consider(S, Result);
  if RegQueryStringValue(HKCU, 'Software\Valve\Steam', 'SteamPath', S) then begin
    StringChangeEx(S, '/', '\', True);
    SteamLibraries(S, Result);
  end;
  Consider(ExpandConstant('{commonpf32}\Doom 3'), Result);
end;

function FindFile(Param, Name: String): String;
begin
  Result := ExpandConstant('{param:' + Param + '}');
  if (Result = '') and FileExists(ExpandConstant('{src}\') + Name) then Result := ExpandConstant('{src}\') + Name;
  if (Result = '') and FileExists(ExpandConstant('{%USERPROFILE}\Downloads\') + Name) then
    Result := ExpandConstant('{%USERPROFILE}\Downloads\') + Name;
end;

procedure OpenReprisal(Sender: TObject);
var Code: Integer;
begin
  ShellExec('open', 'https://www.moddb.com/mods/doom-3-reprisal', '', '', SW_SHOWNORMAL, ewNoWait, Code);
end;

procedure InitializeWizard;
var Button: TNewButton;
begin
  GamePage := CreateInputDirPage(wpSelectDir, 'Doom 3', 'Where is your original DOOM 3 from 2004?',
    'Choose the folder that contains the "base" folder. The game is only read, never changed. The BFG Edition does not work.', False, '');
  GamePage.Add('');
  GamePage.Values[0] := FindDoom;
  ModPage := CreateInputFilePage(GamePage.ID, 'Reprisal 2.1.0', 'Choose the mod archives you downloaded',
    'The archives are not included, download them from their authors. Without Reprisal only the program is installed and you can prepare the data later from the Start menu.');
  ModPage.Add('Doom3Reprisal-2.1.0-Windows-x64.zip:', 'Reprisal 2.1.0|*.zip', '.zip');
  ModPage.Add('hellraiser_addon_v1.rar (optional):', 'Hellraiser 1.0|*.rar', '.rar');
  ModPage.Values[0] := FindFile('REPRISALZIP', 'Doom3Reprisal-2.1.0-Windows-x64.zip');
  ModPage.Values[1] := FindFile('HELLRAISER', 'hellraiser_addon_v1.rar');
  Button := TNewButton.Create(ModPage);
  Button.Parent := ModPage.Surface;
  Button.Caption := 'Open the Reprisal page';
  Button.SetBounds(0, ModPage.Edits[1].Top + ScaleY(40), ScaleX(180), ScaleY(25));
  Button.OnClick := @OpenReprisal;
end;

{ Data prepared by an earlier installation are kept, so nothing needs to be picked again. }
function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := (PageID = GamePage.ID) and HasData;
end;

function FileProblem(Path, Expected, Title: String): String;
begin
  Result := '';
  if Path = '' then Exit;
  if not FileExists(Path) then Result := 'File not found: ' + Path
  else if CompareText(GetSHA256OfFile(Path), Expected) <> 0 then
    Result := 'This is not the supported archive of ' + Title + '. It may be another version or an incomplete download.';
end;

function Ascii(S: String): Boolean;
var I: Integer;
begin
  Result := True;
  for I := 1 to Length(S) do if Ord(S[I]) > 127 then Result := False;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var Problem: String;
begin
  Result := True;
  Problem := '';
  if CurPageID = wpSelectDir then begin
    if FileExists(AddBackslash(WizardDirValue) + 'base\pak000.pk4') then
      Problem := 'This is the folder of the original game. Choose another one so it stays untouched.'
    else if not Ascii(WizardDirValue) then
      Problem := 'Choose a folder without accented characters, the game engine is not tested with them.';
  end else if CurPageID = GamePage.ID then begin
    if not IsClassicDoom(GamePage.Values[0]) then
      Problem := 'base\pak000.pk4 to pak008.pk4 are missing in this folder. The original DOOM 3 version 1.3.1 is needed.';
  end else if CurPageID = ModPage.ID then begin
    if not HasData then Problem := FileProblem(ModPage.Values[0], '{#ReprisalSHA}', 'Reprisal 2.1.0');
    if Problem = '' then Problem := FileProblem(ModPage.Values[1], '{#HellraiserSHA}', 'Hellraiser 1.0');
    if (Problem = '') and (ModPage.Values[0] = '') and not HasData then
      Result := SuppressibleMsgBox('You cannot play without the Reprisal 2.1.0 archive. Continue anyway?', mbConfirmation, MB_YESNO, IDYES) = IDYES;
  end;
  if Problem <> '' then begin
    SuppressibleMsgBox(Problem, mbError, MB_OK, IDOK);
    Result := False;
  end;
end;

procedure ShowLine(const S: String; const Error, FirstLine: Boolean);
begin
  if Trim(S) = '' then Exit;
  Log(S);
  if Error and (LastLine = '') then LastLine := S;
  if not Error then WizardForm.FilenameLabel.Caption := S;
end;

function RunScript(Title, Args: String): Boolean;
var Code: Integer;
begin
  LastLine := '';
  { Inherited from PowerShell 7 it would hide the modules of Windows PowerShell. }
  SetEnvironmentVariable('PSModulePath', 0);
  WizardForm.StatusLabel.Caption := Title;
  WizardForm.FilenameLabel.Caption := '';
  WizardForm.ProgressGauge.Style := npbstMarquee;
  try
    Result := ExecAndLogOutput(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
      '-NoProfile -NonInteractive -ExecutionPolicy Bypass -File ' + Args, ExpandConstant('{app}'),
      SW_HIDE, ewWaitUntilTerminated, Code, @ShowLine) and (Code = 0);
  finally
    WizardForm.ProgressGauge.Style := npbstNormal;
  end;
  if not Result then Failure := Title + #13#10 + LastLine;
end;

procedure CurStepChanged(CurStep: TSetupStep);
var App: String;
begin
  if CurStep <> ssPostInstall then Exit;
  App := ExpandConstant('{app}\');
  if not HasData and (ModPage.Values[0] <> '') then
    RunScript('Preparing game data from your own files. This can take a few minutes.',
      '"' + App + 'Install-LocalData.ps1" -Doom3Path "' + RemoveBackslashUnlessRoot(GamePage.Values[0]) + '" -ReprisalArchive "' + ModPage.Values[0] + '"');
  if (Failure = '') and HasData and (ModPage.Values[1] <> '') then
    RunScript('Preparing Hellraiser.', '"' + App + 'Install-Hellraiser.ps1" -Archive "' + ModPage.Values[1] + '"');
  if Failure <> '' then
    SuppressibleMsgBox('Preparing the data failed.' + #13#10 + Failure + #13#10#13#10 +
      'The program is installed. You can try again from the Start menu.', mbError, MB_OK, IDOK);
end;

function GetCustomSetupExitCode: Integer;
begin
  if Failure <> '' then Result := 10 else Result := 0;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var Local: String;
begin
  if CurUninstallStep <> usPostUninstall then Exit;
  Local := ExpandConstant('{app}\.local');
  if DirExists(Local + '\game') and (SuppressibleMsgBox('Also delete the prepared copy of the game data (about 3.5 GB)?' + #13#10 +
    'Your original DOOM 3 and your saved games are kept.', mbConfirmation, MB_YESNO, IDNO) = IDYES) then begin
    DelTree(Local + '\game', True, True, True);
    DeleteFile(Local + '\installed.json');
  end;
  RemoveDir(Local);
  RemoveDir(ExpandConstant('{app}'));
  if DirExists(Local + '\profiles') then
    SuppressibleMsgBox('Saved games and profiles were kept in ' + Local + '\profiles.', mbInformation, MB_OK, IDOK);
end;
