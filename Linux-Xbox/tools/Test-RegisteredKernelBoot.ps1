$ErrorActionPreference = 'Stop'
$package = Get-AppxPackage -Name 'cf54bea0-99ed-4294-8b71-0439d05fb5df'
if (-not $package) { throw 'Register the Debug x64 app layout before running this test.' }
$log = Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\kernel-boot.log"
$started = Get-Date
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class LinuxXboxKernelActivation {
    [ComImport, Guid("2e941141-7f97-4756-ba1d-9decde894a3d"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IActivation {
        [PreserveSig] int ActivateApplication([MarshalAs(UnmanagedType.LPWStr)] string app,
            [MarshalAs(UnmanagedType.LPWStr)] string arguments, uint options, out uint process);
    }
    public static uint Launch(string app) {
        object instance = Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("45BA127D-10A8-46EA-8AB7-56EA9078943C")));
        try {
            uint process;
            int hr = ((IActivation)instance).ActivateApplication(app, "kernel-boot", 0, out process);
            Marshal.ThrowExceptionForHR(hr);
            return process;
        } finally { Marshal.ReleaseComObject(instance); }
    }
}
'@
$applicationPid = [LinuxXboxKernelActivation]::Launch($package.PackageFamilyName + '!App')
Write-Output "Activated Linux-Xbox kernel boot diagnostic (PID $applicationPid)."
$deadline = (Get-Date).AddSeconds(30)
do {
    if ((Test-Path -LiteralPath $log) -and (Get-Item -LiteralPath $log).LastWriteTime -ge $started) {
        $report = Get-Content -LiteralPath $log -Raw
        if ($report -notmatch 'Desktop Linux ainda indisponivel\.') {
            Start-Sleep -Milliseconds 200
            continue
        }
        Write-Output $report
        if ($report -notmatch 'fork_state=0') { throw 'Native process descriptor/state clone probe failed.' }
        if ($report -notmatch 'Kernel Linux iniciado e verificado\.' -or $report -notmatch 'status=0; boot=0; running=1; uname=0; write=31; read=31; halt=0' -or
            $report -notmatch 'ELF status=0; exit=43; syscalls=13; kernel_calls=8' -or
            $report -notmatch 'Linux ELF using real Linux VFS') {
            throw 'AppContainer kernel boot test failed; see the report above.'
        }
        Write-Output 'PASS: Linux 6.12 kernel boot, native ELF, real kernel syscalls, VFS and halt inside the registered UWP AppContainer on this PC.'
        exit 0
    }
    if (-not (Get-Process -Id $applicationPid -ErrorAction SilentlyContinue)) {
        throw 'Linux-Xbox exited before reporting kernel status. Inspect LocalState/kernel-live.log and the Windows crash report.'
    }
    Start-Sleep -Milliseconds 200
} while ((Get-Date) -lt $deadline)
throw "No fresh kernel report at $log. Restart the app before repeating a boot; inspect LocalState/kernel-live.log."




