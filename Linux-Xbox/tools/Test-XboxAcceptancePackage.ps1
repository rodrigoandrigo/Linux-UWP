#requires -Version 7.0
param([Parameter(Mandatory)][string]$PackagePath,[Parameter(Mandatory)][string]$CertificatePath,[string]$OutputDirectory,[switch]$RequireM7,[switch]$RequireM8,[switch]$RequireAlsa,[switch]$RequireFatNtfs)
$ErrorActionPreference='Stop'
$PackagePath=[IO.Path]::GetFullPath($PackagePath)
if(!$OutputDirectory){$OutputDirectory=Split-Path $PackagePath -Parent}
New-Item -ItemType Directory -Force $OutputDirectory | Out-Null
$auditOptions=@();if($RequireM7) {$auditOptions+='--require-m7'}
if($RequireM8) {$auditOptions+='--require-m8'}
if($RequireAlsa) {$auditOptions+='--require-alsa'}
if($RequireFatNtfs) {$auditOptions+='--require-fat-ntfs'}
& C:\msys64\ucrt64\bin\python.exe (Join-Path $PSScriptRoot 'm6_package_audit.py') $PackagePath @auditOptions --output (Join-Path $OutputDirectory 'package-audit.json') | Out-Host
if($LASTEXITCODE){throw 'Package payload/blockmap validation failed'}
Add-Type -AssemblyName System.IO.Compression.FileSystem
Add-Type -AssemblyName System.Security.Cryptography.Pkcs
$zip=[IO.Compression.ZipFile]::OpenRead($PackagePath)
function Read-Part([string]$name) {
 $entry=$zip.GetEntry($name);if(!$entry){throw "Missing signed package part: $name"}
 $memory=[IO.MemoryStream]::new();$stream=$entry.Open();try{$stream.CopyTo($memory);return ,$memory.ToArray()}finally{$stream.Dispose();$memory.Dispose()}
}
try {
 $signature=Read-Part 'AppxSignature.p7x'
 if([Text.Encoding]::ASCII.GetString($signature,0,4) -ne 'PKCX'){throw 'Invalid APPX signature header'}
 $cms=[Security.Cryptography.Pkcs.SignedCms]::new();$cms.Decode([byte[]]$signature[4..($signature.Length-1)]);$cms.CheckSignature($true)
 if($cms.SignerInfos.Count -ne 1 -or $cms.SignerInfos[0].DigestAlgorithm.Value -ne '2.16.840.1.101.3.4.2.1'){throw 'Expected one SHA256 signer'}
 $certificate=[Security.Cryptography.X509Certificates.X509Certificate2]::new([IO.Path]::GetFullPath($CertificatePath))
 if($cms.SignerInfos[0].Certificate.Thumbprint -ne $certificate.Thumbprint){throw 'Unexpected package signer'}
 [xml]$manifest=([Text.Encoding]::UTF8.GetString((Read-Part 'AppxManifest.xml'))).TrimStart([char]0xfeff)
 if($manifest.Package.Identity.Publisher -ne $certificate.Subject){throw 'Publisher/certificate mismatch'}
 $chain=[Security.Cryptography.X509Certificates.X509Chain]::new()
 try {
  $chain.ChainPolicy.TrustMode=[Security.Cryptography.X509Certificates.X509ChainTrustMode]::CustomRootTrust
  $chain.ChainPolicy.RevocationMode=[Security.Cryptography.X509Certificates.X509RevocationMode]::NoCheck
  $null=$chain.ChainPolicy.CustomTrustStore.Add($certificate)
  if(!$chain.Build($certificate)){throw 'Development certificate validation failed with process-local trust'}
 }finally{$chain.Dispose()}
 # Standard APPX SIP SHA256 digest records inside signed SpcIndirectDataContent.
 $content=$cms.ContentInfo.Content;$hex=[Convert]::ToHexString($content);$at=$hex.IndexOf('4150505841585043')
 if($at -lt 0 -or $at%2 -or ($content.Length-$at/2-4)%36){throw 'Invalid APPX SIP digest records'}
 $digests=@{}
 for($position=[int]($at/2)+4;$position -lt $content.Length;$position+=36){
  $tag=[Text.Encoding]::ASCII.GetString($content,$position,4)
  if($tag -notin @('AXPC','AXCD','AXCT','AXBM','AXCI') -or $digests.ContainsKey($tag)){throw 'Unexpected/duplicate APPX digest tag'}
  $digests[$tag]=[Convert]::ToHexString([byte[]]$content[($position+4)..($position+35)])
 }
 foreach($pair in @(@{Tag='AXBM';Part='AppxBlockMap.xml'},@{Tag='AXCT';Part='[Content_Types].xml'})) {
  if($digests[$pair.Tag] -ne [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData((Read-Part $pair.Part)))){throw ('Signed digest mismatch: '+$pair.Part)}
 }
 if($zip.GetEntry('AppxMetadata/CodeIntegrity.cat')){if($digests['AXCI'] -ne [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData((Read-Part 'AppxMetadata/CodeIntegrity.cat')))){throw 'Code integrity digest mismatch'}}
}finally{$zip.Dispose()}
$auth=Get-AuthenticodeSignature -FilePath $PackagePath
if($auth.Status -in @('HashMismatch','NotSigned') -or !$auth.SignerCertificate -or $auth.SignerCertificate.Thumbprint -ne $certificate.Thumbprint){throw "Windows signature validation failed: $($auth.Status)"}
[pscustomobject]@{Package=$PackagePath;Sha256=(Get-FileHash $PackagePath -Algorithm SHA256).Hash;Bytes=(Get-Item $PackagePath).Length;Signer=$certificate.Subject;Thumbprint=$certificate.Thumbprint;CertificateExpires=$certificate.NotAfter;CmsSignatureValid=$true;SignedBlockmapDigestValid=$true;PayloadBlockHashesValid=$true;AuthenticodeStatus=[string]$auth.Status;Trust='Development certificate validated with process-local custom trust; no certificate store modification';Installed=$false} | ConvertTo-Json -Depth 3 | Set-Content (Join-Path $OutputDirectory 'signature-validation.json')
Write-Output 'PASS: signed Debug x64 package, publisher, signed blockmap/content-type digests and payload hashes; no installation or certificate import.'
