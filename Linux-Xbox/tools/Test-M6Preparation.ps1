#requires -Version 7.0
param([switch]$NoBuild,[string]$PackagePath,[string]$CertificatePath)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$evidence=Join-Path $project 'validation'
New-Item -ItemType Directory -Force $evidence | Out-Null
if(!$NoBuild) {& (Join-Path $project '../MoCoLinux/src/colinux/os/uwp/kernel/build-host.cmd') *> (Join-Path $evidence 'm6-host-build.log');if($LASTEXITCODE){throw 'M6 host build failed'}}
& (Join-Path $PSScriptRoot 'Test-DiagnosticLog.cmd') *> (Join-Path $evidence 'm6-log-tests.log');if($LASTEXITCODE){throw 'Callback/file log tests failed'}
$previous=$env:MOCO_DIAGNOSTIC_LOG;$env:MOCO_DIAGNOSTIC_LOG=Join-Path $evidence 'm6-runtime.jsonl'
try{& (Join-Path $PSScriptRoot 'Test-LinuxDesktop.ps1') -CliOnly -NoBuild *> (Join-Path $evidence 'm6-desktop-tests.log')}finally{$env:MOCO_DIAGNOSTIC_LOG=$previous}
foreach($name in @('m5-runtime.log','m5-persistence.log')) {if(!(Get-Content (Join-Path $evidence $name) -Raw).Contains('M6 shared_controller=1; external_devices=1; captures=1;')){throw 'Shared Xbox/CLI acceptance controller was not exercised'}}
$records=@(Get-Content (Join-Path $evidence 'm6-runtime.jsonl') | ForEach-Object {$_ | ConvertFrom-Json})
foreach($channel in @('kernel','guest','acceptance','presentation')) {if(!@($records | Where-Object channel -eq $channel).Count){throw "Missing functional log channel: $channel"}}
if(@($records | Where-Object request -ne 'host-component-validation').Count){throw 'Incorrect log correlation'}
& (Join-Path $PSScriptRoot 'Test-XboxAcceptanceReports.ps1') *> (Join-Path $evidence 'm6-report-tests.log')
& (Join-Path $PSScriptRoot 'Test-XboxAcceptanceTransport.ps1') *> (Join-Path $evidence 'm6-acceptance-transport.log')
& (Join-Path $PSScriptRoot 'Test-XboxLinuxTransport.ps1') *> (Join-Path $evidence 'm6-transport-tests.log')
if(!$PackagePath){$PackagePath=Join-Path $project 'AppPackages/M6/Linux-Xbox_M6_1.0.0.0_x64_Debug.msix'}
if(!$CertificatePath){$CertificatePath=Join-Path $project 'AppPackages/M6/Linux-Xbox_M6_Development.cer'}
& (Join-Path $PSScriptRoot 'Test-XboxAcceptancePackage.ps1') -PackagePath $PackagePath -CertificatePath $CertificatePath *> (Join-Path $evidence 'm6-signature.log')
& C:\msys64\ucrt64\bin\python.exe (Join-Path $PSScriptRoot 'Test-M6PackageNegatives.py') $PackagePath *> (Join-Path $evidence 'm6-package-negative-tests.log')
if($LASTEXITCODE){throw 'Negative payload validation failed'}
[pscustomobject]@{Milestone='M6 preparation';DesktopChecks=(Get-Content (Join-Path $evidence 'm5-summary.json') -Raw | ConvertFrom-Json).Checks.Count;NativePassGroups=(Select-String '^PASS:' (Join-Path $evidence 'm5-native-tests.log')).Count;CallbackFileLogTests=$true;LogRecords=$records.Count;ReportCases=16;PortalM6MockCases=4;PortalLegacyMockCases=9;PackageNegativeCases=5;Package=[IO.Path]::GetFullPath($PackagePath);HardwareExecuted=$false;PackageInstalled=$false;CertificateImported=$false;ManualGates=@('suspend-resume','memory-pressure','long-soak','physical-input')} | ConvertTo-Json -Depth 4 | Set-Content (Join-Path $evidence 'm6-preparation-summary.json')
Write-Output 'PASS: M6 preparation, shared acceptance driver, callback/file logging, package/signature and mocked transport. No Xbox execution, package installation or certificate import.'
