@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
for %%I in ("%~dp0..\..\..\..\..") do set "nativeRoot=%%~fI"
pushd "%nativeRoot%\.native-kernel\host"
cl /nologo /std:c++17 /EHsc /W4 /WX /MD /DUNICODE /D_UNICODE /DWINAPI_FAMILY=WINAPI_FAMILY_APP "%~dp0host_audio_test.cpp" "%~dp0host_audio.cpp" /Fe:host_audio_test.exe /link WindowsApp.lib
set result=%errorlevel%
popd
exit /b %result%
