param([switch]$CliOnly,[switch]$NoBuild)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '..\MoCoLinux'))
if(!$NoBuild) {
& (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'Native kernel build failed.' }
}
$artifact=& (Join-Path $PSScriptRoot 'Build-LinuxProgram.ps1') -Source (Join-Path $moco 'src\colinux\os\uwp\user\programs\cross_signal_test.c') -Name cross-signals -Libc
$image=Join-Path $moco ('.native-kernel\cross-signals-'+[Guid]::NewGuid().ToString('N')+'.img')
Copy-Item -LiteralPath (Join-Path $project 'Assets\LinuxHomeSeed.img') -Destination $image
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name cross-signals -ImagePath $image -NoBuild | Out-Host
$report=& (Join-Path $PSScriptRoot 'Run-LinuxScript.ps1') -Command 'exec /home/apps/cross-signals/program' -ImagePath $image -NoBuild |
    Tee-Object -FilePath (Join-Path $project 'validation\linux-cross-signals-cli.log')
$markers=@('cross-signals: native cross-PID kill/tkill/tgkill, masked delivery, zombie probes and fatal blocked I/O cancellation OK','exec=1;')
foreach($marker in $markers) { if (!(($report -join "`n").Contains($marker))) { $report | Out-Host; throw "Missing $marker" } }
$inputFile=[IO.Path]::GetTempFileName()
try {
    [IO.File]::WriteAllText($inputFile,"exec /home/apps/cross-signals/program --root-block`n",[Text.UTF8Encoding]::new($false))
    $rootReport=& (Join-Path $moco '.native-kernel\host\kernel_boot_probe.exe') script $image $inputFile
    $rootExit=$LASTEXITCODE
    $rootReport | Set-Content (Join-Path $project 'validation\linux-cross-signals-root-cli.log')
    $rootText=$rootReport -join "`n"
    if($rootExit -ne 143 -or !$rootText.Contains('cross-signals: root waiting for child termination signal') -or
        $rootText -notmatch 'SCRIPT status=0; exit=143; exec=1; mount=0; unmount=0; sync=0; flush=0; signal=15;') {
        $rootReport | Out-Host; throw 'Root blocked-I/O termination or clean kernel shutdown failed.'
    }
} finally { Remove-Item -LiteralPath $inputFile -Force }
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
if ($CliOnly) { Write-Output 'PASS: native cross-process signals and fatal I/O cancellation in CLI.'; exit 0 }
$package=Get-AppxPackage -Name cf54bea0-99ed-4294-8b71-0439d05fb5df
if (!$package) { throw 'Register the UWP app first.' }
$validationImage=Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home-validation.img"
$name='cross-signals-'+[Guid]::NewGuid().ToString('N').Substring(0,8)
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name $name -ImagePath $validationImage -NoBuild | Out-Host
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command "exec /home/apps/$name/program" -ExpectedMarker $markers -LogName linux-cross-signals-appcontainer
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command "exec /home/apps/$name/program --root-block" -ExpectedExitCode 143 `
    -ExpectedMarker @('cross-signals: root waiting for child termination signal','; signal=15;') -LogName linux-cross-signals-root-appcontainer
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $validationImage
Write-Output 'PASS: native cross-process signals, masked delivery, zombie probes and fatal I/O cancellation in CLI and UWP.'
exit 0
