$ErrorActionPreference='Stop'
$root=Join-Path $PSScriptRoot ('../validation/m6-portal-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory -Force $root | Out-Null
foreach($mode in @('m6-success','m6-stale','m6-failure','m6-wrong-device')) {
 $folder=Join-Path $root $mode;New-Item -ItemType Directory -Force $folder | Out-Null;$ready=Join-Path $folder 'ready.json'
 $helper=Start-Process C:\msys64\ucrt64\bin\python.exe -ArgumentList @('-u',('"'+(Join-Path $PSScriptRoot 'fixtures/device_portal.py')+'"'),'--ready',('"'+$ready+'"'),'--mode',$mode) -WindowStyle Hidden -PassThru -RedirectStandardOutput (Join-Path $folder 'server.log') -RedirectStandardError (Join-Path $folder 'server-error.log')
 $uri=$null
 try {
  $deadline=(Get-Date).AddSeconds(10);while(!(Test-Path $ready)){if($helper.HasExited -or (Get-Date) -gt $deadline){throw 'M6 portal fixture failed'};Start-Sleep -Milliseconds 50}
  $port=(Get-Content $ready -Raw | ConvertFrom-Json).port;$uri="http://127.0.0.1:$port/"
  & pwsh -NoProfile -File (Join-Path $PSScriptRoot 'Test-XboxLinux.ps1') -Scenario M6 -PortalUri $uri -TimeoutSeconds 5 -OutputDirectory (Join-Path $folder 'evidence') *> (Join-Path $folder 'client.log')
  $code=$LASTEXITCODE;if(($mode -eq 'm6-success') -ne ($code -eq 0)){Get-Content (Join-Path $folder 'client.log') | Out-Host;throw "M6 mock unexpected outcome: $mode"}
 }finally{if($uri -and !$helper.HasExited){$null=Invoke-WebRequest ($uri+'shutdown') -TimeoutSec 5};if(!$helper.WaitForExit(5000)){$helper.Kill($true)};$helper.Dispose()}
 $requests=Get-Content (Join-Path $folder 'requests.json') -Raw | ConvertFrom-Json
 $posts=@($requests | Where-Object method -eq POST);$deletes=@($requests | Where-Object method -eq DELETE)
 if($mode -eq 'm6-success' -and ($posts.Count -ne 4 -or $deletes.Count -ne 2)){throw 'Expected two one-shot uploads/launches and clean stops'}
 if($mode -ne 'm6-success' -and $deletes.Count){throw 'Failed/stale M6 report stopped the app'}
 if($mode -eq 'm6-wrong-device' -and $posts.Count){throw 'Non-Xbox target was modified'}
 Write-Output "PASS: mocked $mode; no deployment endpoints."
}
Write-Output "PASS: M6 two-process initial/persistence transport; mock evidence only, not Xbox execution: $root"
