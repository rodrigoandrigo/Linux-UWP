#requires -Version 7.0
param([switch]$Software)
$ErrorActionPreference='Stop'
$p=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$m=[IO.Path]::GetFullPath("$p/../MoCoLinux");$work="$p/validation/m363-acceptance-$([guid]::NewGuid().ToString('N'))"
New-Item -ItemType Directory $work|Out-Null
$a=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$m/src/colinux/os/uwp/user/programs/m363_parallel_acceptance.c" -Name m363 -Libc -OutputDirectory "$work/program"
$image="$work/home.img";Copy-Item "$p/Assets/LinuxHomeSeed.img" $image
$probe="$m/.native-kernel/host/kernel_boot_probe.exe"
& $probe install $image $a.ElfPath $a.ProfilePath m363 *> "$work/install.log"
if($LASTEXITCODE){throw 'Fixture install into disposable image failed'}
[IO.File]::WriteAllText("$work/commands.txt","exec /home/apps/m363/program`n")
$savedLog=$env:MOCO_DIAGNOSTIC_LOG;$savedTls=$env:MOCO_FORCE_SOFTWARE_TLS;$env:MOCO_DIAGNOSTIC_LOG="$work/runtime.jsonl";if($Software){$env:MOCO_FORCE_SOFTWARE_TLS='1'}
$process=Start-Process $probe -ArgumentList @('script-busybox',$image,"$work/commands.txt","$p/Assets/LinuxUserspace/busybox.elf"|ForEach-Object{'"'+$_+'"'}) -WindowStyle Hidden -PassThru -RedirectStandardOutput "$work/run.log" -RedirectStandardError "$work/run.stderr"
try{if(!$process.WaitForExit(60000)){$process.Kill($true);$process.WaitForExit();throw 'Parallel rendezvous timed out'};$code=$process.ExitCode}finally{$process.Dispose();$env:MOCO_DIAGNOSTIC_LOG=$savedLog;$env:MOCO_FORCE_SOFTWARE_TLS=$savedTls}
$text=Get-Content "$work/run.log" -Raw;$passed=$code -eq 0 -and $text.Contains('passed=1') -and $text.Contains('SCRIPT status=0; exit=0;')
$records=@(Get-Content "$work/runtime.jsonl"|ForEach-Object{$_|ConvertFrom-Json});$workers=@($records|Where-Object{$_.message -match 'pool_worker host_tid=(\d+)'}|ForEach-Object{[regex]::Match($_.message,'host_tid=(\d+)').Groups[1].Value}|Sort-Object -Unique)
$passed=$passed -and $workers.Count -eq 2 -and @($records|Where-Object{$_.message -eq 'parallel_pair=2; same_vm=1'}).Count -gt 0
if($Software){$passed=$passed -and @($records|Where-Object{$_.message -match 'native_fs=0; software_tls=[1-9]\d*'}).Count -gt 0}
[pscustomobject]@{Milestone='M36.4';ProbeSha256=(Get-FileHash $probe).Hash;FixtureSourceSha256=(Get-FileHash "$m/src/colinux/os/uwp/user/programs/m363_parallel_acceptance.c").Hash;Software=[bool]$Software;RuntimeLog="$work/runtime.jsonl";Passed=$passed;ExitCode=$code;Log="$work/run.log";Requires='two native Linux tasks progress without cooperative syscall/yield inside rendezvous';Caveat='bounded rendezvous is a necessary concurrency check, not a complete memory/service race validation';PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json|Set-Content "$p/validation/$(if($Software){'pool-software-acceptance.json'}else{'pool-native-acceptance.json'})"
Get-Content "$work/run.log" -Tail 4|Out-Host
if(!$passed){throw 'M36.4 acceptance failed; concurrent Linux execution has not been demonstrated'}
