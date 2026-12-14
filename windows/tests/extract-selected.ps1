# Проверяет множественное выделение, меню, выбор папки, пароль и отмену в установленном просмотрщике.
param([switch]$CheckConflicts)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes,UIAutomationClientsideProviders
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class SelectUI {
 struct Rect { public int left,top,right,bottom; }
 [DllImport("user32")] static extern bool GetMenuItemRect(IntPtr owner,IntPtr menu,uint pos,out Rect rect);
 [DllImport("user32")] static extern bool SetCursorPos(int x,int y);
 [DllImport("user32")] static extern void mouse_event(uint flags,uint dx,uint dy,uint data,UIntPtr extra);
 public static IntPtr Popup(){return FindWindow("#32768",null);}
 public static bool ClickMenu(IntPtr owner,IntPtr menu,uint pos){
    Rect r;if(!GetMenuItemRect(owner,menu,pos,out r))return false;
    SetCursorPos((r.left+r.right)/2,(r.top+r.bottom)/2); System.Threading.Thread.Sleep(100);
    mouse_event(2,0,0,0,UIntPtr.Zero);mouse_event(4,0,0,0,UIntPtr.Zero);return true;
 }
 public delegate bool Visitor(IntPtr h,IntPtr l);
 [DllImport("user32")] static extern bool EnumWindows(Visitor fn,IntPtr l);
 [DllImport("user32")] static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
 [DllImport("user32")] public static extern IntPtr GetDlgItem(IntPtr h,int id);
 public static IntPtr Window(uint pid,int control){
   IntPtr result=IntPtr.Zero;EnumWindows((h,l)=>{uint owner;GetWindowThreadProcessId(h,out owner);
   if(owner==pid && GetDlgItem(h,control)!=IntPtr.Zero){result=h;return false;}return true;},IntPtr.Zero);return result;}
 [DllImport("user32")] public static extern IntPtr GetLastActivePopup(IntPtr h);
 [DllImport("user32",CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls,string title);
 [DllImport("user32")] public static extern IntPtr SendMessage(IntPtr h,uint msg,IntPtr wp,IntPtr lp);
 [DllImport("user32")] public static extern bool PostMessage(IntPtr h,uint msg,IntPtr wp,IntPtr lp);
 [DllImport("user32")] public static extern bool EndMenu();
 [DllImport("user32")] public static extern bool IsWindow(IntPtr h);
 [DllImport("user32")] public static extern int GetMenuItemCount(IntPtr menu);
 [DllImport("user32")] public static extern uint GetMenuItemID(IntPtr menu,int i);
 [DllImport("user32")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32")] public static extern bool SetProcessDPIAware();
}
'@
[void][SelectUI]::SetProcessDPIAware()
$any=[Windows.Automation.Condition]::TrueCondition
$null=[Windows.Automation.AutomationElement]::RootElement.FindAll(2,$any)
$bin="$env:LOCALAPPDATA/Programs/Zyl"
$work=New-Item -Type Directory (Join-Path $env:TEMP ("ZylSelection-"+[guid]::NewGuid()))

function Wait-For([scriptblock]$test){
 foreach($i in 1..200){$result=& $test;if($result -and !($result -is [intptr] -and $result -eq [intptr]::Zero)){return $result};Start-Sleep -Milliseconds 40}
 throw "Не выполнено условие $test"
}

function Unlock($dialog){
 foreach($letter in 'Zyl-test-17'.ToCharArray()){[void][SelectUI]::SendMessage([SelectUI]::GetDlgItem($dialog,116),258,[int]$letter,0)}
 [void][SelectUI]::PostMessage($dialog,273,1,0)
}

function Run-Extraction($archive,$dest,[bool]$cancel){
 $browser=Start-Process "$bin/Zyl.Desktop.exe" -ArgumentList ('browse "'+$archive+'"') -PassThru
 try{
   $hw=Wait-For { [SelectUI]::Window($browser.Id,305) }
   $view=[Windows.Automation.AutomationElement]::FromHandle($hw)
   $rows=Wait-For {
      if(($pass=[SelectUI]::Window($browser.Id,116)) -ne [intptr]::Zero){Unlock $pass;Start-Sleep -Milliseconds 150}
      $view.FindAll(4,$any)|Where-Object {$_.Current.ControlType.ProgrammaticName -in 'ControlType.ListItem','ControlType.DataItem' -and $_.Current.Name -in 'Папка','@выбран.txt'}
   }
   if(@($rows).Count -ne 2){throw 'Не найдены обе строки'}
   $rows[0].GetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern).Select()
   $rows[1].GetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern).AddToSelection()
   $list=[SelectUI]::GetDlgItem($hw,305)
   $r=$rows[0].Current.BoundingRectangle
   $point=([int]($r.Top+$r.Height/2) -shl 16) -bor [int]($r.Left+10)

   [void][SelectUI]::SetForegroundWindow($hw)
   Start-Sleep -Milliseconds 350
   [void][SelectUI]::PostMessage($hw,123,$list,$point)
   $popup=Wait-For {[SelectUI]::Popup()}
   $menu=[SelectUI]::SendMessage($popup,0x1e1,0,0)
   $ids=for($i=0;$i -lt [SelectUI]::GetMenuItemCount($menu);++$i){[SelectUI]::GetMenuItemID($menu,$i)}
   if(344 -notin $ids){throw 'В меню нет выборочной распаковки'}
   if(![SelectUI]::ClickMenu($hw,$menu,[array]::IndexOf([uint32[]]$ids,[uint32]344))){throw 'Не удалось выбрать команду'}
   $picker=Wait-For {$d=[SelectUI]::GetLastActivePopup($hw);if($d -and $d -ne $hw){$d}}
   $dialog=[Windows.Automation.AutomationElement]::FromHandle($picker)
   $edit=Wait-For {$dialog.FindAll(4,$any)|Where-Object {$_.Current.ControlType.ProgrammaticName -eq 'ControlType.Edit' -and $_.Current.AutomationId -in '1152','1148','1001'}|Select-Object -Last 1}
   $edit.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).SetValue($dest)
   [void][SelectUI]::PostMessage($picker,273,1,0)
   Start-Sleep -Milliseconds 220
   if([SelectUI]::IsWindow($picker)){[void][SelectUI]::PostMessage($picker,273,1,0)}
   $progress=Wait-For {[SelectUI]::Window($browser.Id,113)}
   $observed=Wait-For {
     if(($pass=[SelectUI]::Window($browser.Id,116)) -ne [intptr]::Zero){Unlock $pass}
     $bar=[SelectUI]::GetDlgItem($progress,113)
     $percent=[SelectUI]::SendMessage($bar,0x408,0,0).ToInt32()
     if($percent -gt 0 -and $percent -lt 100){$percent}
   }
   if($CheckConflicts -and !$cancel){
     $question=Wait-For {[SelectUI]::Window($browser.Id,125)}
     [void][SelectUI]::SendMessage([SelectUI]::GetDlgItem($question,125),0xf1,1,0)
     [void][SelectUI]::PostMessage($question,273,122,0)
   }
   if($cancel){[void][SelectUI]::PostMessage($progress,273,2,0)}
   $null=Wait-For {![SelectUI]::IsWindow($progress)}
   "OK $([IO.Path]::GetExtension($archive)) progress=$observed cancel=$cancel"
 }finally{
   if(!$browser.HasExited){[void]$browser.CloseMainWindow();if(!$browser.WaitForExit(3000)){$browser.Kill();$browser.WaitForExit()}}
 }
}
try{
 $src=New-Item -Type Directory "$work/src"
 $null=New-Item -Type Directory "$src/Папка/пустая" -Force
 [IO.File]::WriteAllText("$src/@выбран.txt",'проверка')
 [IO.File]::WriteAllText("$src/пропустить.txt",'исключён')
 $block=[byte[]]::new(1MB);[Random]::new(42).NextBytes($block)
 $writer=[IO.File]::Create("$src/Папка/data.bin")
 try{foreach($i in 1..96){$writer.Write($block,0,$block.Length)}}finally{$writer.Dispose()}
 foreach($ext in 'zip','7z'){
   $archive="$work/proof.$ext"
   $crypto=if($ext -eq '7z'){'-mhe=on'}else{'-mem=AES256','-mcu=on'}
   Push-Location $src
   try{ & "$bin/7z.exe" a "-t$ext" -mx=1 -pZyl-test-17 $crypto $archive '.' | Out-Null;if($LASTEXITCODE){throw 'fixture'} }finally{Pop-Location}
   foreach($cancel in $false,$true){
     $dest=(New-Item -Type Directory "$work/$ext-$cancel").FullName
     if($CheckConflicts -and !$cancel){
       $null=New-Item -Type Directory "$dest/Папка"
       foreach($name in '@выбран.txt','Папка/data.bin','Папка/keep.txt'){[IO.File]::WriteAllText("$dest/$name",'original')}
     }
     Run-Extraction $archive $dest $cancel
     if($cancel){if(Get-ChildItem -Force -LiteralPath $dest){throw 'Остались частичные файлы'};continue}
     foreach($name in '@выбран.txt','Папка/data.bin'){if((Get-FileHash -LiteralPath "$dest/$name").Hash -ne (Get-FileHash -LiteralPath "$src/$name").Hash){throw $name}}
     if($CheckConflicts -and [IO.File]::ReadAllText("$dest/Папка/keep.txt") -ne 'original'){throw 'Потерян посторонний файл'}
     if(!(Test-Path "$dest/Папка/пустая") -or (Test-Path "$dest/пропустить.txt")){throw 'Неверный состав результата'}
   }
 }
}finally{
 if($work.Parent.FullName -eq [IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetTempPath()) -and $work.Name -like 'ZylSelection-*'){Remove-Item -LiteralPath $work.FullName -Recurse -Force}
}

