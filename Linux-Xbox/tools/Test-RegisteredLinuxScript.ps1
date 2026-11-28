param(
    [Parameter(Mandatory=$true)][string[]]$Command,
    [string[]]$ExpectedMarker = @(),
    [switch]$Queued,
    [ValidateRange(0,255)][int]$ExpectedExitCode = 0,
    [ValidatePattern('^[A-Za-z0-9_-]+$')][string]$LogName = 'linux-script-appcontainer'
)
$ErrorActionPreference = 'Stop'
$project = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$package = Get-AppxPackage -Name 'cf54bea0-99ed-4294-8b71-0439d05fb5df'
if (-not $package) { throw 'Register the Debug x64 app layout first.' }
$executable = Join-Path $package.InstallLocation 'Linux-Xbox.exe'
if (Get-Process Linux-Xbox -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $executable }) { throw 'Close Linux-Xbox before starting a scripted kernel process.' }
foreach ($line in $Command) { if ($line.Length -gt 254 -or $line -match '[^\x20-\x7e]') { throw 'Test commands must be printable ASCII lines of at most 254 bytes.' } }
$script = $Command -join "`n"
if (-not $script.Length -or $script.Length -gt 4096) { throw 'Test script must contain 1..4096 ASCII bytes.' }
if (-not ('LinuxXboxScriptActivation' -as [type])) { Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class LinuxXboxScriptActivation {
    [ComImport, Guid("2e941141-7f97-4756-ba1d-9decde894a3d"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IActivation {
        [PreserveSig] int ActivateApplication([MarshalAs(UnmanagedType.LPWStr)] string app,
            [MarshalAs(UnmanagedType.LPWStr)] string arguments, uint options, out uint process);
    }
    public static uint Launch(string app, string arguments) {
        object instance = Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("45BA127D-10A8-46EA-8AB7-56EA9078943C")));
        try { uint process; Marshal.ThrowExceptionForHR(((IActivation)instance).ActivateApplication(app, arguments, 0, out process)); return process; }
        finally { Marshal.ReleaseComObject(instance); }
    }
}
'@ }
$local = Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState"
$log = Join-Path $local 'linux-session.log'
$started = Get-Date
$activationArguments='linux-script-test:'+$script
$requestPath=Join-Path $local 'linux-portal-test.txt'
if($Queued) {
    $stream=[IO.File]::Open($requestPath,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
    try { $bytes=[Text.Encoding]::ASCII.GetBytes("MOCO_LINUX_TEST_V1`n"+$script); $stream.Write($bytes,0,$bytes.Length) } finally { $stream.Dispose() }
    $activationArguments=''
}
$applicationPid = [LinuxXboxScriptActivation]::Launch($package.PackageFamilyName+'!App',$activationArguments)
$report = $null;
$deadline = $started.AddSeconds(60)
do {
    $candidate=Get-Item -LiteralPath $log -ErrorAction SilentlyContinue
    if ($candidate -and $candidate.LastWriteTime -ge $started) {
        $report = Get-Content -LiteralPath $log -Raw -ErrorAction SilentlyContinue
        # CreationCollisionOption::ReplaceExisting can expose the empty file
        # before the asynchronous UWP write finishes. Keep polling that report.
        if ($report -and $report.Contains('SESSION COMPLETE')) { break }
    }
    if (-not (Get-Process -Id $applicationPid -ErrorAction SilentlyContinue)) { throw 'The scripted app exited before a fresh kernel report.' }
    Start-Sleep -Milliseconds 200
} while ((Get-Date) -lt $deadline)
if (-not $report -or -not $report.Contains('SESSION COMPLETE')) { throw 'Timed out waiting for the scripted kernel session.' }
if($Queued -and (Test-Path -LiteralPath $requestPath)) { throw 'The one-shot portal request was not consumed.' }
$report | Set-Content -LiteralPath (Join-Path $project "validation\$LogName.log")
Write-Output $report
if ($report -notmatch "SESSION status=0; terminal=0; exit=$ExpectedExitCode; syscalls=\d+; framebuffer=\d+; halt=0; render=0; mount=0; unmount=0; flush=0; sync=0; exec=\d+") { throw 'Scripted Linux UWP status or clean shutdown validation failed.' }
foreach ($marker in $ExpectedMarker) { if (-not $report.Contains($marker)) { throw "Missing script result: $marker" } }
$kernelLog = Get-Item -LiteralPath (Join-Path $local 'linux-kernel-session.log')
if ($kernelLog.LastWriteTime -lt $started -or (Get-Content -LiteralPath $kernelLog.FullName -Raw) -cmatch 'deleted inode|I/O error|BUG:|WARNING:') { throw 'Kernel runtime/filesystem error or stale log.' }
$process = Get-Process -Id $applicationPid -ErrorAction Stop
if ($process.Path -ne $executable -or $process.StartTime -lt $started.AddSeconds(-1)) { throw 'Ownership mismatch; leaving process untouched.' }
Stop-Process -Id $applicationPid
Wait-Process -Id $applicationPid -Timeout 10 -ErrorAction SilentlyContinue
Write-Output 'PASS: scripted native Linux UWP session and clean shutdown; owned halted app stopped.'
