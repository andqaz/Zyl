# Управляет только системным окном тестового процесса StoreOutputProbe.
# Идентификаторы edt1, IDOK и IDCANCEL принадлежат диалогу выбора папки.
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class StoreTestDialog {
 [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr parent,int id);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h,StringBuilder s,int size);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr SendMessage(IntPtr h,int msg,IntPtr w,string s);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr SendMessage(IntPtr h,int msg,IntPtr w,StringBuilder s);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,int msg,IntPtr w,IntPtr l);
}
'@

# Выбирает папку через штатные элементы диалога, не трогая клавиатуру и буфер обмена.
function Select-ZylTestFolder($Process, [string]$Folder, [bool]$Cancel) {
    if ($Process.Name -ne 'StoreOutputProbe' -or !(Test-Path -LiteralPath $Folder -PathType Container)) {
        throw 'Unexpected process or folder'
    }
    $until = [datetime]::UtcNow.AddSeconds(20)
    while (!$Process.HasExited -and [datetime]::UtcNow -lt $until) {
        Start-Sleep -Milliseconds 150
        $Process.Refresh()
        $h = $Process.MainWindowHandle
        $class = [Text.StringBuilder]::new(32)
        [void][StoreTestDialog]::GetClassName($h,$class,32)
        if ($class.ToString() -ne '#32770') { continue }
        $edit = [StoreTestDialog]::GetDlgItem($h,1152)
        $button = [StoreTestDialog]::GetDlgItem($h,$(if($Cancel){2}else{1}))
        if (!$edit.ToInt64() -or !$button.ToInt64()) { continue }
        if (!$Cancel) {
            [void][StoreTestDialog]::SendMessage($edit,12,0,$Folder)
            $read = [Text.StringBuilder]::new(1024)
            [void][StoreTestDialog]::SendMessage($edit,13,$read.Capacity,$read)
            if ($read.ToString() -ne $Folder) { throw 'Unexpected destination' }
        }
        Write-Host $Process.MainWindowTitle
        if (![StoreTestDialog]::PostMessage($button,0xf5,0,0)) { throw 'Click failed' }
        return
    }
    throw 'Missing Store destination dialog'
}
