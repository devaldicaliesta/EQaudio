param(
    [Parameter(Mandatory)][string]$Setup,
    [Parameter(Mandatory)][string]$Tools,
    [Parameter(Mandatory)][string]$Shots
)

$ErrorActionPreference = 'Stop'
$failures = 0
$base = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio'
$program = Join-Path $env:ProgramFiles 'EQaudio'

function Confirm-That([bool]$Ok, [string]$Name, [string]$Detail = '') {
    if (-not $Ok) { $script:failures++ }
    Write-Host ("{0}{1}{2}" -f $(if ($Ok) { 'ok    ' } else { 'FAIL  ' }), $Name, $(if ($Detail) { "  ($Detail)" } else { '' }))
}

function Find-Endpoint([string]$Flow, [string]$Pattern) {
    foreach ($key in Get-ChildItem "$base\$Flow") {
        $name = (Get-ItemProperty "$($key.PSPath)\Properties" -ErrorAction Ignore).'{a45c254e-df1c-4efd-8020-67d146a850e0},2'
        if ($name -match $Pattern -and (Get-ItemProperty $key.PSPath).DeviceState -eq 1) { return $key.PSChildName }
    }
}

function Invoke-Setup([string]$File, [string[]]$Arguments) {
    $process = Start-Process $File $Arguments -PassThru
    if (-not $process.WaitForExit(120000)) { $process.Kill(); return -1 }
    $process.ExitCode
}

$silent = '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/SP-'
Confirm-That ((Invoke-Setup $Setup $silent) -eq 0) 'setup installs'
foreach ($file in 'EQaudio.exe', 'EQaudioAPO.dll', 'eqaudio-ctl.exe', 'ui\index.html', 'ui\fonts\saira.woff2') {
    Confirm-That (Test-Path (Join-Path $program $file)) "installed $file"
}
Confirm-That (-not (Test-Path (Join-Path $program 'ui\src\preview.js'))) 'preview data is not shipped'

$env:RENDER_GUID = Find-Endpoint 'Render' 'CABLE Input'
$env:CAPTURE_GUID = Find-Endpoint 'Capture' 'CABLE Output'
node tests/window.mjs $program $Tools $Shots
Confirm-That ($LASTEXITCODE -eq 0) 'the window works from start to finish'

$ctl = Join-Path $program 'eqaudio-ctl.exe'
& $ctl attach $env:RENDER_GUID --restart-audio
Confirm-That ($LASTEXITCODE -eq 0) 'engine is in use before updating'
Confirm-That ((Invoke-Setup $Setup $silent) -eq 0) 'setup updates while the engine is in use'
Confirm-That ((Get-Service Audiosrv).Status -eq 'Running') 'audio service runs after updating'
Confirm-That (((& $ctl list) | ConvertFrom-Json | Where-Object guid -eq $env:RENDER_GUID).attached) 'the device keeps its EQ after updating'

Confirm-That ((Invoke-Setup (Join-Path $program 'unins000.exe') $silent) -eq 0) 'uninstall runs'
Start-Sleep 3
Confirm-That (-not (Test-Path (Join-Path $program 'EQaudioAPO.dll'))) 'program files are removed'
Confirm-That (-not (Test-Path 'HKLM:\SOFTWARE\EQaudio')) 'registry settings are removed'
Confirm-That (-not (Test-Path "$base\Render\$env:RENDER_GUID\FxProperties")) 'device settings are back to the original'
Confirm-That ((Get-Service Audiosrv).Status -eq 'Running') 'audio service runs after uninstalling'
Confirm-That (Test-Path "$env:ProgramData\EQaudio\state.json") 'presets are kept for a later install'
& (Join-Path $Tools 'eqaudio-probe.exe') $env:RENDER_GUID $env:CAPTURE_GUID 1 2>$null
Confirm-That ($LASTEXITCODE -eq 0) 'sound plays after uninstalling'

Write-Host "$failures failures"
exit $(if ($failures) { 1 } else { 0 })
