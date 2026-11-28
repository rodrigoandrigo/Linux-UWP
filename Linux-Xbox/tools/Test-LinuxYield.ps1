$ErrorActionPreference = 'Stop'
$project = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco = [IO.Path]::GetFullPath((Join-Path $project '..\..\MoCoLinux'))
& (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'Native kernel host build failed.' }
$artifact = & (Join-Path $PSScriptRoot 'Build-LinuxProgram.ps1') -Source (Join-Path $moco 'src\colinux\os\uwp\user\programs\yield_test.c') -Name yield-test -Libc
$image = Join-Path $moco ('.native-kernel\yield-' + [Guid]::NewGuid().ToString('N') + '.img')
Copy-Item -LiteralPath (Join-Path $project 'Assets\LinuxHomeSeed.img') -Destination $image
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name yield -ImagePath $image -NoBuild | Out-Host
$output = & (Join-Path $PSScriptRoot 'Run-LinuxScript.ps1') -Command 'exec /home/apps/yield/program' -ImagePath $image -NoBuild
$output | Set-Content -LiteralPath (Join-Path $project 'validation\linux-yield.log')
$marker = 'yield: native CPU continuation, nested stack, heap, TLS and signal handler OK'
$text = $output -join "`n"
if (!$text.Contains($marker) -or !$text.Contains('SCRIPT status=0; exit=0;') -or !$text.Contains('resumes=146; yields=146')) { throw 'CLI native continuation failed.' }
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
$package = Get-AppxPackage -Name 'cf54bea0-99ed-4294-8b71-0439d05fb5df'
if (!$package) { throw 'Register the UWP app first.' }
$validationImage = Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home-validation.img"
$name = 'yield-' + [Guid]::NewGuid().ToString('N').Substring(0,8)
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name $name -ImagePath $validationImage -NoBuild | Out-Host
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command "exec /home/apps/$name/program" -ExpectedMarker @($marker,'; yields=146') -LogName linux-yield-appcontainer
if ($LASTEXITCODE -ne 0) { throw 'UWP native continuation failed.' }
$nativeReport=Get-Content -LiteralPath (Join-Path $project 'validation\linux-yield-appcontainer.log') -Raw
if ($nativeReport -notmatch 'resumes=(\d+); yields=146' -or [uint64]$Matches[1] -lt 146) { throw 'Missing successful UWP CPU continuations.' }
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $validationImage
Write-Output 'PASS: native cooperative CPU continuation in CLI and UWP.'
