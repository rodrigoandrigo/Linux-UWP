param(
    [Parameter(Mandatory=$true)][string]$ElfPath,
    [string]$OutputPath,
    [switch]$AllSyscalls,
    [string]$LlvmBin = 'C:\Program Files\LLVM\bin',
    [string]$SiteSymbolPattern = '^moco_[A-Za-z0-9_]+_site$'
)
$ErrorActionPreference = 'Stop'
$ElfPath = [IO.Path]::GetFullPath($ElfPath)
if (-not $OutputPath) { $OutputPath = $ElfPath + '.moco' }
$bytes = [IO.File]::ReadAllBytes($ElfPath)
if ($bytes.Length -lt 64 -or $bytes.Length -gt 16MB -or $bytes[0] -ne 0x7f -or
    [Text.Encoding]::ASCII.GetString($bytes,1,3) -ne 'ELF' -or $bytes[4] -ne 2 -or $bytes[5] -ne 1 -or
    [BitConverter]::ToUInt16($bytes,16) -notin @(2,3) -or [BitConverter]::ToUInt16($bytes,18) -ne 62) {
    throw 'Expected a bounded little-endian x86-64 ET_EXEC/ET_DYN ELF.'
}
$symbols = & (Join-Path $LlvmBin 'llvm-nm.exe') --defined-only $ElfPath
if ($LASTEXITCODE -ne 0) { throw 'ELF symbol extraction failed.' }
$sites = @($symbols | ForEach-Object {
    if ($_ -match '^([0-9a-fA-F]+)\s+\w\s+(\S+)$' -and $Matches[2] -match $SiteSymbolPattern) {
        # Save the address before a second regex can replace the Matches table.
        $address = ($_ -split '\s+')[0]
        [Convert]::ToUInt64($address,16)
    }
} | Sort-Object -Unique)
# LLVM supplies instruction boundaries; never scan arbitrary ELF bytes for FS.
$fsTag=[uint64]::Parse('8000000000000000',[Globalization.NumberStyles]::HexNumber)
$disassembly=& (Join-Path $LlvmBin 'llvm-objdump.exe') -d --x86-asm-syntax=intel $ElfPath
if($LASTEXITCODE) {throw 'FS instruction disassembly failed'}
$fsSites=@($disassembly | ForEach-Object {
 if($_ -match '(?:fs:|\b(?:rdfsbase|wrfsbase)\b)' -and $_ -match '^\s*([0-9a-fA-F]+):') {
  ([Convert]::ToUInt64($Matches[1],16) -bor $fsTag)
 }
})
if($AllSyscalls){$sites+=@($disassembly|ForEach-Object{if($_ -match '^\s*([0-9a-fA-F]+):\s+(?:[0-9a-fA-F]{2}\s+)+syscall\s*$'){[Convert]::ToUInt64($Matches[1],16)}})}
$sites=@(@($sites)+@($fsSites) | Sort-Object -Unique)
if ($sites.Count -gt 8192) { throw 'Expected at most 8192 exact syscall/FS instruction sites.' }
$phoff = [BitConverter]::ToUInt64($bytes,32)
$phsize = [BitConverter]::ToUInt16($bytes,54)
$phcount = [BitConverter]::ToUInt16($bytes,56)
if ($phsize -ne 56 -or $phoff -gt $bytes.Length -or [uint64]$phcount * 56 -gt $bytes.Length - $phoff) {
    throw 'Invalid ELF program-header table.'
}
foreach ($encodedSite in $sites) {
    $isFs=($encodedSite -band $fsTag) -ne 0
    $site=$encodedSite -band 0x7fffffffffffffff
    $valid = $false
    for ($i=0; $i -lt $phcount; ++$i) {
        $p = [int]($phoff + $i * 56)
        if ([BitConverter]::ToUInt32($bytes,$p) -ne 1 -or ([BitConverter]::ToUInt32($bytes,$p+4) -band 1) -eq 0) { continue }
        $offset = [BitConverter]::ToUInt64($bytes,$p+8)
        $address = [BitConverter]::ToUInt64($bytes,$p+16)
        $size = [BitConverter]::ToUInt64($bytes,$p+32)
        if ($site -lt $address -or $size -lt 2 -or $site - $address -gt $size - 2) { continue }
        $delta = $site - $address
        if ($offset -gt $bytes.Length -or $delta -gt $bytes.Length - $offset -or $bytes.Length - $offset - $delta -lt 2) { continue }
        $index = [int]($offset + $delta)
        if ($isFs -or ($bytes[$index] -eq 0x0f -and $bytes[$index+1] -eq 0x05)) { $valid = $true }
    }
    if (-not $valid) { throw "Declared syscall site is not SYSCALL in an executable segment: $site" }
}
$sha = [Security.Cryptography.SHA256]::Create()
try { $digest = $sha.ComputeHash($bytes) } finally { $sha.Dispose() }
$writer = [IO.BinaryWriter]::new([IO.File]::Create([IO.Path]::GetFullPath($OutputPath)))
try {
    $writer.Write([Text.Encoding]::ASCII.GetBytes('MOCOELF1'))
    $writer.Write([uint64]$bytes.Length); $writer.Write([uint64]$sites.Count)
    $writer.Write([byte[]]$digest); $writer.Write([uint64]1)
    foreach ($site in $sites) { $writer.Write([uint64]$site) }
} finally { $writer.Dispose() }
Write-Output "Generated matching ELF syscall profile: $OutputPath"

