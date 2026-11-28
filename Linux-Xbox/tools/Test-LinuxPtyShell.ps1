param([switch]$CliOnly)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '..\..\MoCoLinux'))
& (Join-Path $moco 'src\colinux\os\uwp\user\programs\Build-Terminal.ps1') | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'Terminal ELF build failed.' }
& (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'Native host build failed.' }
$image=Join-Path $moco ('.native-kernel\pty-shell-'+[Guid]::NewGuid().ToString('N')+'.img')
Copy-Item -LiteralPath (Join-Path $project 'Assets\LinuxHomeSeed.img') -Destination $image
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath (Join-Path $project 'Assets\LinuxUserspace\busybox.elf') -Name shellbox -ImagePath $image -NoBuild | Out-Host
$commands=@('shell',"printf 'relay-shell-output:%s\n' 42",'/bin/busybox uname','printf abcdef | /bin/busybox wc -c','echo relay-pipeline:$?','printf relay-persist > /home/pty-relay.txt','exit 7')
# The CLI does not bundle /bin/busybox; populate the volatile VFS using Linux.
$setup=@('cp /home/apps/shellbox/program /bin/busybox','chmod 755 /bin/busybox','cp /home/apps/shellbox/program.moco /bin/busybox.moco')
$report=& (Join-Path $PSScriptRoot 'Run-LinuxScript.ps1') -Command ($setup+$commands) -ImagePath $image -NoBuild |
    Tee-Object -FilePath (Join-Path $project 'validation\linux-pty-shell-cli.log')
$joined=$report -join "`n"
$markers=@('Shell Linux por PTY. Use exit para voltar ao terminal.','relay-shell-output:42','relay-pipeline:0','shell: encerrado; codigo=7','exec=3;')
foreach($marker in $markers) { if(!$joined.Contains($marker)) { $report | Out-Host; throw "Missing $marker" } }
if($joined -notmatch '(?m)^6\r?$' -or $joined.Contains('falha na sessao PTY') -or $joined.Contains('applet not found')) { throw 'PTY pipeline/relay failure.' }
$eof=& (Join-Path $PSScriptRoot 'Run-LinuxScript.ps1') -Command ($setup+@('shell','echo relay-eof-output')) -ImagePath $image -NoBuild |
    Tee-Object -FilePath (Join-Path $project 'validation\linux-pty-shell-eof-cli.log')
if(!(($eof -join "`n").Contains('shell: encerrado; codigo=0'))) { throw 'Host EOF did not end the PTY shell cleanly.' }
$verify=@('cat /home/pty-relay.txt','graphics','exit')
$verification=& (Join-Path $PSScriptRoot 'Run-LinuxScript.ps1') -Command $verify -ImagePath $image -NoBuild |
    Tee-Object -FilePath (Join-Path $project 'validation\linux-pty-shell-return-cli.log')
foreach($marker in @('relay-persist','framebuffer: 1280x720 BGRA gerado pelo ELF Linux')) { if(!(($verification -join "`n").Contains($marker))) { throw "Missing $marker" } }
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
if($CliOnly) { Write-Output 'PASS: terminal PTY shell, pipeline, exit status, persistence and graphics in CLI.'; exit 0 }
$interactive=$commands+@('echo outer-terminal-restored','shell','echo relay-second-shell','exit','graphics','exit')
$interactiveMarkers=@($markers | Where-Object { $_ -ne 'exec=3;' })+@('exec=4;','outer-terminal-restored','relay-second-shell','shell: encerrado; codigo=0','framebuffer: 1280x720 BGRA gerado pelo ELF Linux')
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command $interactive -ExpectedMarker $interactiveMarkers -LogName linux-pty-shell-appcontainer
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Command $verify -ExpectedMarker @('relay-persist','framebuffer: 1280x720 BGRA gerado pelo ELF Linux') -LogName linux-pty-shell-return-appcontainer
$package=Get-AppxPackage -Name cf54bea0-99ed-4294-8b71-0439d05fb5df
$validationImage=Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home-validation.img"
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $validationImage
Write-Output 'PASS: terminal PTY shell, pipeline, exit status, persistence and graphics in CLI and PC UWP.'
exit 0
