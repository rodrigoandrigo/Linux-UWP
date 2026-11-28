$ErrorActionPreference='Stop'
$started=Get-Date
$nonce='queued-'+[guid]::NewGuid().ToString('N')
$commands=@("echo $nonce-begin",'uname','shell',"echo $nonce-shell",'exit','graphics','desktop','cat /home/desktop-note.txt',"echo $nonce-end",'exit')
& (Join-Path $PSScriptRoot 'Test-RegisteredLinuxScript.ps1') -Queued -Command $commands -ExpectedMarker @($nonce,'shell: encerrado; codigo=0','desktop: file created','arquivo-criado-pela-interface-linux','framebuffer=1;','exec=1;') -LogName linux-portal-queued
$report=Get-Content (Join-Path $PSScriptRoot '..\validation\linux-portal-queued.log') -Raw
if(!$report.Contains('PORTAL REQUEST '+$nonce)) { throw 'Missing independent request ID in final report.' }
$package=Get-AppxPackage -Name cf54bea0-99ed-4294-8b71-0439d05fb5df
$live=Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-portal-live.log"
if((Get-Item $live).LastWriteTime -lt $started -or !(Get-Content $live -Raw).Contains('PORTAL REQUEST '+$nonce)) { throw 'Missing fresh pre-kernel diagnostic record.' }
Copy-Item -LiteralPath $live -Destination (Join-Path $PSScriptRoot '..\validation\linux-portal-live-pc.log')
$capture=Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-framebuffer.bmp"
if((Get-Item -LiteralPath $capture).LastWriteTime -lt $started) { throw 'Stale GPU capture.' }
Add-Type -AssemblyName System.Drawing
$bitmap=[Drawing.Bitmap]::FromFile($capture)
try {
    if($bitmap.Width -lt 320 -or [Math]::Abs($bitmap.Width/$bitmap.Height-16.0/9.0) -gt 0.01) { throw 'Lost 16:9 output.' }
    $pixel=$bitmap.GetPixel([int]($bitmap.Width*140/1280),[int]($bitmap.Height*100/720))
    if([Math]::Abs($pixel.R-34) -gt 2 -or [Math]::Abs($pixel.G-57) -gt 2 -or [Math]::Abs($pixel.B-84) -gt 2) { throw 'GPU readback mismatch.' }
    $bitmap.Save((Join-Path $PSScriptRoot '..\validation\linux-portal-queued.png'),[Drawing.Imaging.ImageFormat]::Png)
} finally { $bitmap.Dispose() }
Write-Output 'PASS: one-shot queued request, real Linux kernel/PTY shell and GPU framebuffer on PC UWP; not Xbox hardware validation.'

exit 0
