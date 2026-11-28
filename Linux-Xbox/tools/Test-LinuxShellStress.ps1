param([ValidateRange(1,100)][int]$Runs=10,[ValidatePattern('^[A-Za-z0-9_-]+$')][string]$LogPrefix='linux-shell-stress')
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$package=Get-AppxPackage -Name cf54bea0-99ed-4294-8b71-0439d05fb5df
if (!$package) { throw 'Register the UWP app first.' }
$executable=Join-Path $package.InstallLocation 'Linux-Xbox.exe'
if (Get-Process Linux-Xbox -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $executable }) { throw 'Close Linux-Xbox before stress testing.' }
for($i=0;$i -lt $Runs;++$i) {
    $started=Get-Date; $failure=$null
    $caseLog=Join-Path $project "validation\$LogPrefix-$i.log"
    try { & (Join-Path $PSScriptRoot 'Test-LinuxShellProcesses.ps1') | Out-File -LiteralPath $caseLog }
    catch { $failure=$_ }
    $source=Join-Path $project 'validation\linux-child-exec-shell-processes.log'
    if (!(Test-Path -LiteralPath $source) -or (Get-Item -LiteralPath $source).LastWriteTime -lt $started) { throw 'No fresh native shell report.' }
    $report=Get-Content -LiteralPath $source -Raw
    $report | Set-Content -LiteralPath $caseLog
    if ($failure) {
        $failure | Out-String | Set-Content -LiteralPath (Join-Path $project "validation\$LogPrefix-$i.error.txt")
        if ($report.Contains('SESSION COMPLETE') -and $report.Contains('halt=0; render=0; mount=0; unmount=0; flush=0; sync=0')) {
            Get-Process Linux-Xbox -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $executable -and $_.StartTime -ge $started.AddSeconds(-1) } | Stop-Process
        }
        $report | Out-Host
        throw "Native shell stress failed at case $i; see $caseLog"
    }
    Write-Output "PASS: native shell stress case $i."
}
Write-Output "PASS: $Runs independent native shell sessions."
exit 0
