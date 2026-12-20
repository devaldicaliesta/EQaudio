$ErrorActionPreference = 'Stop'
$folder = Join-Path $env:RUNNER_TEMP 'cable'
New-Item -ItemType Directory -Force $folder | Out-Null
Invoke-WebRequest 'https://download.vb-audio.com/Download_CABLE/VBCABLE_Driver_Pack45.zip' -OutFile "$folder\cable.zip"
Expand-Archive "$folder\cable.zip" "$folder\files" -Force
foreach ($catalog in Get-ChildItem "$folder\files" -Filter *.cat) {
    $certificate = (Get-AuthenticodeSignature $catalog.FullName).SignerCertificate
    if ($certificate) {
        Export-Certificate -Cert $certificate -FilePath "$folder\publisher.cer" | Out-Null
        Import-Certificate "$folder\publisher.cer" -CertStoreLocation Cert:\LocalMachine\TrustedPublisher | Out-Null
    }
}
foreach ($name in 'AudioEndpointBuilder', 'Audiosrv') {
    Set-Service $name -StartupType Automatic
    Start-Service $name
}
$consent = 'SOFTWARE\Microsoft\Windows\CurrentVersion\CapabilityAccessManager\ConsentStore\microphone'
foreach ($path in "HKLM:\$consent", "HKCU:\$consent", "HKCU:\$consent\NonPackaged") {
    New-Item $path -Force | Out-Null
    Set-ItemProperty $path Value Allow
}
$setup = Start-Process "$folder\files\VBCABLE_Setup_x64.exe" '-i', '-h' -PassThru
if (-not $setup.WaitForExit(90000)) { $setup.Kill() }
$render = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Render'
$deadline = (Get-Date).AddSeconds(40)
do {
    Start-Sleep 1
    $found = Get-ChildItem $render -ErrorAction Ignore | Where-Object {
        (Get-ItemProperty "$($_.PSPath)\Properties" -ErrorAction Ignore).'{a45c254e-df1c-4efd-8020-67d146a850e0},2' -match 'CABLE Input' }
} while (-not $found -and (Get-Date) -lt $deadline)
if (-not $found) { throw 'the virtual cable did not appear' }
Write-Host "virtual cable ready: $($found.PSChildName -join ', ')"
