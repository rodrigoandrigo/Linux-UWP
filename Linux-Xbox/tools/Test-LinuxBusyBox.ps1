$ErrorActionPreference = 'Stop'
$project = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco = [IO.Path]::GetFullPath((Join-Path $project '..\..\MoCoLinux'))
$elf = Join-Path $project 'Assets\LinuxUserspace\busybox.elf'
$image = Join-Path $moco ('.native-kernel\busybox-check-' + [Guid]::NewGuid().ToString('N') + '.img')
Copy-Item -LiteralPath (Join-Path $project 'Assets\LinuxHomeSeed.img') -Destination $image
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $elf -Name 'busybox' -ImagePath $image | Out-Host
$cli = [Collections.Generic.List[string]]::new()
foreach ($case in @(
    @{ Args='--list'; Marker="cat`n" },
    @{ Args='ls -l /home'; Marker='busybox-note.txt'; Prepare=$true },
    @{ Args='cat /home/busybox-note.txt'; Marker='busybox-real-file' },
    @{ Args='head /home/busybox-note.txt'; Marker='busybox-real-file' },
    @{ Args='wc /home/busybox-note.txt'; Marker='18 /home/busybox-note.txt' },
    @{ Args='uname -s'; Marker="`nLinux`n" }
)) {
    $commands = @()
    if ($case.Prepare) { $commands += 'write /home/busybox-note.txt busybox-real-file' }
    $commands += 'exec -a busybox /home/apps/busybox/program ' + $case.Args
    $output = & (Join-Path $PSScriptRoot 'Run-LinuxScript.ps1') -ImagePath $image -Command $commands -NoBuild
    $text = ($output -join "`n").Replace("`r",'')
    if (-not $text.Contains($case.Marker) -or -not $text.Contains('SCRIPT status=0; exit=0; exec=1;')) { throw "BusyBox CLI case failed: $($case.Args)" }
    $cli.Add($text)
}
$cli | Set-Content -LiteralPath (Join-Path $project 'validation\linux-busybox-cli.log')
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command @('exec /bin/busybox --list') -ExpectedMarker @("`nash`n","`ncat`n","`nls`n") -LogName linux-busybox-list-appcontainer
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command @('write /home/busybox-note.txt busybox-real-file','exec /bin/busybox ls -l /home') -ExpectedMarker @('busybox-note.txt','-rw-------') -LogName linux-busybox-ls-appcontainer
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command @('exec /bin/busybox cat /home/busybox-note.txt') -ExpectedMarker @("`nbusybox-real-file`n") -LogName linux-busybox-cat-appcontainer
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command @('exec /bin/busybox sh','echo busybox-late-input','for word in alpha beta; do echo $word; done','read token','delayed-value','echo received:$token','uname -s','pwd','exit') -ExpectedMarker @("`nbusybox-late-input`n","`nalpha`n","`nbeta`n",'received:delayed-value',"`nLinux`n","`n/home`n") -LogName linux-busybox-shell-appcontainer
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command @('exec /bin/busybox false') -ExpectedExitCode 1 -LogName linux-busybox-false-appcontainer
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command @('exec /bin/busybox sh',"trap 'echo busybox-signal-caught' USR1",'kill -USR1 $$','echo pid:$$','echo after-trap','exit') `
    -ExpectedMarker @('busybox-signal-caught','pid:1000','after-trap','; signal=0') -LogName linux-busybox-signal-appcontainer
$package = Get-AppxPackage -Name 'cf54bea0-99ed-4294-8b71-0439d05fb5df'
$validationImage = Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home-validation.img"
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $validationImage
Write-Output 'PASS: real BusyBox utilities, packaged userspace, delayed-input ash, persistence and nonzero exit semantics in UWP.'
