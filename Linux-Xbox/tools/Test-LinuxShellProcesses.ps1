$ErrorActionPreference='Stop'
$commands=@(
    'exec /bin/busybox sh',
    'printf "shell-pipe-data\n" | /bin/busybox cat | /bin/busybox wc -c',
    'echo chain-status:$?',
    'echo substitution:$(/bin/busybox echo command-substitution)',
    '/bin/busybox echo redirected-data | /bin/busybox cat > /home/process-pipeline.txt',
    '/bin/busybox cat /home/process-pipeline.txt',
    '/bin/busybox false',
    'echo child-status:$?',
    'exit'
)
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command $commands `
    -ExpectedMarker @("`n16`n",'chain-status:0','substitution:command-substitution','redirected-data','child-status:1') `
    -LogName linux-child-exec-shell-processes
$package=Get-AppxPackage -Name cf54bea0-99ed-4294-8b71-0439d05fb5df
$image=Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home-validation.img"
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
Write-Output 'PASS: BusyBox native child exec, chained pipes, command substitution, redirection and external exit status in UWP.'
exit 0
