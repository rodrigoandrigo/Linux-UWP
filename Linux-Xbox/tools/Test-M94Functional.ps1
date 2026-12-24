#requires -Version 7.0
param([switch]$NoBuild,[ValidateSet('All','Resume','Cancel')][string]$Case='All')
$ErrorActionPreference='Stop'
. "$PSScriptRoot/M92ContinuityReport.ps1"
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$evidence=Join-Path $project 'validation'
$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'))
if(!$NoBuild) {
 & "$PSScriptRoot/Build-LinuxCompositor.ps1" -NoBuildDependencies *> (Join-Path $evidence 'm9-4-frontend-build.log')
 & "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> (Join-Path $evidence 'm9-4-host-build.log');if($LASTEXITCODE){throw 'Host build failed'}
 & "$PSScriptRoot/Test-NativeHost.cmd" *> (Join-Path $evidence 'm9-4-components.log');if($LASTEXITCODE){throw 'Component tests failed'}
}
& C:/msys64/ucrt64/bin/python.exe "$PSScriptRoot/test_m94_contrast.py";if($LASTEXITCODE){throw 'Contrast validation failed'}
$backend=$env:MOCO_FORCE_SOFTWARE_TLS;$diagnostic=$env:MOCO_DIAGNOSTIC_LOG;$results=@()
try {
 $env:MOCO_FORCE_SOFTWARE_TLS='1'
 foreach($kind in $(if($Case -eq 'All'){@('Resume','Cancel')}else{@($Case)})) {
  $work=Join-Path $evidence ('m9-4-'+$kind.ToLower()+'-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
  $frame=Join-Path $work 'desktop.bgra';$env:MOCO_DIAGNOSTIC_LOG=Join-Path $work 'linux-runtime.jsonl'
  $mode=if($kind -eq 'Cancel'){'desktop-cancel'}else{'desktop-functional'}
  $loader=Join-Path $moco '.native-kernel/musl-shared/lib/libc.so'
  $arguments=@($mode,(Join-Path $work 'session.img'),$loader,($loader+'.moco'),(Join-Path $project 'Assets/LinuxGraphics'),$frame,(Join-Path $project 'Assets/LinuxUserspace/busybox.elf'),(Join-Path $project 'Assets/LinuxHomeSeed.img'))|ForEach-Object {'"'+$_+'"'}
  $probe=Join-Path $moco '.native-kernel/host/kernel_boot_probe.exe'
  $p=Start-Process $probe -ArgumentList $arguments -WindowStyle Hidden -PassThru -RedirectStandardOutput (Join-Path $work 'desktop.log') -RedirectStandardError (Join-Path $work 'stderr.log')
  try {if(!$p.WaitForExit(120000)){$p.Kill($true);$p.WaitForExit();throw "M9.4 $kind timeout"};$status=$p.ExitCode}finally{$p.Dispose()}
  $text=Get-Content (Join-Path $work 'desktop.log') -Raw
  if($status -or !$text.Contains('DESKTOP status=0; exit=0; stage=10; capture=1;')) {Get-Content (Join-Path $work 'desktop.log') -Tail 45|Out-Host;throw "M9.4 $kind failed"}
  $report=Get-Content ($frame+'.acceptance.json') -Raw|ConvertFrom-Json
  foreach($field in @('enabled','consoleUtf8','openDesktop','ptyUtf8','mouseFocus')) {if(!$report.functional.$field){throw "Missing functional evidence: $field"}}
  $records=@(Get-Content $env:MOCO_DIAGNOSTIC_LOG|ForEach-Object {$_|ConvertFrom-Json})
  foreach($marker in @('M9.4 console UTF-8 and Abrir desktop route PASS','M9.4 mouse/focus inside, background, host loss, drag and modifier release PASS')) {if(!@($records|Where-Object message -CEQ $marker).Count){throw "Missing evidence: $marker"}}
  if($kind -eq 'Cancel') {
   if($report.phase -cne 'cancelled' -or !$report.complete -or $report.passed -or $report.hardwarePassed -or !$report.functional.cancelled -or $report.suspendHooks -or $report.resumeHooks -or !$text.Contains('M9 boots=1; pauses=0; resumes=0; error=0')){throw 'Cancellation incorrectly approved suspension or lost session'}
   if(!@($records|Where-Object message -CEQ 'M9.4 cancelled wait; guest input usable; no suspend approval PASS').Count){throw 'Cancelled session did not accept input'}
  }else {
   $null=Assert-M92ContinuityReport (Get-Content ($frame+'.continuity.json') -Raw|ConvertFrom-Json) $report 'host-component-validation' -Script
   if($report.functional.cancelled){throw 'Passed session marked cancelled'}
  }
  & C:/msys64/ucrt64/bin/python.exe "$PSScriptRoot/test_m93_unicode.py" $work;if($LASTEXITCODE){throw 'Portuguese glyph pixels failed'}
  & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath (Join-Path $work 'session.img')|Out-Host
  $manifest=Get-Content (Join-Path $work 'collection/collection.json') -Raw|ConvertFrom-Json
  if(!$manifest.complete){throw 'Functional evidence collection incomplete'}
  $results+=[pscustomobject]@{Case=$kind;Work=$work;Functional=$report.functional;Passed=$report.passed;Cancelled=$report.functional.cancelled;CollectionFiles=$manifest.files.Count;HardwareExecuted=$false;PackageInstalled=$false;CertificateImported=$false}
 }
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$backend;$env:MOCO_DIAGNOSTIC_LOG=$diagnostic}
$results|ConvertTo-Json -Depth 8|Set-Content (Join-Path $evidence ('m9-4-'+$Case.ToLower()+'-validation.json'))
Write-Output 'PASS: M9.4 functional stages, console/desktop routes, UTF-8, mouse/focus, readable contrast and requested lifecycle/cancellation cases. No installation.'
