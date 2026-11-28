param([switch]$NoBuild)
$ErrorActionPreference = 'Stop'
$project = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco = [IO.Path]::GetFullPath((Join-Path $project '..\..\MoCoLinux'))
$package = Get-AppxPackage -Name 'cf54bea0-99ed-4294-8b71-0439d05fb5df'
if (!$package) { throw 'Register the current Debug UWP app before testing.' }
$executable = Join-Path $package.InstallLocation 'Linux-Xbox.exe'
if (Get-Process Linux-Xbox -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $executable }) {
    throw 'Close Linux-Xbox before starting the process-state diagnostic.'
}
if (!$NoBuild) {
    & (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host
    if ($LASTEXITCODE -ne 0) { throw 'Native kernel diagnostic build failed.' }
}
$report = & (Join-Path $moco '.native-kernel\host\kernel_boot_probe.exe')
if ($LASTEXITCODE -ne 0 -or ($report -join "`n") -notmatch 'fork_state=0') {
    $report | Out-Host
    throw 'CLI process resource clone diagnostic failed.'
}
$report | Set-Content -LiteralPath (Join-Path $project 'validation\linux-fork-state-cli.log')
$started = Get-Date
$report = & (Join-Path $PSScriptRoot 'Test-RegisteredKernelBoot.ps1')
$report | Set-Content -LiteralPath (Join-Path $project 'validation\linux-fork-state-appcontainer.log')
$report | Out-Host
$activation = $report | Select-String -Pattern 'diagnostic \(PID (\d+)\)' | Select-Object -First 1
if (!$activation) { throw 'Missing owned app PID.' }
$applicationPid = [int]$activation.Matches[0].Groups[1].Value
$process = Get-Process -Id $applicationPid -ErrorAction Stop
if ($process.Path -ne $executable -or $process.StartTime -lt $started.AddSeconds(-1)) {
    throw 'Ownership mismatch; leaving the app untouched.'
}
if (($report -join "`n") -notmatch 'fork_state=0' -or ($report -join "`n") -notmatch 'halt=0') {
    throw 'Incomplete process-state or kernel halt evidence.'
}
Stop-Process -Id $applicationPid
Wait-Process -Id $applicationPid -Timeout 10 -ErrorAction SilentlyContinue
Write-Output 'PASS: process resource cloning, shared offsets/status/input queue, independent FD flags and pipe lifetime in CLI and UWP.'
exit 0
