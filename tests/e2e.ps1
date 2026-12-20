param(
    [Parameter(Mandatory)][string]$Bin,
    [Parameter(Mandatory)][string]$Tools
)

$ErrorActionPreference = 'Stop'
$failures = 0
$base = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio'
$effects = '{d04e05a6-594b-4fb6-a80d-01af5eed7d1d}'
$ours = '{654E181C-B8D8-44E0-B94B-C61E9BF17FEB}'
$ctl = Join-Path $Bin 'eqaudio-ctl.exe'
$probe = Join-Path $Tools 'eqaudio-probe.exe'
$engineTests = Join-Path $Tools 'engine_tests.exe'

function Confirm-That([bool]$Ok, [string]$Name, [string]$Detail = '') {
    if (-not $Ok) { $script:failures++ }
    Write-Host ("{0}{1}{2}" -f $(if ($Ok) { 'ok    ' } else { 'FAIL  ' }), $Name, $(if ($Detail) { "  ($Detail)" } else { '' }))
}

function Find-Endpoint([string]$Flow, [string]$Pattern) {
    foreach ($key in Get-ChildItem "$base\$Flow") {
        $properties = Get-ItemProperty "$($key.PSPath)\Properties" -ErrorAction Ignore
        $name = "$($properties.'{a45c254e-df1c-4efd-8020-67d146a850e0},2') $($properties.'{b3f8fa53-0004-438e-9003-51a46e139bfc},6')"
        if ($name -match $Pattern -and (Get-ItemProperty $key.PSPath).DeviceState -eq 1) { return $key.PSChildName }
    }
}

function Read-Effects([string]$Guid) {
    $path = "$base\Render\$Guid\FxProperties"
    if (-not (Test-Path $path)) { return 'absent' }
    $key = Get-Item $path
    ($key.GetValueNames() | Sort-Object | ForEach-Object {
        $value = $key.GetValue($_)
        "$_=$($key.GetValueKind($_)):$($value -join '|')"
    }) -join "`n"
}

function Invoke-Ctl([string[]]$Arguments) {
    & $ctl @Arguments | Out-Host
    $LASTEXITCODE
}

function Measure-Tones([int]$Seconds = 2, [string]$Source = $capture) {
    $output = & $probe $render $Source $Seconds 2>&1
    $code = $LASTEXITCODE
    $lines = @($output | Where-Object { $_ -is [string] -and $_.StartsWith('{') })
    if ($code -ne 0 -or -not $lines) { throw "probe failed with code ${code}: $($output -join ' ')" }
    $script:lastMeasurement = $lines -join "`n"
    $lines[-1] | ConvertFrom-Json
}

function Compare-Tones($Measured, $Reference, $Expected) {
    $worst = 0.0
    foreach ($tone in $Reference.PSObject.Properties.Name) {
        $difference = [double]$Measured.$tone - [double]$Reference.$tone
        $target = if ($Expected) { [double]$Expected.$tone } else { 0.0 }
        $worst = [Math]::Max($worst, [Math]::Abs($difference - $target))
    }
    $worst
}

function Get-Expected([string]$Config) {
    $file = New-TemporaryFile
    [IO.File]::WriteAllText($file, $Config)
    $json = & $engineTests --tones $file
    Remove-Item $file
    $json | ConvertFrom-Json
}

function Set-Profile([string]$Text) {
    $target = Join-Path $env:ProgramData "EQaudio\engine\$($render.ToLower()).txt"
    [IO.File]::WriteAllText("$target.tmp", $Text)
    Move-Item "$target.tmp" $target -Force
}

$render = Find-Endpoint 'Render' 'CABLE Input'
$capture = Find-Endpoint 'Capture' 'CABLE Output'
Write-Host "render $render capture $capture"
if (-not $render -or -not $capture) { throw 'virtual cable not found' }

$before = Read-Effects $render
Write-Host "effects before:`n$before"
$reference = Measure-Tones
Write-Host "reference: $($reference | ConvertTo-Json -Compress)"

Confirm-That ((Invoke-Ctl @('install')) -eq 0) 'engine registers'
$profileText = "Preamp: -5 dB`nFilter: ON LSC Fc 60 Hz Gain 4 dB Q 0.7`nFilter: ON PK Fc 233 Hz Gain -3 dB Q 1`nFilter: ON PK Fc 2900 Hz Gain 4 dB Q 1.4`nFilter: ON HSC Fc 9000 Hz Gain 3 dB Q 0.7`n"
Set-Profile $profileText
Confirm-That ((Invoke-Ctl @('attach', $render, '--restart-audio')) -eq 0) 'engine attaches and audio restarts'
Write-Host "effects after:`n$(Read-Effects $render)"
Start-Sleep 2
$expected = Get-Expected $profileText
$measured = Measure-Tones
Write-Host "expected: $($expected | ConvertTo-Json -Compress)"
Write-Host "measured: $($measured | ConvertTo-Json -Compress)"
$worst = Compare-Tones $measured $reference $expected
Confirm-That ($worst -lt 0.15) 'the sound follows the profile' "worst error $([Math]::Round($worst, 3)) dB"
$loaded = Get-Process audiodg -ErrorAction Ignore | ForEach-Object { $_.Modules.ModuleName }
Confirm-That ($loaded -contains 'EQaudioAPO.dll') 'Windows audio engine loaded the library'

$second = "Preamp: -6 dB`nPrecision: Matched`nLimiter: ON`nFilter: ON PK Fc 11500 Hz Gain 6 dB Q 0.8`nGraphicEQ: 20 3; 100 3; 1000 0; 20000 -2`n"
$job = Start-Job { param($p, $r, $c) & $p $r $c 7 2>$null } -ArgumentList $probe, $render, $capture
Start-Sleep 3
Set-Profile $second
$lines = @(Receive-Job $job -Wait -AutoRemoveJob)
$worst = Compare-Tones ($lines[-1] | ConvertFrom-Json) $reference (Get-Expected $second)
Confirm-That ($worst -lt 0.2) 'a new profile applies while sound is playing' "worst error $([Math]::Round($worst, 3)) dB"

Set-Profile ''
$worst = Compare-Tones (Measure-Tones) $reference $null
if ($worst -ge 0.05) { Write-Host "measured:`n$lastMeasurement" }
Confirm-That ($worst -lt 0.05) 'an empty profile leaves the sound untouched' "worst error $([Math]::Round($worst, 3)) dB"

Set-Profile $profileText
$worst = Compare-Tones (Measure-Tones 2 'loopback') $reference $null
Write-Host "info  loopback differs from reference by $([Math]::Round($worst, 2)) dB, so the spectrum shows sound after the equalizer: $($worst -gt 1)"

Confirm-That ((Invoke-Ctl @('detach', $render, '--restart-audio')) -eq 0) 'engine detaches'
Start-Sleep 1
Confirm-That ((Read-Effects $render) -eq $before) 'device settings are restored exactly'
$worst = Compare-Tones (Measure-Tones) $reference $null
Confirm-That ($worst -lt 0.05) 'sound is back to the original' "worst error $([Math]::Round($worst, 3)) dB"

Add-Type @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Text;
public static class Seed {
    [DllImport("ntdll.dll")] static extern int RtlAdjustPrivilege(int privilege, bool enable, bool thread, out bool before);
    [DllImport("advapi32.dll", CharSet = CharSet.Unicode)] static extern int RegCreateKeyExW(IntPtr root, string path, int reserved, string type, int options, int access, IntPtr security, out IntPtr key, out int state);
    [DllImport("advapi32.dll", CharSet = CharSet.Unicode)] static extern int RegSetValueExW(IntPtr key, string name, int reserved, int type, byte[] data, int size);
    [DllImport("advapi32.dll", CharSet = CharSet.Unicode)] static extern int RegDeleteValueW(IntPtr key, string name);
    [DllImport("advapi32.dll")] static extern int RegCloseKey(IntPtr key);
    static void Check(int code) { if (code != 0) throw new Win32Exception(code); }
    public static void Write(string path, string[] remove, string[] names, string[] values, bool[] lists) {
        bool before;
        RtlAdjustPrivilege(17, true, false, out before);
        RtlAdjustPrivilege(18, true, false, out before);
        IntPtr key;
        int state;
        Check(RegCreateKeyExW(new IntPtr(unchecked((int)0x80000002)), path, 0, null, 4, 0x20006, IntPtr.Zero, out key, out state));
        try {
            foreach (string name in remove) RegDeleteValueW(key, name);
            for (int i = 0; i < names.Length; i++) {
                byte[] data = Encoding.Unicode.GetBytes(values[i].Replace("|", "\0") + (lists[i] ? "\0\0" : "\0"));
                Check(RegSetValueExW(key, names[i], 0, lists[i] ? 7 : 1, data, data.Length));
            }
        } finally { RegCloseKey(key); }
    }
}
'@

$modes = '{d3993a3f-99c2-4402-b5ec-a92a0367664b}'
$default = '{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}'
$stream = '{62dc1a93-ae24-464c-a43e-452f824c4250}'
$mode = '{637c490d-eee3-4c0a-973f-371958802da2}'
$endpoint = '{13AB3EBD-137E-4903-9D89-60BE8277FD17}'
$otherPre = '{EACD2258-FCAC-4FF4-B36D-419E924A6D79}'
$otherPost = '{EC1CC9CE-FAED-4822-828A-82A81A6F018F}'

function Set-Effects([hashtable]$Values) {
    $path = "$base\Render\$render\FxProperties"
    $present = @(if (Test-Path $path) { (Get-Item $path).GetValueNames() })
    $names = [string[]]$Values.Keys
    [Seed]::Write($path.Replace('HKLM:\', ''), [string[]]$present, $names, [string[]]($names | ForEach-Object { $Values[$_] -join '|' }), [bool[]]($names | ForEach-Object { $Values[$_] -is [array] }))
}

function Test-Layout([string]$Title, [hashtable]$Layout, [hashtable]$Reference, [string[]]$Kept, [string[]]$Gone) {
    Set-Effects $Reference
    $null = Invoke-Ctl @('restart-audio')
    Start-Sleep 1
    $sound = Measure-Tones
    Set-Effects $Layout
    $seeded = Read-Effects $render
    $null = Invoke-Ctl @('install')
    Set-Profile $profileText
    Confirm-That ((Invoke-Ctl @('attach', $render, '--restart-audio')) -eq 0) "$Title`: engine attaches"
    $state = Read-Effects $render
    Write-Host "effects after:`n$state"
    $allKept = @($Kept | Where-Object { $state -notmatch [regex]::Escape($_) }).Count -eq 0
    $allGone = @($Gone | Where-Object { $_ -and $state -match [regex]::Escape($_) }).Count -eq 0
    Confirm-That ($allKept -and $allGone -and $state -match $ours) "$Title`: the right effects stay in place"
    Start-Sleep 1
    $worst = Compare-Tones (Measure-Tones) $sound $expected
    Confirm-That ($worst -lt 0.3) "$Title`: the sound follows the profile" "worst error $([Math]::Round($worst, 3)) dB"
    Confirm-That ((Invoke-Ctl @('uninstall')) -eq 0) "$Title`: uninstall succeeds"
    Confirm-That ((Read-Effects $render) -eq $seeded) "$Title`: uninstall restores the device exactly"
}

$legacy = @{ "$effects,5" = $stream; "$effects,6" = $mode; "$effects,7" = $endpoint }
Test-Layout 'vendor effects' $legacy $legacy @($stream, $mode, $endpoint) @()

$composite = @{ "$effects,13" = @($stream); "$effects,14" = @($mode); "$effects,15" = @($endpoint); "$modes,5" = @($default); "$modes,6" = @($default); "$modes,7" = @($default) }
Test-Layout 'effect lists' $composite $composite @($stream, $mode, $endpoint) @()

$shared = $composite.Clone()
$shared["$effects,5"] = $otherPre
$shared["$effects,7"] = $otherPost
$backup = New-Item "HKLM:\SOFTWARE\EqualizerAPO\Child APOs\$render" -Force
foreach ($index in 1, 2, 5, 6, 7) { Set-ItemProperty $backup.PSPath "$effects,$index" '!VALUE' }
Test-Layout 'Equalizer APO on effect lists' $shared $composite @($stream, $mode, $endpoint) @($otherPre, $otherPost)
Remove-Item 'HKLM:\SOFTWARE\EqualizerAPO' -Recurse

$mixed = $composite.Clone()
foreach ($name in $legacy.Keys) { $mixed[$name] = $legacy[$name] }
Test-Layout 'vendor effects and lists' $mixed $mixed @($stream, $mode, $endpoint) @()

Confirm-That (-not (Test-Path "HKLM:\SOFTWARE\Classes\CLSID\$ours")) 'uninstall removes the registration'
Confirm-That (-not (Test-Path 'HKLM:\SOFTWARE\EQaudio')) 'uninstall removes its settings key'
$null = Invoke-Ctl @('restart-audio')

Write-Host "$failures failures"
exit $(if ($failures) { 1 } else { 0 })
