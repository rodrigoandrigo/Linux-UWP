# Uses the existing authenticated/CSRF Device Portal transport in Test-XboxLinux.ps1.
. (Join-Path $PSScriptRoot 'XboxAcceptanceReport.ps1')
function Invoke-XboxAcceptancePortal {
 $cases=@()
 foreach($phase in @('initial','persistence')) {
  $folder=Join-Path $OutputDirectory $phase;New-Item -ItemType Directory -Force $folder | Out-Null
  $pending=$false;try{$null=Download-Portal 'linux-xbox-acceptance.txt';$pending=$true}catch{if([int]$_.Exception.Response.StatusCode -ne 404){throw}}
  if($pending){throw 'Pending acceptance request exists; leaving it untouched'}
  $request=Join-Path $folder 'linux-xbox-acceptance.txt'
  [IO.File]::WriteAllText($request,"MOCO_XBOX_ACCEPTANCE_V1`n$nonce`n$phase`n",[Text.UTF8Encoding]::new($false))
  $null=Invoke-Portal 'api/filesystem/apps/file' -Method POST -Query @{knownfolderid='LocalAppData';packagefullname=$package.PackageFullName;path='/LocalState';extract='false'} -Form @{file=Get-Item $request}
  $null=Invoke-Portal 'api/taskmanager/app' -Method POST -Query @{appid=(Encode-Portal ($package.PackageFamilyName+'!App'));package=(Encode-Portal $package.PackageFullName)}
  $running=Json-Content (Invoke-Portal 'api/resourcemanager/processes')
  $owned=@($running.Processes | Where-Object {$_.PackageFullName -eq $package.PackageFullName -and $_.ImageName -eq 'Linux-Xbox.exe'})
  if($owned.Count -ne 1){throw 'Acceptance process ownership unavailable; leaving app untouched'}
  $pidOwned=$owned[0].ProcessId;$deadline=[DateTime]::UtcNow.AddSeconds($TimeoutSeconds);$report=$null
  while([DateTime]::UtcNow -lt $deadline) {
   try {
    $response=Download-Portal 'm6-acceptance.json';$candidate=Json-Content $response
    if($candidate.nonce -ceq $nonce -and $candidate.phase -ceq $phase -and $candidate.complete -eq $true){$report=$candidate;Save-Content $response (Join-Path $folder 'm6-acceptance.json');break}
   }catch{if($_.Exception.Response -and [int]$_.Exception.Response.StatusCode -ne 404){throw}}
   Start-Sleep -Milliseconds 250
  }
  if(!$report){throw "No fresh completed M6 report ($phase); app left untouched"}
  $null=Assert-XboxAcceptanceReport -Report $report -Nonce $nonce -Phase $phase
  foreach($name in @('linux-runtime.jsonl','m6-gpu.bmp','m6-framebuffer.bgra')) {Save-Content (Download-Portal $name) (Join-Path $folder $name)}
  $records=@(Get-Content (Join-Path $folder 'linux-runtime.jsonl') | ForEach-Object {$_ | ConvertFrom-Json})
  $matching=@($records | Where-Object request -CEQ $nonce)
  foreach($channel in @('acceptance','kernel','guest','resources','presentation')) {if(!@($matching | Where-Object channel -EQ $channel).Count){throw "Missing callback/file log channel: $channel"}}
  if(!@($matching | Where-Object message -CEQ "M6 $phase begin").Count){throw 'Log phase correlation missing'}
  $raw=[IO.File]::ReadAllBytes((Join-Path $folder 'm6-framebuffer.bgra'));if($raw.Length -ne 1280*720*4){throw 'Invalid guest frame capture'}
  Add-Type -AssemblyName System.Drawing;$bitmap=[Drawing.Bitmap]::FromFile((Join-Path $folder 'm6-gpu.bmp'))
  try {
   foreach($point in @(@(50,80),@(560,80),@(560,420))) {
    $pixel=$bitmap.GetPixel([int]([Math]::Floor($bitmap.Width*$point[0]/1280)),[int]([Math]::Floor($bitmap.Height*$point[1]/720)))
    $offset=($point[1]*1280+$point[0])*4
    if($pixel.B -ne $raw[$offset] -or $pixel.G -ne $raw[$offset+1] -or $pixel.R -ne $raw[$offset+2]){throw 'Xbox GPU/guest sample mismatch'}
   }
  }finally{$bitmap.Dispose()}
  $current=Json-Content (Invoke-Portal 'api/resourcemanager/processes')
  if(!@($current.Processes | Where-Object {$_.PackageFullName -eq $package.PackageFullName -and $_.ProcessId -eq $pidOwned}).Count){throw 'Process ownership changed; leaving app untouched'}
  $null=Invoke-Portal 'api/taskmanager/app' -Method DELETE -Query @{package=(Encode-Portal $package.PackageFullName)}
  $stopped=$false;$stopDeadline=[DateTime]::UtcNow.AddSeconds(10)
  while([DateTime]::UtcNow -lt $stopDeadline) {
   $remaining=Json-Content (Invoke-Portal 'api/resourcemanager/processes')
   if(!@($remaining.Processes | Where-Object {$_.PackageFullName -eq $package.PackageFullName -and $_.ProcessId -eq $pidOwned}).Count){$stopped=$true;break}
   Start-Sleep -Milliseconds 100
  }
  if(!$stopped){throw 'Owned process did not exit; refusing another boot in the same process'}
  $cases+=[pscustomobject]@{Phase=$phase;ProcessId=$pidOwned;FunctionalPassed=$true;Report=(Join-Path $folder 'm6-acceptance.json')}
 }
 [pscustomobject]@{Scenario='M6';Nonce=$nonce;DeviceType=$device.DeviceType;Cases=$cases;AcceptanceComplete=$false;ManualGates=@('suspend-resume','memory-pressure','long-soak','physical-input');PackageInstalledByScript=$false} | ConvertTo-Json -Depth 5 | Set-Content (Join-Path $OutputDirectory 'm6-result.json')
 Write-Output "PASS: Xbox functional initial/persistence acceptance; manual gates pending; no installation. Evidence: $OutputDirectory"
}
