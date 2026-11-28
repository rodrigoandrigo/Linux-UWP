@echo off
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
if not exist "%~dp0..\x64\FsProbe" mkdir "%~dp0..\x64\FsProbe"
pushd "%~dp0..\x64\FsProbe"
ml64 /nologo /c /Fonative_entry_x64.obj "../../../../MoCoLinux/src/colinux/os/uwp/user/native_entry_x64.asm"
if errorlevel 1 (popd & exit /b 1)
cl /nologo /EHsc /W4 /WX /std:c++17 "../../../../MoCoLinux/src/colinux/os/uwp/tests/fs_context_probe.cpp" native_entry_x64.obj /Fe:fs_context_probe.exe
if errorlevel 1 (popd & exit /b 1)
fs_context_probe.exe
set probe_result=%errorlevel%
popd
exit /b %probe_result%
