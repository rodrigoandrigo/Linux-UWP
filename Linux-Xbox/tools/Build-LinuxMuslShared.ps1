param([switch]$SkipStaticBuild)
$ErrorActionPreference='Stop'
$moco=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\MoCoLinux'))
if(!$SkipStaticBuild) { & (Join-Path $PSScriptRoot 'Build-LinuxLibc.ps1') | Out-Host }
$programs=Join-Path $moco 'src\colinux\os\uwp\user\programs'
$builtins=Join-Path $moco '.native-kernel\compiler-rt-19.1.7'
New-Item -ItemType Directory -Force $builtins | Out-Null
foreach($item in (Get-Content (Join-Path $programs 'compiler-rt.lock.json') -Raw | ConvertFrom-Json)) {
 $file=Join-Path $builtins $item.Name
 if(!(Test-Path $file)) {
  $base=if($item.Name -eq 'LICENSE.TXT') { 'https://raw.githubusercontent.com/llvm/llvm-project/llvmorg-19.1.7/compiler-rt/' } else { 'https://raw.githubusercontent.com/llvm/llvm-project/llvmorg-19.1.7/compiler-rt/lib/builtins/' }
  Invoke-WebRequest ($base+$item.Name) -OutFile $file
 }
 if((Get-FileHash $file -Algorithm SHA256).Hash -ne $item.Sha256) { throw "compiler-rt checksum mismatch: $($item.Name)" }
}
& C:\msys64\ucrt64\bin\python.exe (Join-Path $programs 'prepare_musl_loader.py') $moco | Out-Host
if($LASTEXITCODE) { throw 'musl loader source preparation failed' }
$env:MOCO_MUSL_ROOT=$moco
& C:\msys64\usr\bin\bash.exe (Join-Path $programs 'build_musl_shared.sh') | Out-Host
if($LASTEXITCODE) { throw 'Shared musl compilation failed' }
$prefix=Join-Path $moco '.native-kernel\musl-shared'
Copy-Item (Join-Path $moco '.native-kernel\musl-source\COPYRIGHT') $prefix
Copy-Item (Join-Path $builtins 'LICENSE.TXT') (Join-Path $prefix 'COMPILER-RT-LICENSE.TXT')
& (Join-Path $programs 'New-ExecProfile.ps1') -ElfPath (Join-Path $prefix 'lib\libc.so') | Out-Host
if($LASTEXITCODE) { throw 'Shared musl profile failed' }
[pscustomobject]@{Root=$prefix; Interpreter=(Join-Path $prefix 'lib\libc.so'); Headers=(Join-Path $moco '.native-kernel\musl-native\include')}
