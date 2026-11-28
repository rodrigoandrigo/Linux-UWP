param([switch]$CliOnly)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '..\..\MoCoLinux'))
& (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'Native kernel build failed.' }
$artifact=& (Join-Path $PSScriptRoot 'Build-LinuxProgram.ps1') -Source (Join-Path $moco 'src\colinux\os\uwp\user\programs\fork_test.c') -Name fork-test -Libc
$image=Join-Path $moco ('.native-kernel\fork-'+[Guid]::NewGuid().ToString('N')+'.img')
Copy-Item -LiteralPath (Join-Path $project 'Assets\LinuxHomeSeed.img') -Destination $image
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name fork -ImagePath $image -NoBuild | Out-Host
$report=& (Join-Path $PSScriptRoot 'Run-LinuxScript.ps1') -Command 'exec /home/apps/fork/program' -ImagePath $image -NoBuild
$report | Set-Content -LiteralPath (Join-Path $project 'validation\linux-fork-cli.log')
$markers=@('fork: child CPU, stack, heap, TLS, mmap and shared file offset OK','fork: parent isolation, cwd, child status, EFAULT retry and reaping OK','fork: WNOHANG, child fault, process limit and slot reuse OK','exec=2;')
foreach($marker in $markers) { if (($report -join "`n").Contains($marker) -eq $false) { $report | Out-Host; throw "Missing $marker" } }
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
if ($CliOnly) { Write-Output 'PASS: native fork and wait in CLI.'; exit 0 }
$package=Get-AppxPackage -Name cf54bea0-99ed-4294-8b71-0439d05fb5df
$validationImage=Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home-validation.img"
$name='fork-'+[Guid]::NewGuid().ToString('N').Substring(0,8)
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name $name -ImagePath $validationImage -NoBuild | Out-Host
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command "exec /home/apps/$name/program" -ExpectedMarker $markers -LogName linux-fork-appcontainer
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command "exec /home/apps/$name/program --invalid-handler" -ExpectedExitCode 139 -ExpectedMarker @('fork: invalid SIGCHLD handler requested','; signal=11') -LogName linux-fork-termination-appcontainer
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $validationImage
Write-Output 'PASS: native fork, cooperative process switching and wait in CLI and UWP.'
exit 0
