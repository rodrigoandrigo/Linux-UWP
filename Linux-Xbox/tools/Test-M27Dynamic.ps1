#requires -Version 7.0
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'));$v=Join-Path $project 'validation'
$work=Join-Path $v ('m27-dynamic-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
$artifact=& "$PSScriptRoot/Build-LinuxMuslProgram.ps1" -NoBuildLibc -MainSource "$moco/src/colinux/os/uwp/user/programs/m27_dynamic_test.c" -OutputDirectory "$work/build"
$image="$work/home.img";Copy-Item "$project/Assets/LinuxHomeSeed.img" $image
$probe="$moco/.native-kernel/host/kernel_boot_probe.exe"
function Probe([string[]]$Arguments,[string]$Name){
 $p=Start-Process $probe -ArgumentList @($Arguments|ForEach-Object{'"'+$_+'"'}) -WindowStyle Hidden -PassThru -RedirectStandardOutput "$work/$Name.log" -RedirectStandardError "$work/$Name.stderr"
 try{if(!$p.WaitForExit(120000)){$p.Kill($true);$p.WaitForExit();throw "M27 dynamic timeout: $work"};$code=$p.ExitCode}finally{$p.Dispose()}
 $text=Get-Content "$work/$Name.log" -Raw;if($code){Get-Content "$work/$Name.log" -Tail 40|Out-Host;throw "M27 dynamic failed $Name exit=$code; $work"};return $text
}
$oldTls=$env:MOCO_FORCE_SOFTWARE_TLS;$oldLog=$env:MOCO_DIAGNOSTIC_LOG
try{
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$env:MOCO_DIAGNOSTIC_LOG="$work/runtime.jsonl"
 foreach($item in @(@{Name='m27-dynamic';Elf=$artifact.ElfPath},@{Name='m27-needed';Elf=$artifact.Needed},@{Name='m27-late';Elf=$artifact.Plugin})){$null=Probe @('install',$image,$item.Elf,($item.Elf+'.moco'),$item.Name) ('install-'+$item.Name)}
 $lines=@('cp /home/apps/m27-needed/program /home/apps/m27-dynamic/libneeded.so','cp /home/apps/m27-needed/program.moco /home/apps/m27-dynamic/libneeded.so.moco','cp /home/apps/m27-late/program /home/apps/m27-dynamic/liblate.so','cp /home/apps/m27-late/program.moco /home/apps/m27-dynamic/liblate.so.moco','exec /home/apps/m27-dynamic/program')
 $script="$work/script.txt";[IO.File]::WriteAllText($script,($lines -join "`n")+"`n")
 $text=Probe @('script-musl',$image,$script,$artifact.Interpreter,($artifact.Interpreter+'.moco')) 'dynamic'
 if(!$text.Contains('M27 DYNAMIC MAPS PASS')-or !$text.Contains('SCRIPT status=0; exit=0;')-or $text.Contains('LKL HOST PANIC')){Get-Content "$work/dynamic.log" -Tail 40|Out-Host;throw "M27 dynamic completion missing; $work"}
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $image|Out-Host
 [pscustomobject]@{Milestone='M27';Passed=$true;Work=$work;Log="$work/dynamic.log";MainElfSha256=(Get-FileHash $artifact.ElfPath).Hash;MuslInterpreter=$true;NeededModule=$true;Dlopen=$true;RenamedUnlinkedAnchor=$true;DlcloseRetainsMapping=$true;HardwareExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json -Depth 5|Set-Content "$v/m27-dynamic-validation.json"
 Write-Output "PASS: M27 actual musl PIE/interpreter, needed/dlopen module maps and renamed/unlinked anchors; $work"
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$oldTls;$env:MOCO_DIAGNOSTIC_LOG=$oldLog}
