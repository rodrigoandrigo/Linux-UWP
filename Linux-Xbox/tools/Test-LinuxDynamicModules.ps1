#requires -Version 7.0
param([Parameter(Mandatory)][string]$ArtifactDirectory)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$probe=[IO.Path]::GetFullPath((Join-Path $project '..\MoCoLinux\.native-kernel\host\kernel_boot_probe.exe'))
$root=Join-Path $project ('validation\dynamic-modules-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force $root | Out-Null
function Edit-Elf([string]$path,[scriptblock]$change) {
 $bytes=[IO.File]::ReadAllBytes($path); & $change $bytes | Out-Null; [IO.File]::WriteAllBytes($path,$bytes)
 $profile=[IO.File]::ReadAllBytes($path+'.moco')
 [BitConverter]::GetBytes([uint64]$bytes.Length).CopyTo($profile,8)
 [Security.Cryptography.SHA256]::HashData($bytes).CopyTo($profile,24)
 [IO.File]::WriteAllBytes($path+'.moco',$profile)
}
function Find-Program([byte[]]$bytes,[uint32]$type) {
 $at=[BitConverter]::ToUInt64($bytes,32); $count=[BitConverter]::ToUInt16($bytes,56)
 for($i=0;$i -lt $count;$i++) { $p=[int]($at+$i*56); if([BitConverter]::ToUInt32($bytes,$p) -eq $type) { return $p } }
 throw "Missing program header $type"
}
function First-Rela([byte[]]$bytes) {
 $p=Find-Program $bytes 2; $at=[BitConverter]::ToUInt64($bytes,$p+8); $size=[BitConverter]::ToUInt64($bytes,$p+32); $address=0
 for($n=$at;$n -lt $at+$size;$n+=16) { if([BitConverter]::ToInt64($bytes,$n) -eq 7) { $address=[BitConverter]::ToUInt64($bytes,$n+8); break } }
 if(!$address) { throw 'No RELA table' }
 $ph=[BitConverter]::ToUInt64($bytes,32); $count=[BitConverter]::ToUInt16($bytes,56)
 for($i=0;$i -lt $count;$i++) { $p=[int]($ph+$i*56); if([BitConverter]::ToUInt32($bytes,$p) -ne 1) { continue }; $va=[BitConverter]::ToUInt64($bytes,$p+16); $size=[BitConverter]::ToUInt64($bytes,$p+32); if($address -ge $va -and $address-$va -lt $size) { return [int]([BitConverter]::ToUInt64($bytes,$p+8)+$address-$va) } }
 throw 'RELA table not backed'
}
$results=[Collections.Generic.List[object]]::new()
function Case([string]$name,[int]$expected,[scriptblock]$change) {
 $dir=Join-Path $root $name; New-Item -ItemType Directory $dir | Out-Null
 foreach($file in @('dynamic.elf','dynamic.elf.moco','libmiddle.so','libmiddle.so.moco','libleaf.so','libleaf.so.moco')) { Copy-Item (Join-Path $ArtifactDirectory $file) $dir }
 & $change $dir
 $report=& $probe link-host (Join-Path $dir 'dynamic.elf') (Join-Path $dir 'dynamic.elf.moco') $dir
 $status=$LASTEXITCODE; $text=$report -join "`n"; $report | Set-Content (Join-Path $dir 'result.log')
 if(!$text.Contains("LINK status=$expected;") -or ($expected -eq 0 -and $status -ne 0) -or ($expected -ne 0 -and ($status -ne 3 -or !$text.Contains('preserved=1')))) { throw "Module case failed: $name : $text" }
 $results.Add([pscustomobject]@{Case=$name; Expected=$expected; Status=$status; Report=$text})
 Write-Output "PASS: dynamic module case $name"
}
Case valid 0 { param($dir) }
Case fixed-main 0 { param($dir) Copy-Item (Join-Path $ArtifactDirectory 'dynamic-fixed.elf') (Join-Path $dir 'dynamic.elf') -Force; Copy-Item (Join-Path $ArtifactDirectory 'dynamic-fixed.elf.moco') (Join-Path $dir 'dynamic.elf.moco') -Force }
Case missing-module -2 { param($dir) Remove-Item (Join-Path $dir 'libleaf.so') }
Case missing-profile -2 { param($dir) Remove-Item (Join-Path $dir 'libleaf.so.moco') }
Case mismatched-profile -8 { param($dir) $path=Join-Path $dir 'libleaf.so'; $b=[IO.File]::ReadAllBytes($path); $b[63]=$b[63] -bxor 1; [IO.File]::WriteAllBytes($path,$b) }
Case invalid-phdr -8 { param($dir) Edit-Elf (Join-Path $dir 'libleaf.so') { param($b) [BitConverter]::GetBytes([uint64]::MaxValue).CopyTo($b,32) } }
Case unsupported-relocation -95 { param($dir) Edit-Elf (Join-Path $dir 'libmiddle.so') { param($b) $at=First-Rela $b; [BitConverter]::GetBytes([uint32]37).CopyTo($b,$at+8) } }
Case text-relocation -8 { param($dir) Edit-Elf (Join-Path $dir 'libmiddle.so') { param($b) $at=First-Rela $b; $ph=[BitConverter]::ToUInt64($b,32); $count=[BitConverter]::ToUInt16($b,56); for($i=0;$i -lt $count;$i++) { $p=[int]($ph+$i*56); if([BitConverter]::ToUInt32($b,$p) -eq 1 -and ([BitConverter]::ToUInt32($b,$p+4) -band 1)) { [BitConverter]::GetBytes([BitConverter]::ToUInt64($b,$p+16)).CopyTo($b,$at); break } } } }
Case unsupported-tls -95 { param($dir) Edit-Elf (Join-Path $dir 'libleaf.so') { param($b) $at=Find-Program $b 0x6474e551; [BitConverter]::GetBytes([uint32]7).CopyTo($b,$at); [BitConverter]::GetBytes([uint64]1).CopyTo($b,$at+40) } }
Case wrong-interpreter -95 { param($dir) Edit-Elf (Join-Path $dir 'dynamic.elf') { param($b) $at=Find-Program $b 3; $offset=[BitConverter]::ToUInt64($b,$at+8); $b[$offset+1]=[byte][char]'x' } }
Case unresolved-symbol -2 { param($dir) Edit-Elf (Join-Path $dir 'dynamic.elf') { param($b) $s=[Text.Encoding]::Latin1.GetString($b); $at=$s.IndexOf("app_value`0"); if($at -lt 0) { throw 'Missing symbol' }; $b[$at]=[byte][char]'z' } }
$results | ConvertTo-Json -Depth 4 | Set-Content (Join-Path $project 'validation\m3-module-results.json')
Write-Output "PASS: $($results.Count) dynamic module validation cases; no package installation."
$global:LASTEXITCODE=0
