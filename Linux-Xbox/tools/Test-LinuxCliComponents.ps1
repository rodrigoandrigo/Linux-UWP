# Runs only the CLI branches of the existing component tests. No app registration.
param(
    [ValidateSet('ChildExec','Clone','CloneFiles','CloneFs','CrossSignals','Epoll',
        'EventTimerFd','Fork','Futex','LargeStack','Messages','ProcessGroups',
        'ProcessIo','Pty','PtyShell','SharedAnonymous','SignalInterrupt',
        'SignalPollMask','SignalSuspend','Timers','TlsRecovery','UnixSockets','Threads','FileMappings','DynamicElf','MuslLoader','Compositor','Desktop')]
    [string[]]$Component = @('ChildExec','Clone','CloneFiles','CloneFs','CrossSignals',
        'Epoll','EventTimerFd','Fork','Futex','LargeStack','Messages','ProcessGroups',
        'ProcessIo','Pty','PtyShell','SharedAnonymous','SignalInterrupt',
        'SignalPollMask','SignalSuspend','Timers','TlsRecovery','UnixSockets','Threads','FileMappings','DynamicElf','MuslLoader','Compositor','Desktop')
)
$ErrorActionPreference = 'Stop'
$evidence = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\validation\cli-components'))
New-Item -ItemType Directory -Force -Path $evidence | Out-Null
$pwsh = (Get-Command pwsh -ErrorAction Stop).Source
$results = [Collections.Generic.List[object]]::new()
foreach ($name in $Component) {
    $log = Join-Path $evidence "$name.log"
    $started = Get-Date
    & $pwsh -NoProfile -File (Join-Path $PSScriptRoot "Test-Linux$name.ps1") -CliOnly *> $log
    $status = $LASTEXITCODE
    $results.Add([pscustomobject]@{
        Component = $name; ExitCode = $status; Log = $log
        Started = $started.ToString('o'); Seconds = [Math]::Round(((Get-Date)-$started).TotalSeconds,2)
    })
    $results | ConvertTo-Json -Depth 3 | Set-Content -LiteralPath (Join-Path $evidence 'results.json')
    Write-Output "Component $name exit=$status; log=$log"
}
$failed = @($results | Where-Object ExitCode -ne 0)
if ($failed.Count) { throw "$($failed.Count) CLI component checks failed. See $evidence" }
Write-Output "PASS: $($results.Count) Linux CLI component checks; desktop host only."
