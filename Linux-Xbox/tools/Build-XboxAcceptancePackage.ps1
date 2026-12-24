#requires -Version 7.0
param([switch]$NoBuild,[string]$CertificatePath,[string]$OutputDirectory,[ValidateSet('M6','M7','M7.1','M8','M9','M9.1','M9.2','M9.3','M9.4','M9.5','M10','M11','M12','M13','M14')][string]$Milestone='M6')
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$sdk='C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64'
$python='C:\msys64\ucrt64\bin\python.exe'
if(!$OutputDirectory) {$OutputDirectory=Join-Path $project ('AppPackages/'+$Milestone)}
$OutputDirectory=[IO.Path]::GetFullPath($OutputDirectory);New-Item -ItemType Directory -Force $OutputDirectory | Out-Null
if(!$CertificatePath) {$CertificatePath=Join-Path $project 'Linux-Xbox_TemporaryKey.pfx'}
$certificate=[Security.Cryptography.X509Certificates.X509Certificate2]::new([IO.Path]::GetFullPath($CertificatePath),'',[Security.Cryptography.X509Certificates.X509KeyStorageFlags]::EphemeralKeySet)
if(!$certificate.HasPrivateKey -or $certificate.Subject -ne 'CN=rodri' -or $certificate.NotAfter -le (Get-Date)) {throw 'A valid development signing PFX matching CN=rodri is required'}
if(!$NoBuild) {
 if($Milestone -in @('M13','M14')) {& (Join-Path $PSScriptRoot 'Build-LinuxAlsa.ps1') *> (Join-Path $project 'validation/m13-alsa-build.log')}
 if($Milestone -in @('M10','M11','M12','M13','M14')) {& (Join-Path $project '../MoCoLinux/src/colinux/os/uwp/kernel/Prepare-LklKernel.ps1') *> (Join-Path $project 'validation/m10-kernel-package-build.log')}
 if($Milestone -in @('M9.5','M10','M11','M12','M13','M14')) {& (Join-Path $project '../MoCoLinux/src/colinux/os/uwp/user/programs/Build-Terminal.ps1') *> (Join-Path $project 'validation/m9-5-terminal-build.log')}
 if($Milestone -in @('M9','M9.1','M9.2','M9.3','M9.4','M9.5','M10','M11','M12','M13','M14')) {& (Join-Path $PSScriptRoot 'Build-LinuxCompositor.ps1') -NoBuildDependencies *> (Join-Path $project 'validation/m9-package-frontend.log')}
 if($Milestone -in @('M8','M9','M9.1','M9.2','M9.3','M9.4','M9.5','M10','M11','M12','M13','M14')) {& (Join-Path $PSScriptRoot 'Build-M8Profiles.ps1') *> (Join-Path $project 'validation/m8-package-profiles.log')}
 if($Milestone -eq 'M14'){& (Join-Path $PSScriptRoot 'Write-KernelFeatures.ps1')}
 & 'C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe' (Join-Path $project 'Linux-Xbox.vcxproj') /t:Build /p:Configuration=Debug /p:Platform=x64 /p:AppxPackageSigningEnabled=false /p:GenerateAppxPackageOnBuild=true /p:AppxBundle=Never /p:UapAppxPackageBuildMode=SideloadOnly /m:4 /nologo /v:minimal *> (Join-Path $project 'validation/m6-package-build.log')
 if($LASTEXITCODE) {throw 'Debug x64 packaging build failed'}
}
$unsignedPackage=Join-Path $project 'AppPackages/Linux-Xbox/Linux-Xbox_1.0.0.0_x64_Debug_Test/Linux-Xbox_1.0.0.0_x64_Debug.msix'
if(!(Test-Path $unsignedPackage)) {throw 'Missing unsigned build package'}
$work=Join-Path $project ('validation/m6-pack-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force $work | Out-Null
$stage=Join-Path $work 'payload';$runtime=Join-Path $work 'vclibs'
& "$sdk\makeappx.exe" unpack /p $unsignedPackage /d $stage /o *> (Join-Path $work 'unpack.log');if($LASTEXITCODE){throw 'Payload extraction failed'}
$framework='C:\Program Files (x86)\Microsoft SDKs\Windows Kits\10\ExtensionSDKs\Microsoft.VCLibs\14.0\Appx\Debug\x64\Microsoft.VCLibs.x64.Debug.14.00.appx'
& "$sdk\makeappx.exe" unpack /p $framework /d $runtime /o *> (Join-Path $work 'runtime-unpack.log');if($LASTEXITCODE){throw 'C++ runtime extraction failed'}
Get-ChildItem $runtime -File -Filter '*.dll' | Copy-Item -Destination $stage -Force
Copy-Item "$sdk\ucrt\ucrtbased.dll" $stage -Force
[xml]$manifest=Get-Content (Join-Path $stage 'AppxManifest.xml') -Raw
$ns=[Xml.XmlNamespaceManager]::new($manifest.NameTable);$ns.AddNamespace('p','http://schemas.microsoft.com/appx/manifest/foundation/windows10')
foreach($dependency in @($manifest.SelectNodes('/p:Package/p:Dependencies/p:PackageDependency',$ns))) {$null=$dependency.ParentNode.RemoveChild($dependency)}
$manifest.Save((Join-Path $stage 'AppxManifest.xml'))
foreach($name in @('AppxBlockMap.xml','AppxSignature.p7x','[Content_Types].xml')) { $file=Join-Path $stage $name;if(Test-Path -LiteralPath $file){Remove-Item -LiteralPath $file} }
$auditOptions=@();if($Milestone -in @('M13','M14')){$auditOptions+='--require-alsa'};if($Milestone -eq 'M14'){$auditOptions+='--require-fat-ntfs'};if(($Milestone -like 'M7*' -or $Milestone -in @('M8','M9','M9.1','M9.2','M9.3','M9.4','M9.5','M10','M11','M12','M13','M14'))) {$auditOptions+='--require-m7'}
if($Milestone -in @('M8','M9','M9.1','M9.2','M9.3','M9.4','M9.5','M10','M11','M12','M13','M14')) {$auditOptions+='--require-m8'}
& $python (Join-Path $PSScriptRoot 'm6_package_audit.py') $stage --trim-runtime @auditOptions --output (Join-Path $work 'closure.json') *> (Join-Path $work 'closure.log')
if($LASTEXITCODE) {Get-Content (Join-Path $work 'closure.log') | Out-Host;throw 'Package dependency closure failed'}
$package=Join-Path $OutputDirectory ('Linux-Xbox_'+$Milestone+'_1.0.0.0_x64_Debug.msix')
& "$sdk\makeappx.exe" pack /d $stage /p $package /o /h SHA256 *> (Join-Path $work 'pack.log');if($LASTEXITCODE){throw 'Package generation failed'}
& "$sdk\signtool.exe" sign /fd SHA256 /f $CertificatePath $package *> (Join-Path $work 'sign.log');if($LASTEXITCODE){throw 'Package signing failed'}
[IO.File]::WriteAllBytes((Join-Path $OutputDirectory ('Linux-Xbox_'+$Milestone+'_Development.cer')),$certificate.Export([Security.Cryptography.X509Certificates.X509ContentType]::Cert))
Copy-Item (Join-Path $work 'closure.json') (Join-Path $OutputDirectory 'dependency-closure.json') -Force
& (Join-Path $PSScriptRoot 'Test-XboxAcceptancePackage.ps1') -PackagePath $package -CertificatePath (Join-Path $OutputDirectory ('Linux-Xbox_'+$Milestone+'_Development.cer')) -OutputDirectory $OutputDirectory -RequireM7:(($Milestone -like 'M7*' -or $Milestone -in @('M8','M9','M9.1','M9.2','M9.3','M9.4','M9.5','M10','M11','M12','M13','M14'))) -RequireM8:($Milestone -in @('M8','M9','M9.1','M9.2','M9.3','M9.4','M9.5','M10','M11','M12','M13','M14')) -RequireAlsa:($Milestone -in @('M13','M14')) -RequireFatNtfs:($Milestone -eq 'M14')
Write-Output "Signed Debug x64 package: $package"
