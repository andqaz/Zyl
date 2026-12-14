# Проверяет видимые проценты, оценку времени и завершение дочерних процессов при отмене ZIP и 7z.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
Add-Type -TypeDefinition 'using System; using System.Runtime.InteropServices;public static class CancelTestInput{[DllImport("user32")] public static extern bool PostMessage(IntPtr window, uint message, IntPtr wp, IntPtr lp);[DllImport("user32")] public static extern bool SetProcessDPIAware();}'
[void][CancelTestInput]::SetProcessDPIAware()
$work=New-Item -ItemType Directory (Join-Path ([IO.Path]::GetTempPath()) ("ZylCancel-"+[guid]::NewGuid()))
$settings=Join-Path $env:LOCALAPPDATA "Zyl/preferences.json"
$previous=if(Test-Path $settings){[IO.File]::ReadAllText($settings)}
$exe=Join-Path $env:LOCALAPPDATA "Programs/Zyl/Zyl.Progress.exe"
try {
    $source=Join-Path $work.FullName 'sample.bin'
    $block=[byte[]]::new(1MB)
    $random=[Random]::new(3457)
    $stream=[IO.File]::Create($source)
    try{foreach($i in 1..512){$random.NextBytes($block); $stream.Write($block,0,$block.Length)}}finally{$stream.Dispose()}
    foreach($format in 0,1){
        $prefs=if($previous){$previous|ConvertFrom-Json -AsHashtable}else{@{}}
        $prefs.Format=$format;$prefs.Level=2;$prefs.PackThreads=1
        [IO.File]::WriteAllText($settings,($prefs|ConvertTo-Json -Compress))
        $p=Start-Process $exe -ArgumentList ('create "'+$source+'"') -PassThru
        $eta=$null
        try{
            foreach($retry in 1..150){
                Start-Sleep -Milliseconds 100
                $p.Refresh()
                if($p.HasExited){throw "Упаковка завершилась до проверки отмены"}
                if($p.MainWindowHandle -eq [IntPtr]::Zero){continue}
                $u=[System.Windows.Automation.AutomationElement]::FromHandle($p.MainWindowHandle)
                $all=$u.FindAll(4,[System.Windows.Automation.Condition]::TrueCondition)
                $eta=$all | Where-Object {$_.Current.Name -match '\d+:\d+'} | Select-Object -First 1
                if($eta){break}
            }
            if(!$eta){throw 'Нет процентов и расчётного времени'}
            $percentage=$all|Where-Object {$_.Current.Name -match '^\d+\s*%$'}|Select-Object -First 1
            if(!$percentage){throw 'Нет значения процента'}
            if($format -eq 0 -and $env:ZYL_PROGRESS_PREVIEW){
                python -c "import sys;from PIL import ImageGrab; ImageGrab.grab(window=int(sys.argv[1])).save(sys.argv[2])" $p.MainWindowHandle.ToInt64() $env:ZYL_PROGRESS_PREVIEW
            }
            $text=$percentage.Current.Name+" "+$eta.Current.Name
            $cores=@(Get-CimInstance Win32_Process -Filter "ParentProcessId=$($p.Id) AND Name='zyl.exe'")
            if(!$cores){throw 'Не найден процесс ядра'}
            $ids=@($cores.ProcessId)
            foreach($core in $cores){$ids+=@(Get-CimInstance Win32_Process -Filter "ParentProcessId=$($core.ProcessId)"|Select-Object -ExpandProperty ProcessId)}
            if($format -eq 1 -and $ids.Count -lt 2){throw 'Не найден дочерний кодировщик 7z'}
            if($format -eq 0){
                $button=$all | Where-Object {$_.Current.ClassName -eq 'Button' -and $_.Current.Name -in 'Отмена','Cancel','Бас тарту'} | Select-Object -First 1
                if(!$button){throw 'Кнопка отмены не найдена'}
                # BM_CLICK нажимает найденную кнопку независимо от положения мыши и DPI.
                if(![CancelTestInput]::PostMessage([IntPtr]$button.Current.NativeWindowHandle,0xf5,[IntPtr]::Zero,[IntPtr]::Zero)){
                    throw 'Не удалось нажать кнопку отмены'
                }
            }else{[void]$p.CloseMainWindow()}
            if(!$p.WaitForExit(5000)){throw 'Окно не закрылось после отмены'}
            foreach($idValue in $ids){if(Get-Process -Id $idValue -ErrorAction SilentlyContinue){throw "Остался процесс $idValue"}}
            if(@(Get-ChildItem $work.FullName -Force).Count -ne 1){throw 'Остались незавершённые файлы'}
            Write-Output ("OK "+@('ZIP — Отмена','7z — закрытие окна')[$format]+", "+$text+", остановлено процессов: "+$ids.Count)
        }finally{if(!$p.HasExited){[void]$p.CloseMainWindow();[void]$p.WaitForExit(5000)}}
    }
}finally{
    if($null -ne $previous){[IO.File]::WriteAllText($settings,$previous)}else{Remove-Item -LiteralPath $settings -ErrorAction SilentlyContinue}
    $actual=[IO.Path]::GetFullPath($work.FullName)
    if([IO.Path]::GetDirectoryName($actual) -eq [IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetTempPath()) -and $work.Name -like 'ZylCancel-*'){Remove-Item -LiteralPath $actual -Recurse -Force}
}
