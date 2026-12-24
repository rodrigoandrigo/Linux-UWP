#requires -Version 7.0
param([switch]$CliOnly,[switch]$NoBuild)
$ErrorActionPreference='Stop'
if(!$CliOnly) { throw 'Use -CliOnly; this test performs no package installation/registration.' }
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '..\MoCoLinux'))
New-Item -ItemType Directory -Force -Path (Join-Path $project 'validation') | Out-Null
if(!$NoBuild) {
    & (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host
    if($LASTEXITCODE -ne 0) { throw 'Native host build failed.' }
}
$artifact=& (Join-Path $PSScriptRoot 'Build-LinuxProgram.ps1') -Source (Join-Path $moco 'src\colinux\os\uwp\user\programs\file_mapping_test.c') -Name file-mappings -Libc
$image=Join-Path $moco ('.native-kernel\file-mappings-'+[guid]::NewGuid().ToString('N')+'.img')
Copy-Item -LiteralPath (Join-Path $project 'Assets\LinuxHomeSeed.img') -Destination $image
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name file-mappings -ImagePath $image -NoBuild | Out-Host
$probe=Join-Path $moco '.native-kernel\host\kernel_boot_probe.exe'
$inputFile=[IO.Path]::GetTempFileName()
try {
    foreach($case in @(
        @{Name='basic'; Args=''; Marker='append and partial unmap OK'},
        @{Name='verify'; Args='verify'; Marker='persisted data verified after kernel restart OK'},
        @{Name='truncate'; Args='truncate'; Marker='SIGBUS beyond EOF OK'},
        @{Name='lifetime'; Args='lifetime'; Marker='inode identity and mapping release OK'},
        @{Name='shm'; Args='shm'; Marker='POSIX shm independent opens/unlink OK'},
        @{Name='sharing'; Args='sharing'; Marker='offset-normalized shared futex OK'},
        @{Name='transfer'; Args='transfer'; Marker='SCM_RIGHTS preserves backing after sender close OK'},
        @{Name='eof'; Args='eof'; Marker='file-mmap: entering direct SIGBUS test'; GuestExit=135}
    )) {
        [IO.File]::WriteAllText($inputFile,('exec /home/apps/file-mappings/program '+$case.Args+"`n"),[Text.UTF8Encoding]::new($false))
        $out=Join-Path $project ('validation\linux-file-mappings-'+$case.Name+'.log')
        $err=Join-Path $project ('validation\linux-file-mappings-'+$case.Name+'-stderr.log')
        $process=Start-Process -FilePath $probe -ArgumentList @('script',('"'+$image+'"'),('"'+$inputFile+'"')) -WindowStyle Hidden -PassThru -RedirectStandardOutput $out -RedirectStandardError $err
        try {
            if(!$process.WaitForExit(60000)) { $process.Kill($true); $process.WaitForExit(); throw "File-mapping timeout: $($case.Name)" }
            $status=$process.ExitCode
        } finally { $process.Dispose() }
        $report=Get-Content -LiteralPath $out -Raw
        $guestExit=if($case.ContainsKey('GuestExit')) { $case.GuestExit } else { 0 }
        if($status -ne $guestExit -or !$report.Contains($case.Marker) -or !$report.Contains("SCRIPT status=0; exit=$guestExit;") -or !$report.Contains('unmount=0; sync=0; flush=0;') -or ($guestExit -eq 135 -and !$report.Contains('signal=7;'))) {
            $report | Out-Host; throw "File-mapping case failed: $($case.Name), exit=$status"
        }
        Write-Output "PASS: file mapping case $($case.Name)."
    }
} finally { Remove-Item -LiteralPath $inputFile -Force -ErrorAction SilentlyContinue }
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
Write-Output 'PASS: file-backed mappings, memfd and POSIX shm in CLI; no package installation.'
