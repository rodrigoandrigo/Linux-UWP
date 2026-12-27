@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
if not exist "%~dp0..\x64\GpuTests" mkdir "%~dp0..\x64\GpuTests"
pushd "%~dp0..\x64\GpuTests"
cl /nologo /std:c++17 /EHsc /W4 /WX /MD /DUNICODE /D_UNICODE /DWINAPI_FAMILY=WINAPI_FAMILY_APP "../../../MoCoLinux/src/colinux/os/uwp/user/gpu_compositor.cpp" "../../../MoCoLinux/src/colinux/os/uwp/tests/gpu_compositor_tests.cpp" /Fe:gpu_compositor_tests.exe /link WindowsApp.lib d3d11.lib d2d1.lib dxgi.lib
set result=%errorlevel%
popd
exit /b %result%
