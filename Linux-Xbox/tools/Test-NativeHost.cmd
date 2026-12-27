@echo off
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
set "hosttests_dir=%~dp0..\x64\HostTests"
if /i "%~1"=="WorkerStateHostTests" set "hosttests_dir=%~dp0..\x64\WorkerStateHostTests"
if not exist "%hosttests_dir%" mkdir "%hosttests_dir%"
pushd "%hosttests_dir%"
ml64 /nologo /c /Fonative_entry_x64.obj "../../../MoCoLinux/src/colinux/os/uwp/user/native_entry_x64.asm"
if errorlevel 1 (popd & exit /b 1)
cl /nologo /EHsc /W4 /WX /std:c++17 /DUNICODE /D_UNICODE "../../../MoCoLinux/src/colinux/os/uwp/user/native_host.cpp" "../../../MoCoLinux/src/colinux/os/uwp/user/native_elf.cpp" "../../../MoCoLinux/src/colinux/os/uwp/tests/native_elf_tests.cpp" native_entry_x64.obj "../../../MoCoLinux/src/colinux/os/uwp/user/native_region.cpp" "../../../MoCoLinux/src/colinux/os/uwp/tests/native_region_tests.cpp" "../../../MoCoLinux/src/colinux/os/uwp/user/framebuffer_presenter.cpp" "../../../MoCoLinux/src/colinux/os/uwp/user/gpu_compositor.cpp" "../../../MoCoLinux/src/colinux/os/uwp/tests/presenter_tests.cpp" "../../../MoCoLinux/src/colinux/os/uwp/user/user_devices.cpp" "../../../MoCoLinux/src/colinux/os/uwp/user/elf_stage.cpp" "../../../MoCoLinux/src/colinux/os/uwp/user/elf_dynamic.cpp" "../../../MoCoLinux/src/colinux/os/uwp/tests/device_elf_tests.cpp" "../../../MoCoLinux/src/colinux/os/uwp/user/user_mmu.cpp" "../../../MoCoLinux/src/colinux/os/uwp/user/user_syscalls.cpp" "../../../MoCoLinux/src/colinux/os/uwp/tests/mmu_syscall_tests.cpp" "../../../MoCoLinux/src/colinux/os/uwp/tests/host_tests.cpp" "../../../MoCoLinux/src/colinux/os/uwp/tests/software_fs_tests.cpp" "../../../MoCoLinux/src/colinux/os/uwp/tests/lifecycle_tests.cpp" /Fehost_tests.exe /link WindowsApp.lib d3d11.lib d2d1.lib dxgi.lib
if errorlevel 1 (popd & exit /b 1)
host_tests.exe
set test_result=%errorlevel%
popd
exit /b %test_result%







