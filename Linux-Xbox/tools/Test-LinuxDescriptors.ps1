param([switch]$NoBuild,[switch]$HostOnly)
$ErrorActionPreference = 'Stop'
$project = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco = [IO.Path]::GetFullPath((Join-Path $project '..\MoCoLinux'))
if(!$NoBuild){
 & (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host
 if ($LASTEXITCODE -ne 0) { throw 'Native kernel host build failed.' }
}
$source = Join-Path $moco 'src\colinux\os\uwp\user\programs\descriptor_test.c'
$artifact = & (Join-Path $PSScriptRoot 'Build-LinuxProgram.ps1') -Source $source -Name 'descriptor-test'
$image = Join-Path $moco ('.native-kernel\descriptors-' + [Guid]::NewGuid().ToString('N') + '.img')
Copy-Item -LiteralPath (Join-Path $project 'Assets\LinuxHomeSeed.img') -Destination $image
if($HostOnly){
 $probe=Join-Path $moco '.native-kernel/host/kernel_boot_probe.exe'
 & $probe install $image $artifact.ElfPath $artifact.ProfilePath 'descriptors'|Out-Host
 if($LASTEXITCODE){throw 'Disposable image preparation failed'}
 $commands=$image+'.txt';[IO.File]::WriteAllText($commands,"exec /home/apps/descriptors/program`n")
 $output=& $probe script $image $commands
 if($LASTEXITCODE){throw 'Host descriptor probe failed'}
}else{
 & (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name 'descriptors' -ImagePath $image -NoBuild | Out-Host
 $output = & (Join-Path $PSScriptRoot 'Run-LinuxScript.ps1') -Command 'exec /home/apps/descriptors/program' -ImagePath $image -NoBuild
}
$output | Set-Content -LiteralPath (Join-Path $project 'validation\linux-descriptors.log')
$text = $output -join "`n"
foreach ($marker in @('descriptors: shared offsets, append flags and dup replacement OK',
    'descriptors: stdin/stdout redirection and lowest-free open OK',
    'descriptors: exec CLOEXEC and inherited file offset OK','SCRIPT status=0; exit=0; exec=3;')) {
    if (-not $text.Contains($marker)) { throw "Missing result: $marker" }
}
if ($text.Contains('TEST FAIL')) { throw 'Linux descriptor regression failed.' }
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
if($HostOnly){
 [pscustomobject]@{Passed=$true;HostOnly=$true;Image=$image;HardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json|Set-Content (Join-Path $project 'validation/linux-descriptors-host-validation.json')
 Write-Output 'PASS: host-only descriptor duplication, redirection, flags, exhaustion and exec inheritance; no app activation or installation.';return
}
$package = Get-AppxPackage -Name 'cf54bea0-99ed-4294-8b71-0439d05fb5df'
if (-not $package) { throw 'Register Linux-Xbox to validate descriptors inside UWP.' }
$validationImage = Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home-validation.img"
$name = 'descriptors-' + [Guid]::NewGuid().ToString('N').Substring(0,8)
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name $name -ImagePath $validationImage -NoBuild | Out-Host
$started = Get-Date
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxSession.ps1') -ImportedProgram $name -ProgramKind descriptors | Tee-Object -Variable report
if ($LASTEXITCODE -ne 0) { throw 'UWP descriptor test failed.' }
$activation = $report | Select-String -Pattern 'diagnostic \(PID (\d+)\)' | Select-Object -First 1
if (-not $activation) { throw 'Missing owned application PID.' }
$applicationPid = [int]$activation.Matches[0].Groups[1].Value
$process = Get-Process -Id $applicationPid -ErrorAction Stop
if ($process.Path -ne (Join-Path $package.InstallLocation 'Linux-Xbox.exe') -or $process.StartTime -lt $started.AddSeconds(-1)) {
    throw 'Process ownership mismatch; leaving it untouched.'
}
Stop-Process -Id $applicationPid
Wait-Process -Id $applicationPid -Timeout 10 -ErrorAction SilentlyContinue
Copy-Item -LiteralPath (Join-Path $project 'validation\linux-session-appcontainer.log') -Destination (Join-Path $project 'validation\linux-descriptors-appcontainer.log')
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $validationImage
Write-Output 'PASS: real kernel descriptor duplication, redirection, flags, exhaustion and exec inheritance.'
