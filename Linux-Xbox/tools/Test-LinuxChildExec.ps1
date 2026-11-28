param([switch]$CliOnly)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '..\..\MoCoLinux'))
& (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'Native kernel build failed.' }
$programs=Join-Path $moco 'src\colinux\os\uwp\user\programs'
$parent=& (Join-Path $PSScriptRoot 'Build-LinuxProgram.ps1') -Source (Join-Path $programs 'exec_parent_test.c') -Name exec-parent -Libc
$child=& (Join-Path $PSScriptRoot 'Build-LinuxProgram.ps1') -Source (Join-Path $programs 'exec_child_test.c') -Name exec-child -Libc
$image=Join-Path $moco ('.native-kernel\child-exec-'+[Guid]::NewGuid().ToString('N')+'.img')
Copy-Item -LiteralPath (Join-Path $project 'Assets\LinuxHomeSeed.img') -Destination $image
foreach($item in @($parent,$child)) { & (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $item.ElfPath -Name $item.Name -ImagePath $image -NoBuild | Out-Host }
$report=& (Join-Path $PSScriptRoot 'Run-LinuxScript.ps1') -Command 'exec /home/apps/exec-parent/program /home/apps/exec-child/program' -ImagePath $image -NoBuild
$report | Set-Content -LiteralPath (Join-Path $project 'validation\linux-child-exec-cli.log')
$markers=@('exec: failed root replacement preserved image and CLOEXEC','exec: failed native allocation preserved old CPU image, TLS and CLOEXEC','exec: new ELF, argv/env, TLS, BSS, signals and inherited file OK','exec: child replacement and parent continuation, descriptors and cwd OK','exec=2;')
foreach($marker in $markers) { if (!(($report -join "`n").Contains($marker))) { $report | Out-Host; throw "Missing $marker" } }
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
if ($CliOnly) { Write-Output 'PASS: native child exec and failed replacement rollback in CLI.'; exit 0 }
$package=Get-AppxPackage -Name cf54bea0-99ed-4294-8b71-0439d05fb5df
if (!$package) { throw 'Register the UWP app first.' }
$validationImage=Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home-validation.img"
$suffix=[Guid]::NewGuid().ToString('N').Substring(0,8)
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $parent.ElfPath -Name "parent-$suffix" -ImagePath $validationImage -NoBuild | Out-Host
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $child.ElfPath -Name "child-$suffix" -ImagePath $validationImage -NoBuild | Out-Host
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command "exec /home/apps/parent-$suffix/program /home/apps/child-$suffix/program" -ExpectedMarker $markers -LogName linux-child-exec-appcontainer
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $validationImage
Write-Output 'PASS: native child exec, parent continuation, overlapping images and failed replacement rollback in CLI and UWP.'
exit 0
