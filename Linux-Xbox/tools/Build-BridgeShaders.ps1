#requires -Version 7.0
$ErrorActionPreference='Stop'
$root=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../MoCoLinux/src/colinux/os/uwp/user'))
$fxc='C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64/fxc.exe'
foreach($entry in @('vs','ps','cs','ps_alt','vs_buffer','vs_color','ps_color','cs_alt')){
 $profile=if($entry -eq 'vs_buffer' -or $entry -eq 'vs_color'){'vs_5_0'}elseif($entry -eq 'ps_alt' -or $entry -eq 'ps_color'){'ps_5_0'}elseif($entry -eq 'cs_alt'){'cs_5_0'}else{$entry+'_5_0'}
 & $fxc /nologo /T $profile /E $entry /Fh "$root/bridge_$entry.h" /Vn "bridge_$entry" "$root/bridge_shaders.hlsl"
 if($LASTEXITCODE){throw "Shader compile failed: $entry"}
}
