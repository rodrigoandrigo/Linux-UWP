param([switch]$VerifyPersistence, [ValidatePattern('^[A-Za-z0-9_-]{1,32}$')][string]$ImportedProgram,
    [ValidateSet('argv','descriptors','pipes','tls','libc','filesystem','signals')][string]$ProgramKind = 'argv')
$ErrorActionPreference = 'Stop'
$package = Get-AppxPackage -Name 'cf54bea0-99ed-4294-8b71-0439d05fb5df'
if (-not $package) { throw 'Register the Debug x64 app layout before running this test.' }
$log = Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-session.log"
$started = Get-Date
if (-not ('LinuxXboxSessionActivation' -as [type])) { Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class LinuxXboxSessionActivation {
    [ComImport, Guid("2e941141-7f97-4756-ba1d-9decde894a3d"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IActivation {
        [PreserveSig] int ActivateApplication([MarshalAs(UnmanagedType.LPWStr)] string app,
            [MarshalAs(UnmanagedType.LPWStr)] string arguments, uint options, out uint process);
    }
    public static uint Launch(string app, string arguments) {
        object instance = Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("45BA127D-10A8-46EA-8AB7-56EA9078943C")));
        try {
            uint process;
            int hr = ((IActivation)instance).ActivateApplication(app, arguments, 0, out process);
            Marshal.ThrowExceptionForHR(hr);
            return process;
        } finally { Marshal.ReleaseComObject(instance); }
    }
}
'@
}
$arguments = if ($VerifyPersistence) { 'linux-persistence-test' } else { 'linux-session-test' }
if ($ImportedProgram) { $arguments = $(if ($VerifyPersistence) { 'linux-import-read:' } else { 'linux-import-test:' }) + $ImportedProgram }
$applicationPid = [LinuxXboxSessionActivation]::Launch($package.PackageFamilyName + '!App', $arguments)
Write-Output "Activated Linux-Xbox Linux session diagnostic (PID $applicationPid)."
$deadline = (Get-Date).AddSeconds(30)
do {
    if ((Test-Path -LiteralPath $log) -and (Get-Item -LiteralPath $log).LastWriteTime -ge $started) {
        $report = Get-Content -LiteralPath $log -Raw
        if ($report -notmatch 'SESSION COMPLETE') {
            Start-Sleep -Milliseconds 200
            continue
        }
        Write-Output $report
        if ($report -notmatch 'SESSION status=0; terminal=0; exit=0; syscalls=\d+; framebuffer=1; halt=0; render=0; mount=0; unmount=0; flush=0; sync=0; exec=3' -or
            $report -notmatch 'linux\$ cat note\r?\nterminal-vfs-ok\r?\n' -or $report -notmatch 'framebuffer: 1280x720' -or
            $report -notmatch 'desktop: file created' -or $report -notmatch 'linux\$ cat /home/desktop-note.txt\r?\narquivo-criado-pela-interface-linux\r?\n' -or
            $report -notmatch 'linux\$ cat /home/native-validation-note.txt\r?\nappcontainer-persistent-ok\r?\n' -or
            $report -notmatch "terminal-input-a\u00e7\u00e3o") {
            throw 'Linux terminal/framebuffer validation failed.'
        }
        if ($ProgramKind -eq 'argv' -and ($report -notmatch 'execve: argc argv envp OK' -or
            $report -notmatch 'execve: hash/EFAULT/E2BIG rejection and failed-exec descriptor preservation OK' -or
            $report -notmatch 'execve: CLOEXEC and inherited descriptor OK' -or
            $report -notmatch 'execve: nova imagem do terminal iniciada' -or
            $report -notmatch 'execve: falhou; programa anterior preservado' -or
            $report -match 'execve TEST FAIL|ERRO: execve retornou')) {
            throw 'Native VFS execve, argument/environment or descriptor inheritance validation failed.'
        }
        if ($ProgramKind -eq 'descriptors') {
            foreach ($marker in @('descriptors: shared offsets, append flags and dup replacement OK',
                'descriptors: stdin/stdout redirection and lowest-free open OK',
                'descriptors: exec CLOEXEC and inherited file offset OK')) {
                if (-not $report.Contains($marker)) { throw "Missing descriptor validation: $marker" }
            }
            if (-not $ImportedProgram -or $report -match 'TEST FAIL|ERRO: execve retornou') { throw 'Descriptor program validation failed.' }
        }
        if ($ProgramKind -eq 'pipes') {
            foreach ($marker in @('pipes: nonblocking data, poll readiness, timeout and HUP OK',
                'pipes: bad pointers/flags, legacy pipe and pair-allocation rollback OK',
                'pipes: exec inheritance, CLOEXEC and drained EOF OK')) {
                if (-not $report.Contains($marker)) { throw "Missing pipe validation: $marker" }
            }
            if (-not $ImportedProgram -or $report -match 'TEST FAIL|ERRO: execve retornou') { throw 'Pipe program validation failed.' }
        }
        if ($ProgramKind -eq 'tls') {
            foreach ($marker in @('tls: native FS loads across kernel calls and waits OK',
                'tls: compiler local-exec template, zero fill and updates OK',
                'tls: exec reset FS to zero OK')) {
                if (-not $report.Contains($marker)) { throw "Missing TLS validation: $marker" }
            }
            if (-not $ImportedProgram -or $report -match 'TEST FAIL|ERRO: execve retornou') { throw 'TLS program validation failed.' }
        }
        if ($ProgramKind -eq 'libc') {
            foreach ($marker in @('musl: main TLS malloc errno uname OK (6.12.0)',
                'musl: stdio file write/read and allocation growth OK',
                'musl: libc startup and TLS reset after exec OK')) {
                if (-not $report.Contains($marker)) { throw "Missing libc validation: $marker" }
            }
            if (-not $ImportedProgram -or $report -match 'TEST FAIL|ERRO: execve retornou' -or
                ($VerifyPersistence -and -not $report.Contains('musl: previous session file OK'))) { throw 'libc program/persistence validation failed.' }
        }
        if ($ProgramKind -eq 'filesystem') {
            foreach ($marker in @('filesystem: stat ABI, directory-relative files, hardlinks and symlinks OK',
                'filesystem: libc directory iteration, errors and empty-path descriptors OK',
                'filesystem: metadata survives exec OK')) {
                if (-not $report.Contains($marker)) { throw "Missing filesystem validation: $marker" }
            }
            if (-not $ImportedProgram -or $report -match 'TEST FAIL|ERRO: execve retornou' -or
                ($VerifyPersistence -and -not $report.Contains('filesystem: previous session metadata OK'))) { throw 'Filesystem program validation failed.' }
        }
        if ($ProgramKind -eq 'signals') {
            foreach ($marker in @('signals: native nested handlers mask coalescing and sigreturn OK',
                'signals: native protection fault repaired and instruction resumed OK',
                'signals: reset action unmaskable bits and rejected inputs OK',
                'signals: mask pending ignore and identity survive exec OK')) {
                if (-not $report.Contains($marker)) { throw "Missing signal validation: $marker" }
            }
            if (-not $ImportedProgram -or $report -match 'TEST FAIL|ERRO: execve retornou') { throw 'Signal program validation failed.' }
        }
        if ($report -notmatch 'programa anterior preservado; errno=2' -or
            (-not $VerifyPersistence -and -not $ImportedProgram -and $report -notmatch 'programa anterior preservado; errno=13') -or
            ($VerifyPersistence -and $report -match 'linux\$ cp /bin/moco-argv')) {
            throw 'execve permission/ENOENT or persistent executable validation failed.'
        }
        if ($ImportedProgram -and (($ProgramKind -eq 'argv' -and $report -notmatch 'external ELF: source build outside app') -or
            $report -notmatch [regex]::Escape("linux`$ exec /home/apps/$ImportedProgram/program hello Linux"))) {
            throw 'Externally compiled Linux ELF did not execute through the VFS.'
        }
        if ($VerifyPersistence) {
            $ready = $report.IndexOf('desktop: ready')
            if ($ready -lt 0 -or $report.Substring(0, $ready) -notmatch 'linux\$ cat /home/desktop-note.txt\r?\narquivo-criado-pela-interface-linux\r?\n') {
                throw 'GUI file was not readable before this session recreated it.'
            }
        }
        $kernelLog = Join-Path (Split-Path $log) 'linux-kernel-session.log'
        if (-not (Test-Path -LiteralPath $kernelLog) -or (Get-Item -LiteralPath $kernelLog).LastWriteTime -lt $started) {
            throw 'No fresh Linux kernel session log.'
        }
        $kernelOutput = Get-Content -LiteralPath $kernelLog -Raw
        if ($kernelOutput -notmatch 'Linux version 6\.12\.0' -or $kernelOutput -cmatch 'deleted inode|I/O error|BUG:|WARNING:') {
            throw 'Linux kernel reported a runtime or filesystem error.'
        }
        if ($VerifyPersistence -and ($report -match 'linux\$ write /home/native-validation-note.txt' -or
            $report -notmatch '(?s)linux\$ cat /home/desktop-note.txt\r?\narquivo-criado-pela-interface-linux\r?\n.*linux\$ desktop')) {
            throw 'The second boot did not read the existing files before modifying them.'
        }
        $capture = Join-Path (Split-Path $log) 'linux-framebuffer.bmp'
        if (-not (Test-Path -LiteralPath $capture) -or (Get-Item -LiteralPath $capture).LastWriteTime -lt $started) {
            throw 'No fresh GPU framebuffer capture.'
        }
        Add-Type -AssemblyName System.Drawing
        $bitmap = [System.Drawing.Bitmap]::FromFile($capture)
        try {
            if ($bitmap.Width -lt 320 -or [Math]::Abs($bitmap.Width / $bitmap.Height - 16.0 / 9.0) -gt 0.01) {
                throw 'Rendered output lost its 16:9 proportion.'
            }
            $header = $bitmap.GetPixel([int]($bitmap.Width * 140 / 1280), [int]($bitmap.Height * 100 / 720))
            if ([Math]::Abs($header.R - 34) -gt 2 -or [Math]::Abs($header.G - 57) -gt 2 -or [Math]::Abs($header.B - 84) -gt 2) {
                throw "GPU readback does not match the Linux-generated window header: $header"
            }
            $evidence = Join-Path $PSScriptRoot '..\validation'
            New-Item -ItemType Directory -Force $evidence | Out-Null
            $bitmap.Save((Join-Path $evidence 'linux-desktop.png'), [System.Drawing.Imaging.ImageFormat]::Png)
            Copy-Item -LiteralPath $log -Destination (Join-Path $evidence 'linux-session-appcontainer.log')
            if ($VerifyPersistence) { Copy-Item -LiteralPath $log -Destination (Join-Path $evidence 'linux-persistence-appcontainer.log') }
            Write-Output "PASS: GPU readback $($bitmap.Width)x$($bitmap.Height), 16:9, Linux GUI header pixels."
        } finally { $bitmap.Dispose() }
        Write-Output 'PASS: native Linux terminal and ELF framebuffer in the UWP AppContainer.'
        exit 0
    }
    if (-not (Get-Process -Id $applicationPid -ErrorAction SilentlyContinue)) {
        throw 'Linux-Xbox exited before reporting kernel status. Inspect LocalState/kernel-live.log and the Windows crash report.'
    }
    Start-Sleep -Milliseconds 200
} while ((Get-Date) -lt $deadline)
throw "No fresh kernel report at $log. Restart the app before repeating a boot; inspect LocalState/kernel-live.log."







