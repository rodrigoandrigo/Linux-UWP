$ErrorActionPreference = 'Stop'
$package = Get-AppxPackage -Name 'cf54bea0-99ed-4294-8b71-0439d05fb5df'
if (-not $package) { throw 'Register the Debug x64 app layout before running this test.' }
$log = Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\native-smoke.log"
$started = Get-Date
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class LinuxXboxActivation {
    [ComImport, Guid("2e941141-7f97-4756-ba1d-9decde894a3d"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IActivation {
        [PreserveSig] int ActivateApplication([MarshalAs(UnmanagedType.LPWStr)] string app,
            [MarshalAs(UnmanagedType.LPWStr)] string arguments, uint options, out uint process);
    }
    public static uint Launch(string app) {
        object instance = Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("45BA127D-10A8-46EA-8AB7-56EA9078943C")));
        try {
            uint process;
            int hr = ((IActivation)instance).ActivateApplication(app, "native-smoke", 0, out process);
            Marshal.ThrowExceptionForHR(hr);
            return process;
        } finally { Marshal.ReleaseComObject(instance); }
    }
}
'@
$applicationPid = [LinuxXboxActivation]::Launch($package.PackageFamilyName + '!App')
Write-Output "Activated Linux-Xbox native ELF diagnostic (PID $applicationPid)."
$deadline = (Get-Date).AddSeconds(30)
do {
    if ((Test-Path -LiteralPath $log) -and (Get-Item -LiteralPath $log).LastWriteTime -ge $started) {
        $report = Get-Content -LiteralPath $log -Raw
        if ($report -notmatch 'Este teste nao inicializa o kernel Linux\.') {
            Start-Sleep -Milliseconds 200
            continue
        }
        Write-Output $report
        if ($report -notmatch 'Native image banks: PASS' -or $report -notmatch 'Native memory banks: PASS' -or $report -notmatch 'ELF executado\.' -or $report -notmatch 'status=0; exit=37; syscalls=3; host=0; fault=0') {
            throw 'AppContainer native ELF test failed; see the report above.'
        }
        Write-Output 'PASS: native ELF write/exit inside the registered UWP AppContainer on this PC. No Linux kernel boot.'
        exit 0
    }
    Start-Sleep -Milliseconds 200
} while ((Get-Date) -lt $deadline)
throw "No fresh diagnostic report received at $log"

