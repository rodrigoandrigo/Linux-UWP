$ErrorActionPreference = 'Stop'
$project = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco = [IO.Path]::GetFullPath((Join-Path $project '..\..\MoCoLinux'))
$artifact = Get-Content -LiteralPath (Join-Path $project 'validation\linux-import-build.json') -Raw | ConvertFrom-Json
$probe = Join-Path $moco '.native-kernel\host\kernel_boot_probe.exe'
$cache = Join-Path $moco '.native-kernel'
$image = Join-Path $cache ('installer-check-' + [Guid]::NewGuid().ToString('N') + '.img')
Copy-Item -LiteralPath (Join-Path $project 'Assets\LinuxHomeSeed.img') -Destination $image
$badProfile = $image + '.bad.moco'
$bytes = [IO.File]::ReadAllBytes($artifact.ProfilePath); $bytes[24] = $bytes[24] -bxor 255
[IO.File]::WriteAllBytes($badProfile,$bytes)
$before = (Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash
$output = & $probe install $image $artifact.ElfPath $badProfile 'installed'
$status = $LASTEXITCODE
if ($status -eq 0 -or ($output -join "`n") -notmatch 'INSTALL validation=-8; image untouched' -or
    $before -ne (Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash) { throw 'Bad package changed the image or was accepted.' }
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $artifact.ElfPath -ProfilePath $artifact.ProfilePath -Name 'installed' -ImagePath $image -NoBuild | Out-Host
$replacement = Join-Path $moco 'src\colinux\os\uwp\user\programs\terminal.elf'
$output = & $probe install $image $replacement ($replacement+'.moco') 'installed'
$status = $LASTEXITCODE
if ($status -eq 0 -or ($output -join "`n") -notmatch 'install=-17;') { throw 'Existing program was not protected against replacement.' }
$output = & (Join-Path $PSScriptRoot 'Run-LinuxScript.ps1') -ImagePath $image -Command 'exec /home/apps/installed/program hello Linux' -NoBuild
$text = $output -join "`n"
if ($text -notmatch 'external ELF: source build outside app' -or $text -notmatch 'execve: CLOEXEC and inherited descriptor OK' -or
    $text -notmatch 'SCRIPT status=0; exit=0; exec=3;' -or $text -match 'TEST FAIL') { throw 'The original program failed after a rejected replacement.' }
$output | Set-Content -LiteralPath (Join-Path $project 'validation\linux-installer-safety.log')
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image
$exitSource = Join-Path $moco 'src\colinux\os\uwp\user\programs\exit_test.c'
$exitArtifact = & (Join-Path $PSScriptRoot 'Build-LinuxProgram.ps1') -Source $exitSource -Name 'exit-test'
& (Join-Path $PSScriptRoot 'Install-LinuxProgram.ps1') -ElfPath $exitArtifact.ElfPath -ProfilePath $exitArtifact.ProfilePath -Name 'exits' -ImagePath $image -NoBuild | Out-Host
$commands = $image + '.commands'
[IO.File]::WriteAllText($commands,"exec /home/apps/exits/program`n",[Text.UTF8Encoding]::new($false))
try {
    $output = & $probe script $image $commands
    $status = $LASTEXITCODE
    $output | Set-Content -LiteralPath (Join-Path $project 'validation\linux-exit-code.log')
    if ($status -ne 23 -or ($output -join "`n") -notmatch 'SCRIPT status=0; exit=23; exec=1;') {
        throw 'Linux program exit code was confused with a kernel failure.'
    }
} finally { Remove-Item -LiteralPath $commands -ErrorAction SilentlyContinue }
Write-Output 'PASS: bad SHA rejected without image writes; existing program preserved; scripted EOF and original ELF execution passed.'
