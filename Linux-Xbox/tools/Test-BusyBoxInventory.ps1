#requires -Version 7.0
# Read-only audit of the packaged BusyBox; writes only disposable validation files.
param()
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'))
$work=Join-Path $project ('validation/busybox-inventory-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
$image=Join-Path $work 'home.img';Copy-Item "$project/Assets/LinuxHomeSeed.img" $image
$probe="$moco/.native-kernel/host/kernel_boot_probe.exe";$asset="$project/Assets/LinuxUserspace/busybox.elf"
function Invoke-AuditProbe([string[]]$Arguments,[string]$Name){
 $quoted=@($Arguments|ForEach-Object{'"'+$_+'"'})
 $p=Start-Process $probe -ArgumentList $quoted -WindowStyle Hidden -PassThru -RedirectStandardOutput "$work/$Name.log" -RedirectStandardError "$work/$Name.stderr"
 try{if(!$p.WaitForExit(30000)){$p.Kill($true);$p.WaitForExit();throw "Audit timeout: $Name"};$status=$p.ExitCode}finally{$p.Dispose()}
 [pscustomobject]@{ExitCode=$status;Log="$work/$Name.log";Text=(Get-Content "$work/$Name.log" -Raw)}
}
$previousTls=$env:MOCO_FORCE_SOFTWARE_TLS;$previousLog=$env:MOCO_DIAGNOSTIC_LOG
try{
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$env:MOCO_DIAGNOSTIC_LOG="$work/runtime.jsonl"
 $prepared=Invoke-AuditProbe @('install',$image,$asset,($asset+'.moco'),'busybox-audit') 'prepare'
 if($prepared.ExitCode){throw 'Disposable guest fixture preparation failed'}
 $results=@();$applets=@()
 $names=@(Get-Content "$project/Assets/LinuxUserspace/busybox.applets.json" -Raw|ConvertFrom-Json)
 $cases=@(@{Name='list';Applet='--list';Exit=0;Marker=("`n"+($names -join "`n")+"`n")})
 foreach($name in @('wget','ping','ip')){$cases+=@{Name=('missing-'+$name);Applet=$name;Exit=127;Marker=($name+': applet not found')}}
 $cases+=@{Name='shell';Applet='sh';Exit=0;Marker='pipeline-ok';Input=@("printf 'shell-builtin-ok\n'",'echo pipeline-ok | cat','echo redirection-ok > /home/busybox-audit.txt','cat /home/busybox-audit.txt','kill -CONT $$','echo cont-status:$?','jobs','echo jobs-status:$?','/bin/sh -c true','echo alias-status:$?','cat /proc/self/stat','exit 0')}
 foreach($case in $cases){
  $commands=@(('exec /bin/busybox '+$case.Applet))
  if($case.Input){$commands+=$case.Input}
  $script=Join-Path $work ($case.Name+'.txt');[IO.File]::WriteAllText($script,($commands -join "`n")+"`n")
  $r=Invoke-AuditProbe @('script-busybox',$image,$script,$asset) $case.Name;$text=$r.Text.Replace("`r",'')
  if($r.ExitCode -ne $case.Exit -or !$text.Contains($case.Marker) -or !$text.Contains("SCRIPT status=0; exit=$($case.Exit);") -or $text.Contains('LKL HOST PANIC')){throw "Unexpected inventory result: $($case.Name); evidence=$work"}
  if($case.Name -eq 'list'){$applets=@($case.Marker.Trim().Split("`n"))}
  if($case.Name -eq 'shell'){
   foreach($marker in @('shell-builtin-ok','redirection-ok','cont-status:0','jobs-status:0','alias-status:0')){if(!$text.Contains($marker)){throw "Missing audit evidence: $marker; $work"}}
  }
  $results+=[pscustomobject]@{Case=$case.Name;ObservedExit=$r.ExitCode;MatchedCurrentBehavior=$true;Log=$r.Log}
 }
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $image|Out-Host
 [pscustomobject]@{Kind='Current behavior inventory, not full BusyBox acceptance';Version='1.37.0';Work=$work;ElfSha256=(Get-FileHash $asset).Hash;ConfigSha256=(Get-FileHash "$project/Assets/LinuxUserspace/busybox.config").Hash;AppletCount=$applets.Count;Applets=$applets;Results=$results;HardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json -Depth 6|Set-Content "$project/validation/busybox-inventory.json"
 Write-Output "PASS: current BusyBox inventory; $($applets.Count) applets, missing applets and shell limitations reproduced; evidence=$work"
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$previousTls;$env:MOCO_DIAGNOSTIC_LOG=$previousLog}
