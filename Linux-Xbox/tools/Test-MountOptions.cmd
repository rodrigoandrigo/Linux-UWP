@echo off
call "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 >nul
if errorlevel 1 exit /b 1
if not exist "%~dp0..\x64\MountOptionsTests" mkdir "%~dp0..\x64\MountOptionsTests"
pushd "%~dp0..\x64\MountOptionsTests"
cl /nologo /std:c++17 /EHsc /W4 /WX "%~dp0..\..\MoCoLinux\src\colinux\os\uwp\tests\mount_options_tests.cpp" /Fe:mount_options_tests.exe
if errorlevel 1 (popd & exit /b 1)
mount_options_tests.exe
set result=%errorlevel%
popd
exit /b %result%
