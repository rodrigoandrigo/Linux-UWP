#requires -Version 7.0
$ErrorActionPreference='Stop'
$root=Join-Path $PSScriptRoot ('..\validation\portal-transport-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root -Force | Out-Null
$python=(Get-Command python -ErrorAction Stop).Source
$pwsh=(Get-Command pwsh -ErrorAction Stop).Source
foreach($mode in @('success','stale','running','wrong-device','pending','ownership','early-failure','no-report','exited')) {
    $folder=Join-Path $root $mode; New-Item -ItemType Directory -Path $folder | Out-Null
    $ready=Join-Path $folder 'ready.json'
    $fixture=Join-Path $PSScriptRoot 'fixtures\device_portal.py'
    $helper=Start-Process -FilePath $python -ArgumentList @('-u',('"'+$fixture+'"'),'--ready',('"'+$ready+'"'),'--mode',$mode) -WindowStyle Hidden -PassThru -RedirectStandardOutput (Join-Path $folder 'server.log') -RedirectStandardError (Join-Path $folder 'server-error.log')
    $uri=$null
    try {
        $deadline=(Get-Date).AddSeconds(10)
        while(!(Test-Path -LiteralPath $ready)) {
            if($helper.HasExited -or (Get-Date) -gt $deadline) { throw 'Portal fixture did not start.' }
            Start-Sleep -Milliseconds 50
        }
        $port=(Get-Content $ready -Raw | ConvertFrom-Json).port
        $uri="http://127.0.0.1:$port/"
        & $pwsh -NoProfile -File (Join-Path $PSScriptRoot 'Test-XboxLinux.ps1') -PortalUri $uri -TimeoutSeconds 5 -OutputDirectory (Join-Path $folder 'evidence') *> (Join-Path $folder 'client.log')
        $result=$LASTEXITCODE
        if(($mode -eq 'success' -and $result -ne 0) -or ($mode -ne 'success' -and $result -eq 0)) { Get-Content (Join-Path $folder 'client.log') | Out-Host; throw "Unexpected mock outcome: $mode / $result" }
    } finally {
        if($uri -and !$helper.HasExited) { $null=Invoke-WebRequest ($uri+'shutdown') -TimeoutSec 5 }
        if(!$helper.WaitForExit(5000)) { Stop-Process -Id $helper.Id }
        $helper.Dispose()
    }
    $requests=Get-Content (Join-Path $folder 'requests.json') -Raw | ConvertFrom-Json
    $posts=@($requests | Where-Object method -eq POST)
    $deletes=@($requests | Where-Object method -eq DELETE)
    if($mode -in @('running','wrong-device','pending') -and $posts.Count) { throw 'A rejected target was modified.' }
    if($mode -in @('stale','ownership','early-failure','no-report','exited') -and $deletes.Count) { throw 'A stale report caused app termination.' }
    if($mode -eq 'success' -and ($posts.Count -ne 2 -or $deletes.Count -ne 1)) { throw 'Expected one request upload, launch and clean-halt termination.' }
    if($mode -in @('stale','early-failure','no-report','exited')) {
        $manifest=Get-Content (Join-Path $folder 'evidence\diagnostics\manifest.json') -Raw | ConvertFrom-Json
        $live=@($manifest.Files | Where-Object File -eq 'linux-portal-live.log')
        if(!$live.Count -or $live[0].Freshness -ne 'request-correlated') { throw 'Missing correlated pre-kernel diagnostics.' }
        if($mode -eq 'stale' -and @($manifest.Files | Where-Object { $_.File -eq 'linux-session.log' -and $_.Freshness -ne 'unverified' }).Count) { throw 'A stale session snapshot was treated as fresh evidence.' }
        if(Test-Path (Join-Path $folder 'evidence\result.json')) { throw 'Failure produced a success result.' }
    }
    Write-Output "PASS: mocked Device Portal $mode."
}
Write-Output "PASS: protocol/CSRF, target/ownership and stale-report validation. Mock evidence only, not Xbox execution: $root"

exit 0
