param([switch]$NoLibcBuild)
$ErrorActionPreference = 'Stop'
$project = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco = [IO.Path]::GetFullPath((Join-Path $project '..\..\MoCoLinux'))
if (-not $NoLibcBuild) { & (Join-Path $PSScriptRoot 'Build-LinuxLibc.ps1') | Out-Host }
& (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'Native kernel host build failed.' }
$source = Join-Path $moco 'src\colinux\os\uwp\user\programs\libc_test.c'
$artifact = & (Join-Path $PSScriptRoot 'Build-LinuxProgram.ps1') -Source $source -Name 'libc-test' -Libc
$image = Join-Path $moco ('.native-kernel\libc-' + [Guid]::NewGuid().ToString('N') + '.img')
Copy-Item -LiteralPath (Join-Path $project 'Assets\LinuxHomeSeed.img') -Destination $image
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name 'libc' -ImagePath $image -NoBuild | Out-Host
$output = & (Join-Path $PSScriptRoot 'Run-LinuxScript.ps1') -Command 'exec /home/apps/libc/program' -ImagePath $image -NoBuild
$output | Set-Content -LiteralPath (Join-Path $project 'validation\linux-libc.log')
$text = $output -join "`n"
foreach ($marker in @('musl: main TLS malloc errno uname OK (6.12.0)',
    'musl: stdio file write/read and allocation growth OK',
    'musl: libc startup and TLS reset after exec OK','SCRIPT status=0; exit=0; exec=3;')) {
    if (-not $text.Contains($marker)) { throw "Missing result: $marker" }
}
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
$package = Get-AppxPackage -Name 'cf54bea0-99ed-4294-8b71-0439d05fb5df'
if (-not $package) { throw 'Register Linux-Xbox to validate libc inside UWP.' }
$validationImage = Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home-validation.img"
$name = 'libc-' + [Guid]::NewGuid().ToString('N').Substring(0,8)
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name $name -ImagePath $validationImage -NoBuild | Out-Host
for ($pass=0; $pass -lt 2; ++$pass) {
    $started = Get-Date
    & (Join-Path $PSScriptRoot 'Test-RegisteredLinuxSession.ps1') -ImportedProgram $name -ProgramKind libc -VerifyPersistence:($pass -gt 0) | Tee-Object -Variable report
    if ($LASTEXITCODE -ne 0) { throw 'UWP libc test failed.' }
    $activation = $report | Select-String -Pattern 'diagnostic \(PID (\d+)\)' | Select-Object -First 1
    if (-not $activation) { throw 'Missing owned application PID.' }
    $applicationPid = [int]$activation.Matches[0].Groups[1].Value
    $process = Get-Process -Id $applicationPid -ErrorAction Stop
    if ($process.Path -ne (Join-Path $package.InstallLocation 'Linux-Xbox.exe') -or $process.StartTime -lt $started.AddSeconds(-1)) {
        throw 'Process ownership mismatch; leaving it untouched.'
    }
    Stop-Process -Id $applicationPid
    Wait-Process -Id $applicationPid -Timeout 10 -ErrorAction SilentlyContinue
    Copy-Item -LiteralPath (Join-Path $project 'validation\linux-session-appcontainer.log') -Destination (Join-Path $project "validation\linux-libc-pass-$pass.log")
}
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $validationImage
Write-Output 'PASS: source-port musl startup, TLS, allocation, errno, stdio and exec in native CLI and two UWP processes.'
