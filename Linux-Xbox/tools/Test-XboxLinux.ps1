#requires -Version 7.0
<#
.SYNOPSIS
Runs the installed Linux-Xbox kernel/terminal/framebuffer test via Device Portal.
.DESCRIPTION
Uses the official WDP REST endpoints. Requires the build containing the one-shot
LocalState request handler. Does not install, uninstall or replace disk images.
#>
param(
    [Parameter(Mandatory=$true)][uri]$PortalUri,
    [PSCredential]$Credential,
    [switch]$SkipCertificateCheck,
    [ValidateRange(5,600)][int]$TimeoutSeconds=120,
    [string]$OutputDirectory
    ,[ValidateSet('Legacy','M6')][string]$Scenario='Legacy'
)
$ErrorActionPreference='Stop'
if($PortalUri.Scheme -notin @('https','http') -or $PortalUri.UserInfo -or $PortalUri.Query -or $PortalUri.Fragment -or $PortalUri.AbsolutePath -ne '/') { throw 'Use a Device Portal origin, e.g. https://192.168.1.20:11443/.' }
if($Credential -and $PortalUri.Scheme -ne 'https') { throw 'Use HTTPS when supplying Device Portal credentials.' }
$session=[Microsoft.PowerShell.Commands.WebRequestSession]::new()
$headers=@{}
if($Credential) {
    $secret=$Credential.GetNetworkCredential()
    $headers.Authorization='Basic '+[Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($secret.UserName+':'+$secret.Password))
    $secret=$null
}
function Invoke-Portal {
    param([string]$Path,[string]$Method='GET',[hashtable]$Query=@{},[hashtable]$Form)
    $suffix=($Query.GetEnumerator() | Sort-Object Key | ForEach-Object { [uri]::EscapeDataString($_.Key)+'='+[uri]::EscapeDataString([string]$_.Value) }) -join '&'
    $target=[uri]::new($PortalUri,($Path.TrimStart('/')+$(if($suffix){'?'+$suffix})))
    $cookie=$session.Cookies.GetCookies($PortalUri)['CSRF-Token']
    if($cookie) { $headers['X-CSRF-Token']=$cookie.Value }
    $options=@{Uri=$target;Method=$Method;Headers=$headers;WebSession=$session;TimeoutSec=20;MaximumRedirection=0;SkipCertificateCheck=[bool]$SkipCertificateCheck}
    if($Form) { $options.Form=$Form }
    Invoke-WebRequest @options
}
function Text-Content($Response) {
    if($Response.Content -is [byte[]]) { return [Text.Encoding]::UTF8.GetString($Response.Content) }
    [string]$Response.Content
}
function Json-Content($Response) { (Text-Content $Response) | ConvertFrom-Json }
function Encode-Portal([string]$Value) { [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($Value)) }
function Download-Portal([string]$Name) {
    Invoke-Portal 'api/filesystem/apps/file' -Query @{knownfolderid='LocalAppData';packagefullname=$package.PackageFullName;path='/LocalState';filename=$Name}
}
function Save-Content($Response,[string]$Path) {
    if($Response.Content -is [byte[]]) { [IO.File]::WriteAllBytes($Path,$Response.Content) }
    else { [IO.File]::WriteAllText($Path,[string]$Response.Content,[Text.UTF8Encoding]::new($false)) }
}
function Collect-PortalDiagnostics {
    $folder=Join-Path $OutputDirectory 'diagnostics'
    New-Item -ItemType Directory -Path $folder -Force | Out-Null
    $observations=@()
    foreach($name in @('linux-portal-live.log','linux-session.log','linux-kernel-session.log','kernel-live.log')) {
        try {
            $response=Download-Portal $name
            Save-Content $response (Join-Path $folder $name)
            $correlated=(Text-Content $response).Contains('PORTAL REQUEST '+$nonce)
            $observations += [ordered]@{File=$name;Downloaded=$true;Freshness=$(if($correlated){'request-correlated'}else{'unverified'})}
        } catch { $observations += [ordered]@{File=$name;Downloaded=$false;Error=$_.Exception.Message} }
    }
    try { Json-Content (Invoke-Portal 'api/resourcemanager/processes') | ConvertTo-Json -Depth 8 | Set-Content (Join-Path $folder 'processes.json') } catch {}
    [ordered]@{Nonce=$nonce;Utc=[DateTime]::UtcNow.ToString('o');Files=$observations;Note='Diagnostic downloads do not prove test completion. Uncorrelated files can be stale.'} |
        ConvertTo-Json -Depth 8 | Set-Content (Join-Path $folder 'manifest.json')
}
$device=Json-Content (Invoke-Portal 'api/os/devicefamily')
if($device.DeviceType -ne 'Windows.Xbox') { throw "Expected Windows.Xbox, got $($device.DeviceType). No app was changed." }
$packages=Json-Content (Invoke-Portal 'api/app/packagemanager/packages')
$matches=@($packages.InstalledPackages | Where-Object { $_.Name -eq 'cf54bea0-99ed-4294-8b71-0439d05fb5df' })
if($matches.Count -ne 1) { throw 'Install one matching x64 Linux-Xbox package before running this test.' }
$package=$matches[0]
$processes=Json-Content (Invoke-Portal 'api/resourcemanager/processes')
if(@($processes.Processes | Where-Object { $_.PackageFullName -eq $package.PackageFullName }).Count) { throw 'Linux-Xbox is already running; finish its session first.' }
$nonce='portal-'+[guid]::NewGuid().ToString('N')
if(!$OutputDirectory) { $OutputDirectory=Join-Path $PSScriptRoot ('..\validation\xbox-linux\'+$nonce) }
$OutputDirectory=[IO.Path]::GetFullPath($OutputDirectory)
New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null
if($Scenario -eq 'M6') { . (Join-Path $PSScriptRoot 'XboxAcceptancePortal.ps1');Invoke-XboxAcceptancePortal;exit 0 }
$commands=@("echo $nonce-begin",'uname','shell',"echo $nonce-shell",'exit','graphics','desktop','cat /home/desktop-note.txt',"echo $nonce-end",'exit')
$request=Join-Path $OutputDirectory 'linux-portal-test.txt'
[IO.File]::WriteAllText($request,"MOCO_LINUX_TEST_V1`n"+($commands -join "`n"),[Text.UTF8Encoding]::new($false))
$package | ConvertTo-Json -Depth 6 | Set-Content (Join-Path $OutputDirectory 'package.json')
$device | ConvertTo-Json -Depth 6 | Set-Content (Join-Path $OutputDirectory 'device.json')
$pending=$false
try { $null=Download-Portal 'linux-portal-test.txt'; $pending=$true } catch { if([int]$_.Exception.Response.StatusCode -ne 404) { throw } }
if($pending) { throw 'A portal test request already exists; leaving it untouched.' }
# Only the test request is uploaded. Validation uses linux-home-validation.img.
$null=Invoke-Portal 'api/filesystem/apps/file' -Method POST -Query @{knownfolderid='LocalAppData';packagefullname=$package.PackageFullName;path='/LocalState';extract='false'} -Form @{file=Get-Item -LiteralPath $request}
$null=Invoke-Portal 'api/taskmanager/app' -Method POST -Query @{appid=(Encode-Portal ($package.PackageFamilyName+'!App'));package=(Encode-Portal $package.PackageFullName)}
$running=Json-Content (Invoke-Portal 'api/resourcemanager/processes')
$owned=@($running.Processes | Where-Object { $_.PackageFullName -eq $package.PackageFullName -and $_.ImageName -eq 'Linux-Xbox.exe' })
if($owned.Count -ne 1) { Collect-PortalDiagnostics; throw 'The launched Linux-Xbox process could not be identified; leaving it untouched.' }
$ownedPid=$owned[0].ProcessId
$deadline=[DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
$report=$null
while([DateTime]::UtcNow -lt $deadline) {
    try {
        $candidate=Text-Content (Download-Portal 'linux-session.log')
        if(($candidate.Contains('PORTAL REQUEST '+$nonce) -or ($candidate.Contains($nonce+'-begin') -and $candidate.Contains($nonce+'-end'))) -and $candidate.Contains('SESSION COMPLETE')) { $report=$candidate; break }
    } catch {
        if([int]$_.Exception.Response.StatusCode -ne 404) { throw }
    }
    Start-Sleep -Milliseconds 250
}
if(!$report) { Collect-PortalDiagnostics; throw 'No fresh nonce-matched completed report. Check the installed build and linux-portal-test.txt consumption. The app was left untouched.' }
[IO.File]::WriteAllText((Join-Path $OutputDirectory 'linux-session.log'),$report,[Text.UTF8Encoding]::new($false))
Collect-PortalDiagnostics
if($report -notmatch 'SESSION status=0; terminal=0; exit=0; syscalls=\d+; framebuffer=1; halt=0; render=0; mount=0; unmount=0; flush=0; sync=0; exec=1;' -or $report -notmatch 'fault=0x0;' -or $report.Contains('falha na sessao PTY')) { throw 'Xbox kernel/terminal/graphical session or clean shutdown failed; evidence saved.' }
foreach($marker in @(($nonce+'-shell'),'shell: encerrado; codigo=0','Linux 6.12','desktop: file created','arquivo-criado-pela-interface-linux')) { if(!$report.Contains($marker)) { throw "Missing Xbox test marker: $marker" } }
$kernel=Download-Portal 'linux-kernel-session.log'
Save-Content $kernel (Join-Path $OutputDirectory 'linux-kernel-session.log')
if((Text-Content $kernel) -cmatch 'deleted inode|I/O error|BUG:|WARNING:') { throw 'Kernel runtime/filesystem error in Xbox log.' }
$capture=Join-Path $OutputDirectory 'linux-framebuffer.bmp'
Save-Content (Download-Portal 'linux-framebuffer.bmp') $capture
Add-Type -AssemblyName System.Drawing
$bitmap=[Drawing.Bitmap]::FromFile($capture)
try {
    if($bitmap.Width -lt 320 -or [Math]::Abs($bitmap.Width/$bitmap.Height-16.0/9.0) -gt 0.01) { throw 'Xbox rendered output lost its 16:9 proportion.' }
    $pixel=$bitmap.GetPixel([int]($bitmap.Width*140/1280),[int]($bitmap.Height*100/720))
    if([Math]::Abs($pixel.R-34) -gt 2 -or [Math]::Abs($pixel.G-57) -gt 2 -or [Math]::Abs($pixel.B-84) -gt 2) { throw 'Xbox GPU readback does not match the Linux framebuffer.' }
    $width=$bitmap.Width; $height=$bitmap.Height
} finally { $bitmap.Dispose() }
# Stop only the same launched package/PID after its report proves clean halt.
$current=Json-Content (Invoke-Portal 'api/resourcemanager/processes')
if(!@($current.Processes | Where-Object { $_.PackageFullName -eq $package.PackageFullName -and $_.ProcessId -eq $ownedPid }).Count) { throw 'Process ownership changed; leaving the app untouched.' }
$null=Invoke-Portal 'api/taskmanager/app' -Method DELETE -Query @{package=(Encode-Portal $package.PackageFullName)}
[ordered]@{DeviceType=$device.DeviceType;PackageFullName=$package.PackageFullName;Nonce=$nonce;ProcessId=$ownedPid;Width=$width;Height=$height;Kernel=$true;Terminal=$true;Graphical=$true;CleanHalt=$true;Utc=[DateTime]::UtcNow.ToString('o')} | ConvertTo-Json | Set-Content (Join-Path $OutputDirectory 'result.json')
Write-Output "PASS: Linux kernel, PTY shell and graphical framebuffer on Windows.Xbox; evidence: $OutputDirectory"

exit 0
