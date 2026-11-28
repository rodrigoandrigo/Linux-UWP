param([switch]$CliOnly)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '..\..\MoCoLinux'))
$config=Join-Path $moco '.native-kernel\build-lkl-native\.config'
if (!(Test-Path -LiteralPath $config) -or (Get-Content -LiteralPath $config -Raw) -notmatch '(?m)^CONFIG_TIMERFD=y\r?$') {
    throw 'Prepare-LklKernel.ps1 must build the kernel with TIMERFD enabled first.'
}
& (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'Native kernel build failed.' }
$artifact=& (Join-Path $PSScriptRoot 'Build-LinuxProgram.ps1') -Source (Join-Path $moco 'src\colinux\os\uwp\user\programs\event_timer_fd_test.c') -Name fd-events -Libc
$image=Join-Path $moco ('.native-kernel\fd-events-'+[Guid]::NewGuid().ToString('N')+'.img')
Copy-Item -LiteralPath (Join-Path $project 'Assets\LinuxHomeSeed.img') -Destination $image
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name fd-events -ImagePath $image -NoBuild | Out-Host
$report=& (Join-Path $PSScriptRoot 'Run-LinuxScript.ps1') -Command 'exec /home/apps/fd-events/program' -ImagePath $image -NoBuild
$report | Set-Content -LiteralPath (Join-Path $project 'validation\linux-fd-events-cli.log')
$markers=@('fd-events: real eventfd counters, semaphore, dup, fork and blocking wakeup OK','fd-events: real timerfd periodic/absolute clocks, poll, blocking read, disarm and EFAULT rollback OK','fd-events: kernel event/timer descriptors and CLOEXEC survived native exec correctly','exec=2;')
foreach($marker in $markers) { if (!(($report -join "`n").Contains($marker))) { $report | Out-Host; throw "Missing $marker" } }
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
if ($CliOnly) { Write-Output 'PASS: real eventfd/timerfd kernel descriptors in CLI.'; exit 0 }
$package=Get-AppxPackage -Name cf54bea0-99ed-4294-8b71-0439d05fb5df
if (!$package) { throw 'Register the UWP app first.' }
$validationImage=Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home-validation.img"
$name='events-'+[Guid]::NewGuid().ToString('N').Substring(0,8)
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name $name -ImagePath $validationImage -NoBuild | Out-Host
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command "exec /home/apps/$name/program" -ExpectedMarker $markers -LogName linux-fd-events-appcontainer
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $validationImage
Write-Output 'PASS: real Linux eventfd/timerfd counters, wakeups, timers, poll, inheritance and exec in CLI and UWP.'
exit 0
