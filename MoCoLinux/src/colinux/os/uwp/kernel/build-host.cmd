@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
for %%I in ("%~dp0..\..\..\..\..") do set "nativeRoot=%%~fI"
if not exist "%nativeRoot%\.native-kernel\host" mkdir "%nativeRoot%\.native-kernel\host"
pushd "%nativeRoot%\.native-kernel\host"
if /I "%~1"=="-RelinkOnly" goto link_host
ml64 /nologo /c /Foelf32_probe_x64.obj "%~dp0..\user\elf32_probe_x64.asm"
if errorlevel 1 (popd & exit /b 1)
ml64 /nologo /c /Folkl_jump_x64.obj "%~dp0lkl_jump_x64.asm"
if errorlevel 1 (popd & exit /b 1)
ml64 /nologo /c /Fonative_entry_x64.obj "%~dp0..\user\native_entry_x64.asm"
if errorlevel 1 (popd & exit /b 1)
cl /nologo /std:c++17 /EHsc /W4 /WX /MD /DUNICODE /D_UNICODE /DMOCO_LKL_CONSOLE_PROBE /DWINAPI_FAMILY=WINAPI_FAMILY_APP /I"%nativeRoot%\.native-kernel\generated" /c "%~dp0lkl_host.cpp" "%~dp0lkl_disk.cpp" "%~dp0elf_exec.cpp" "%~dp0kernel_boot_probe.cpp" "%~dp0kernel_boot.cpp" "%~dp0rootfs.cpp" "%~dp0kernel_syscalls.cpp" "%~dp0host_network.cpp" "%~dp0host_audio.cpp" "%~dp0host_alsa.cpp" "%~dp0host_drm.cpp" "%~dp0external_fuse.cpp" "%~dp0..\user\native_elf.cpp" "%~dp0..\user\native_region.cpp" "%~dp0..\user\native_host.cpp" "%~dp0..\user\framebuffer_presenter.cpp" "%~dp0..\user\gpu_compositor.cpp" "%~dp0..\user\elf_stage.cpp" "%~dp0..\user\elf_dynamic.cpp" "%~dp0..\user\user_mmu.cpp" "%~dp0..\user\user_devices.cpp" "%~dp0..\user\user_syscalls.cpp"
if errorlevel 1 (popd & exit /b 1)
cl /nologo /std:c++20 /EHsc /W4 /WX /MD /DUNICODE /D_UNICODE /DMOCO_LKL_CONSOLE_PROBE /DWINAPI_FAMILY=WINAPI_FAMILY_APP /c "%~dp0..\user\external_storage.cpp"
if errorlevel 1 (popd & exit /b 1)
if not exist "%nativeRoot%\.native-kernel\build-lkl-native\lkl-msvc.obj" (popd & exit /b 2)
:link_host
link /nologo /out:kernel_boot_probe.exe /map:kernel_boot_probe.map lkl_host.obj lkl_disk.obj elf_exec.obj kernel_boot_probe.obj kernel_boot.obj rootfs.obj kernel_syscalls.obj host_network.obj host_audio.obj host_alsa.obj host_drm.obj external_fuse.obj external_storage.obj native_elf.obj native_region.obj native_host.obj elf_stage.obj elf_dynamic.obj user_mmu.obj user_devices.obj user_syscalls.obj native_entry_x64.obj elf32_probe_x64.obj lkl_jump_x64.obj "%nativeRoot%\.native-kernel\build-lkl-native\lkl-msvc.obj" framebuffer_presenter.obj gpu_compositor.obj WindowsApp.lib d3d11.lib d2d1.lib dxgi.lib
set nativeResult=%errorlevel%
popd
exit /b %nativeResult%











