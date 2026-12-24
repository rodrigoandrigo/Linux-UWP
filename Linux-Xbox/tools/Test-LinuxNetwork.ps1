#requires -Version 7.0
param([switch]$NoBuild,[switch]$Internet,[ValidateSet('All','tcp4','tcp6','udp4','udp6','server4','server6','dns-udp','dns-tcp','resolve','errors','inherit4','inherit6','interrupt','pins')][string]$Case='All')
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'));$validation=Join-Path $project 'validation'
if(!$NoBuild){& "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> "$validation/m11-host-build.log";if($LASTEXITCODE){throw 'Network host build failed'}}
$work=Join-Path $validation ('m11-network-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
$python='C:/msys64/ucrt64/bin/python.exe';$probe=Join-Path $moco '.native-kernel/host/kernel_boot_probe.exe';$image=Join-Path $work 'home.img';Copy-Item "$project/Assets/LinuxHomeSeed.img" $image
function Invoke-Probe($arguments,$name,$allowUnavailable=$false) {
 $stdout=Join-Path $work ($name+'.log');$stderr=Join-Path $work ($name+'.stderr');$quoted=@($arguments|ForEach-Object {'"'+$_+'"'})
 $p=Start-Process $probe -ArgumentList $quoted -WindowStyle Hidden -PassThru -RedirectStandardOutput $stdout -RedirectStandardError $stderr
 try{if(!$p.WaitForExit(45000)){$p.Kill($true);$p.WaitForExit();throw "Network case timed out: $name"};$status=$p.ExitCode}finally{$p.Dispose()}
 $text=Get-Content $stdout -Raw
 if($status -and !($allowUnavailable -and $status -eq 4)){Get-Content $stdout -Tail 40|Out-Host;throw "Network case failed: $name exit=$status"}
 [pscustomobject]@{Status=$status;Text=$text;Log=$stdout}
}
$previousTls=$env:MOCO_FORCE_SOFTWARE_TLS;$previousLog=$env:MOCO_DIAGNOSTIC_LOG;$servers=$null;$results=@()
try {
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$env:MOCO_DIAGNOSTIC_LOG=Join-Path $work 'prepare.jsonl'
 $artifact=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$moco/src/colinux/os/uwp/user/programs/network_test.c" -Name network -OutputDirectory "$work/program" -Libc
 $null=Invoke-Probe @('install',$image,$artifact.ElfPath,$artifact.ProfilePath,'network') 'prepare'
 $servers=Start-Process $python -ArgumentList @('-X','utf8',('"'+(Join-Path $PSScriptRoot 'fixtures/network_server.py')+'"'),('"'+$work+'"')) -WindowStyle Hidden -PassThru -RedirectStandardOutput "$work/servers.log" -RedirectStandardError "$work/servers.stderr"
 $deadline=[DateTime]::UtcNow.AddSeconds(10);while(!(Test-Path "$work/servers.json") -and [DateTime]::UtcNow -lt $deadline -and !$servers.HasExited){Start-Sleep -Milliseconds 50}
 if(!(Test-Path "$work/servers.json")){throw 'External host IPv4/IPv6 fixture servers unavailable'}
 $ports=Get-Content "$work/servers.json" -Raw|ConvertFrom-Json
 $cases=if($Case -eq 'All'){@('tcp4','tcp6','udp4','udp6','server4','server6','dns-udp','dns-tcp','resolve','errors','inherit4','inherit6','interrupt','pins')}else{@($Case)}
 if($Internet){$cases+=@('external4','external6')}
 foreach($kind in $cases) {
  $command=switch -Regex ($kind){'^tcp([46])$' {"tcp $($Matches[1]) $($ports.$kind)";break};'^udp([46])$' {"udp $($Matches[1]) $($ports.$kind)";break};'^server([46])$' {"server $($Matches[1])";break};'^external([46])$' {"external $($Matches[1])";break};'^inherit([46])$' {"inherit $($Matches[1]) $($ports.('tcp'+$Matches[1]))";break};'^errors$' {"errors 4 $($ports.udp4)";break};'^interrupt$' {"interrupt 4 $($ports.tcp4)";break};'^pins$' {"pins 4 $($ports.tcp4)";break};'^dns-' {$kind.Replace('-',' ');break};default{$kind}}
  $file=Join-Path $work ($kind+'.txt');[IO.File]::WriteAllText($file,"exec /home/apps/network/program $command`n");$env:MOCO_DIAGNOSTIC_LOG=Join-Path $work ($kind+'.jsonl')
  $result=Invoke-Probe @('script',$image,$file) $kind ($kind -like 'external*')
  $unavailable=$kind -like 'external*' -and $result.Status -eq 4
  if(!$result.Text.Contains("SCRIPT status=0; exit=$($result.Status);") -or !$result.Text.Contains('unmount=0; sync=0; flush=0; signal=0;') -or $result.Text.Contains('FAIL')){Get-Content $result.Log -Tail 30|Out-Host;throw "Missing clean network completion: $kind"}
  if(!$unavailable -and !$result.Text.Contains(' OK')){throw "Missing success marker: $kind"}
  $results+=[pscustomobject]@{Case=$kind;Passed=!$unavailable;EnvironmentUnavailable=$unavailable;Log=$result.Log}
  Write-Output "$(if($unavailable){'UNAVAILABLE'}else{'PASS'}): M11 $kind"
 }
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $image|Out-Host
 [pscustomobject]@{Milestone='M11';Passed=(@($results|Where-Object {!$_.Passed -and !$_.EnvironmentUnavailable}).Count -eq 0);Case=$Case;Work=$work;Cases=$results;HostApi='Winsock UWP';HardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json -Depth 8|Set-Content "$validation/m11-$($Case.ToLower())-validation.json"
}finally {
 if($servers){[IO.File]::WriteAllText((Join-Path $work 'stop-servers'),'stop');try{if(!$servers.WaitForExit(3000)){$servers.Kill($true);$servers.WaitForExit()}}finally{$servers.Dispose()}}
 $env:MOCO_FORCE_SOFTWARE_TLS=$previousTls;$env:MOCO_DIAGNOSTIC_LOG=$previousLog
}
