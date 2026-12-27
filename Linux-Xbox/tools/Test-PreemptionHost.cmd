@echo off
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
if not exist "%~dp0..\x64\PreemptionTests" mkdir "%~dp0..\x64\PreemptionTests"
cl /nologo /EHsc /W4 /WX /std:c++17 /DWINAPI_FAMILY=WINAPI_FAMILY_APP "%~dp0..\..\MoCoLinux\src\colinux\os\uwp\tests\preemption_tests.cpp" "%~dp0..\..\MoCoLinux\src\colinux\os\uwp\user\native_region.cpp" /Fe"%~dp0..\x64\PreemptionTests\preemption.exe" /Fo"%~dp0..\x64\PreemptionTests/" /link WindowsApp.lib
if errorlevel 1 exit /b 1
"%~dp0..\x64\PreemptionTests\preemption.exe"
