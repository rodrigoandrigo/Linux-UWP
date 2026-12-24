@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
if not exist "%~dp0..\x64\HostTests" mkdir "%~dp0..\x64\HostTests"
pushd "%~dp0..\x64\HostTests"
cl /nologo /std:c++17 /EHsc /W4 /WX /DUNICODE /D_UNICODE "../../../MoCoLinux/src/colinux/os/uwp/tests/diagnostic_log_tests.cpp" /Fe:diagnostic_log_tests.exe /link WindowsApp.lib
if errorlevel 1 (popd & exit /b 1)
diagnostic_log_tests.exe
set testResult=%errorlevel%
popd
exit /b %testResult%
