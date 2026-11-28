$ErrorActionPreference = 'Stop'
$package = Get-AppxPackage -Name 'cf54bea0-99ed-4294-8b71-0439d05fb5df'
if (-not $package) { throw 'Register Linux-Xbox before this test.' }
$executable = Join-Path $package.InstallLocation 'Linux-Xbox.exe'
if (Get-Process Linux-Xbox -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $executable }) { throw 'Close Linux-Xbox before this test.' }
$name = 'script-argv-' + [Guid]::NewGuid().ToString('N').Substring(0,8)
$source = Join-Path $PSScriptRoot '..\..\..\MoCoLinux\src\colinux\os\uwp\user\programs\argv_test.c'
$artifact = & (Join-Path $PSScriptRoot 'Build-LinuxProgram.ps1') -Source $source -Name $name -Define 'MOCO_IMPORTED_PROGRAM'
$marker = 'external ELF: source build outside app'
if (-not [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($artifact.ElfPath)).Contains($marker) -or
    [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($executable)).Contains($marker)) {
    throw 'Independent ELF marker must exist in the external build and be absent from the app executable.'
}
$image = Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home-validation.img"
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -ProfilePath $artifact.ProfilePath -Name $name -ImagePath $image | Out-Host
for ($pass=0; $pass -lt 3; ++$pass) {
    $started = Get-Date
    & (Join-Path $PSScriptRoot 'Test-RegisteredLinuxSession.ps1') -ImportedProgram $name -VerifyPersistence:($pass -gt 0) | Tee-Object -Variable output
    if ($LASTEXITCODE -ne 0) { throw "Imported ELF pass $pass failed." }
    $activation = $output | Select-String -Pattern 'diagnostic \(PID (\d+)\)' | Select-Object -First 1
    if (-not $activation) { throw 'No owned app PID returned.' }
    $applicationPid = [int]$activation.Matches[0].Groups[1].Value
    $process = Get-Process -Id $applicationPid -ErrorAction Stop
    if ($process.Path -ne $executable -or $process.StartTime -lt $started.AddSeconds(-1)) { throw 'App ownership mismatch; leaving it untouched.' }
    Stop-Process -Id $applicationPid
    Wait-Process -Id $applicationPid -Timeout 10 -ErrorAction SilentlyContinue
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot '..\validation\linux-session-appcontainer.log') `
        -Destination (Join-Path $PSScriptRoot "..\validation\linux-import-pass-$pass.log")
}
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
$artifact | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $PSScriptRoot '..\validation\linux-import-build.json')
Write-Output 'PASS: externally built Linux ELF installed once and executed from the VFS in three separate UWP processes.'
