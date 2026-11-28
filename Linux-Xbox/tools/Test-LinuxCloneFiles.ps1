param([switch]$CliOnly)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '..\..\MoCoLinux'))
& (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'Native kernel build failed.' }
$artifact=& (Join-Path $PSScriptRoot 'Build-LinuxProgram.ps1') -Source (Join-Path $moco 'src\colinux\os\uwp\user\programs\clone_files_test.c') -Name clone-files -Libc
$image=Join-Path $moco ('.native-kernel\clone-files-'+[Guid]::NewGuid().ToString('N')+'.img')
Copy-Item -LiteralPath (Join-Path $project 'Assets\LinuxHomeSeed.img') -Destination $image
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name clone-files -ImagePath $image -NoBuild | Out-Host
$report=& (Join-Path $PSScriptRoot 'Run-LinuxScript.ps1') -Command 'exec /home/apps/clone-files/program' -ImagePath $image -NoBuild |
    Tee-Object -FilePath (Join-Path $project 'validation\linux-clone-files-cli.log')
$markers=@('clone-files: shared close/open/dup/FD flags, child lifetime, fork isolation and failed-exec sharing OK','clone-files: exec detached the shared table before CLOEXEC and private descriptor changes OK','clone-files: blocked read and epoll retained original descriptions across close/reuse OK','exec=2;')
foreach($marker in $markers) { if (!(($report -join "`n").Contains($marker))) { $report | Out-Host; throw "Missing $marker" } }
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
if ($CliOnly) { Write-Output 'PASS: native CLONE_FILES sharing and exec separation in CLI.'; exit 0 }
$package=Get-AppxPackage -Name cf54bea0-99ed-4294-8b71-0439d05fb5df
if (!$package) { throw 'Register the UWP app first.' }
$validationImage=Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home-validation.img"
$name='clone-files-'+[Guid]::NewGuid().ToString('N').Substring(0,8)
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name $name -ImagePath $validationImage -NoBuild | Out-Host
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command "exec /home/apps/$name/program" -ExpectedMarker $markers -LogName linux-clone-files-appcontainer
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $validationImage
Write-Output 'PASS: CLONE_FILES sharing, fork isolation, failed exec and exec table separation in CLI and UWP.'
exit 0
