param([switch]$CliOnly,[switch]$NoBuild)
$ErrorActionPreference = 'Stop'
$project = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco = [IO.Path]::GetFullPath((Join-Path $project '..\MoCoLinux'))
if(!$NoBuild){
    & (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host
    if ($LASTEXITCODE -ne 0) { throw 'Native kernel host build failed.' }
}
$source = Join-Path $moco 'src\colinux\os\uwp\user\programs\signal_test.c'
$artifact = & (Join-Path $PSScriptRoot 'Build-LinuxProgram.ps1') -Source $source -Name 'signal-test' -Libc
$image = Join-Path $moco ('.native-kernel\signals-' + [Guid]::NewGuid().ToString('N') + '.img')
Copy-Item -LiteralPath (Join-Path $project 'Assets\LinuxHomeSeed.img') -Destination $image
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name 'signals' -ImagePath $image -NoBuild | Out-Host
$output = & (Join-Path $PSScriptRoot 'Run-LinuxScript.ps1') -Command 'exec /home/apps/signals/program' -ImagePath $image -NoBuild
$output | Set-Content -LiteralPath (Join-Path $project 'validation\linux-signals.log')
$text = $output -join "`n"
foreach ($marker in @('signals: native nested handlers mask coalescing and sigreturn OK',
    'signals: native protection fault repaired and instruction resumed OK',
    'signals: reset action unmaskable bits and rejected inputs OK',
    'signals: mask pending ignore and identity survive exec OK','SCRIPT status=0; exit=0; exec=3;')) {
    if (-not $text.Contains($marker)) { throw "Missing result: $marker" }
}
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
if($CliOnly){Write-Output 'PASS: native signal handlers, context return, protection-fault repair and exec state in CLI; no application activation.';return}
$package = Get-AppxPackage -Name 'cf54bea0-99ed-4294-8b71-0439d05fb5df'
if (-not $package) { throw 'Register Linux-Xbox to validate signals inside UWP.' }
$validationImage = Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home-validation.img"
$name = 'signals-' + [Guid]::NewGuid().ToString('N').Substring(0,8)
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name $name -ImagePath $validationImage -NoBuild | Out-Host
$started = Get-Date
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxSession.ps1') -ImportedProgram $name -ProgramKind signals | Tee-Object -Variable report
if ($LASTEXITCODE -ne 0) { throw 'UWP signal test failed.' }
$activation = $report | Select-String -Pattern 'diagnostic \(PID (\d+)\)' | Select-Object -First 1
if (-not $activation) { throw 'Missing owned application PID.' }
$applicationPid = [int]$activation.Matches[0].Groups[1].Value
$process = Get-Process -Id $applicationPid -ErrorAction Stop
if ($process.Path -ne (Join-Path $package.InstallLocation 'Linux-Xbox.exe') -or $process.StartTime -lt $started.AddSeconds(-1)) { throw 'Ownership mismatch; leaving process untouched.' }
Stop-Process -Id $applicationPid
Wait-Process -Id $applicationPid -Timeout 10 -ErrorAction SilentlyContinue
Copy-Item -LiteralPath (Join-Path $project 'validation\linux-session-appcontainer.log') -Destination (Join-Path $project 'validation\linux-signals-appcontainer.log')
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command @("exec /home/apps/$name/program --terminate") -ExpectedExitCode 143 `
    -ExpectedMarker @('signals: default termination requested','; signal=15') -LogName linux-signals-terminate-appcontainer
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $validationImage
Write-Output 'PASS: native signal handlers, context return, protection-fault repair, exec state and default termination in CLI and UWP.'
