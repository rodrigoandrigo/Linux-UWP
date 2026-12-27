param([switch]$CliOnly,[switch]$NoBuild)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '..\MoCoLinux'))
if(!$NoBuild) {
& (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'Native kernel build failed.' }
}
$artifact=& (Join-Path $PSScriptRoot 'Build-LinuxProgram.ps1') -Source (Join-Path $moco 'src\colinux\os\uwp\user\programs\signal_suspend_test.c') -Name suspend -Libc
$image=Join-Path $moco ('.native-kernel\suspend-'+[Guid]::NewGuid().ToString('N')+'.img')
Copy-Item -LiteralPath (Join-Path $project 'Assets\LinuxHomeSeed.img') -Destination $image
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name suspend -ImagePath $image -NoBuild | Out-Host
$report=& (Join-Path $PSScriptRoot 'Run-LinuxScript.ps1') -Command 'exec /home/apps/suspend/program' -ImagePath $image -NoBuild |
    Tee-Object -FilePath (Join-Path $project 'validation\linux-suspend-cli.log')
$markers=@('suspend: pending and cross-process delivery, atomic mask, handler mask, restoration, pause and invalid arguments OK','exec=1;')
foreach($marker in $markers) { if (!(($report -join "`n").Contains($marker))) { $report | Out-Host; throw "Missing $marker" } }
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
if ($CliOnly) { Write-Output 'PASS: native sigsuspend and pause in CLI.'; exit 0 }
$package=Get-AppxPackage -Name cf54bea0-99ed-4294-8b71-0439d05fb5df
if (!$package) { throw 'Register the UWP app first.' }
$validationImage=Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home-validation.img"
$name='suspend-'+[Guid]::NewGuid().ToString('N').Substring(0,8)
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name $name -ImagePath $validationImage -NoBuild | Out-Host
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command "exec /home/apps/$name/program" -ExpectedMarker $markers -LogName linux-suspend-appcontainer
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $validationImage
Write-Output 'PASS: native sigsuspend and pause in CLI and UWP.'
exit 0
