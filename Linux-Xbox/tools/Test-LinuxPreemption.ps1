#requires -Version 7.0
param([switch]$NoBuild,[switch]$Dynamic,[switch]$Software)
$ErrorActionPreference='Stop'
$p=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$m=[IO.Path]::GetFullPath("$p/../MoCoLinux");$work="$p/validation/preemption-$([guid]::NewGuid().ToString('N'))"
New-Item -ItemType Directory $work|Out-Null
if(!$NoBuild){& "$m/src/colinux/os/uwp/kernel/build-host.cmd" *> "$work/build.log";if($LASTEXITCODE){throw 'Host build failed'}}
$source="$m/src/colinux/os/uwp/user/programs/preemption_test.c"
if($Dynamic){
 $a=& "$PSScriptRoot/Build-LinuxMuslProgram.ps1" -NoBuildLibc -MainSource $source -OutputDirectory "$work/program";$profile=$a.ElfPath+'.moco'
 & 'C:/Program Files/LLVM/bin/clang.exe' --target=x86_64-linux-gnu -nostdlib -shared -fuse-ld=lld -O2 -fPIC -mno-red-zone -fno-stack-protector '-Wl,--build-id=none' '-Wl,-z,max-page-size=4096' "$m/src/colinux/os/uwp/user/programs/preemption_module.c" -o "$work/program/libspin.so"
 if($LASTEXITCODE){throw 'Preemption DSO build failed'}
 & "$m/src/colinux/os/uwp/user/programs/New-ExecProfile.ps1" -ElfPath "$work/program/libspin.so"|Out-Host
}
else{$a=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source $source -Name preemption -Libc -OutputDirectory "$work/program";$profile=$a.ProfilePath}
$image="$work/home.img";Copy-Item "$p/Assets/LinuxHomeSeed.img" $image;$probe="$m/.native-kernel/host/kernel_boot_probe.exe"
function Probe([string[]]$Arguments,[string]$Name){
 $proc=Start-Process $probe -ArgumentList @($Arguments|ForEach-Object{'"'+$_+'"'}) -WindowStyle Hidden -PassThru -RedirectStandardOutput "$work/$Name.log" -RedirectStandardError "$work/$Name.stderr"
 try{if(!$proc.WaitForExit(45000)){$proc.Kill($true);$proc.WaitForExit();throw "Preemption timed out: $Name; $work"};$code=$proc.ExitCode}finally{$proc.Dispose()}
 $text=Get-Content "$work/$Name.log" -Raw;if($code -or $text.Contains('LKL HOST PANIC')){Get-Content "$work/$Name.log" -Tail 12|Out-Host;throw "Preemption failed $Name code=$code; $work"};return $text
}
$oldTls=$env:MOCO_FORCE_SOFTWARE_TLS;$oldLog=$env:MOCO_DIAGNOSTIC_LOG
try{
 $env:MOCO_FORCE_SOFTWARE_TLS=$(if($Software){'1'}else{$null});$env:MOCO_DIAGNOSTIC_LOG="$work/runtime.jsonl"
 $null=Probe @('install',$image,$a.ElfPath,$profile,'preemption') 'install'
 if($Dynamic){
  $null=Probe @('install',$image,$a.Needed,($a.Needed+'.moco'),'preemption-needed') 'needed'
  $null=Probe @('install',$image,"$work/program/libspin.so","$work/program/libspin.so.moco",'preemption-spin') 'spin'
  [IO.File]::WriteAllText("$work/setup.txt","cp /home/apps/preemption-needed/program /home/apps/preemption/libneeded.so`ncp /home/apps/preemption-needed/program.moco /home/apps/preemption/libneeded.so.moco`ncp /home/apps/preemption-spin/program /home/apps/preemption/libspin.so`ncp /home/apps/preemption-spin/program.moco /home/apps/preemption/libspin.so.moco`n")
  $null=Probe @('script-musl',$image,"$work/setup.txt",$a.Interpreter,($a.Interpreter+'.moco')) 'setup'
 }
 $names=@('threads','fork','signal');if($Dynamic){$names+='module'}
 $cases=@();foreach($case in $names){
  [IO.File]::WriteAllText("$work/commands.txt","exec /home/apps/preemption/program $case`n")
  $args=if($Dynamic){@('script-musl',$image,"$work/commands.txt",$a.Interpreter,($a.Interpreter+'.moco'))}else{@('script-busybox',$image,"$work/commands.txt","$p/Assets/LinuxUserspace/busybox.elf")}
  $text=Probe $args $case
  $records=@(Get-Content "$work/runtime.jsonl"|ForEach-Object{$_|ConvertFrom-Json});$preempt=@($records|Where-Object{$_.message -match '^preempt tid='})
  if(!$text.Contains('PREEMPT PASS')-or !$text.Contains('SCRIPT status=0; exit=0;')-or !$preempt.Count){throw "Missing timed preemption/completion: $case; $work"}
  Copy-Item "$work/runtime.jsonl" "$work/$case.runtime.jsonl"
  $cases+=[pscustomobject]@{Case=$case;Passed=$true;Preemptions=$preempt.Count;Log="$work/$case.log";Runtime="$work/$case.runtime.jsonl"}
 }
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $image|Out-Host
 [pscustomobject]@{Milestone='M37';Passed=$true;Dynamic=[bool]$Dynamic;Software=[bool]$Software;Cases=$cases;ProbeSha256=(Get-FileHash $probe).Hash;FixtureSha256=(Get-FileHash $source).Hash;ModuleSourceSha256=(Get-FileHash "$m/src/colinux/os/uwp/user/programs/preemption_module.c").Hash;PackageInstalled=$false;CertificateImported=$false;HardwareExecuted=$false}|ConvertTo-Json -Depth 6|Set-Content "$p/validation/preemption-$Dynamic-$Software.json"
 "PASS: timed Linux preemption; dynamic=$Dynamic software=$Software; $work"
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$oldTls;$env:MOCO_DIAGNOSTIC_LOG=$oldLog}
