#requires -Version 7.0
param([switch]$NoBuild)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'));$validation=Join-Path $project 'validation'
if(!$NoBuild){& "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> "$validation/m18-host-build.log";if($LASTEXITCODE){throw 'KMS host build failed'}}
$work=Join-Path $validation ('m20-d3d12-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
$image=Join-Path $work 'home.img';Copy-Item "$project/Assets/LinuxHomeSeed.img" $image
$probe=Join-Path $moco '.native-kernel/host/kernel_boot_probe.exe'
function Probe($arguments,$name){
 $stdout=Join-Path $work "$name.log";$stderr=Join-Path $work "$name.stderr";$quoted=@($arguments|ForEach-Object{'"'+$_+'"'})
 $start=@{FilePath=$probe;WindowStyle='Hidden';PassThru=$true;RedirectStandardOutput=$stdout;RedirectStandardError=$stderr};if($quoted.Count){$start.ArgumentList=$quoted}
 $p=Start-Process @start
 try{if(!$p.WaitForExit(60000)){$p.Kill($true);$p.WaitForExit();throw "Timeout: $name"};$status=$p.ExitCode}finally{$p.Dispose()}
 $text=Get-Content $stdout -Raw;if($status){Get-Content $stdout -Tail 45|Out-Host;throw "KMS case failed: $name exit=$status"};$text
}
$env:MOCO_FORCE_SOFTWARE_TLS='1'
$artifact=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$moco/src/colinux/os/uwp/user/programs/d3d12_test.c" -Name d3d12 -OutputDirectory "$work/program" -Libc
$null=Probe @('install',$image,$artifact.ElfPath,$artifact.ProfilePath,'d3d12') 'install'
$commands=Join-Path $work 'commands.txt';[IO.File]::WriteAllText($commands,"exec /home/apps/d3d12/program`n")
$text=Probe @('script',$image,$commands) 'd3d12'
if(!$text.Contains('D12 layouts formats semantics topologies vertex index configurable GPU pixels and negatives OK')){throw 'D3D12 test incomplete'}
[pscustomobject]@{Passed=$true;Work=$work;ConfigurableLayouts=$true;ConfigurableTopologies=$true;VertexBuffers=$true;Index16=$true;Index32=$true;ConfigurableDrawDispatch=$true;DrawDispatch=$true;DirectSharedTexture=$true;ShaderUpload=$true;BuiltinShaders=$true;XboxExecuted=$false;Installed=$false}|ConvertTo-Json|Set-Content "$validation/m23-d3d12.json"
Write-Output 'PASS: Linux -> D3D12 resources, clear commands, queue/fences, shader upload, draw/dispatch and shared UWP presentation'
