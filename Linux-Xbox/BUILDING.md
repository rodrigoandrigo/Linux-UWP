# Local x64 build and component checks

Run these commands in PowerShell from the `Linux-UWP` root. Keep
`Linux-Xbox` and `MoCoLinux` as sibling directories.

Prerequisites: Visual Studio with C++ UWP tools (`v145`), Windows SDK
10.0.26100.0, MSYS2 in `C:\msys64` with UCRT Python and MSYS
GCC/make/flex/bison/bc, and Python available on PATH.

## Prepare the pinned Linux 6.12 LKL kernel

```powershell
& ./MoCoLinux/src/colinux/os/uwp/kernel/Prepare-LklKernel.ps1
```

The script downloads the archive directly, checks the pinned SHA256, applies
the native patches and generates `MoCoLinux/.native-kernel/build-lkl-native/lkl-msvc.obj`
and the host ABI header. It does not use the Git executable. Failed downloads
are discarded; rerun the script after a server or network failure.

Alternatively, fetch the same pinned revision with Git and check out only the
build subset (use an empty source cache or an existing Git source cache):

```powershell
& ./MoCoLinux/src/colinux/os/uwp/kernel/Prepare-LklKernel.ps1 -UseGit
```

Git mode verifies `HEAD` against `source.lock.json`. Linux filename and long
path settings are applied only to the source cache repository.

## Prepare the shared musl runtime

```powershell
& ./Linux-Xbox/tools/Build-LinuxMuslShared.ps1
```

This stages the profiled loader/libc and licenses in the local build cache.
Both x64 layouts include these files and populate `/lib` at kernel startup.
It does not install or register a Windows package.

## Build without deployment or signing

```powershell
& 'C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe' `
    ./Linux-Xbox/Linux-Xbox.vcxproj /t:Build /m:4 `
    /p:Configuration=Debug /p:Platform=x64 `
    /p:AppxPackageSigningEnabled=false /p:AppxPackage=false
if ($LASTEXITCODE -ne 0) { throw 'UWP build failed.' }
```

Use `/p:Configuration=Release` for the optimized build. Executables are under
`Linux-Xbox/x64/<Configuration>/Linux-Xbox/`.

## Component checks without package installation

```powershell
New-Item -ItemType Directory -Force ./Linux-Xbox/validation | Out-Null
& ./Linux-Xbox/tools/Test-NativeHost.cmd
if ($LASTEXITCODE -ne 0) { throw 'Host component tests failed.' }
& ./Linux-Xbox/tools/Test-XboxLinuxTransport.ps1
if ($LASTEXITCODE -ne 0) { throw 'Mock transport tests failed.' }
& ./Linux-Xbox/tools/Test-LinuxHomeImage.ps1 -ImagePath ./Linux-Xbox/Assets/LinuxHomeSeed.img

# Requires the prepared LKL object and generated header:
& ./MoCoLinux/src/colinux/os/uwp/kernel/build-host.cmd
if ($LASTEXITCODE -ne 0) { throw 'Kernel host build failed.' }
& ./MoCoLinux/.native-kernel/host/kernel_boot_probe.exe
if ($LASTEXITCODE -ne 0) { throw 'Kernel boot probe failed.' }

# Requires the static musl source port and LLVM for the test programs:
& ./Linux-Xbox/tools/Build-LinuxLibc.ps1
& ./Linux-Xbox/tools/Test-LinuxCliComponents.ps1
```

O agregador inclui 28 componentes CLI, incluindo threads, mapas por arquivo, ELF dinâmico, loader musl, compositor e sessão desktop. Para executar apenas
M1: `./Linux-Xbox/tools/Test-LinuxThreads.ps1 -CliOnly`. Consulte
[M1-THREADS.md](M1-THREADS.md) para o modelo cooperativo e suas limitações.
Para M2: `./Linux-Xbox/tools/Test-LinuxFileMappings.ps1 -CliOnly`; consulte [M2-FILE-MAPPINGS.md](M2-FILE-MAPPINGS.md).

Para M3: `./Linux-Xbox/tools/Test-LinuxMuslLoader.ps1 -CliOnly` e `./Linux-Xbox/tools/Test-LinuxDynamicElf.ps1 -CliOnly`; consulte [M3-ELF-DYNAMIC.md](M3-ELF-DYNAMIC.md).

Para preparar o runtime gráfico M4 antes dos builds x64:
reexecute `Prepare-LklKernel.ps1` para incorporar FILE_LOCKING e o ABI de
credenciais nativas, depois `./Linux-Xbox/tools/Build-LinuxCompositor.ps1`. Para validar:
`./Linux-Xbox/tools/Test-LinuxCompositor.ps1 -CliOnly`.
Consulte [M4-COMPOSITOR.md](M4-COMPOSITOR.md) para fontes, dependências e limites.

Para M5, use `./Linux-Xbox/tools/Build-LinuxDesktop.ps1` e
`./Linux-Xbox/tools/Test-LinuxDesktop.ps1 -CliOnly`. Consulte
[M5-DESKTOP-SESSION.md](M5-DESKTOP-SESSION.md) para os aplicativos, serviços,
persistência e limites de recursos. A sessão abre pelo comando `session`.

Para preparar o pacote M6 **Debug x64 assinado e com runtimes locais**:
`./Linux-Xbox/tools/Build-XboxAcceptancePackage.ps1`. Ele não instala o pacote
ou certificado. Valide com `./Linux-Xbox/tools/Test-M6Preparation.ps1`.
O MSIX final fica em `AppPackages/M6/`; os pacotes intermediários do MSBuild
não são o artefato autocontido de entrega. Consulte [M6-XBOX-ACCEPTANCE.md](M6-XBOX-ACCEPTANCE.md).

These are desktop component checks and simulated Device Portal checks.
They do not validate execution in the UWP AppContainer or on Xbox hardware.
No package registration, certificate installation or deployment is required.




