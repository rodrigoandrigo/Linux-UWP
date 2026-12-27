#requires -Version 7.0
param([switch]$CliOnly, [switch]$NoBuild,[switch]$NoBuildLibc)
$ErrorActionPreference='Stop'
if (!$CliOnly) { throw 'This milestone is validated with -CliOnly; no package installation or registration is performed.' }
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '..\MoCoLinux'))
New-Item -ItemType Directory -Force -Path (Join-Path $project 'validation') | Out-Null
if(!$NoBuildLibc){
 & (Join-Path $PSScriptRoot 'Build-LinuxLibc.ps1') | Out-Host
 if ($LASTEXITCODE -ne 0) { throw 'Thread-aware musl source build failed.' }
}
if (!$NoBuild) {
    & (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host
    if ($LASTEXITCODE -ne 0) { throw 'Native host build failed.' }
}
$artifact=& (Join-Path $PSScriptRoot 'Build-LinuxProgram.ps1') -Source (Join-Path $moco 'src\colinux\os\uwp\user\programs\thread_test.c') -Name threads -Libc
$image=Join-Path $moco ('.native-kernel\threads-'+[Guid]::NewGuid().ToString('N')+'.img')
Copy-Item -LiteralPath (Join-Path $project 'Assets\LinuxHomeSeed.img') -Destination $image
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -Name threads -ImagePath $image -NoBuild | Out-Host
$probe=Join-Path $moco '.native-kernel\host\kernel_boot_probe.exe'
$inputFile=[IO.Path]::GetTempFileName()
try {
    foreach($case in @(
        @{Name='basic'; Args=''; Exit=0; Marker='threads: fork after last join preserves process isolation and wait OK'},
        @{Name='leader'; Args='leader-exit'; Exit=0; Marker='threads: initial thread exited, remaining thread completed'},
        @{Name='group'; Args='exit-group'; Exit=29; Marker='threads: exit_group requested'},
        @{Name='guard'; Args='guard'; Exit=139; Marker='signal=11;'},
        @{Name='signal'; Args='signal-group'; Exit=143; Marker='signal=15;'},
        @{Name='pending'; Args='pending'; Exit=0; Marker='threads: process pending signal consumed by the unblocking thread OK'}
    )) {
        [IO.File]::WriteAllText($inputFile,('exec /home/apps/threads/program '+$case.Args+"`n"),[Text.UTF8Encoding]::new($false))
        $stdout=Join-Path $project ('validation\linux-threads-'+$case.Name+'-stdout.log')
        $stderr=Join-Path $project ('validation\linux-threads-'+$case.Name+'-stderr.log')
        $process=Start-Process -FilePath $probe -ArgumentList @('script',('"'+$image+'"'),('"'+$inputFile+'"')) -WindowStyle Hidden -PassThru -RedirectStandardOutput $stdout -RedirectStandardError $stderr
        $peakWorkingSet=0L; $peakPrivateBytes=0L; $deadline=(Get-Date).AddSeconds(60)
        try {
            while(!$process.WaitForExit(20)) {
                try {
                    $process.Refresh()
                    $peakWorkingSet=[Math]::Max($peakWorkingSet,$process.PeakWorkingSet64)
                    $peakPrivateBytes=[Math]::Max($peakPrivateBytes,$process.PrivateMemorySize64)
                } catch [InvalidOperationException] { } # Child can exit between samples.
                if((Get-Date) -gt $deadline) { $process.Kill($true); $process.WaitForExit(); throw "Thread case timed out: $($case.Name)" }
            }
            $status=$process.ExitCode
        } finally { $process.Dispose() }
        $report=@(Get-Content -LiteralPath $stdout)
        $report+="MEMORY sampled_peak_working_set_bytes=$peakWorkingSet; sampled_peak_private_bytes=$peakPrivateBytes"
        $report | Set-Content -LiteralPath (Join-Path $project ('validation\linux-threads-'+$case.Name+'.log'))
        $text=$report -join "`n"
        if($status -ne $case.Exit -or !$text.Contains($case.Marker) -or !$text.Contains("SCRIPT status=0; exit=$($case.Exit);") -or
            !$text.Contains('unmount=0; sync=0; flush=0;')) { $report | Out-Host; throw "Thread case failed: $($case.Name), exit=$status" }
        if($case.Name -eq 'basic') {
            foreach($marker in @('private mmap, protections, TIDs, TLS, signals, mutex, condition and timed wait OK','128 create/join cycles','failure rollback and recovery OK','destination wake OK')) {
                if(!$text.Contains($marker)) { throw "Missing thread marker: $marker" }
            }
            $copies=[regex]::Match($text,'vm_copy_bytes=(\d+)'); $peak=[regex]::Match($text,'vm_peak_snapshot_bytes=(\d+)')
            if(!$copies.Success -or !$peak.Success -or [uint64]$copies.Groups[1].Value -eq 0 -or [uint64]$peak.Groups[1].Value -gt 16MB) { throw 'Missing or excessive VM snapshot accounting.' }
        }
        Write-Output "PASS: Linux pthread case $($case.Name)."
    }
} finally { Remove-Item -LiteralPath $inputFile -Force -ErrorAction SilentlyContinue }
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
Write-Output 'PASS: shared-VM Linux threads, real musl pthread_create/join and clean kernel/disk shutdown in CLI.'
