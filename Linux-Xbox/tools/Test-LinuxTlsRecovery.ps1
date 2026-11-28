param([switch]$CliOnly)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '..\..\MoCoLinux'))
& (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'Native kernel build failed.' }
$artifact=& (Join-Path $PSScriptRoot 'Build-LinuxProgram.ps1') -Source (Join-Path $moco 'src\colinux\os\uwp\user\programs\tls_recovery_test.c') -Name tls-recovery
$image=Join-Path $moco ('.native-kernel\tls-recovery-'+[Guid]::NewGuid().ToString('N')+'.img')
Copy-Item -LiteralPath (Join-Path $project 'Assets\LinuxHomeSeed.img') -Destination $image
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name tls-recovery -ImagePath $image -NoBuild | Out-Host
$report=& (Join-Path $PSScriptRoot 'Run-LinuxScript.ps1') -Command 'exec /home/apps/tls-recovery/program' -ImagePath $image -NoBuild
$report | Set-Content -LiteralPath (Join-Path $project 'validation\linux-tls-recovery-cli.log')
$marker='TLS recovery: 1002 lost FS loads/stores, signed offsets and data integrity OK'
$text=$report -join "`n"; $count=[regex]::Match($text,'fs_repairs=(\d+)')
if (!$text.Contains($marker) -or !$count.Success -or [uint64]$count.Groups[1].Value -lt 1002) { $report | Out-Host; throw 'Missing deterministic FS recovery evidence.' }
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
if ($CliOnly) { Write-Output 'PASS: deterministic FS loss recovery in CLI.'; exit 0 }
$package=Get-AppxPackage -Name cf54bea0-99ed-4294-8b71-0439d05fb5df
if (!$package) { throw 'Register the UWP app first.' }
$validationImage=Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home-validation.img"
$name='tls-fix-'+[Guid]::NewGuid().ToString('N').Substring(0,8)
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name $name -ImagePath $validationImage -NoBuild | Out-Host
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command "exec /home/apps/$name/program" -ExpectedMarker $marker -LogName linux-tls-recovery-appcontainer
$text=Get-Content -LiteralPath (Join-Path $project 'validation\linux-tls-recovery-appcontainer.log') -Raw
$count=[regex]::Match($text,'fs_repairs=(\d+)')
if (!$count.Success -or [uint64]$count.Groups[1].Value -lt 1002) { throw 'Missing UWP FS recovery counter.' }
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $validationImage
Write-Output 'PASS: native FS loss recovery, positive/negative TLS loads and stores in CLI and UWP.'
exit 0
