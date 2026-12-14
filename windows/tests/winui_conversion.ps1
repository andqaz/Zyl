# Интеграционная проверка пакетной конвертации в тестовой сборке WinUI.
# Открывает выделение в отдельном экземпляре и измеряет время от подтверждения
# до публикации ожидаемых архивов. Каталог готовит вызывающий тест.
param(
    [Parameter(Mandatory)][string]$Desktop,
    [Parameter(Mandatory)][string]$Folder,
    [Parameter(Mandatory)][ValidateSet('zip','7z')][string]$Format,
    [Parameter(Mandatory)][int]$Expected
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
$ae = [System.Windows.Automation.AutomationElement]
$scope = [System.Windows.Automation.TreeScope]
$folderPath = (Resolve-Path -LiteralPath $Folder).Path
$proc = Start-Process -FilePath $Desktop -ArgumentList "browse `"$folderPath`"" -WindowStyle Hidden -PassThru

# Ищет только кнопки тестового процесса, включая отдельные всплывающие панели.
function Find-ZylButton([string]$id) {
    $owner = [System.Windows.Automation.PropertyCondition]::new($ae::ProcessIdProperty,$proc.Id)
    $match = [System.Windows.Automation.PropertyCondition]::new($ae::AutomationIdProperty,$id)
    foreach ($window in $ae::RootElement.FindAll($scope::Children,$owner)) {
        $element = $window.FindFirst($scope::Descendants,$match)
        if ($element -and $element.Current.IsEnabled -and !$element.Current.IsOffscreen) { return $element }
    }
}

# Ожидает анимацию меню перед поиском следующей команды.
function Invoke-ZylButton([string]$id) {
    $watch = [Diagnostics.Stopwatch]::StartNew()
    do {
        if ($proc.HasExited) { throw 'Zyl exited' }
        $button = Find-ZylButton $id
        if ($button) {
            $button.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
            return
        }
        Start-Sleep -Milliseconds 100
    } while ($watch.Elapsed.TotalSeconds -lt 10)
    throw "Missing button $id"
}

try {
    $before = @(Get-ChildItem -LiteralPath $folderPath -File -Filter "*.$Format").Count
    Start-Sleep -Milliseconds 1600
    foreach ($id in 'MoreButton','SelectAll','MoreButton','Convert') {
        Invoke-ZylButton $id
        Start-Sleep -Milliseconds 650
    }
    $target = if ($Format -eq 'zip') { 'PrimaryButton' } else { 'SecondaryButton' }
    $clock = [Diagnostics.Stopwatch]::StartNew()
    Invoke-ZylButton $target
    while (@(Get-ChildItem -LiteralPath $folderPath -File -Filter "*.$Format").Count -lt $before+$Expected) {
        if ($proc.HasExited -or $clock.Elapsed.TotalSeconds -gt 90) { throw 'Publication timeout' }
        Start-Sleep -Milliseconds 20
    }
    $clock.ElapsedMilliseconds
    Start-Sleep -Milliseconds 700
} finally {
    if (!$proc.HasExited) {
        $null = $proc.CloseMainWindow()
        if (!$proc.WaitForExit(5000)) { throw 'Zyl did not close' }
    }
}
