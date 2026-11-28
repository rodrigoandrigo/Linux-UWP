param([switch]$CliOnly)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '..\..\MoCoLinux'))
& (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'Native kernel build failed.' }
$artifact=& (Join-Path $PSScriptRoot 'Build-LinuxProgram.ps1') -Source (Join-Path $moco 'src\colinux\os\uwp\user\programs\futex_test.c') -Name futex -Libc
$image=Join-Path $moco ('.native-kernel\futex-'+[Guid]::NewGuid().ToString('N')+'.img')
Copy-Item -LiteralPath (Join-Path $project 'Assets\LinuxHomeSeed.img') -Destination $image
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name futex -ImagePath $image -NoBuild | Out-Host
$report=& (Join-Path $PSScriptRoot 'Run-LinuxScript.ps1') -Command 'exec /home/apps/futex/program' -ImagePath $image -NoBuild |
    Tee-Object -FilePath (Join-Path $project 'validation\linux-futex-cli.log')
$markers=@('futex: shared wait/wake, FIFO and bitsets, relative and absolute clocks, private/remap isolation, clear-TID wake, signals and cancellation OK','exec=1;')
foreach($marker in $markers) { if (!(($report -join "`n").Contains($marker))) { $report | Out-Host; throw "Missing $marker" } }
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
if ($CliOnly) { Write-Output 'PASS: native futex wait/wake in CLI.'; exit 0 }
$package=Get-AppxPackage -Name cf54bea0-99ed-4294-8b71-0439d05fb5df
if (!$package) { throw 'Register the UWP app first.' }
$validationImage=Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home-validation.img"
$name='futex-'+[Guid]::NewGuid().ToString('N').Substring(0,8)
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name $name -ImagePath $validationImage -NoBuild | Out-Host
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command "exec /home/apps/$name/program" -ExpectedMarker $markers -LogName linux-futex-appcontainer
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $validationImage
Write-Output 'PASS: native futex wait/wake in CLI and UWP.'
exit 0
