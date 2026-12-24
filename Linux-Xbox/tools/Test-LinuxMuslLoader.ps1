#requires -Version 7.0
param([switch]$CliOnly,[switch]$NoBuild,[switch]$NoBuildLibc,[ValidateSet('smoke','full','interpreter')][string[]]$Case=@('smoke','full','interpreter'))
$ErrorActionPreference='Stop'
if(!$CliOnly) { throw 'Use -CliOnly; no package registration or deployment.' }
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '..\MoCoLinux'))
if(!$NoBuild) { & (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host; if($LASTEXITCODE) { throw 'Host build failed' } }
$artifact=& (Join-Path $PSScriptRoot 'Build-LinuxMuslProgram.ps1') -NoBuildLibc:$NoBuildLibc
$image=Join-Path $moco ('.native-kernel\musl-loader-'+[guid]::NewGuid().ToString('N')+'.img')
Copy-Item (Join-Path $project 'Assets\LinuxHomeSeed.img') $image
foreach($item in @(@{Name='musl-loader';Elf=$artifact.ElfPath},@{Name='musl-needed';Elf=$artifact.Needed},@{Name='musl-late';Elf=$artifact.Plugin},@{Name='musl-broken';Elf=$artifact.Broken})) {
 & (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $item.Elf -Name $item.Name -ImagePath $image -NoBuild | Out-Host
}
$common=@(
 'cp /home/apps/musl-needed/program /home/apps/musl-loader/libneeded.so',
 'cp /home/apps/musl-needed/program.moco /home/apps/musl-loader/libneeded.so.moco',
 'cp /home/apps/musl-late/program /home/apps/musl-loader/liblate.so',
 'cp /home/apps/musl-late/program.moco /home/apps/musl-loader/liblate.so.moco',
 'cp /home/apps/musl-late/program /home/apps/musl-loader/librejected.so',
 'cp /home/apps/musl-late/program.moco /home/apps/musl-loader/librejected.so.moco',
 'cp /home/apps/musl-broken/program /home/apps/musl-loader/libbroken.so',
 'cp /home/apps/musl-broken/program.moco /home/apps/musl-loader/libbroken.so.moco'
)
$inputFile=[IO.Path]::GetTempFileName()
try {
 foreach($name in $Case) {
  $command=if($name -eq 'interpreter') { 'exec /lib/ld-musl-x86_64.so.1 /home/apps/musl-loader/program smoke' } else { 'exec /home/apps/musl-loader/program '+$(if($name -eq 'smoke'){'smoke'}else{''}) }
  $commands=$common+@($command)
  [IO.File]::WriteAllText($inputFile,($commands -join "`n")+"`n",[Text.UTF8Encoding]::new($false))
  $out=Join-Path $project "validation\linux-musl-loader-$name.log"; $err=Join-Path $project "validation\linux-musl-loader-$name-stderr.log"
  $probe=Join-Path $moco '.native-kernel\host\kernel_boot_probe.exe'
  $process=Start-Process $probe -ArgumentList @('script-musl',('"'+$image+'"'),('"'+$inputFile+'"'),('"'+$artifact.Interpreter+'"'),('"'+$artifact.Interpreter+'.moco"')) -WindowStyle Hidden -PassThru -RedirectStandardOutput $out -RedirectStandardError $err
  try { if(!$process.WaitForExit(60000)) { $process.Kill($true); $process.WaitForExit(); throw "Musl loader timeout: $name" }; $status=$process.ExitCode } finally { $process.Dispose() }
  $report=Get-Content $out -Raw
  $markers=@('musl-loader: actual musl startup, constructors and initial TLS OK','musl-loader: needed destructor OK','SCRIPT status=0; exit=0;','unmount=0; sync=0; flush=0;')
  if($name -eq 'full') { $markers+=@('late TLS/DTV for existing and new pthreads, alignment and isolation OK','dlopen/dlsym scopes, dladdr/phdr, dlclose retention and errors OK','dynamically mapped code/data/TLS survive fork banks OK','dlopen module syscall profile and GNU_RELRO fault handler OK','plugin destructor at process exit OK') }
  foreach($marker in $markers) { if($status -ne 0 -or !$report.Contains($marker)) { $report | Out-Host; throw "Musl loader $name failed: $marker, exit=$status" } }
  if($name -eq 'full' -and ($report -notmatch 'fs_repairs=(\d+);' -or [uint64]$Matches[1] -lt 16)) { throw 'Dynamic module FS recovery was not exercised' }
  if($name -eq 'full' -and !$report.Contains('unlink/recreate keeps original module inode and TLS identity OK')) { throw 'Module inode lifetime not tested' }
  Write-Output "PASS: musl loader $name"
 }
} finally { Remove-Item $inputFile -Force -ErrorAction SilentlyContinue }
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
Write-Output 'PASS: actual musl loader, dynamic TLS, dlopen/dlsym/dlclose; no package installation.'
