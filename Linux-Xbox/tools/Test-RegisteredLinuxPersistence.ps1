$ErrorActionPreference = 'Stop'
$package = Get-AppxPackage -Name 'cf54bea0-99ed-4294-8b71-0439d05fb5df'
if (-not $package) { throw 'Register Linux-Xbox before this test.' }
$executable = Join-Path $package.InstallLocation 'Linux-Xbox.exe'
if (Get-Process Linux-Xbox -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $executable }) {
    throw 'Close Linux-Xbox before running the three-process persistence test.'
}
for ($pass = 0; $pass -lt 3; ++$pass) {
    $started = Get-Date
    & (Join-Path $PSScriptRoot 'Test-RegisteredLinuxSession.ps1') -VerifyPersistence:($pass -gt 0) | Tee-Object -Variable output
    if ($LASTEXITCODE -ne 0) { throw "Linux session pass $pass failed." }
    $activation = ($output | Select-String -Pattern 'diagnostic \(PID (\d+)\)' | Select-Object -First 1)
    if (-not $activation) { throw 'No owned application PID returned.' }
    $applicationPid = [int]$activation.Matches[0].Groups[1].Value
    $process = Get-Process -Id $applicationPid -ErrorAction Stop
    if ($process.Path -ne $executable -or $process.StartTime -lt $started.AddSeconds(-1)) {
        throw 'Application ownership check failed; leaving the process untouched.'
    }
    # The child script proved SESSION COMPLETE, halt=0 and disk flush=0.
    # Stop only this test-owned, already halted app to boot a new kernel image.
    Stop-Process -Id $applicationPid
    Wait-Process -Id $applicationPid -Timeout 10 -ErrorAction SilentlyContinue
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot '..\validation\linux-session-appcontainer.log') `
        -Destination (Join-Path $PSScriptRoot "..\validation\linux-persistence-pass-$pass.log")
}
$image = Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home-validation.img"
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
Write-Output 'PASS: terminal and GUI files survived three separate UWP processes with clean sync/unmount/flush.'
