; Устанавливает нативную сборку для текущего пользователя. Регистрацией оболочки управляет Zyl.Desktop.
#define Version "1.7.0"
#ifndef TargetArch
#define TargetArch "x64"
#endif
#if TargetArch == "arm64"
#define AllowedArch "arm64"
#else
#define AllowedArch "x64compatible"
#endif
[Setup]
AppId=AndreyKomarov.Zyl
AppName=Zyl
LicenseFile=..\..\LICENSE
AppVersion={#Version}
VersionInfoVersion={#Version}.0
AppPublisher=Andrey Komarov
AppPublisherURL=https://github.com/andqaz/Zyl
DefaultDirName={localappdata}\Programs\Zyl
DisableDirPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed={#AllowedArch}
ArchitecturesInstallIn64BitMode={#AllowedArch}
MinVersion=10.0
WizardStyle=modern
ChangesAssociations=yes
CloseApplications=no
SetupIconFile=..\Zyl.Desktop\Assets\Zyl.ico
UninstallDisplayIcon={app}\Zyl.Desktop.exe
OutputDir=..\..\build\installer
OutputBaseFilename=Zyl-{#Version}-Setup-{#TargetArch}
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
en.Defaults=Confirm Zyl as the default app in Windows Settings
ru.Defaults=Подтвердить выбор Zyl в параметрах приложений по умолчанию

[Tasks]
Name: archives; Description: "ZIP, 7z, RAR"; GroupDescription: "{cm:Associations}"
Name: images; Description: "ISO, DMG, IMG, WIM"; GroupDescription: "{cm:Associations}"; Flags: unchecked checkedonce
Name: formats; Description: "TAR, GZ/GZIP, XZ, ZST, BZ2, LZ4, CAB"; GroupDescription: "{cm:Associations}"; Flags: unchecked checkedonce
Name: menu; Description: "{cm:Menu}"

[Dirs]
Name: "{app}\update-state"

[Files]
Source: "..\..\build\Zyl.WinUI\*"; Excludes: "Identity\*,Zyl.Shell.dll"; DestDir: "{app}\versions\{#Version}"; Flags: ignoreversion recursesubdirs
Source: "..\..\build\desktop-win32\updater\gui.exe"; DestDir: "{app}"; DestName: "Zyl.Desktop.exe"; Flags: ignoreversion
Source: "..\..\build\desktop-win32\updater\gui.exe"; DestDir: "{app}"; DestName: "Zyl.Progress.exe"; Flags: ignoreversion
Source: "..\..\build\desktop-win32\updater\console.exe"; DestDir: "{app}"; DestName: "zyl.exe"; Flags: ignoreversion
Source: "..\Updater\worker.ps1"; DestDir: "{app}\updater"; Flags: ignoreversion
Source: "..\Updater\Stop-Agent.ps1"; DestDir: "{app}\updater"; Flags: ignoreversion
Source: "..\Updater\Transfer.ps1"; DestDir: "{app}\updater"; Flags: ignoreversion
Source: "..\Updater\release-key.xml"; DestDir: "{app}\updater"; Flags: ignoreversion
Source: "..\..\build\Zyl.WinUI\Zyl.Shell.dll"; DestDir: "{app}"; Flags: ignoreversion; BeforeInstall: StageShell
Source: "..\Zyl.Desktop\Assets\Zyl.ico"; DestDir: "{app}\Assets"; Flags: ignoreversion
Source: "..\..\build\Zyl.WinUI\Identity\*"; DestDir: "{app}\Identity"; Flags: ignoreversion recursesubdirs
#ifdef ExplorerIdentityMsix
Source: "{#ExplorerIdentityMsix}"; DestDir: "{app}\Identity"; DestName: "Zyl.Explorer.msix"; Flags: ignoreversion
#endif

[Icons]
Name: "{userprograms}\Zyl"; Filename: "{app}\Zyl.Desktop.exe"

[Run]
Filename: "{code:DefaultAppsPage}"; Description: "{cm:Defaults}"; Flags: shellexec postinstall skipifsilent; Check: InteractiveAssociationSetup; Tasks: archives or images or formats

[UninstallDelete]
Type: filesandordirs; Name: "{app}\versions"
Type: filesandordirs; Name: "{app}\update-state"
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
  NeedsDefaultConfirmation: Boolean;

#include "Associations.iss"

function InteractiveAssociationSetup: Boolean;
begin
  Result := NeedsDefaultConfirmation and (ExpandConstant('{param:ZYLUPDATE|0}') <> '1');
end;

{ На новых версиях Windows открываем страницу зарегистрированного приложения. }
function DefaultAppsPage(Param: String): String;
var
  Version: TWindowsVersion;
  Revision: Cardinal;
begin
  Result := 'ms-settings:defaultapps';
  GetWindowsVersionEx(Version);
  Revision := 0;
  RegQueryDWordValue(HKLM64, 'SOFTWARE\Microsoft\Windows NT\CurrentVersion', 'UBR', Revision);
  if (Version.Build >= 22631) or
     ((Version.Build = 22621) and (Revision >= 1555)) or
     ((Version.Build = 22000) and (Revision >= 1817)) then
    Result := Result + '?registeredAppUser=Zyl';
end;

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

procedure RemoveLegacyCopies(Relative: String);
var
  Item: TFindRec;
  Source, Old: String;
begin
  Source := ExpandConstant('{app}\versions\{#Version}\') + Relative;
  Old := ExpandConstant('{app}\') + Relative;
  if FindFirst(Source + '*', Item) then begin
    try
      repeat
        if (Item.Name <> '.') and (Item.Name <> '..') then begin
          if (Item.Attributes and FILE_ATTRIBUTE_DIRECTORY) <> 0 then begin
            if (Relative <> '') or (Item.Name = 'Assets') or
               (Item.Name = 'Languages') or (Item.Name = 'help') then begin
              RemoveLegacyCopies(Relative + Item.Name + '\');
              RemoveDir(Old + Item.Name);
            end;
          end else if (CompareText(Relative + Item.Name, 'Assets\Zyl.ico') = 0) then begin
            { Значок используется командами оболочки между обновлениями. }
          end else if (Relative <> '') or
            ((CompareText(Item.Name, 'Zyl.Desktop.exe') <> 0) and
             (CompareText(Item.Name, 'Zyl.Progress.exe') <> 0) and
             (CompareText(Item.Name, 'zyl.exe') <> 0) and
             (CompareText(Item.Name, 'Zyl.Shell.dll') <> 0)) then
            DeleteFile(Old + Item.Name);
        end;
      until not FindNext(Item);
    finally
      FindClose(Item);
    end;
  end;
end;

procedure CurStepChanged(Step: TSetupStep);
begin
  if Step = ssInstall then
    KeepIntegration := (ExpandConstant('{param:ZYLUPDATE|0}') = '1') and
                       FileExists(ExpandConstant('{app}\unins000.exe'));
  if Step = ssPostInstall then begin
    if not SaveStringToFile(ExpandConstant('{app}\update-state\in-use'), '', True) or
       not SaveStringToFile(ExpandConstant('{app}\update-state\archive-work'), '', True) or
       not SaveStringToFile(ExpandConstant('{app}\update-state\active'), '{#Version}', False) then
      RaiseException('Cannot initialize the update state');
  end;
  if Step = ssDone then begin
    InstallCompleted := True;
    RemoveLegacyCopies('');
  end;
  if (Step = ssPostInstall) and KeepIntegration then ApplyIntegration('sync');
  if (Step = ssPostInstall) and not KeepIntegration then begin
    ApplyIntegration('groups ' + TaskFlag('archives') + ' ' + TaskFlag('images') + ' ' + TaskFlag('formats') + ' ' + TaskFlag('menu'));
    NeedsDefaultConfirmation := ApplySelectedDefaults;
  end;
end;

procedure CurUninstallStepChanged(Step: TUninstallStep);
var
  Code: Integer;
begin
  if Step = usUninstall then begin
    if not Exec(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
      '-NoProfile -NonInteractive -ExecutionPolicy RemoteSigned -File "' + ExpandConstant('{app}\updater\Stop-Agent.ps1') + '"',
      ExpandConstant('{app}'), SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0) then
      RaiseException('Could not stop the update agent');
    ApplyIntegration('stop');
    RestoreExtensions(True);
    ApplyIntegration('0 0 remove');
  end;
end;
