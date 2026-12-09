; Устанавливает нативную сборку для текущего пользователя. Регистрацией оболочки управляет Zyl.Desktop.
#define Version "1.1.1"
[Setup]
AppId=AndreyKomarov.Zyl
AppName=Zyl
AppVersion={#Version}
VersionInfoVersion={#Version}.0
AppPublisher=Andrey Komarov
AppPublisherURL=https://github.com/andqaz/Zyl
DefaultDirName={localappdata}\Programs\Zyl
DisableDirPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
WizardStyle=modern
ChangesAssociations=yes
CloseApplications=no
SetupIconFile=..\Zyl.Desktop\Assets\Zyl.ico
UninstallDisplayIcon={app}\Zyl.Desktop.exe
OutputDir=..\..\build\installer
OutputBaseFilename=Zyl-{#Version}-Setup-x64
Compression=lzma2
SolidCompression=yes

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl"

[CustomMessages]
en.Associations=Register Zyl in Default apps
ru.Associations=Добавить Zyl в список приложений по умолчанию
en.Menu=Show Zyl commands in File Explorer
ru.Menu=Показывать команды Zyl в меню Проводника
en.Defaults=Choose default apps in Windows Settings
ru.Defaults=Выбрать приложения по умолчанию в параметрах Windows

[Tasks]
Name: zip; Description: "ZIP (.zip)"; GroupDescription: "{cm:Associations}"
Name: formats; Description: "TAR, GZ, XZ, ZST, BZ2, LZ4, RAR, CAB, ISO, DMG"; GroupDescription: "{cm:Associations}"
Name: seven; Description: "7z (.7z)"; GroupDescription: "{cm:Associations}"
Name: menu; Description: "{cm:Menu}"

[Files]
Source: "..\..\build\Zyl.Native\*.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\..\build\Zyl.Native\*.dll"; Excludes: "Zyl.Shell.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\..\build\Zyl.Native\Zyl.Shell.dll"; DestDir: "{app}"; Flags: ignoreversion; BeforeInstall: StageShell
Source: "..\..\build\Zyl.Native\*.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\..\build\Zyl.Native\Assets\*"; DestDir: "{app}\Assets"; Flags: ignoreversion
Source: "..\..\build\Zyl.Native\Languages\*.json"; DestDir: "{app}\Languages"; Flags: ignoreversion
Source: "..\..\build\Zyl.Native\Identity\*"; DestDir: "{app}\Identity"; Flags: ignoreversion recursesubdirs
Source: "..\..\build\Zyl.Native\help\*"; DestDir: "{app}\help"; Flags: ignoreversion

[Icons]
Name: "{userprograms}\Zyl"; Filename: "{app}\Zyl.Desktop.exe"

[Run]
Filename: "ms-settings:defaultapps"; Description: "{cm:Defaults}"; Flags: shellexec postinstall unchecked skipifsilent; Tasks: zip or seven or formats

[UninstallDelete]
Type: files; Name: "{app}\Zyl.Shell.dll.*.previous"
; При регистрации внешнего пакета Windows создаёт этот каталог рядом с манифестом.
Type: filesandordirs; Name: "{app}\Identity\microsoft.system.package.metadata"
Type: dirifempty; Name: "{app}\Identity"
Type: dirifempty; Name: "{app}"
Type: files; Name: "{localappdata}\Zyl\language"
Type: files; Name: "{localappdata}\Zyl\preferences.json"
Type: files; Name: "{localappdata}\Zyl\last-error.log"
Type: filesandordirs; Name: "{localappdata}\Zyl\Working"
Type: filesandordirs; Name: "{localappdata}\Zyl\Updates"
Type: dirifempty; Name: "{localappdata}\Zyl"

[Code]
var
  PreviousShell: String;
  InstallCompleted: Boolean;
  KeepIntegration: Boolean;

procedure StageShell;
var
  Current, Candidate: String;
  Index: Integer;
  Old: TFindRec;
begin
  if FindFirst(ExpandConstant('{app}\Zyl.Shell.dll.*.previous'), Old) then begin
    try
      repeat
        DeleteFile(ExpandConstant('{app}\') + Old.Name);
      until not FindNext(Old);
    finally
      FindClose(Old);
    end;
  end;
  Current := ExpandConstant('{app}\Zyl.Shell.dll');
  if not FileExists(Current) then Exit;
  { Проводник может удерживать модуль до выхода пользователя. Его старый экземпляр
    продолжает работать, а следующая активация COM получает новую библиотеку. }
  Index := 0;
  repeat
    Index := Index + 1;
    Candidate := Current + '.' + IntToStr(Index) + '.previous';
  until not FileExists(Candidate);
  if RenameFile(Current, Candidate) then PreviousShell := Candidate;
end;

procedure DeinitializeSetup;
var
  Current: String;
begin
  if PreviousShell = '' then Exit;
  Current := ExpandConstant('{app}\Zyl.Shell.dll');
  if not InstallCompleted then begin
    if not FileExists(Current) then RenameFile(PreviousShell, Current);
  end else DeleteFile(PreviousShell);
end;

function TaskFlag(Name: String): String;
begin
  if WizardIsTaskSelected(Name) then Result := '1' else Result := '0';
end;

procedure ApplyIntegration(Args: String);
var
  Code: Integer;
begin
  if not Exec(ExpandConstant('{app}\Zyl.Desktop.exe'), '--integration ' + Args,
              ExpandConstant('{app}'), SW_HIDE, ewWaitUntilTerminated, Code) then
    RaiseException(SysErrorMessage(Code));
  if Code <> 0 then
    RaiseException(Format('Zyl Explorer integration (%d)', [Code]));
end;

procedure CurStepChanged(Step: TSetupStep);
begin
  if Step = ssInstall then
    KeepIntegration := (ExpandConstant('{param:ZYLUPDATE|0}') = '1') and
                       FileExists(ExpandConstant('{app}\unins000.exe'));
  if Step = ssDone then InstallCompleted := True;
  if (Step = ssPostInstall) and KeepIntegration then ApplyIntegration('labels');
  if (Step = ssPostInstall) and not KeepIntegration then
    ApplyIntegration(TaskFlag('zip') + ' ' + TaskFlag('seven') + ' ' + TaskFlag('menu') + ' ' + TaskFlag('formats'));
end;

procedure CurUninstallStepChanged(Step: TUninstallStep);
begin
  if Step = usUninstall then begin
    ApplyIntegration('stop');
    ApplyIntegration('0 0 remove');
  end;
end;
