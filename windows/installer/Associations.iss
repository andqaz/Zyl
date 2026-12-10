{ Привязывает расширения из зарегистрированных возможностей Zyl к обычным
  классам пользователя. Хранит прежние значения для отмены и запрашивает
  у оболочки фактический ProgID перед предложением открыть параметры Windows. }
const
  ClassesPath = 'Software\Classes\';
  AssociationList = 'Software\Zyl\Capabilities\FileAssociations';
  PreviousHandlers = 'Software\ZylSetup\PreviousHandlers';
  AssocStrProgID = 20;
  AssocChanged = $08000000;

function QueryAssociation(Flags, Query: Cardinal; Extension: String; Extra: Integer;
  Buffer: String; var Size: Cardinal): Integer;
  external 'AssocQueryStringW@shlwapi.dll stdcall';
procedure NotifyAssociations(Event, Flags, Item1, Item2: Integer);
  external 'SHChangeNotify@shell32.dll stdcall';

{ Сохраняет предыдущий класс только перед заменой, включая отсутствие значения.
  Повторный запуск установки сохраняет первоначальную резервную копию. }
procedure BindExtension(Ext, ProgID: String);
var
  Key, Current, Saved: String;
begin
  Key := ClassesPath + Ext;
  if RegQueryStringValue(HKCU, Key, '', Current) then begin
    if CompareText(Current, ProgID) = 0 then Exit;
    Saved := '=' + Current;
  end else begin
    if RegValueExists(HKCU, Key, '') then Exit;
    Saved := '-';
  end;
  if not RegWriteStringValue(HKCU, PreviousHandlers, Ext, Saved) or
     not RegWriteStringValue(HKCU, Key, '', ProgID) then
    RaiseException('Cannot register ' + Ext);
end;

{ Восстанавливает расширения, которые сняли в мастере или удаляют вместе с Zyl.
  Сторонние изменения, сделанные после установки, сохраняются. }
procedure RestoreExtensions(Uninstalling: Boolean);
var
  Names: TArrayOfString;
  I: Integer;
  Ext, Key, Current, Saved: String;
begin
  if not RegGetValueNames(HKCU, PreviousHandlers, Names) then Exit;
  for I := 0 to GetArrayLength(Names) - 1 do begin
    Ext := Names[I];
    if (not Uninstalling) and RegValueExists(HKCU, AssociationList, Ext) then Continue;
    Key := ClassesPath + Ext;
    if RegQueryStringValue(HKCU, Key, '', Current) and
       (CompareText(Current, 'Zyl.Archive' + Ext) = 0) then begin
      if not RegQueryStringValue(HKCU, PreviousHandlers, Ext, Saved) then Continue;
      if Saved = '-' then begin
        if not RegDeleteValue(HKCU, Key, '') then RaiseException('Cannot clear ' + Ext);
      end else if not RegWriteStringValue(HKCU, Key, '', Copy(Saved, 2, Length(Saved))) then
        RaiseException('Cannot restore ' + Ext);
    end;
    RegDeleteValue(HKCU, PreviousHandlers, Ext);
  end;
  RegDeleteKeyIfEmpty(HKCU, PreviousHandlers);
  RegDeleteKeyIfEmpty(HKCU, 'Software\ZylSetup');
end;

{ Возвращает True, только если для выбранного расширения требуется подтверждение. }
function ApplySelectedDefaults: Boolean;
var
  Names: TArrayOfString;
  I: Integer;
  ProgID, Actual: String;
  Size: Cardinal;
begin
  Result := False;
  RestoreExtensions(False);
  if not RegGetValueNames(HKCU, AssociationList, Names) then begin
    NotifyAssociations(AssocChanged, 0, 0, 0);
    Exit;
  end;
  for I := 0 to GetArrayLength(Names) - 1 do
    if RegQueryStringValue(HKCU, AssociationList, Names[I], ProgID) then
      BindExtension(Names[I], ProgID);
  NotifyAssociations(AssocChanged, 0, 0, 0);
  for I := 0 to GetArrayLength(Names) - 1 do begin
    Size := 1024;
    SetLength(Actual, Size);
    if QueryAssociation(0, AssocStrProgID, Names[I], 0, Actual, Size) = 0 then
      Actual := Copy(Actual, 1, Size - 1)
    else Actual := '';
    Log('Effective association for ' + Names[I] + ': ' + Actual);
    if CompareText(Actual, 'Zyl.Archive' + Names[I]) <> 0 then Result := True;
  end;
end;
