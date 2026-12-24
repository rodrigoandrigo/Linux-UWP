#requires -Version 7.0
param([switch]$NoBuild,[switch]$NoBuildAssets)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'))
if(!$NoBuildAssets) { & "$PSScriptRoot/Build-M7Assets.ps1" | Out-Host }
if(!$NoBuild) {
 & (Join-Path $moco 'src/colinux/os/uwp/kernel/build-host.cmd') | Out-Host
 if($LASTEXITCODE) {throw 'M7 host build failed'}
 & "$PSScriptRoot/Test-NativeHost.cmd" | Out-Host
 if($LASTEXITCODE) {throw 'M7 native component tests failed'}
}
$work=Join-Path $project ('validation/m7-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force $work | Out-Null
$probe=Join-Path $moco '.native-kernel/host/kernel_boot_probe.exe'
$interpreter=Join-Path $moco '.native-kernel/musl-shared/lib/libc.so'
$original=Join-Path $project 'Assets/LinuxM7'
$results=@()
foreach($case in @('positive','invalid-profile','unsupported-fs','missing-needed')) {
 $assets=Join-Path $work $case;New-Item -ItemType Directory -Force $assets | Out-Null
 Copy-Item "$original/*" $assets
 $disk=Join-Path $assets 'scratch.img';Copy-Item (Join-Path $project 'Assets/LinuxHomeSeed.img') $disk
 if($case -eq 'invalid-profile') {
  $path=Join-Path $assets 'liblate.so.moco';$bytes=[IO.File]::ReadAllBytes($path);$bytes[24]=$bytes[24] -bxor 1;[IO.File]::WriteAllBytes($path,$bytes)
 }
 if($case -eq 'unsupported-fs') {
  $path=Join-Path $assets 'm7-static.elf';$bytes=[IO.File]::ReadAllBytes($path);$profile=[IO.File]::ReadAllBytes($path+'.moco')
  $tag=[uint64]::Parse('8000000000000000',[Globalization.NumberStyles]::HexNumber);$site=$null
  $count=[BitConverter]::ToUInt64($profile,16)
  for($i=0;$i -lt $count;++$i) {$entry=[BitConverter]::ToUInt64($profile,64+8*$i);if($entry -band $tag) {$site=$entry -band 0x7fffffffffffffff;break}}
  if($null -eq $site) {throw 'No FS fixture site'}
  $offset=$null;$phoff=[BitConverter]::ToUInt64($bytes,32);$phnum=[BitConverter]::ToUInt16($bytes,56)
  for($i=0;$i -lt $phnum;++$i) {$p=[int]($phoff+56*$i);if([BitConverter]::ToUInt32($bytes,$p) -ne 1) {continue};$va=[BitConverter]::ToUInt64($bytes,$p+16);$size=[BitConverter]::ToUInt64($bytes,$p+32);if($site -ge $va -and $site-$va -lt $size) {$offset=[BitConverter]::ToUInt64($bytes,$p+8)+$site-$va;break}}
  if($null -eq $offset) {throw 'No FS fixture segment'}
  # Deliberately unsupported FS-prefixed UD2, with a valid ELF/profile digest.
  $bytes[$offset]=0x64;$bytes[$offset+1]=0x0f;$bytes[$offset+2]=0x0b
  [Array]::Copy([Security.Cryptography.SHA256]::HashData($bytes),0,$profile,24,32)
  [IO.File]::WriteAllBytes($path,$bytes);[IO.File]::WriteAllBytes($path+'.moco',$profile)
 }
 if($case -eq 'missing-needed') {
  $path=Join-Path $assets 'program.elf';$bytes=[IO.File]::ReadAllBytes($path)
  # Equal-length DT_NEEDED substitution followed by a fresh, valid profile.
  $text=[Text.Encoding]::Latin1.GetString($bytes);if(!$text.Contains('libneeded.so')) {throw 'Missing fixture DT_NEEDED'}
  [IO.File]::WriteAllBytes($path,[Text.Encoding]::Latin1.GetBytes($text.Replace('libneeded.so','libabsent.so')))
  & (Join-Path $moco 'src/colinux/os/uwp/user/programs/New-ExecProfile.ps1') -ElfPath $path | Out-Host
 }
 $report=Join-Path $assets 'm7-probe.json';$out=Join-Path $assets 'stdout.log';$err=Join-Path $assets 'stderr.log'
 $previousLog=$env:MOCO_DIAGNOSTIC_LOG;$env:MOCO_DIAGNOSTIC_LOG=Join-Path $assets 'linux-runtime.jsonl'
 try {
  $process=Start-Process $probe -ArgumentList @('m7',('"'+$disk+'"'),('"'+$assets+'"'),('"'+$interpreter+'"'),('"'+$report+'"')) -WindowStyle Hidden -PassThru -RedirectStandardOutput $out -RedirectStandardError $err
  try {if(!$process.WaitForExit(60000)) {$process.Kill($true);$process.WaitForExit();throw "M7 timeout: $case"};$status=$process.ExitCode} finally {$process.Dispose()}
 } finally {if($null -eq $previousLog) {Remove-Item Env:MOCO_DIAGNOSTIC_LOG -ErrorAction SilentlyContinue} else {$env:MOCO_DIAGNOSTIC_LOG=$previousLog}}
 if(!(Test-Path $report)) {throw "Missing report: $case"}
 $r=Get-Content $report -Raw | ConvertFrom-Json
 if(!$r.complete -or !$r.gsUnchanged -or !$r.logCallbacks -or $r.logErrors) {throw "M7 host state or diagnostics failed: $case"}
 if($r.tlsBackend -ne 'software' -and (!$r.fsEffective -or !$r.fsRestored -or $r.fsBefore -ne $r.fsAfter)) {throw 'Native FS restoration failed'}
 if($case -eq 'positive') {
  & "$PSScriptRoot/Test-M7Report.ps1" -ReportPath $report | Out-Host
  $rejected=$false;try { & "$PSScriptRoot/Test-M7Report.ps1" -ReportPath $report -RequireXbox | Out-Null } catch {$rejected=$true}
  if(!$rejected) {throw 'Host results accepted as Xbox evidence'}
  # A reporting-policy test only: changing OS metadata never enables CPU execution.
  if($r.probeVersion -ne 'M7.1' -or $r.cpuid.leaf0.Count -ne 4 -or $r.cpuid.leaf1.Count -ne 4 -or $r.cpuid.leaf7Subleaf0.Count -ne 4) {throw 'M7.1 raw CPUID metadata missing'}
  $r.osReportedFs=$false;$r.cpuSupportedFs=$false;$r.cpuid.leaf7Subleaf0[1]=$r.cpuid.leaf7Subleaf0[1] -band 0xfffffffe
  if($r.tlsBackend -eq 'software') {$r.fsEffective=$false;$r.fsRestored=$false;$r.fsException=3221225501}
  $policy=Join-Path $assets 'os-flag-false-policy.json'
  $r | ConvertTo-Json -Depth 5 | Set-Content $policy
  & "$PSScriptRoot/Test-M7Report.ps1" -ReportPath $policy | Out-Host
  if($status -or !$r.passed -or $r.hardwarePassed -or !$r.kernelExecuted -or ($r.tlsBackend -ne 'software' -and $r.fsRepairs -lt 16)) {Get-Content $out -Tail 30 | Out-Host;throw 'M7 positive failed'}
  foreach($stage in $r.stages.PSObject.Properties) {if($stage.Value -ne 'pass') {throw "M7 stage failed: $($stage.Name)"}}
  & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $disk | Out-Host
 } elseif($case -eq 'invalid-profile' -or $case -eq 'unsupported-fs') {
  if($case -eq 'unsupported-fs' -and !$r.error.Contains('-95')) {throw 'Unsupported FS instruction did not fail closed'}
  if(!$status -or $r.passed -or $r.assetsLoaded -or $r.kernelExecuted) {throw 'Invalid profile was not rejected before boot'}
  foreach($stage in $r.stages.PSObject.Properties) {if($stage.Value -ne 'not-run') {throw 'Rejected asset produced executed stage'}}
 } else {
  if(!$status -or $r.passed -or !$r.kernelExecuted -or $r.stages.static_tls -ne 'pass' -or $r.stages.pthreads -ne 'pass' -or $r.stages.musl_loader -ne 'fail' -or $r.stages.dynamic_tls -ne 'not-run' -or $r.stages.dlopen_dlclose -ne 'not-run') {Get-Content $report | Out-Host;throw 'Failed loader produced incorrect stage accounting'}
 }
 if($case -ne 'positive') {
  $rejected=$false;try { & "$PSScriptRoot/Test-M7Report.ps1" -ReportPath $report | Out-Null } catch {$rejected=$true}
  if(!$rejected) {throw 'Failed report accepted as PASS'}
 }
 $records=@(Get-Content (Join-Path $assets 'linux-runtime.jsonl') | ForEach-Object {$_ | ConvertFrom-Json})
 if(!$records.Count) {throw 'No correlated callback/file diagnostics'}
 if(@($records | Where-Object request -ne 'host-component-validation').Count -or !@($records | Where-Object channel -eq 'm7').Count) {throw 'M7 log correlation/channel failed'}
 $results+=@{case=$case;exit=$status;report=$report;passed=$true}
 Write-Output "PASS: M7 $case"
}
$results | ConvertTo-Json -Depth 5 | Set-Content (Join-Path $project 'validation/m7-validation.json')
Write-Output "PASS: M7 shared controller, real musl/TLS/pthreads and negative cases; artifacts in $work; no package installation."
