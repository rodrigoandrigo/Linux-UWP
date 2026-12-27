@echo off
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
if not exist "%~dp0..\x64\M361Tests" mkdir "%~dp0..\x64\M361Tests"
ml64 /nologo /c /Fo"%~dp0..\x64\M361Tests\entry.obj" "%~dp0..\..\MoCoLinux\src\colinux\os\uwp\user\native_entry_x64.asm"
if errorlevel 1 exit /b 1
cl /nologo /EHsc /W4 /WX /std:c++17 "%~dp0..\..\MoCoLinux\src\colinux\os\uwp\tests\m361_workers.cpp" "%~dp0..\..\MoCoLinux\src\colinux\os\uwp\user\native_region.cpp" "%~dp0..\x64\M361Tests\entry.obj" /Fe"%~dp0..\x64\M361Tests\workers.exe" /Fo"%~dp0..\x64\M361Tests/" /link WindowsApp.lib
if errorlevel 1 exit /b 1
"%~dp0..\x64\M361Tests\workers.exe"
