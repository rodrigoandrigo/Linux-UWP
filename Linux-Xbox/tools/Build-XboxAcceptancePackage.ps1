#requires -Version 7.0
param([switch]$NoBuild,[string]$CertificatePath,[string]$OutputDirectory,[ValidateSet('M6','M7','M7.1','M8','M9','M9.1','M9.2','M9.3','M9.4','M9.5','M10','M11','M12','M13','M14','M15','M16','M17','M18','M19','M20','M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')][string]$Milestone='M6')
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
 if($Milestone -eq 'M41'){& $python (Join-Path $PSScriptRoot 'Build-M41Probe.py');if($LASTEXITCODE){throw 'M41 fixture build failed'}}
 if($Milestone -in @('M40','M41')){& $python (Join-Path $PSScriptRoot 'Build-Elf32Probe.py');if($LASTEXITCODE){throw 'ELF32 fixture build failed'}}
 if($Milestone -in @('M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Build-LinuxBusyBox.ps1') *> (Join-Path $project 'validation/m25-busybox-build.log')}
 if($Milestone -in @('M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Build-BridgeShaders.ps1')}
 if($Milestone -in @('M13','M14','M15','M16','M17','M18','M19','M20','M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')) {& (Join-Path $PSScriptRoot 'Build-LinuxAlsa.ps1') *> (Join-Path $project 'validation/m13-alsa-build.log')}
 if($Milestone -in @('M10','M11','M12','M13','M14','M15','M16','M17','M18','M19','M20','M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')) {& (Join-Path $project '../MoCoLinux/src/colinux/os/uwp/kernel/Prepare-LklKernel.ps1') *> (Join-Path $project 'validation/m10-kernel-package-build.log')}
 if($Milestone -in @('M9.5','M10','M11','M12','M13','M14','M15','M16','M17','M18','M19','M20','M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')) {& (Join-Path $project '../MoCoLinux/src/colinux/os/uwp/user/programs/Build-Terminal.ps1') *> (Join-Path $project 'validation/m9-5-terminal-build.log')}
 if($Milestone -in @('M15','M16','M17','M18','M19','M20','M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')) {& (Join-Path $PSScriptRoot 'Build-LinuxGraphics.ps1') -NoBuildMusl *> (Join-Path $project 'validation/m15-graphics-build.log')}
 if($Milestone -in @('M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Build-LinuxFoot.ps1') *> (Join-Path $project 'validation/m24-foot-build.log')}
 if($Milestone -in @('M9','M9.1','M9.2','M9.3','M9.4','M9.5','M10','M11','M12','M13','M14','M15','M16','M17','M18','M19','M20','M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')) {& (Join-Path $PSScriptRoot 'Build-LinuxCompositor.ps1') -NoBuildDependencies *> (Join-Path $project 'validation/m9-package-frontend.log')}
 if($Milestone -in @('M8','M9','M9.1','M9.2','M9.3','M9.4','M9.5','M10','M11','M12','M13','M14','M15','M16','M17','M18','M19','M20','M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')) {& (Join-Path $PSScriptRoot 'Build-M8Profiles.ps1') *> (Join-Path $project 'validation/m8-package-profiles.log')}
 if($Milestone -in @('M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Build-DistributionRootfs.ps1')}
 if($Milestone -in @('M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Build-DistributionCatalog.py');if($LASTEXITCODE){throw 'Distribution catalog failed'};& (Join-Path $PSScriptRoot 'Write-DistributionCatalogMetadata.ps1')}
 if($Milestone -in @('M14','M15','M16','M17','M18','M19','M20','M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Write-KernelFeatures.ps1')}
 if($Milestone -in @('M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Write-M25Metadata.ps1') -NativeAccounting:($Milestone -in @('M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')) -NativeSignals:($Milestone -in @('M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41'))}
 if($Milestone -in @('M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Write-M26Metadata.ps1') -Extended:($Milestone -in @('M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41'))}
 if($Milestone -in @('M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Write-M27Metadata.ps1')}
 if($Milestone -in @('M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Write-M28Metadata.ps1')}
 if($Milestone -in @('M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Write-M29Metadata.ps1') -Namespaces:($Milestone -in @('M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41'))}
 if($Milestone -in @('M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Write-M30Metadata.ps1') -Multithread:($Milestone -in @('M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41'))}
 if($Milestone -in @('M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Write-M31Metadata.ps1')}
 if($Milestone -in @('M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Write-M32Metadata.ps1')}
 if($Milestone -in @('M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Write-M33Metadata.ps1')}
 if($Milestone -in @('M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Write-M34Metadata.ps1')}
 if($Milestone -in @('M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Write-M35Metadata.ps1')}
 if($Milestone -in @('M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Write-WorkerStateMetadata.ps1')}
 if($Milestone -in @('M36.3','M36.4','M37','M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Write-SharedVmMetadata.ps1')}
 if($Milestone -in @('M36.4','M37','M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Write-WorkerPoolMetadata.ps1')}
 if($Milestone -in @('M37','M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Write-PreemptionMetadata.ps1')}
 if($Milestone -in @('M38','M39','M40','M41')){& (Join-Path $PSScriptRoot 'Write-RootfsMetadata.ps1')}
 if($Milestone -in @('M40','M41')){& (Join-Path $PSScriptRoot 'Write-Elf32ProbeMetadata.ps1')}
 if($Milestone -eq 'M41'){& (Join-Path $PSScriptRoot 'Write-M41Metadata.ps1')}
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
$auditOptions=@();if($Milestone -in @('M13','M14','M15','M16','M17','M18','M19','M20','M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){$auditOptions+='--require-alsa'};if($Milestone -in @('M14','M15','M16','M17','M18','M19','M20','M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){$auditOptions+='--require-fat-ntfs'};if(($Milestone -like 'M7*' -or $Milestone -in @('M8','M9','M9.1','M9.2','M9.3','M9.4','M9.5','M10','M11','M12','M13','M14','M15','M16','M17','M18','M19','M20','M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41'))) {$auditOptions+='--require-m7'}
if($Milestone -in @('M8','M9','M9.1','M9.2','M9.3','M9.4','M9.5','M10','M11','M12','M13','M14','M15','M16','M17','M18','M19','M20','M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')) {$auditOptions+='--require-m8'}
& $python (Join-Path $PSScriptRoot 'm6_package_audit.py') $stage --trim-runtime @auditOptions --output (Join-Path $work 'closure.json') *> (Join-Path $work 'closure.log')
if($LASTEXITCODE) {Get-Content (Join-Path $work 'closure.log') | Out-Host;throw 'Package dependency closure failed'}
$package=Join-Path $OutputDirectory ('Linux-Xbox_'+$Milestone+'_1.0.0.0_x64_Debug.msix')
& "$sdk\makeappx.exe" pack /d $stage /p $package /o /h SHA256 *> (Join-Path $work 'pack.log');if($LASTEXITCODE){throw 'Package generation failed'}
& "$sdk\signtool.exe" sign /fd SHA256 /f $CertificatePath $package *> (Join-Path $work 'sign.log');if($LASTEXITCODE){throw 'Package signing failed'}
[IO.File]::WriteAllBytes((Join-Path $OutputDirectory ('Linux-Xbox_'+$Milestone+'_Development.cer')),$certificate.Export([Security.Cryptography.X509Certificates.X509ContentType]::Cert))
Copy-Item (Join-Path $work 'closure.json') (Join-Path $OutputDirectory 'dependency-closure.json') -Force
& (Join-Path $PSScriptRoot 'Test-XboxAcceptancePackage.ps1') -PackagePath $package -CertificatePath (Join-Path $OutputDirectory ('Linux-Xbox_'+$Milestone+'_Development.cer')) -OutputDirectory $OutputDirectory -RequireM7:(($Milestone -like 'M7*' -or $Milestone -in @('M8','M9','M9.1','M9.2','M9.3','M9.4','M9.5','M10','M11','M12','M13','M14','M15','M16','M17','M18','M19','M20','M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41'))) -RequireM8:($Milestone -in @('M8','M9','M9.1','M9.2','M9.3','M9.4','M9.5','M10','M11','M12','M13','M14','M15','M16','M17','M18','M19','M20','M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')) -RequireAlsa:($Milestone -in @('M13','M14','M15','M16','M17','M18','M19','M20','M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')) -RequireFatNtfs:($Milestone -in @('M14','M15','M16','M17','M18','M19','M20','M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41'))
if($Milestone -in @('M15','M16','M17','M18','M19','M20','M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')) {
 & $python (Join-Path $PSScriptRoot 'Test-M15Package.py') $package; if($LASTEXITCODE){throw 'GPU package validation failed'}
 & $python (Join-Path $PSScriptRoot 'Test-M95PackageContents.py') $package; if($LASTEXITCODE){throw 'Current build package validation failed'}
}
if($Milestone -eq 'M16') { & $python (Join-Path $PSScriptRoot 'Test-M16Package.py') $package; if($LASTEXITCODE){throw 'External storage package validation failed'} }
if($Milestone -eq 'M17') { & $python (Join-Path $PSScriptRoot 'Test-M17Package.py') $package; if($LASTEXITCODE){throw 'External storage write package validation failed'} }
if($Milestone -in @('M18','M19','M20','M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')) { & $python (Join-Path $PSScriptRoot 'Test-M18Package.py') $package; if($LASTEXITCODE){throw 'DRM/KMS and CPU fix package validation failed'} }
Write-Output "Signed Debug x64 package: $package"

if($Milestone -in @('M20','M21','M22','M23','M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-M20Package.py') $package;if($LASTEXITCODE){throw 'D3D12 package audit failed'}}

if($Milestone -in @('M24','M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-M24Package.py') $package;if($LASTEXITCODE){throw 'Foot package audit failed'}}

if($Milestone -in @('M25','M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-M25Package.py') $package;if($LASTEXITCODE){throw 'M25 package audit failed'}}

if($Milestone -in @('M26','M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-M26Package.py') $package;if($LASTEXITCODE){throw 'M26 package audit failed'}}

if($Milestone -in @('M27','M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-M27Package.py') $package;if($LASTEXITCODE){throw 'M27 package audit failed'}}

if($Milestone -in @('M28','M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-M28Package.py') $package;if($LASTEXITCODE){throw 'M28 package audit failed'}}

if($Milestone -in @('M29','M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-M29Package.py') $package;if($LASTEXITCODE){throw 'M29 package audit failed'}}

if($Milestone -in @('M30','M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-M30Package.py') $package;if($LASTEXITCODE){throw 'M30 package audit failed'}}

if($Milestone -in @('M31','M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-M31Package.py') $package;if($LASTEXITCODE){throw 'M31 package audit failed'}}

if($Milestone -in @('M32','M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-M32Package.py') $package;if($LASTEXITCODE){throw 'M32 package audit failed'}}

if($Milestone -in @('M33','M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-M33Package.py') $package;if($LASTEXITCODE){throw 'M33 package audit failed'}}

if($Milestone -in @('M34','M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-M34Package.py') $package;if($LASTEXITCODE){throw 'M34 package audit failed'}}

if($Milestone -in @('M35','M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-M35Package.py') $package;if($LASTEXITCODE){throw 'M35 audit failed'}}
if($Milestone -in @('M36.1','M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-M361Package.py') $package;if($LASTEXITCODE){throw 'M36.1 foundation audit failed'}}

if($Milestone -in @('M36.2','M36.3','M36.4','M37','M38','M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-WorkerStatePackage.py') $package;if($LASTEXITCODE){throw 'Worker state audit failed'}}

if($Milestone -in @('M36.3','M36.4','M37','M38','M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-SharedVmPackage.py') $package;if($LASTEXITCODE){throw 'Shared VM audit failed'}}

if($Milestone -in @('M36.4','M37','M38','M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-WorkerPoolPackage.py') $package;if($LASTEXITCODE){throw 'Worker pool audit failed'}}

if($Milestone -in @('M37','M38','M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-PreemptionPackage.py') $package;if($LASTEXITCODE){throw 'Preemption package audit failed'}}

if($Milestone -in @('M38','M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-RootfsPackage.py') $package;if($LASTEXITCODE){throw 'Rootfs package audit failed'}}

if($Milestone -in @('M39','M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-DistributionCatalogPackage.py') $package;if($LASTEXITCODE){throw 'Distribution catalog audit failed'}}

if($Milestone -in @('M40','M41')){& $python (Join-Path $PSScriptRoot 'Test-Elf32ProbePackage.py') $package;if($LASTEXITCODE){throw 'Native ELF32 probe package audit failed'}}

if($Milestone -eq 'M41'){& $python (Join-Path $PSScriptRoot 'Test-M41Package.py') $package;if($LASTEXITCODE){throw 'M41 probe and desktop package audit failed'}}
