/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "kernel_boot.h"
#include "elf_exec.h"
#include "../user/user_devices.h"
#include <cstdio>
#include <array>
int wmain(int argc, wchar_t** argv)
{
    if (argc > 1 && std::wstring(argv[1]) == L"script") {
        if (argc != 4) { std::puts("usage: kernel_boot_probe script image commands-file"); return 2; }
        std::FILE* file = nullptr;
        if (_wfopen_s(&file, argv[3], L"rb") || !file) return 2;
        std::array<char, 65537> bytes;
        const auto size = std::fread(bytes.data(), 1, bytes.size(), file);
        const bool failed = std::ferror(file) != 0;
        std::fclose(file);
        if (failed || size > 65536) { std::puts("Script must be at most 64 KiB."); return 2; }
        moco::uwp::UserDevices devices;
        if (!devices.FeedConsole(std::string(bytes.data(), size))) return 2;
        devices.CloseConsoleInput();
        const auto result = moco::uwp::kernel::RunLinuxSession(devices, argv[2]);
        std::printf("%s", devices.TakeConsoleOutput().c_str());
        std::printf("SCRIPT status=%lld; exit=%u; exec=%llu; mount=%lld; unmount=%lld; sync=%lld; flush=%lld; signal=%u; resumes=%llu; yields=%llu; fs_repairs=%llu\n",
            static_cast<long long>(result.status), result.terminalExit, static_cast<unsigned long long>(result.execTransitions),
            static_cast<long long>(result.mount), static_cast<long long>(result.unmount),
            static_cast<long long>(result.diskSync), static_cast<long long>(result.diskFlush), result.terminalSignal,
            static_cast<unsigned long long>(result.terminalResumes),static_cast<unsigned long long>(result.terminalYields),
            static_cast<unsigned long long>(result.terminalTlsRecoveries));
        return result.status ? 1 : static_cast<int>(result.terminalExit);
    }
    if (argc > 1 && std::wstring(argv[1]) == L"install") {
        if (argc != 6) { std::puts("usage: kernel_boot_probe install image elf profile name"); return 2; }
        std::string name;
        for (const wchar_t* p = argv[5]; *p; ++p) { if (*p > 127) return 2; name.push_back(static_cast<char>(*p)); }
        moco::uwp::kernel::ExecImage image;
        const auto loaded = moco::uwp::kernel::LoadHostExecPackage(argv[3], argv[4], image);
        if (loaded) { std::printf("INSTALL validation=%lld; image untouched\n", static_cast<long long>(loaded)); return 3; }
        moco::uwp::UserDevices devices;
        devices.FeedConsole("exit\n");
        const auto result = moco::uwp::kernel::RunLinuxSession(devices, argv[2], &image, name.c_str());
        std::printf("INSTALL status=%lld; install=%lld; mount=%lld; unmount=%lld; sync=%lld; flush=%lld\n",
            static_cast<long long>(result.status), static_cast<long long>(result.install), static_cast<long long>(result.mount),
            static_cast<long long>(result.unmount), static_cast<long long>(result.diskSync), static_cast<long long>(result.diskFlush));
        if (!result.status) std::printf("Installed /home/apps/%s/program\n", name.c_str());
        return result.status ? 1 : 0;
    }
    std::puts("Starting actual Linux 6.12 LKL kernel with native UWP host callbacks...");
    moco::uwp::UserDevices terminal;
    const bool persistent = argc > 2;
    const bool readOnlyTest = argc > 1 && std::wstring(argv[1]) == L"persist-read";
    if (persistent) {
        terminal.FeedConsole("exec /bin/missing\n");
        if (!readOnlyTest) terminal.FeedConsole("cp /bin/moco-argv /home/moco-argv\ncp /bin/moco-argv.moco /home/moco-argv.moco\nexec /home/moco-argv hello Linux\nchmod 755 /home/moco-argv\n");
        terminal.FeedConsole("exec /home/moco-argv hello Linux\n");
    }
    if (persistent && !readOnlyTest) terminal.FeedConsole("write /home/persistent.txt disk-roundtrip-ok\n");
    if (persistent) terminal.FeedConsole("cat /home/persistent.txt\n");
    if (argc > 1) {
        terminal.FeedConsole(std::string("uname\npwd\nmkdir /work\ncd /work\nwrite note terminal-vfs-ok\ncat note\nls\ngraphics\ndesktop\ncat ") +
            (persistent ? "/home/desktop-note.txt" : "/desktop-note.txt") + "\nexit\n");
        terminal.PushInput({moco::uwp::HostInput::Kind::PointerButton, 1, 880, 140, true});
        terminal.PushInput({moco::uwp::HostInput::Kind::PointerButton, 2, 880, 140, false});
        terminal.PushInput({moco::uwp::HostInput::Kind::PointerButton, 1, 1060, 140, true});
    }
    const auto result = argc > 1 ? moco::uwp::kernel::RunLinuxSession(terminal, persistent ? argv[2] : nullptr) : moco::uwp::kernel::RunKernelBootProbe();
    std::printf("%s", result.log.c_str());
    std::printf("status=%lld boot=%d running=%d uname=%lld release=%s write=%lld read=%lld halt=%lld\n",
        static_cast<long long>(result.status), result.boot, int(result.running), static_cast<long long>(result.uname),
        result.release.c_str(), static_cast<long long>(result.written), static_cast<long long>(result.read),
        static_cast<long long>(result.halt));
    std::printf("ELF status=%lld exit=%u syscalls=%llu kernel_calls=%llu fork_state=%lld\n%s",
        static_cast<long long>(result.elfStatus), result.elfExit,
        static_cast<unsigned long long>(result.elfSyscalls), static_cast<unsigned long long>(result.kernelCalls),
        static_cast<long long>(result.forkState), result.elfOutput.c_str());
    if (argc > 1) {
        const auto output = terminal.TakeConsoleOutput();
        if (persistent && (result.execTransitions != 3 || output.find("execve: argc argv envp OK\n") == std::string::npos ||
            output.find("execve: hash/EFAULT/E2BIG rejection and failed-exec descriptor preservation OK\n") == std::string::npos ||
            output.find("execve: CLOEXEC and inherited descriptor OK\n") == std::string::npos ||
            output.find("execve: nova imagem do terminal iniciada\n") == std::string::npos ||
            output.find("execve TEST FAIL") != std::string::npos || output.find("ERRO: execve retornou") != std::string::npos)) {
            std::printf("exec transitions=%llu\n%s", static_cast<unsigned long long>(result.execTransitions), output.c_str()); return 4;
        }
        std::printf("DISK mount=%lld unmount=%lld flush=%lld\n", static_cast<long long>(result.mount),
            static_cast<long long>(result.unmount), static_cast<long long>(result.diskFlush));
        if (persistent && (result.mount || result.unmount || result.diskFlush ||
            output.find("linux$ cat /home/persistent.txt\ndisk-roundtrip-ok\n") == std::string::npos)) return 3;
        std::printf("TERMINAL status=%lld exit=%u syscalls=%llu\n%s", static_cast<long long>(result.terminalStatus),
            result.terminalExit, static_cast<unsigned long long>(result.terminalSyscalls), output.c_str());
        std::uint64_t generation = 0;
        std::vector<std::uint32_t> pixels;
        if (result.terminalStatus || result.terminalExit || output.find("linux$ cat note\nterminal-vfs-ok\n") == std::string::npos ||
            output.find("note\n") == std::string::npos || output.find("framebuffer: 1280x720") == std::string::npos ||
            output.find("desktop: file created\n") == std::string::npos ||
            output.find(std::string("linux$ cat ") + (persistent ? "/home/desktop-note.txt" : "/desktop-note.txt") +
                "\narquivo-criado-pela-interface-linux\n") == std::string::npos ||
            !terminal.Snapshot(generation, pixels) || pixels.size() != 1280 * 720 || pixels[0] != 0xff101c30u) return 2;
        std::puts("PASS: native Linux terminal, kernel directories/files and ELF-produced framebuffer pixels");
    }
    if (result.status) return 1;
    std::puts("PASS: real Linux kernel boot, uname, VFS create/write/read and clean halt on Windows host");
    return 0;
}
