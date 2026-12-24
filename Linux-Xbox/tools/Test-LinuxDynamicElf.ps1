#requires -Version 7.0
param([switch]$CliOnly,[switch]$NoBuild)
$ErrorActionPreference='Stop'
if(!$CliOnly) { throw 'Use -CliOnly; no package deployment is performed.' }
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '..\MoCoLinux'))
$programs=Join-Path $moco 'src\colinux\os\uwp\user\programs'
if(!$NoBuild) { & (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host; if($LASTEXITCODE) { throw 'Host build failed' } }
$dynamic=& (Join-Path $PSScriptRoot 'Build-LinuxDynamicProgram.ps1')
& (Join-Path $PSScriptRoot 'Test-LinuxDynamicModules.ps1') -ArtifactDirectory $dynamic.OutputDirectory | Out-Host
$launcher=& (Join-Path $PSScriptRoot 'Build-LinuxProgram.ps1') -Source (Join-Path $programs 'dynamic_launcher_test.c') -Name dyn-launcher -Libc
$image=Join-Path $moco ('.native-kernel\dynamic-'+[guid]::NewGuid().ToString('N')+'.img')
Copy-Item (Join-Path $project 'Assets\LinuxHomeSeed.img') $image
foreach($item in @(@{Name='dynamic'; Elf=$dynamic.ElfPath},@{Name='dyn-fixed'; Elf=$dynamic.Fixed},@{Name='dyn-leaf'; Elf=$dynamic.Leaf},@{Name='dyn-middle'; Elf=$dynamic.Middle},@{Name='dyn-launcher'; Elf=$launcher.ElfPath})) {
    & (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $item.Elf -Name $item.Name -ImagePath $image -NoBuild | Out-Host
}
$commands=@(
 'cp /home/apps/dyn-leaf/program /home/apps/dynamic/libleaf.so',
 'cp /home/apps/dyn-leaf/program.moco /home/apps/dynamic/libleaf.so.moco',
 'cp /home/apps/dyn-middle/program /home/apps/dynamic/libmiddle.so',
 'cp /home/apps/dyn-middle/program.moco /home/apps/dynamic/libmiddle.so.moco',
 'chmod 644 /home/apps/dynamic/libleaf.so',
 'chmod 644 /home/apps/dynamic/libmiddle.so',
 'exec /home/apps/dyn-launcher/program'
)
$inputFile=[IO.Path]::GetTempFileName()
try {
 [IO.File]::WriteAllText($inputFile,($commands -join "`n")+"`n",[Text.UTF8Encoding]::new($false))
 $log=Join-Path $project 'validation\linux-dynamic-elf.log'; $err=Join-Path $project 'validation\linux-dynamic-elf-stderr.log'
 $probe=Join-Path $moco '.native-kernel\host\kernel_boot_probe.exe'
 $process=Start-Process $probe -ArgumentList @('script',('"'+$image+'"'),('"'+$inputFile+'"')) -WindowStyle Hidden -PassThru -RedirectStandardOutput $log -RedirectStandardError $err
 try { if(!$process.WaitForExit(60000)) { $process.Kill($true); $process.WaitForExit(); throw 'Dynamic ELF timeout' }; $status=$process.ExitCode } finally { $process.Dispose() }
 $report=Get-Content $log -Raw
 foreach($marker in @('dynamic: DSO syscall profile OK','dynamic: PIE, needed graph','dynamic: GNU_RELRO CPU write protection OK','dynamic: app fini OK','dynamic: middle fini OK','dynamic: leaf fini OK','dynamic-launch: three dynamic execs','dynamic-launch: fixed ET_EXEC with dynamic dependencies OK','dynamic-launch: missing/mismatched module profiles preserve process and CLOEXEC OK','SCRIPT status=0; exit=0;','unmount=0; sync=0; flush=0;')) {
  if($status -or !$report.Contains($marker)) { $report | Out-Host; throw "Dynamic ELF validation failed: $marker (exit $status)" }
 }
 if(!$report.Contains('dynamic-launch: relative executable origin OK')) { throw 'Relative executable origin not tested' }
} finally { Remove-Item $inputFile -Force -ErrorAction SilentlyContinue }
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
Write-Output 'PASS: profiled dynamic ELF, PIE/DSO relocation, constructors/finalizers and exec/fork in CLI.'
