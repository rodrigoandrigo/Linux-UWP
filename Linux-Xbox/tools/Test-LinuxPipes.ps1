$ErrorActionPreference = 'Stop'
$project = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco = [IO.Path]::GetFullPath((Join-Path $project '..\..\MoCoLinux'))
& (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'Native kernel host build failed.' }
$source = Join-Path $moco 'src\colinux\os\uwp\user\programs\pipe_test.c'
$artifact = & (Join-Path $PSScriptRoot 'Build-LinuxProgram.ps1') -Source $source -Name 'pipe-test'
$image = Join-Path $moco ('.native-kernel\pipes-' + [Guid]::NewGuid().ToString('N') + '.img')
Copy-Item -LiteralPath (Join-Path $project 'Assets\LinuxHomeSeed.img') -Destination $image
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name 'pipes' -ImagePath $image -NoBuild | Out-Host
$output = & (Join-Path $PSScriptRoot 'Run-LinuxScript.ps1') -Command 'exec /home/apps/pipes/program' -ImagePath $image -NoBuild
$output | Set-Content -LiteralPath (Join-Path $project 'validation\linux-pipes.log')
$text = $output -join "`n"
foreach ($marker in @('pipes: nonblocking data, poll readiness, timeout and HUP OK',
    'pipes: bad pointers/flags, legacy pipe and pair-allocation rollback OK',
    'pipes: exec inheritance, CLOEXEC and drained EOF OK','SCRIPT status=0; exit=0; exec=3;')) {
    if (-not $text.Contains($marker)) { throw "Missing result: $marker" }
}
if ($text.Contains('TEST FAIL')) { throw 'Linux pipe regression failed.' }
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
$package = Get-AppxPackage -Name 'cf54bea0-99ed-4294-8b71-0439d05fb5df'
if (-not $package) { throw 'Register Linux-Xbox to validate pipes inside UWP.' }
$validationImage = Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home-validation.img"
$name = 'pipes-' + [Guid]::NewGuid().ToString('N').Substring(0,8)
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name $name -ImagePath $validationImage -NoBuild | Out-Host
$started = Get-Date
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxSession.ps1') -ImportedProgram $name -ProgramKind pipes | Tee-Object -Variable report
if ($LASTEXITCODE -ne 0) { throw 'UWP pipe test failed.' }
$activation = $report | Select-String -Pattern 'diagnostic \(PID (\d+)\)' | Select-Object -First 1
if (-not $activation) { throw 'Missing owned application PID.' }
$applicationPid = [int]$activation.Matches[0].Groups[1].Value
$process = Get-Process -Id $applicationPid -ErrorAction Stop
if ($process.Path -ne (Join-Path $package.InstallLocation 'Linux-Xbox.exe') -or $process.StartTime -lt $started.AddSeconds(-1)) {
    throw 'Process ownership mismatch; leaving it untouched.'
}
Stop-Process -Id $applicationPid
Wait-Process -Id $applicationPid -Timeout 10 -ErrorAction SilentlyContinue
Copy-Item -LiteralPath (Join-Path $project 'validation\linux-session-appcontainer.log') -Destination (Join-Path $project 'validation\linux-pipes-appcontainer.log')
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $validationImage
Write-Output 'PASS: real Linux pipes, poll/ppoll, timeouts, HUP, errors, pair rollback and exec inheritance.'
